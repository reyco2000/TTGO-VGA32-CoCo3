# Room in IRAM for Wi-Fi (Task 41), without patching FabGL or the framework.
#
# Linking esp_wifi adds about 16 KB to .iram0.text; at e7a2603 there were 2.4 KB free.
# Two pieces of code that this firmware never runs from an interrupt or with the flash
# cache off are moved to flash here:
#
# 1. FabGL code that is IRAM_ATTR but never runs here (~7.3 KB): the BitmappedDisplay-
#    Controller drawing code (displaycontroller.cpp) and its Rect helpers (fabutils.cpp),
#    and SoundGenerator (soundgen.cpp). Nothing draws through BitmappedDisplayController:
#    the picture is VGADirectController plus our own scanline callback, and fatalHalt
#    uses VGATextController, a TextualDisplayController; it is linked through vtables.
#    SoundGenerator is never started (audio_out owns I2S0), and its interrupt is not an
#    IRAM one anyway. After each of these files is compiled, and before it is archived,
#    objcopy renames its .iram1.N sections to .text.fabgl_flash.N (.iram1.N.literal to
#    .literal.fabgl_flash.N), so the flash text rule takes them. The build fails if a
#    renamed section holds anything but the expected class's code, or if there is
#    nothing to rename: either means FabGL changed.
#
# 2. libc time, stdio, strtol/strtoul/atoi and environment objects (~8.7 KB), and two string
#    objects only httpd links (Task 45b). The framework's prebuilt sections.ld puts them in
#    IRAM because of CONFIG_SPIRAM_CACHE_LIB*_IN_IRAM:
#    with the PSRAM workaround the ROM copies can't be used, and the IRAM copies keep
#    them callable with the cache off, as ROM code is. Nothing here calls them that way.
#    A filtered copy of the framework's sections.ld is written to the build dir, which
#    goes first in LIBPATH so `-T sections.ld` finds it (the dir is named after the
#    content, so a new copy changes the link command and SCons links again). For each
#    object in MOVED it drops the object's .iram0.text and .dram0.data (rodata) lines
#    and its EXCLUDE_FILE entries in .flash.text and .flash.rodata, so the generic flash
#    rules take its code and rodata. The copy is made from the pinned framework's file
#    at each build; nothing is vendored. The build fails if a line or entry it expects
#    is missing.
#    The other mem*, str* and ctype objects stay in IRAM: the VGA interrupt and core 1 use
#    them. So do itoa and utoa: abort() and __assert_func, in IRAM, call itoa.
import hashlib
import os
import re
import shutil
import subprocess

from SCons.Action import Action
from SCons.Environment import Base as SConsEnvironment

Import("env")

# ---- 1. FabGL code out of IRAM -------------------------------------------------------

# FabGL source -> the only (mangled) names its .iram1 sections may hold.
FABGL_OBJECTS = {
    "displaycontroller.cpp": "_ZN5fabgl26BitmappedDisplayController",
    "fabutils.cpp": "_ZNK5fabgl4Rect",  # Rect::merge, Rect::intersection: drawing helpers
    "devdrivers/soundgen.cpp": "_ZN5fabgl14SoundGenerator",  # never started: audio_out owns I2S0
}
IRAM_SECTION = re.compile(r"^\.iram1(\.\d+)?(\.literal)?$")


def _tool(build_env, name):
    # Found through the build env's PATH (the toolchain package), not os.environ's.
    path = build_env.WhereIs("xtensa-esp32-elf-" + name)
    if not path:
        raise SystemExit("extra_script_iram: xtensa-esp32-elf-%s not found" % name)
    return path


def _fabgl_to_flash_action(prefix):
    def action(target, source, env):
        obj = target[0].get_abspath()
        objdump = _tool(env, "objdump")
        out = subprocess.check_output([objdump, "-h", obj], text=True)
        names = []
        for line in out.splitlines():
            f = line.split()
            if len(f) >= 2 and f[0].isdigit() and IRAM_SECTION.match(f[1]):
                names.append(f[1])
        if not names:
            raise SystemExit("extra_script_iram: no .iram1 sections in %s: FabGL changed?" % obj)
        code = set(n for n in names if not n.endswith(".literal"))
        seen = set()
        for line in subprocess.check_output([objdump, "-t", obj], text=True).splitlines():
            f = line.split()
            # "addr l/g F .iram1.N size name"
            if " F " in line and len(f) >= 6 and f[-3] in code:
                if not f[-1].startswith(prefix):
                    raise SystemExit("extra_script_iram: %s in %s is not %s" % (f[-1], obj, prefix))
                seen.add(f[-3])
        if seen != code:
            raise SystemExit("extra_script_iram: %s: IRAM section without a %s function" % (obj, prefix))
        args = [_tool(env, "objcopy")]
        for n in names:
            if n.endswith(".literal"):
                new = ".literal.fabgl_flash" + n[len(".iram1"):-len(".literal")]
            else:
                new = ".text.fabgl_flash" + n[len(".iram1"):]
            args += ["--rename-section", "%s=%s" % (n, new)]
        subprocess.check_call(args + [obj])
        print("extra_script_iram: %s: %d IRAM sections moved to flash" % (os.path.basename(obj), len(names)))

    return action


