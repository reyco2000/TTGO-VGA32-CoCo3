// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/net_config.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  /coco/network.cfg: the network settings and their file format. Host-tested.
// ============================================================================

// /coco/network.cfg: the Network setting, plain text, a "key=value" a line. The board reads it
// at boot, before the memory is allocated, as it picks the layout (ram_alloc.cpp). This part
// knows nothing of the board, so the native tests run it; net_config.cpp reads and writes the file.
//
//   network=on      all CoCo RAM and the ROM buffers in PSRAM: internal RAM left for WiFi,
//                   and the WiFi station started with the two keys below
//   network=off     blocks $38-$3F and the ROM buffers in internal RAM (the default), no WiFi
//   ssid=<name>     the network to join, 1 to 32 bytes
//   password=<key>  its WPA2 passphrase, 8 to 63 bytes; empty or no line for an open network
//   drivewire=on    the Becker port and the DriveWire client (default off); used only with
//                   network=on and a dw_host
//   dw_host=<host>  the DriveWire server, an IPv4 address or a name, 1 to 63 bytes
//   dw_port=<n>     its TCP port, 1 to 65535 (default 65504)
//   debug=on        the debug HTTP API (default off); used only with network=on
//   dw_rom=standard the HDB-DOS for the Becker port in the cartridge slot on DriveWire boots
//                   (in place of disk11.rom): standard is /coco/roms/hdbdw3bc3.rom (the
//                   default), timeout is hdbdw3bc3t.rom, the same with a 2 s DriveWire timeout
//
// The key in any case, spaces around it and the = allowed, CRLF or LF. The value is all of
// the line after the first =, blanks (space, tab) trimmed at both ends: a password may hold
// an =, but not a leading or trailing blank. For each key the last line counts. A value too
// long, or a password of 1 to 7 bytes, makes the WiFi part not configured (netCfgWifi says
// which). Any other line is not this file's business: it is skipped on reading and kept on
// writing. The Network row writes network= only, keeping the ssid= and password= lines; the
// WiFi screen writes ssid= and password= only (netCfgSerializeWifi), keeping the rest; the
// DriveWire screen the one DriveWire key the user changed, and /api/bus all four
// (netCfgSerializeDw).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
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

// --- DriveWire ---------------------------------------------------------------------------

constexpr size_t kDwHostMax = 63;
constexpr uint16_t kDwDefaultPort = 65504;
// HDB-DOS 1.4 for the CoCo 3's Becker port, 8 KB each, in /coco/roms/ (TTGO-VGA32-COCO's
// names). Timeout: DWRead gives up after 2 s instead of spinning for ever.
constexpr const char* kDwRomStandard = "hdbdw3bc3.rom";
constexpr const char* kDwRomTimeout = "hdbdw3bc3t.rom";
inline const char* dwRomFile(bool timeout) { return timeout ? kDwRomTimeout : kDwRomStandard; }

// Off: drivewire= is not on (missing, off, or another value). NoHost: on, no dw_host= or an
// empty one. BadHost: over 63 bytes or a character no host name or IPv4 address has.
// BadPort: dw_port= not a number in 1..65535. Only Ok, with Network On, enables the port.
enum class DwCfg : uint8_t { Off, Ok, NoHost, BadHost, BadPort };

struct NetDw {
    char host[kDwHostMax + 1];
    uint16_t port;
    bool romTimeout;            // dw_rom=timeout; standard (or no line) is false
};

namespace netcfg_detail {

inline bool hostChar(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
}

} // namespace netcfg_detail

namespace netcfg_detail {

inline bool hostOk(const char* h, size_t n)
{
    if (n > kDwHostMax) return false;
    for (size_t i = 0; i < n; i++)
        if (!hostChar(h[i])) return false;
    return true;
}

// dw_port='s value: 1 to 5 digits making 1..65535.
inline bool portValue(const char* v, size_t n, uint16_t* out)
{
    if (n == 0 || n > 5) return false;
    uint32_t p = 0;
    for (size_t i = 0; i < n; i++) {
        if (v[i] < '0' || v[i] > '9') return false;
        p = p * 10 + uint32_t(v[i] - '0');
    }
    if (p == 0 || p > 65535) return false;
    *out = uint16_t(p);
    return true;
}

// The DriveWire lines of text, as they are: drivewire= (the last known value), the last
// dw_host= (not checked), and into *out the port (the default unless dw_port= is good) and
// the ROM variant. *portOk is false for a dw_port= that is there, not empty, and not good;
// *portText and *portLen (when given) are the last dw_port='s value, null and 0 for none.
inline bool dwKeys(const char* text, NetDw* out, const char** host, size_t* hostLen, bool* portOk,
                   const char** portText = nullptr, size_t* portTextLen = nullptr)
{
    memset(out, 0, sizeof *out);
    out->port = kDwDefaultPort;
    bool on = false;
    const char* port = nullptr;
    size_t portLen = 0;
    *host = nullptr;
    *hostLen = 0;
    while (text && *text) {
        const char* next;
        const size_t len = lineAt(text, &next);
        const char* v;
        size_t vlen;
        if (keyLine(text, len, "drivewire", &v, &vlen)) {
            if (vlen == 2 && startsNoCase(v, vlen, "on")) on = true;
            else if (vlen == 3 && startsNoCase(v, vlen, "off")) on = false;
        } else if (keyLine(text, len, "dw_host", &v, &vlen)) {
            *host = v;
            *hostLen = vlen;
        } else if (keyLine(text, len, "dw_port", &v, &vlen)) {
            port = v;
            portLen = vlen;
        } else if (keyLine(text, len, "dw_rom", &v, &vlen)) {
            if (vlen == 8 && startsNoCase(v, vlen, "standard")) out->romTimeout = false;
            else if (vlen == 7 && startsNoCase(v, vlen, "timeout")) out->romTimeout = true;
        }
        text = next;
    }
    *portOk = true;
    if (port && portLen > 0) *portOk = portValue(port, portLen, &out->port);
    if (portText) *portText = port;
    if (portTextLen) *portTextLen = portLen;
    return on;
}

} // namespace netcfg_detail

