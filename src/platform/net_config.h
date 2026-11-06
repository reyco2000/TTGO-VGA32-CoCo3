// license:BSD-3-Clause
// copyright-holders:reyco
// /coco/network.cfg: the Network setting, plain text, a "key=value" a line. The board reads it
// at boot, before the memory is allocated, as it picks the layout (ram_alloc.cpp). This part
// knows nothing of the board, so the native tests run it; net_config.cpp reads and writes the file.
//
//   network=on      all CoCo RAM and the ROM buffers in PSRAM: internal RAM left for WiFi
//   network=off     blocks $38-$3F and the ROM buffers in internal RAM (the default)
//
// The key and the value in any case, spaces around them and the = allowed, CRLF or LF. Any
// other line is not this file's business: it is skipped on reading and kept on writing, so
// the keys a later task adds (an SSID, say) survive a change from the menu.
#pragma once
#include <cstddef>
#include <cstring>

// The most of the file read or written; past it the file counts as unreadable.
constexpr size_t kNetCfgMax = 1024;
// What netCfgSerialize can add to the old text: one "network=off\n" and a final newline.
constexpr size_t kNetCfgSlack = 16;

namespace netcfg_detail {

inline bool blank(char c) { return c == ' ' || c == '\t'; }

// s starts with word, any case (word in lower case). Not strncasecmp: libc's str* code is
// linked into IRAM on the board (Task 41), and nothing else there uses that one.
inline bool startsNoCase(const char* s, size_t len, const char* word)
{
    for (size_t i = 0; word[i]; i++) {
        const char c = i < len ? s[i] : 0;
        if ((c >= 'A' && c <= 'Z' ? char(c + 32) : c) != word[i]) return false;
    }
    return true;
}

// The line at text: its length without the LF or CRLF, and where the next one starts.
inline size_t lineAt(const char* text, const char** next)
{
    const char* eol = strchr(text, '\n');
    size_t len = eol ? size_t(eol - text) : strlen(text);
    *next = eol ? eol + 1 : text + len;
    if (len > 0 && text[len - 1] == '\r') len--;
    return len;
}

// A "network = <value>" line: true, and the value's start and length. Else false.
inline bool networkLine(const char* s, size_t len, const char** value, size_t* vlen)
{
    const char* end = s + len;
    while (s < end && blank(*s)) s++;
    constexpr size_t kKey = 7;      // "network"
    if (!startsNoCase(s, size_t(end - s), "network")) return false;
    s += kKey;
    while (s < end && blank(*s)) s++;
    if (s == end || *s != '=') return false;
    s++;
    while (s < end && blank(*s)) s++;
    while (end > s && blank(end[-1])) end--;
    *value = s;
    *vlen = size_t(end - s);
    return true;
}

} // namespace netcfg_detail

// The setting in text (null or "" when there is no file): true for On. The last network=
// line with on or off counts; one with any other value is skipped. No such line: Off.
inline bool netCfgParse(const char* text)
{
    using namespace netcfg_detail;
    bool on = false;
    if (!text) return on;
    while (*text) {
        const char* next;
        const size_t len = lineAt(text, &next);
        const char* v;
        size_t vlen;
        if (networkLine(text, len, &v, &vlen)) {
            if (vlen == 2 && startsNoCase(v, vlen, "on")) on = true;
            else if (vlen == 3 && startsNoCase(v, vlen, "off")) on = false;
        }
        text = next;
    }
    return on;
}

// The file to write into out (size n, NUL included): "network=on" or "network=off" first,
// then every line of old (the file there now, null for none) but its network= lines, each
// ending in LF. False if out is too small: what it holds is then not a whole file.
// kNetCfgMax + kNetCfgSlack always holds an old of up to kNetCfgMax.
inline bool netCfgSerialize(bool on, const char* old, char* out, size_t n)
{
    using namespace netcfg_detail;
    const char* head = on ? "network=on\n" : "network=off\n";
    size_t off = strlen(head);
    if (off >= n) return false;
    memcpy(out, head, off);
    while (old && *old) {
        const char* next;
        const size_t len = lineAt(old, &next);
        const char* v;
        size_t vlen;
        if (!networkLine(old, len, &v, &vlen)) {
            if (off + len + 1 >= n) return false;
            memcpy(out + off, old, len);
            off += len;
            out[off++] = '\n';
        }
        old = next;
    }
    out[off] = 0;
    return true;
}
