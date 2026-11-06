// license:BSD-3-Clause
// copyright-holders:reyco
// /coco/network.cfg: the Network setting, plain text, a "key=value" a line. The board reads it
// at boot, before the memory is allocated, as it picks the layout (ram_alloc.cpp). This part
// knows nothing of the board, so the native tests run it; net_config.cpp reads and writes the file.
//
//   network=on      all CoCo RAM and the ROM buffers in PSRAM: internal RAM left for WiFi,
//                   and the WiFi station started with the two keys below
//   network=off     blocks $38-$3F and the ROM buffers in internal RAM (the default), no WiFi
//   ssid=<name>     the network to join, 1 to 32 bytes
//   password=<key>  its WPA2 passphrase, 8 to 63 bytes; empty or no line for an open network
//
// The key in any case, spaces around it and the = allowed, CRLF or LF. The value is all of
// the line after the first =, blanks (space, tab) trimmed at both ends: a password may hold
// an =, but not a leading or trailing blank. For each key the last line counts. A value too
// long, or a password of 1 to 7 bytes, makes the WiFi part not configured (netCfgWifi says
// which). Any other line is not this file's business: it is skipped on reading and kept on
// writing. The Network row writes network= only, keeping the ssid= and password= lines; the
// WiFi screen writes ssid= and password= only (netCfgSerializeWifi), keeping the rest.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// The most of the file read or written; past it the file counts as unreadable: Network Off
// at boot, and the menu refuses to save over it (rather than lose its other lines).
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

// A "<key> = <value>" line (key in lower case): true, and the value's start and length.
inline bool keyLine(const char* s, size_t len, const char* key, const char** value, size_t* vlen)
{
    const char* end = s + len;
    while (s < end && blank(*s)) s++;
    if (!startsNoCase(s, size_t(end - s), key)) return false;
    s += strlen(key);
    while (s < end && blank(*s)) s++;
    if (s == end || *s != '=') return false;
    s++;
    while (s < end && blank(*s)) s++;
    while (end > s && blank(end[-1])) end--;
    *value = s;
    *vlen = size_t(end - s);
    return true;
}

inline bool networkLine(const char* s, size_t len, const char** value, size_t* vlen)
{
    return keyLine(s, len, "network", value, vlen);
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

// The WiFi keys. The limits are the 802.11 ones esp_wifi takes (wifi_sta_config_t).
constexpr size_t kWifiSsidMax = 32, kWifiPassMin = 8, kWifiPassMax = 63;

enum class WifiCfg : uint8_t { None, Ok, SsidTooLong, BadPassword };

struct NetWifi {
    char ssid[kWifiSsidMax + 1];
    char password[kWifiPassMax + 1];    // "" for an open network
};

// The ssid= and password= of text (null or "": no file) into *out, NUL-terminated. Ok only
// with an SSID that fits and a password of 0 or 8..63 bytes; for anything else *out is all
// zeros. None: no ssid= line, or an empty one.
inline WifiCfg netCfgWifi(const char* text, NetWifi* out)
{
    using namespace netcfg_detail;
    memset(out, 0, sizeof *out);
    const char *ssid = nullptr, *pass = nullptr;
    size_t ssidLen = 0, passLen = 0;
    while (text && *text) {
        const char* next;
        const size_t len = lineAt(text, &next);
        const char* v;
        size_t vlen;
        if (keyLine(text, len, "ssid", &v, &vlen)) {
            ssid = v;
            ssidLen = vlen;
        } else if (keyLine(text, len, "password", &v, &vlen)) {
            pass = v;
            passLen = vlen;
        }
        text = next;
    }
    if (!ssid || ssidLen == 0) return WifiCfg::None;
    if (ssidLen > kWifiSsidMax) return WifiCfg::SsidTooLong;
    if (passLen > kWifiPassMax || (passLen > 0 && passLen < kWifiPassMin)) return WifiCfg::BadPassword;
    memcpy(out->ssid, ssid, ssidLen);
    if (pass) memcpy(out->password, pass, passLen);
    return WifiCfg::Ok;
}

// What netCfgSerializeWifi can add to the old text: "ssid=" and "password=" lines at their
// longest, and a final newline.
constexpr size_t kNetCfgWifiSlack = 128;

// A value the file can hold as it is: no blank at either end (they are trimmed on reading).
inline bool netCfgValueKeeps(const char* v)
{
    const size_t n = strlen(v);
    return n == 0 || (!netcfg_detail::blank(v[0]) && !netcfg_detail::blank(v[n - 1]));
}

// The file to write into out (size n, NUL included) for the WiFi screen: every line of old
// (null for none) but its ssid= and password= lines, each ending in LF, then "ssid=<ssid>"
// and, unless pass is empty (an open network), "password=<pass>". ssid null or "": only the
// removal (Forget). False if out is too small, or for values netCfgWifi would not take back
// as they are (SSID over 32 bytes, a password of 1 to 7 or over 63, a blank at either end,
// a line end): then out is not a whole file. kNetCfgMax + kNetCfgWifiSlack always holds an
// old of up to kNetCfgMax.
inline bool netCfgSerializeWifi(const char* ssid, const char* pass, const char* old, char* out, size_t n)
{
    using namespace netcfg_detail;
    const bool set = ssid && ssid[0];
    if (!pass) pass = "";
    if (set) {
        const size_t s = strlen(ssid), p = strlen(pass);
        if (s > kWifiSsidMax || p > kWifiPassMax || (p > 0 && p < kWifiPassMin)) return false;
        if (!netCfgValueKeeps(ssid) || !netCfgValueKeeps(pass)) return false;
        if (strchr(ssid, '\n') || strchr(ssid, '\r') || strchr(pass, '\n') || strchr(pass, '\r')) return false;
    }
    size_t off = 0;
    while (old && *old) {
        const char* next;
        const size_t len = lineAt(old, &next);
        const char* v;
        size_t vlen;
        if (!keyLine(old, len, "ssid", &v, &vlen) && !keyLine(old, len, "password", &v, &vlen)) {
            if (off + len + 1 >= n) return false;
            memcpy(out + off, old, len);
            off += len;
            out[off++] = '\n';
        }
        old = next;
    }
    if (set) {
        const int w = pass[0] ? snprintf(out + off, n - off, "ssid=%s\npassword=%s\n", ssid, pass)
                              : snprintf(out + off, n - off, "ssid=%s\n", ssid);
        if (w < 0 || size_t(w) >= n - off) return false;
        off += size_t(w);
    }
    if (off >= n) return false;
    out[off] = 0;
    return true;
}