// The DriveWire keys of text (null or "": no file) into *out. *out always gets the port
// (the default unless dw_port= is good) and the ROM variant; the host only with Ok. For
// each key the last line counts; for drivewire= and dw_rom= the last with a known value
// (on/off, standard/timeout, any case), as for network=.
inline DwCfg netCfgDw(const char* text, NetDw* out)
{
    using namespace netcfg_detail;
    const char* host;
    size_t hostLen;
    bool portOk;
    const bool on = dwKeys(text, out, &host, &hostLen, &portOk);
    if (!on) return DwCfg::Off;
    if (!host || hostLen == 0) return DwCfg::NoHost;
    if (!hostOk(host, hostLen)) return DwCfg::BadHost;
    if (!portOk) return DwCfg::BadPort;
    memcpy(out->host, host, hostLen);
    return DwCfg::Ok;
}

// The DriveWire keys as the file holds them, drivewire on or off: what Setup's DriveWire
// screen shows as saved (netCfgDwFile), and, from the boot's text, what this boot runs.
// A bad dw_host= or dw_port= (one netCfgDw refuses) is kept as its first kDwBadShown bytes,
// for the screen to show it as such.
constexpr size_t kDwBadShown = 12;
struct NetDwFile {
    bool on;                        // drivewire=on
    NetDw dw;                       // a good host or "" (none, or a bad one), the port (the
                                    // default unless dw_port= is good), the ROM variant
    char badHost[kDwBadShown + 1];  // a bad dw_host='s first bytes; "" when good or none
    char badPort[kDwBadShown + 1];  // the same for dw_port=
};

inline void netCfgDwFile(const char* text, NetDwFile* out)
{
    using namespace netcfg_detail;
    memset(out, 0, sizeof *out);
    const char *host, *port;
    size_t hostLen, portLen;
    bool portOk;
    out->on = dwKeys(text, &out->dw, &host, &hostLen, &portOk, &port, &portLen);
    if (host && hostOk(host, hostLen)) memcpy(out->dw.host, host, hostLen);
    else if (host && hostLen > 0) memcpy(out->badHost, host, hostLen < kDwBadShown ? hostLen : kDwBadShown);
    if (!portOk) memcpy(out->badPort, port, portLen < kDwBadShown ? portLen : kDwBadShown);
}

// netCfgDw's verdict on the text f came from (netCfgDw(text) == netCfgDwCfg(netCfgDwFile(text))).
inline DwCfg netCfgDwCfg(const NetDwFile& f)
{
    if (!f.on) return DwCfg::Off;
    if (f.badHost[0]) return DwCfg::BadHost;
    if (!f.dw.host[0]) return DwCfg::NoHost;
    if (f.badPort[0]) return DwCfg::BadPort;
    return DwCfg::Ok;
}

// Two files a boot runs the same way: the same netCfgDw verdict, and with Ok the same host,
// port and ROM. Any other verdict leaves DriveWire off, whatever the rest says.
inline bool netCfgDwSameRun(const NetDwFile& a, const NetDwFile& b)
{
    const DwCfg c = netCfgDwCfg(a);
    if (c != netCfgDwCfg(b)) return false;
    return c != DwCfg::Ok || (strcmp(a.dw.host, b.dw.host) == 0 && a.dw.port == b.dw.port &&
                              a.dw.romTimeout == b.dw.romTimeout);
}