def _fabgl_middleware(prefix):
    def middleware(build_env, node):
        own = build_env.Clone()
        # Unused by the source; it changes the command line, so an object built before
        # this step existed is compiled again and gets the rename.
        own.Append(CPPDEFINES=[("COCO_FABGL_IRAM_TO_FLASH", 1)])
        obj = own.Object(node)
        # SCons's own AddPostAction: PlatformIO's wrapper defers it to a list that is
        # never run for this env when the object does not exist yet, as on a clean build.
        SConsEnvironment.AddPostAction(own, obj, Action(_fabgl_to_flash_action(prefix), None))
        return obj

    return middleware


for _src, _prefix in FABGL_OBJECTS.items():
    env.AddBuildMiddleware(_fabgl_middleware(_prefix), "*/FabGL/src/" + _src)

# ---- 2. libc objects out of IRAM -----------------------------------------------------

MOVED = [
    # time
    "mktime", "tzset_r", "lcltime_r", "gmtime_r", "tzcalc_limits", "time", "tzset", "tzlock", "gettzinfo",
    # stdio
    "fvwrite", "findfp", "fflush", "ungetc", "refill", "makebuf", "fclose", "wsetup", "stdio", "fwalk", "wctomb_r",
    # number parsing. itoa and utoa stay: abort() and __assert_func, in IRAM, call itoa.
    # atoi (Task 44: lwIP's netif_find, from the sockets) is called by nothing in IRAM; its
    # own callee, _strtol_r, is already moved.
    "strtol", "strtoul", "sccl", "atoi",
    # environment
    "getenv_r", "envlock",
    # Task 45b: esp_http_server's (httpd_parse: strncasecmp; httpd_ws: strtok_r), linked only
    # for it. Its task is on core 0 and never runs with the cache off; nothing in IRAM calls
    # them (core 1 and the VGA interrupt use mem*, str*cpy/len/chr, not these).
    "strncasecmp", "strtok_r",
]


def _filtered_sections_ld(text):
    lines = text.split("\n")

    def section_of(i):
        for j in range(i, -1, -1):
            m = re.match(r"^  (\.[\w.]+)\s*(\(NOLOAD\))?\s*:", lines[j])
            if m:
                return m.group(1)
        return None

    for obj in MOVED:
        tok = "*libc.a:lib_a-%s.*" % obj
        iram_line = "    %s(.literal .literal.* .text .text.*)" % tok
        dram_line = "    %s(.rodata .rodata.* .sdata2 .sdata2.* .srodata .srodata.*)" % tok
        for want, sect in ((iram_line, ".iram0.text"), (dram_line, ".dram0.data")):
            hits = [i for i, l in enumerate(lines) if l == want]
            if len(hits) != 1 or section_of(hits[0]) != sect:
                raise SystemExit("extra_script_iram: sections.ld: expected one %s line for %s" % (sect, obj))
            del lines[hits[0]]
        pat = re.compile(r" " + re.escape(tok) + r"(?=[ )])")
        for sect in (".flash.text", ".flash.rodata"):
            hits = [i for i, l in enumerate(lines) if "EXCLUDE_FILE(" in l and pat.search(l) and section_of(i) == sect]
            if len(hits) != 1:
                raise SystemExit("extra_script_iram: sections.ld: expected %s EXCLUDE_FILE for %s" % (sect, obj))
            lines[hits[0]] = pat.sub("", lines[hits[0]])
    out = "\n".join(lines)
    # The intent, stated directly: no rule anywhere still names a moved object.
    for obj in MOVED:
        if ("*libc.a:lib_a-%s.*" % obj) in out:
            raise SystemExit("extra_script_iram: sections.ld: lib_a-%s still named after filtering" % obj)
    return out


def _framework_sections_ld():
    fw = env.PioPlatform().get_package_dir("framework-arduinoespressif32")
    return os.path.join(fw, "tools", "sdk", "esp32", "ld", "sections.ld")


with open(_framework_sections_ld()) as f:
    new_text = "/* Generated by extra_script_iram.py from the framework's sections.ld. */\n" + _filtered_sections_ld(f.read())
# The dir is named after the content: a new copy changes the link command, so SCons links
# again (a script found through -L is not a dependency it tracks).
ld_root = os.path.join(env.subst("$BUILD_DIR"), "ld_iram")
ld_dir = os.path.join(ld_root, hashlib.sha1(new_text.encode()).hexdigest()[:12])
ld_out = os.path.join(ld_dir, "sections.ld")
if not os.path.exists(ld_out):
    if os.path.isdir(ld_root):
        shutil.rmtree(ld_root)
    os.makedirs(ld_dir)
    with open(ld_out, "w") as f:
        f.write(new_text)

# The framework's script appends its own ld dir later; ours is searched first.
env.Prepend(LIBPATH=[ld_dir])
