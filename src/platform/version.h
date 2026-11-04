// license:BSD-3-Clause
// copyright-holders:reyco
// The firmware's version and build date, as the F3 menu's About screen shows them.
// No Arduino or ESP headers: the host tests build it.
#pragma once
#include <cstring>

#define FIRMWARE_VERSION "0.1.0"

// "dd.mm.yyyy" from a date in __DATE__'s form, "Mmm dd yyyy" (the day space-padded),
// into out[11]. A date not in that form gives "??.??.????".
inline void firmwareBuildDate(char out[11], const char* date = __DATE__)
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