// The DriveWire screen's checks, the file's own rules: a host of 0 to 63 bytes of letters,
// digits, '.' and '-' ("" is none), and a port of 1..65535 in digits.
inline bool netCfgDwHostOk(const char* host) { return netcfg_detail::hostOk(host, strlen(host)); }
inline bool netCfgDwPortParse(const char* text, uint16_t* port)
{
    return netcfg_detail::portValue(text, strlen(text), port);
}

// --- Debug API ----------------------------------------------------------------------------

// debug=on (any case) turns the debug HTTP API on; the last debug= line with on or off counts,
// no such line is off.
inline bool netCfgDebug(const char* text)
{
    using namespace netcfg_detail;
    bool on = false;
    while (text && *text) {
        const char* next;
        const size_t len = lineAt(text, &next);
        const char* v;
        size_t vlen;
        if (keyLine(text, len, "debug", &v, &vlen)) {
            if (vlen == 2 && startsNoCase(v, vlen, "on")) on = true;
            else if (vlen == 3 && startsNoCase(v, vlen, "off")) on = false;
        }
        text = next;
    }
    return on;
}

namespace netcfg_detail {

// Copy the lines of old to out at *off but those of the keys (null-terminated list); false if
// out (size n) is too small.
inline bool copyLinesWithout(const char* old, const char* const* keys, char* out, size_t n, size_t* off)
{
    while (old && *old) {
        const char* next;
        const size_t len = lineAt(old, &next);
        bool drop = false;
        for (const char* const* k = keys; *k && !drop; k++) {
            const char* v;
            size_t vlen;
            drop = keyLine(old, len, *k, &v, &vlen);
        }
        if (!drop) {
            if (*off + len + 1 >= n) return false;
            memcpy(out + *off, old, len);
            *off += len;
            out[(*off)++] = '\n';
        }
        old = next;
    }
    return true;
}

} // namespace netcfg_detail

// What the two functions below can add to the old text.
constexpr size_t kNetCfgDebugSlack = 16;
constexpr size_t kNetCfgDwSlack = 128;

// The file to write into out (size n, NUL included): every line of old (null for none) but
// its debug= lines, then "debug=on" or "debug=off". False if out is too small.
inline bool netCfgSerializeDebug(bool on, const char* old, char* out, size_t n)
{
    using namespace netcfg_detail;
    static const char* const keys[] = {"debug", nullptr};
    size_t off = 0;
    if (!copyLinesWithout(old, keys, out, n, &off)) return false;
    const int w = snprintf(out + off, n - off, "debug=%s\n", on ? "on" : "off");
    return w >= 0 && size_t(w) < n - off;
}

// The DriveWire keys a save writes (netCfgSerializeDw): the screen writes the one the user
// changed, /api/bus all four.
enum : uint8_t { kDwFieldOn = 1, kDwFieldHost = 2, kDwFieldPort = 4, kDwFieldRom = 8, kDwFieldAll = 15 };

// The same for the DriveWire keys in fields: every line of old but those keys' lines, then
// for each of them in this order drivewire=on|off, dw_host=<host> (none for an empty host:
// the line only goes), dw_port=<port>, dw_rom=standard|timeout. The other DriveWire lines
// stay as the file has them, bad or not. False if out is too small, or a host or port
// written would not read back.
inline bool netCfgSerializeDw(uint8_t fields, bool on, const NetDw& dw, const char* old, char* out, size_t n)
{
    using namespace netcfg_detail;
    const char* keys[5];
    int k = 0;
    if (fields & kDwFieldOn) keys[k++] = "drivewire";
    if (fields & kDwFieldHost) keys[k++] = "dw_host";
    if (fields & kDwFieldPort) keys[k++] = "dw_port";
    if (fields & kDwFieldRom) keys[k++] = "dw_rom";
    keys[k] = nullptr;
    const size_t hl = strnlen(dw.host, kDwHostMax + 1);
    if ((fields & kDwFieldHost) && !hostOk(dw.host, hl)) return false;
    if ((fields & kDwFieldPort) && dw.port == 0) return false;
    size_t off = 0;
    if (!copyLinesWithout(old, keys, out, n, &off) || off >= n) return false;
    out[off] = 0;
    char line[16 + kDwHostMax];
    for (int f = kDwFieldOn; f <= kDwFieldRom; f <<= 1) {
        if (!(fields & f)) continue;
        if (f == kDwFieldOn) snprintf(line, sizeof line, "drivewire=%s\n", on ? "on" : "off");
        else if (f == kDwFieldHost && !hl) continue;
        else if (f == kDwFieldHost) snprintf(line, sizeof line, "dw_host=%s\n", dw.host);
        else if (f == kDwFieldPort) snprintf(line, sizeof line, "dw_port=%u\n", unsigned(dw.port));
        else snprintf(line, sizeof line, "dw_rom=%s\n", dw.romTimeout ? "timeout" : "standard");
        const size_t l = strlen(line);
        if (off + l >= n) return false;
        memcpy(out + off, line, l + 1);
        off += l;
    }
    return true;
}
