#!/usr/bin/env python3
# license:BSD-3-Clause
# copyright-holders:reyco
"""Regenerate test/test_cpu6309/ref/ from MAME's HD6309 (machine coco3h).

  python3 tools/mame6309/regen.py [--mame PATH] [--roms DIR] [--keep]

MAME defaults to $MAME, else `mame` on the PATH; the ROM directory defaults
to $COCO_ROMS.

Builds a throw-away rompath under /tmp from symlinks, runs MAME headless with
runner.lua, converts each raw debugger trace into a reference file and checks
it (end reached, cycles increasing, every executed mnemonic equal to the
hand-written one). Nothing is written outside /tmp and the ref directory.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, HERE)
import progs  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(HERE))
REF = os.path.join(ROOT, "test", "test_cpu6309", "ref")
IO_WRITES = {0xFF90, 0xFF92, 0xFF93, 0xFF40, 0xFF48}
IO_READS = {0xFF92, 0xFF93, 0xFF40}
IRQ_NAMES = {0: "IRQ", 1: "FIRQ"}          # MAME M6809_IRQ_LINE, M6809_FIRQ_LINE; else NMI


def lua_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def write_lua(path, plist, outdir):
    out = ["PROGS = {"]
    for p in plist:
        mem = ",".join("{%d,%s}" % (a, lua_string(b.hex().upper())) for a, b, _ in p.memory())
        regs = ",".join("%s=%d" % (k, v) for k, v in sorted(p.regs.items()))
        checks = ",".join("{%d,%d}" % c for c in progs.CHECKS)
        out.append("{name=%s,endpc=%d,regs={%s},mem={%s},checks={%s}}," %
                   (lua_string(p.name), p.end, regs, mem, checks))
    out.append("}")
    out.append("OUTDIR = %s" % lua_string(outdir))
    with open(os.path.join(HERE, "runner.lua")) as f:
        out.append(f.read())
    with open(path, "w") as f:
        f.write("\n".join(out))


def make_rompath(scratch, roms):
    rp = os.path.join(scratch, "roms")
    for d in ("coco3h", "gime_ntsc", "coco_fdc"):
        os.makedirs(os.path.join(rp, d))
    os.symlink(os.path.join(roms, "coco3.rom"), os.path.join(rp, "coco3h", "coco3.rom"))
    for r in ("disk10.rom", "disk11.rom"):
        if os.path.exists(os.path.join(roms, r)):
            os.symlink(os.path.join(roms, r), os.path.join(rp, "coco_fdc", r))
    # The GIME character ROM is not dumped here; it only feeds the video
    # generator, so a zero file stands in (MAME warns about its checksum).
    with open(os.path.join(rp, "gime_ntsc", "gime_charset.bin"), "wb") as f:
        f.write(bytes(640))
    return rp


def mame_cmd(mame, rompath, script, scratch):
    return [mame, "coco3h", "-rompath", rompath, "-debug", "-debugger", "none",
            "-autoboot_script", script, "-video", "none", "-sound", "none",
            "-nothrottle", "-skip_gameinfo", "-noreadconfig", "-noplugins",
            "-nvram_directory", os.path.join(scratch, "nvram"),
            "-cfg_directory", os.path.join(scratch, "cfg"),
            "-state_directory", os.path.join(scratch, "sta"),
            "-diff_directory", os.path.join(scratch, "diff"),
            "-snapshot_directory", os.path.join(scratch, "snap"),
            "-input_directory", os.path.join(scratch, "inp")]


S_RE = re.compile(r"^([sS]) ((?:[0-9A-F]+ ){13})(\d+)\s*(?:([0-9A-F]{4}): (.*))?$")
I_RE = re.compile(r"^\s*\(interrupted at ([0-9A-F]{4}), IRQ (\d+)\)")


def parse_trace(path):
    recs = []
    with open(path) as f:
        for line in f:
            line = line.rstrip("\n")
            if not line.strip():
                continue
            m = I_RE.match(line)
            if m:
                n = int(m.group(2))
                recs.append(("i", IRQ_NAMES.get(n, "NMI"), int(m.group(1), 16), n))
                continue
            m = S_RE.match(line)
            if not m:
                raise ValueError("%s: cannot parse %r" % (path, line))
            f13 = [int(t, 16) for t in m.group(2).split()]
            recs.append(("s", m.group(1) == "S", f13, int(m.group(3)), m.group(4), (m.group(5) or "").strip()))
    return recs


def norm(s):
    s = s.split(";")[0] if not s.startswith(("OIM", "AIM", "EIM", "TIM")) else s.split(" ;")[0]
    return " ".join(s.split()).upper()


def hexlines(tag, addr, data, width=64):
    out = []
    for i in range(0, len(data), width):
        out.append("%s %04X %s" % (tag, addr + i, data[i:i + width].hex().upper()))
    return out


def sparse(addr, data):
    """Runs of non-zero bytes (gaps of < 4 zeros are kept inside a run)."""
    runs, i, n = [], 0, len(data)
    while i < n:
        if data[i] == 0:
            i += 1
            continue
        j = i
        while j < n:
            if data[j] != 0:
                j += 1
                continue
            k = j
            while k < n and data[k] == 0 and k - j < 4:
                k += 1
            if k < n and k - j < 4 and data[k] != 0:
                j = k
            else:
                break
        runs.append((addr + i, data[i:j]))
        i = j
    return runs


def convert(p, scratch, problems, diffs, fcb_quirks, io_seen):
    meta = {}
    finals = []
    outside = []
    with open(os.path.join(scratch, p.name + ".meta")) as f:
        for line in f:
            k, v = line.split(" ", 1)
            v = v.strip()
            if k == "final":
                a, h = v.split()
                finals.append((int(a, 16), bytes.fromhex(h)))
            elif k == "outside":
                kind, addr, n = v.split()
                outside.append((kind, int(addr, 16), int(n)))
            else:
                meta[k] = v
    if meta.get("status") != "ok":
        problems.append("%s: status %s" % (p.name, meta.get("status")))
    for kind, addr, n in sorted(outside):
        # Expected: the program's own I/O writes, and the dummy reads of the
        # handlers' CLR $FF92/$FF93/$FF40 (a flat bus returns its own byte there,
        # CLR's result does not depend on it).
        ok = (kind == "write" and addr in IO_WRITES) or (kind == "read" and addr in IO_READS)
        io_seen.add((kind, addr, ok))
        if not ok:
            problems.append("%s: %s at $%04X (x%d) outside RAM" % (p.name, kind, addr, n))
    if meta.get("loadmismatch") != "0":
        problems.append("%s: %s bytes did not read back after loading" % (p.name, meta.get("loadmismatch")))
    recs = parse_trace(os.path.join(scratch, p.name + ".trace"))
    comments = dict(progs.RUNTIME_COMMENTS)
    comments.update(p.comments())
    srecs = [r for r in recs if r[0] == "s"]
    if not srecs or not srecs[0][1]:
        problems.append("%s: no initial state line" % p.name)
        return None, 0
    base = srecs[0][3]
    out = []
    out.append("# HD6309 reference trace from MAME coco3h. Generated by tools/mame6309/regen.py; do not edit.")
    out.append("# %s: %s" % (p.name, p.desc))
    out.append("# s PC A B E F X Y U S DP CC V MD cycles ; MAME disassembly of the instruction at PC")
    out.append("name %s" % p.name)
    out.append("org %04X" % p.org)
    out.append("end %04X" % p.end)
    for a, b, c in p.memory():
        out.extend(hexlines("mem", a, b))
    for a, n in progs.CHECKS:
        out.append("check %04X %04X" % (a, n))
    last = -1
    nsteps = 0
    for r in recs:
        if r[0] == "i":
            out.append("i %s %04X" % (r[1], r[2]))
            continue
        _, initial, f13, cyc, dpc, dis = r
        pc = f13[0]
        if not initial and dpc and int(dpc, 16) != pc:
            problems.append("%s: trace PC mismatch %s" % (p.name, dpc))
        rel = cyc - base
        if rel < last or (rel == last and not initial):
            problems.append("%s: cycles not increasing at %04X" % (p.name, pc))
        last = rel
        mine = comments.get(pc)
        if mine is None:
            problems.append("%s: executed %04X, not an instruction start of the program" % (p.name, pc))
        elif not mine[1]:
            problems.append("%s: executed data at %04X" % (p.name, pc))
        if initial:
            dis = mine[0] if mine else "?"
        elif mine:
            my = mine[0]
            mm = norm(dis).split(" ")[0]
            if my.lower().startswith(("illegal", "lda    illegal")):
                pass
            elif dis.startswith("FCB") and not dis.startswith("FCB    $" + my.split()[0]):
                # MAME's disassembler shows FCB for $1050/$1057/$1058 (NEGW/ASRW/
                # ASLW: executed by its CPU core, unknown to its disassembler), and
                # in the trace also for the next good opcode after one of those or
                # after an illegal $10/$11 opcode. Execution is unaffected.
                dis = "%s [MAME trace disassembly showed: %s]" % (my.split(";")[0].strip(), dis)
                fcb_quirks.append((p.name, pc))
            elif norm(my).split(" ")[0] != mm:
                problems.append("%s: %04X mnemonic: mine %r, MAME %r" % (p.name, pc, my, dis))
            elif norm(my) != norm(dis):
                diffs.add((norm(my), norm(dis)))
        fields = "%04X %02X %02X %02X %02X %04X %04X %04X %04X %02X %02X %04X %02X" % tuple(f13)
        out.append("s %s %d ; %s" % (fields, rel, " ".join(dis.split())))
        nsteps += 1
    if srecs[-1][2][0] != p.end:
        problems.append("%s: last state PC %04X, expected end %04X" % (p.name, srecs[-1][2][0], p.end))
    for a, data in finals:
        for ra, rb in sparse(a, data):
            out.extend(hexlines("final", ra, rb))
    out.append("done")
    return "\n".join(out) + "\n", nsteps


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mame", default=os.environ.get("MAME", "mame"),
                    help="MAME binary (default: $MAME, else mame on the PATH)")
    ap.add_argument("--roms", default=os.environ.get("COCO_ROMS"),
                    help="CoCo ROM directory (default: $COCO_ROMS)")
    ap.add_argument("--keep", action="store_true", help="keep the /tmp scratch directory")
    ap.add_argument("--verbose", action="store_true", help="list operand spelling differences")
    ap.add_argument("--only", nargs="*", help="program names (default: all)")
    ap.add_argument("--from", dest="from_dir", help="convert the raw output kept in this scratch directory, don't run MAME")
    args = ap.parse_args()
    if not args.from_dir and not args.roms:
        ap.error("no ROM directory: set COCO_ROMS or pass --roms")

    plist = progs.programs()
    if args.only:
        plist = [p for p in plist if p.name in args.only]
    scratch = args.from_dir or tempfile.mkdtemp(prefix="mame6309.", dir="/tmp")
    if args.from_dir:
        args.keep = True
    try:
        if not args.from_dir:
            rompath = make_rompath(scratch, args.roms)
            script = os.path.join(scratch, "run.lua")
            write_lua(script, plist, scratch)
            cmd = mame_cmd(args.mame, rompath, script, scratch)
            print("running:", " ".join(cmd))
            with open(os.path.join(scratch, "mame.out"), "w") as mo:
                subprocess.run(cmd, cwd=scratch, stdout=mo, stderr=subprocess.STDOUT, timeout=1800)
        with open(os.path.join(scratch, "runner.log")) as f:
            print(f.read(), end="")
        problems, diffs, total, fcb_quirks, io_seen = [], set(), 0, [], set()
        os.makedirs(REF, exist_ok=True)
        if not args.only:
            for fn in os.listdir(REF):
                if fn.endswith(".txt") or fn == "INDEX":
                    os.remove(os.path.join(REF, fn))
        names = []
        for p in plist:
            text, n = convert(p, scratch, problems, diffs, fcb_quirks, io_seen)
            if text is None:
                continue
            with open(os.path.join(REF, p.name + ".txt"), "w") as f:
                f.write(text)
            names.append(p.name + ".txt")
            total += n
            print("%-12s %5d states %7d bytes" % (p.name, n, len(text)))
        if not args.only:
            with open(os.path.join(REF, "INDEX"), "w") as f:
                f.write("\n".join(names) + "\n")
        size = sum(os.path.getsize(os.path.join(REF, n)) for n in os.listdir(REF))
        print("total %d states, ref directory %d bytes" % (total, size))
        if args.verbose:
            for a, b in sorted(diffs):
                print("operand text differs: mine %-28s MAME %s" % (a, b))
        else:
            print("%d hand-written operands are spelled differently by MAME (--verbose lists them)" % len(diffs))
        print("accesses outside RAM:", " ".join("%s:%04X" % (k, a) for k, a, _ in sorted(io_seen)) or "none")
        if fcb_quirks:
            print("MAME trace disassembly showed FCB for executed code at %d places (see README)" % len(fcb_quirks))
        for pr in problems:
            print("PROBLEM:", pr)
        return 1 if problems else 0
    finally:
        if args.keep:
            print("scratch kept:", scratch)
        else:
            shutil.rmtree(scratch)


if __name__ == "__main__":
    sys.exit(main())
