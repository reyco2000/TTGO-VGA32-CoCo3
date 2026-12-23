// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/net_config.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  /coco/network.cfg: reading and writing the network settings file.
// ============================================================================

// /sdcard/coco/network.cfg (net_config.h has the format), read and written by sd_config.cpp.
// Load runs once on sysTask at boot, before inputTask exists. The saves run on inputTask (the
// menu's WiFi, Network, Debug Server rows and DriveWire screen) and on the debug server's httpd task (/api/bus):
// each is a read-modify-write of the whole file through one network.cfg.tmp, so all of them,
// and networkConfigReadWifi, take s_lock around it, and no update is lost. The buffers are
// taken from the heap for the call and given back, so they cost no static DRAM, which WiFi
// needs; they are zeroed first, as they held the password.
#include <Arduino.h>
#include <cstdlib>
#include "freertos/semphr.h"
#include "platform/net_config.h"
#include "platform/platform.h"

namespace {

// Written once by load, before inputTask starts; after that s_saved, s_debug and s_savedSsid
// by inputTask's saves only (/api/bus's changes none of them), and read there by the menu.
bool s_running = false, s_saved = false, s_debug = false;
char s_savedSsid[kWifiSsidMax + 1];     // the file's ssid=, "" for none or a bad one
// The DriveWire keys (netCfgDwFile): as the boot read them (what this boot runs), and as the
// file has them now. s_dwSaved changes under s_lock, by the DriveWire saves (the menu's and
// /api/bus's), which parse what they wrote, and is read under it (networkDwSaved).
NetDwFile s_dwBoot, s_dwSaved;

// Made by load, on sysTask before any other task that saves exists. Static: no heap.
StaticSemaphore_t s_lockMem;
SemaphoreHandle_t s_lock;

struct CfgLock {
    CfgLock() { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~CfgLock() { if (s_lock) xSemaphoreGive(s_lock); }
};

// Zeroes, then frees: the buffers held the password.
void wipeFree(char* p, size_t n)
{
    for (volatile char* q = p; p && q < p + n; q++) *q = 0;
    free(p);
}

// One line for the DriveWire keys, when drivewire=on or the file is otherwise set for it.
void logDw(const char* used, DwCfg cfg, const NetDw& dw)
{
    const char* rom = dwRomFile(dw.romTimeout);
    switch (cfg) {
    case DwCfg::Off: break;
    case DwCfg::Ok:
        logPrintf("%s: drivewire on, server %s:%u, rom %s%s\n", used, dw.host, unsigned(dw.port), rom,
                      s_running ? "" : " (network off: DriveWire off)");
        break;
    case DwCfg::NoHost: logPrintf("%s: drivewire on, no dw_host: DriveWire off\n", used); break;
    case DwCfg::BadHost:
        logPrintf("%s: drivewire on, dw_host not a name or IPv4 address of 1 to %u bytes: DriveWire off\n", used,
                      unsigned(kDwHostMax));
        break;
    case DwCfg::BadPort: logPrintf("%s: drivewire on, dw_port not 1 to 65535: DriveWire off\n", used); break;
    }
}

} // namespace

bool networkConfigLoad(NetWifi* wifi, WifiCfg* cfg, NetDw* dw, DwCfg* dwCfg)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutexStatic(&s_lockMem);
    s_running = s_saved = s_debug = false;
    *cfg = netCfgWifi(nullptr, wifi);
    *dwCfg = netCfgDw(nullptr, dw);
    netCfgDwFile(nullptr, &s_dwBoot);
    s_dwSaved = s_dwBoot;
    if (!sdMount()) {
        logPrintln("network.cfg: no card, network off");
        return false;
    }
    char* const buf = static_cast<char*>(malloc(kNetCfgMax + 1));
    if (!buf) {
        logPrintln("network.cfg: no memory to read it, network off");
        return false;
    }
    bool fromTmp;
    const int n = sdConfigRead("network.cfg", buf, kNetCfgMax, &fromTmp);
    const char* used = fromTmp ? "network.cfg.tmp" : "network.cfg";
    if (n == 0) logPrintln("network.cfg: not found, network off");
    else if (n < 0) logPrintf("%s: unreadable, network off\n", used);
    else {
        s_running = s_saved = netCfgParse(buf);
        s_debug = netCfgDebug(buf);
        *cfg = netCfgWifi(buf, wifi);
        if (*cfg == WifiCfg::Ok) strcpy(s_savedSsid, wifi->ssid);
        // The SSID may be shown; the password only as set or not.
        switch (*cfg) {
        case WifiCfg::Ok:
            logPrintf("%s: network %s, ssid \"%s\", %s\n", used, s_running ? "on" : "off", wifi->ssid,
                          wifi->password[0] ? "password set" : "no password (open network)");
            break;
        case WifiCfg::SsidTooLong:
            logPrintf("%s: network %s, ssid longer than %u bytes: WiFi not configured\n", used,
                          s_running ? "on" : "off", unsigned(kWifiSsidMax));
            break;
        case WifiCfg::BadPassword:
            logPrintf("%s: network %s, password not %u to %u bytes: WiFi not configured\n", used,
                          s_running ? "on" : "off", unsigned(kWifiPassMin), unsigned(kWifiPassMax));
            break;
        default:
            logPrintf("%s: network %s, no ssid\n", used, s_running ? "on" : "off");
            break;
        }
        *dwCfg = netCfgDw(buf, dw);
        logDw(used, *dwCfg, *dw);
        netCfgDwFile(buf, &s_dwBoot);
        s_dwSaved = s_dwBoot;
    }
    wipeFree(buf, kNetCfgMax + 1);      // the password was in it
    return s_running;
}

