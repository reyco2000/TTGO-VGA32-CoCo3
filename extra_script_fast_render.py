# The scanline path gets its own flags, without touching the rest of the firmware.
#
# -Os: the framework's flags put it after build_flags, so it beats our -O2.
# -fstack-protector: a guard check in each call of a function run from an interrupt.
Import("env")

DROP = {"-Os", "-fstack-protector"}


def fast(build_env, node):
    flags = [f for f in build_env["CCFLAGS"] if f not in DROP] + ["-O2"]
    return build_env.Object(node, CCFLAGS=flags)


env.AddBuildMiddleware(fast, "*/emu/render.cpp")
env.AddBuildMiddleware(fast, "*/platform/vga_out.cpp")
