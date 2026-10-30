# The scanline path gets its own flags, without touching the rest of the firmware.
#
# -Os: the framework's flags put it after build_flags, so it beats our -O2.
# -mfix-esp32-psram-cache-issue: a memw after every store, which is most of the cost
# of writing a line pixel by pixel. What it protects against is a store to PSRAM
# getting lost (sdkconfig CONFIG_SPIRAM_CACHE_WORKAROUND); these two files only ever
# read PSRAM, and store to internal RAM.
Import("env")

DROP = {"-Os", "-mfix-esp32-psram-cache-issue", "-fstack-protector"}


def fast(build_env, node):
    flags = [f for f in build_env["CCFLAGS"] if f not in DROP] + ["-O2"]
    return build_env.Object(node, CCFLAGS=flags)


env.AddBuildMiddleware(fast, "*/emu/render.cpp")
env.AddBuildMiddleware(fast, "*/platform/vga_out.cpp")