bool networkConfigSave(bool on)
{
    CfgLock lock;
    char* const old = static_cast<char*>(malloc(kNetCfgMax + 1));
    char* const out = static_cast<char*>(malloc(kNetCfgMax + kNetCfgSlack));
    bool ok = old && out;
    if (ok) {
        // The other keys of the file there now are kept (the SSID and password). One that
        // can't be read, too big say, is left alone and the save fails: replacing it would
        // lose them.
        const int n = sdConfigRead("network.cfg", old, kNetCfgMax, nullptr);
        ok = n >= 0 && netCfgSerialize(on, n > 0 ? old : nullptr, out, kNetCfgMax + kNetCfgSlack) &&
             sdConfigWrite("network.cfg", out);
    }
    wipeFree(old, kNetCfgMax + 1);      // both held the password
    wipeFree(out, kNetCfgMax + kNetCfgSlack);
    if (ok) {
        s_saved = on;
        if (!on) s_debug = false;       // netCfgSerialize wrote debug=off with it
    }
    logPrintf("network.cfg: network %s for the next boot%s\n", on ? "on" : "off, debug off", ok ? "" : ": save FAILED");
    return ok;
}

bool networkConfigSaveWifi(const char* ssid, const char* pass, char* why, size_t whyLen)
{
    CfgLock lock;
    const bool set = ssid && ssid[0];
    snprintf(why, whyLen, "%s", "");
    char* const old = static_cast<char*>(malloc(kNetCfgMax + 1));
    char* const out = static_cast<char*>(malloc(kNetCfgMax + kNetCfgWifiSlack));
    bool ok = false;
    if (!old || !out) {
        snprintf(why, whyLen, "no memory");
    } else {
        // As networkConfigSave: a file that can't be read is left alone, not replaced.
        const int n = sdConfigRead("network.cfg", old, kNetCfgMax, nullptr);
        if (n < 0) snprintf(why, whyLen, "cannot read network.cfg");
        else if (!netCfgSerializeWifi(ssid, pass, n > 0 ? old : nullptr, out, kNetCfgMax + kNetCfgWifiSlack))
            snprintf(why, whyLen, set && !netCfgValueKeeps(ssid) ? "spaces at the name's ends"
                                                                 : "network.cfg too big");
        else if (!sdConfigWrite("network.cfg", out)) snprintf(why, whyLen, "cannot write the card");
        else ok = true;
    }
    wipeFree(old, kNetCfgMax + 1);
    wipeFree(out, kNetCfgMax + kNetCfgWifiSlack);
    if (ok) snprintf(s_savedSsid, sizeof s_savedSsid, "%s", set ? ssid : "");
    // The SSID may be shown; the password never.
    if (!set) logPrintf("network.cfg: wifi forgotten%s%s\n", ok ? "" : ": save FAILED, ", why);
    else logPrintf("network.cfg: wifi ssid \"%s\", %s%s%s\n", ssid, pass && pass[0] ? "password set" : "open network",
                       ok ? "" : ": save FAILED, ", why);
    return ok;
}

