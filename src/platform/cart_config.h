// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/cart_config.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  /coco/machine.cfg: the machine's settings kept on the SD card.
// ============================================================================

// /coco/machine.cfg (Task 55): the machine's settings kept on the card, plain text, a
// "key=value" a line as network.cfg (net_config.h has the rules: the key in any case, blanks
// around the = and the value trimmed, CRLF or LF, the last line of a key counts, other lines
// kept on writing). One key so far:
//
//   cart=<path>     the ROM pak in the cartridge slot from the next boot: a path on the card
//                   from its root, as /coco/carts/game.ccc; no line or an empty value for
//                   none (Disk BASIC, or HDB-DOS on a DriveWire boot)
//
// This part knows nothing of the board, so the native tests run it; cart_config.cpp reads
// and writes the file (sd_config.cpp's atomic save).
#pragma once
#include <cstddef>
#include <cstring>
#include "platform/net_config.h"

// The most of the file read or written; past it the file counts as unreadable: no pak at
// boot, and the menu refuses to save over it (rather than lose its other lines).
constexpr size_t kMachineCfgMax = 1024;
// A path on the card with its NUL, the menu's kMenuPathSize.
constexpr size_t kCartPathMax = 128 - 7;
// What cartCfgSerialize can add to the old text: the cart= line at its longest and a newline.
constexpr size_t kMachineCfgSlack = kCartPathMax + 8;

// The cart= value of text (null or "": no file) into out (n bytes, NUL included): "" for no
// line, an empty one, or one that does not fit or is not a path from the root ("/...").
inline void cartCfgParse(const char* text, char* out, size_t n)
{
    using namespace netcfg_detail;
    if (n) out[0] = 0;
    while (text && *text) {
        const char* next;
        const size_t len = lineAt(text, &next);
        const char* v;
        size_t vlen;
        if (keyLine(text, len, "cart", &v, &vlen)) {
            if (vlen > 0 && vlen < n && v[0] == '/') {
                memcpy(out, v, vlen);
                out[vlen] = 0;
            } else if (n) {
                out[0] = 0;
            }
        }
        text = next;
    }
}

// The file to write into out (size n, NUL included): every line of old (null for none) but
// its cart= lines, each ending in LF, then "cart=<path>" unless path is empty (no pak). False
// if out is too small, or for a path cartCfgParse would not take back as it is (not from the
// root, a blank at either end, a line end, too long): then out is not a whole file.
// kMachineCfgMax + kMachineCfgSlack always holds an old of up to kMachineCfgMax.
inline bool cartCfgSerialize(const char* path, const char* old, char* out, size_t n)
{
    using namespace netcfg_detail;
    const size_t plen = path ? strlen(path) : 0;
    if (plen) {
        if (path[0] != '/' || plen >= kCartPathMax || !netCfgValueKeeps(path)) return false;
        if (strchr(path, '\n') || strchr(path, '\r')) return false;
    }
    size_t off = 0;
    while (old && *old) {
        const char* next;
        const size_t len = lineAt(old, &next);
        const char* v;
        size_t vlen;
        if (!keyLine(old, len, "cart", &v, &vlen)) {
            if (off + len + 1 >= n) return false;
            memcpy(out + off, old, len);
            off += len;
            out[off++] = '\n';
        }
        old = next;
    }
    if (plen) {
        if (off + 5 + plen + 1 >= n) return false;
        memcpy(out + off, "cart=", 5);
        off += 5;
        memcpy(out + off, path, plen);
        off += plen;
        out[off++] = '\n';
    }
    if (off >= n) return false;
    out[off] = 0;
    return true;
}

// The name a path shows: what follows its last /.
inline const char* cartBaseName(const char* path)
{
    const char* slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}
