// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/version.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The firmware's version and build date, as the F3 menu's About screen shows them.
//  No Arduino or ESP headers: the host tests build it.
// ============================================================================
#pragma once
#include <cstring>

#define FIRMWARE_VERSION "0.3.0"

// Board only (build_date.cpp): the date the firmware was built, in __DATE__'s form. That
// file alone is compiled again whenever the date changes (extra_script_build_date.py),
// so an incremental build carries the day it was built, not the day some file last was.
const char* firmwareBuildDateRaw();

// "dd.mm.yyyy" from a date in __DATE__'s form, "Mmm dd yyyy" (the day space-padded),
// into out[11]. A date not in that form, or null, gives "??.??.????". No default: a
// __DATE__ here would be the date of whichever file included this.
inline void firmwareBuildDate(char out[11], const char* date)
{
    static const char kMonths[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    strcpy(out, "??.??.????");
    if (!date || strlen(date) != 11) return;
    int month = -1;
    for (int m = 0; m < 12; m++)
        if (strncmp(date, kMonths + 3 * m, 3) == 0) month = m + 1;
    if (month < 0) return;
    out[0] = date[4] == ' ' ? '0' : date[4];
    out[1] = date[5];
    out[3] = char('0' + month / 10);
    out[4] = char('0' + month % 10);
    memcpy(out + 6, date + 7, 4);
}