bool networkConfigSaveDebug(bool on)
{
    CfgLock lock;
    char* const old = static_cast<char*>(malloc(kNetCfgMax + 1));
    char* const out = static_cast<char*>(malloc(kNetCfgMax + kNetCfgDebugSlack));
    bool ok = old && out;
    if (ok) {
        // As networkConfigSave: a file that can't be read is left alone, not replaced.
        const int n = sdConfigRead("network.cfg", old, kNetCfgMax, nullptr);
        ok = n >= 0 && netCfgSerializeDebug(on, n > 0 ? old : nullptr, out, kNetCfgMax + kNetCfgDebugSlack) &&
             sdConfigWrite("network.cfg", out);
    }
    wipeFree(old, kNetCfgMax + 1);      // both held the password
    wipeFree(out, kNetCfgMax + kNetCfgDebugSlack);
    if (ok) s_debug = on;
    logPrintf("network.cfg: debug %s%s\n", on ? "on" : "off", ok ? "" : ": save FAILED");
    return ok;
}

bool networkConfigSaveDw(uint8_t fields, bool on, const NetDw& dw, char* why, size_t whyLen)
{
    CfgLock lock;
    snprintf(why, whyLen, "%s", "");
    char* const old = static_cast<char*>(malloc(kNetCfgMax + 1));
    char* const out = static_cast<char*>(malloc(kNetCfgMax + kNetCfgDwSlack));
    bool ok = false;
    if (!old || !out) {
        snprintf(why, whyLen, "no memory");
    } else {
        // As networkConfigSave: a file that can't be read is left alone, not replaced.
        const int n = sdConfigRead("network.cfg", old, kNetCfgMax, nullptr);
        if (n < 0) snprintf(why, whyLen, "cannot read network.cfg");
        else if (!netCfgSerializeDw(fields, on, dw, n > 0 ? old : nullptr, out, kNetCfgMax + kNetCfgDwSlack))
            snprintf(why, whyLen, "bad host or port, or network.cfg too big");
        else if (!sdConfigWrite("network.cfg", out)) snprintf(why, whyLen, "cannot write the card");
        else {
            ok = true;
            netCfgDwFile(out, &s_dwSaved);  // the file as written, its untouched keys too
        }
    }
    wipeFree(old, kNetCfgMax + 1);      // both held the password
    wipeFree(out, kNetCfgMax + kNetCfgDwSlack);
    // The keys written only.
    char what[128];
    size_t w = 0;
    what[0] = 0;
    if (fields & kDwFieldOn) w += snprintf(what + w, sizeof what - w, " drivewire %s,", on ? "on" : "off");
    if ((fields & kDwFieldHost) && w < sizeof what)
        w += snprintf(what + w, sizeof what - w, " server %s,", dw.host[0] ? dw.host : "(none)");
    if ((fields & kDwFieldPort) && w < sizeof what) w += snprintf(what + w, sizeof what - w, " port %u,", unsigned(dw.port));
    if ((fields & kDwFieldRom) && w < sizeof what) snprintf(what + w, sizeof what - w, " rom %s,", dwRomFile(dw.romTimeout));
    logPrintf("network.cfg:%s for the next boot%s%s\n", what, ok ? "" : ": save FAILED, ", why);
    return ok;
}

WifiCfg networkConfigReadWifi(NetWifi* wifi)
{
    CfgLock lock;
    WifiCfg cfg = netCfgWifi(nullptr, wifi);
    char* const buf = static_cast<char*>(malloc(kNetCfgMax + 1));
    if (!buf) return cfg;
    const int n = sdConfigRead("network.cfg", buf, kNetCfgMax, nullptr);
    if (n > 0) cfg = netCfgWifi(buf, wifi);
    wipeFree(buf, kNetCfgMax + 1);
    return cfg;
}

const char* networkSavedSsid() { return s_savedSsid; }

void networkDwSaved(NetDwFile* dw)
{
    CfgLock lock;
    *dw = s_dwSaved;
}
const NetDwFile& networkDwBoot() { return s_dwBoot; }

bool networkRunning() { return s_running; }
bool networkSaved() { return s_saved; }
bool networkDebugSaved() { return s_debug; }
