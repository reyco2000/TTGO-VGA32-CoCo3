// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/build_date.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The firmware's build date. extra_script_build_date.py gives this file alone a define
//  holding today's date, FIRMWARE_BUILD_STAMP; the date changing changes the file's
//  command line, and SCons compiles it again. Nothing else depends on it, so the rest
//  of an incremental build is untouched.
// ============================================================================
#include "platform/version.h"

#ifndef FIRMWARE_BUILD_STAMP
#error "FIRMWARE_BUILD_STAMP: built without extra_script_build_date.py, so the date could be stale"
#endif

const char* firmwareBuildDateRaw()
{
    return __DATE__;
}
