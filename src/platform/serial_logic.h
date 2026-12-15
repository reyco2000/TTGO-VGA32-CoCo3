// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/serial_logic.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  /coco/serial.cfg: the bitbanger serial port's settings (Task 70, docs/serial.md).
// ============================================================================

// /coco/serial.cfg: plain text, a "key=value" a line, as network.cfg (net_config.h has the
// rules: the key in any case, blanks around the = and the value trimmed, CRLF or LF, the last
// line of a key counts). The keys:
//
//   port=off|on                    the CoCo's serial port off or on; default off. "console"
//                                  (Task 70's word) reads as on, so an old card keeps its meaning
//   mode=printer|terminal          printer: RXD held ready, console input ignored; terminal:
//                                  console bytes go into the CoCo. Default printer
//   baud=300|600|1200|2400|4800|9600   the CoCo side, 8N1; default 600. The host side of the
//                                  console is always 115200
//   dest=console|file|both         where the CoCo's output goes: the USB console, a file a
//                                  print job in /coco/print/ (Task 71, print_logic.h), or
//                                  both; default console. Terminal input is the console's always
//
// A missing file, line or bad value is that key's default. Values in any case.
//
// This part knows nothing of the board, so the native tests run it; serial_port.cpp reads
// and writes the file (sd_config.cpp's atomic save).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "platform/net_config.h"

enum class SerialDest : uint8_t { Console, File, Both };

struct SerialCfg {
    bool on = false;                // port=on (else off)
    bool terminal = false;          // mode=terminal (else printer)
    uint32_t baud = 600;
    SerialDest dest = SerialDest::Console;
};

constexpr uint32_t kSerialBauds[] = {300, 600, 1200, 2400, 4800, 9600};
constexpr int kSerialBaudCount = int(sizeof kSerialBauds / sizeof kSerialBauds[0]);
constexpr int kSerialBaudDefault = 1;          // 600
// The file at its longest is well under this; past it the file counts as unreadable (defaults).
constexpr size_t kSerialCfgMax = 512;

// The index of baud in kSerialBauds, or -1.
inline int serialBaudIndex(uint32_t baud)
{
    for (int i = 0; i < kSerialBaudCount; i++)
        if (kSerialBauds[i] == baud) return i;
    return -1;
}

namespace serialcfg_detail {
// value is exactly word (lower case), in any case.
inline bool is(const char* v, size_t vlen, const char* word)
{
    return vlen == strlen(word) && netcfg_detail::startsNoCase(v, vlen, word);
}
} // namespace serialcfg_detail

// text (null or "": no file) into *out. Each key's last line with a good value counts; a bad
// value is skipped, as are other keys. The count of lines skipped for a bad value.
inline int serialCfgParse(const char* text, SerialCfg* out)
{
    using namespace netcfg_detail;
    using serialcfg_detail::is;
    *out = SerialCfg{};
    int bad = 0;
    while (text && *text) {
        const char* next;
        const size_t len = lineAt(text, &next);
        const char* v;
        size_t vl;
        if (keyLine(text, len, "port", &v, &vl)) {
            if (is(v, vl, "off")) out->on = false;
            else if (is(v, vl, "on") || is(v, vl, "console")) out->on = true;
            else bad++;
        } else if (keyLine(text, len, "mode", &v, &vl)) {
            if (is(v, vl, "printer")) out->terminal = false;
            else if (is(v, vl, "terminal")) out->terminal = true;
            else bad++;
        } else if (keyLine(text, len, "baud", &v, &vl)) {
            uint32_t b = 0;
            bool digits = vl > 0 && vl <= 5;
            for (size_t i = 0; digits && i < vl; i++) {
                if (v[i] < '0' || v[i] > '9') digits = false;
                else b = b * 10 + uint32_t(v[i] - '0');
            }
            if (digits && serialBaudIndex(b) >= 0) out->baud = b;
            else bad++;
        } else if (keyLine(text, len, "dest", &v, &vl)) {
            if (is(v, vl, "console")) out->dest = SerialDest::Console;
            else if (is(v, vl, "file")) out->dest = SerialDest::File;
            else if (is(v, vl, "both")) out->dest = SerialDest::Both;
            else bad++;
        }
        text = next;
    }
    return bad;
}

inline const char* serialDestCode(SerialDest d)
{
    return d == SerialDest::File ? "file" : d == SerialDest::Both ? "both" : "console";
}

// The whole file for cfg into out (n bytes, NUL included); false if it does not fit. A baud
// not in kSerialBauds is written as the default.
inline bool serialCfgSerialize(const SerialCfg& cfg, char* out, size_t n)
{
    const uint32_t baud = serialBaudIndex(cfg.baud) >= 0 ? cfg.baud : kSerialBauds[kSerialBaudDefault];
    const int len = snprintf(out, n, "port=%s\nmode=%s\nbaud=%u\ndest=%s\n", cfg.on ? "on" : "off",
                             cfg.terminal ? "terminal" : "printer", unsigned(baud), serialDestCode(cfg.dest));
    return len > 0 && size_t(len) < n;
}

// The CoCo's bytes go to the console (UART0), to a file, or both.
inline bool serialToConsole(const SerialCfg& c) { return c.on && c.dest != SerialDest::File; }
inline bool serialToFile(const SerialCfg& c) { return c.on && c.dest != SerialDest::Console; }
// The log lines leave the console only while the CoCo's bytes go there.
inline bool serialMutesLog(const SerialCfg& c) { return serialToConsole(c); }

inline const char* serialDestName(SerialDest d)
{
    return d == SerialDest::File ? "File" : d == SerialDest::Both ? "Both" : "Console";
}

// Setup's Serial row: "Off", "Console 600 Prn", "File 600 Prn", "Both 9600 Term"; with the
// print folder full (999 files, print_logic.h) and a file the output, "File full 600 Prn".
inline void serialSummary(const SerialCfg& cfg, char* out, size_t n, bool fileFull = false)
{
    if (!cfg.on) snprintf(out, n, "Off");
    else
        snprintf(out, n, "%s%s %u %s", serialDestName(cfg.dest), fileFull && serialToFile(cfg) ? " full" : "",
                 unsigned(cfg.baud), cfg.terminal ? "Term" : "Prn");
}
