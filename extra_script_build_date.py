# The firmware's build date (src/platform/version.h, firmwareBuildDateRaw()).
#
# __DATE__ is the date a file was compiled, and an incremental build compiles only what
# changed: in a file that rarely changes it goes stale. build_date.cpp holds the one
# __DATE__ used; this gives that file alone -DFIRMWARE_BUILD_STAMP=yyyymmdd, today's
# date. SCons keeps each object's command line in its signature, so the file is compiled
# again on the first build of each day, and only it: no other file's flags change.
import time

Import("env")

STAMP = time.strftime("%Y%m%d")


def stamped(build_env, node):
    own = build_env.Clone()
    own.Append(CPPDEFINES=[("FIRMWARE_BUILD_STAMP", STAMP)])
    return own.Object(node)


env.AddBuildMiddleware(stamped, "*/platform/build_date.cpp")
