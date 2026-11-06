// license:BSD-3-Clause
// copyright-holders:reyco
// /sdcard/coco/network.cfg (net_config.h has the format), read and written by sd_config.cpp.
// Load runs once on sysTask at boot, before inputTask exists; save runs on inputTask from the
// menu. The buffers are taken from the heap for the call and given back, so they cost no
// static DRAM, which WiFi needs.
#include <Arduino.h>
#include <cstdlib>
#include "platform/net_config.h"
#include "platform/platform.h"

namespace {

// Written once by load, before inputTask starts; after that the saved one only by inputTask.
bool s_running = false, s_saved = false;

} // namespace

bool networkConfigLoad()
{
    s_running = s_saved = false;
    if (!sdMount()) {
        Serial.println("network.cfg: no card, network off");
        return false;
    }
    char* const buf = static_cast<char*>(malloc(kNetCfgMax + 1));
    if (!buf) {
        Serial.println("network.cfg: no memory to read it, network off");
        return false;
    }
    bool fromTmp;
    const int n = sdConfigRead("network.cfg", buf, kNetCfgMax, &fromTmp);
    const char* used = fromTmp ? "network.cfg.tmp" : "network.cfg";
    if (n == 0) Serial.println("network.cfg: not found, network off");
    else if (n < 0) Serial.printf("%s: unreadable, network off\n", used);
    else {
        s_running = s_saved = netCfgParse(buf);
        Serial.printf("%s: network %s\n", used, s_running ? "on" : "off");
    }
    free(buf);
    return s_running;
}

bool networkConfigSave(bool on)
{
    char* const old = static_cast<char*>(malloc(kNetCfgMax + 1));
    char* const out = static_cast<char*>(malloc(kNetCfgMax + kNetCfgSlack));
    bool ok = old && out;
    if (ok) {
        // The other keys of the file there now are kept. One that can't be read is replaced.
        const int n = sdConfigRead("network.cfg", old, kNetCfgMax, nullptr);
        ok = netCfgSerialize(on, n > 0 ? old : nullptr, out, kNetCfgMax + kNetCfgSlack) && sdConfigWrite("network.cfg", out);
    }
    free(old);
    free(out);
    if (ok) s_saved = on;
    Serial.printf("network.cfg: network %s for the next boot%s\n", on ? "on" : "off", ok ? "" : ": save FAILED");
    return ok;
}

bool networkRunning() { return s_running; }
bool networkSaved() { return s_saved; }
