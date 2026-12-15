// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/serial_port.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The CoCo's bitbanger port on the TTGO's console (Task 70, docs/serial.md): serial.cfg,
//  the settings to core 1, and the pump between the emu's rings (emu/bitbanger.h) and UART0.
// ============================================================================
#include <Arduino.h>
#include <atomic>
#include "platform/platform.h"

using namespace emu;

namespace {

constexpr const char* kFile = "serial.cfg";
// The menu's wait for core 1 to take the settings (the debug slot may hold a request of the
// server's first), as the Debug screen's.
constexpr uint32_t kCore1Ms = 500;
constexpr size_t kPumpChunk = 64;           // bytes a step, each way; a stack buffer

SerialCfg s_cfg;                            // now: the boot's, then the menu's
// What the pump does: 0 off, 1 console printer, 2 console terminal. Written by whoever applies
// a setting (sysTask at boot, inputTask from the menu), read by the pump (sysTask).
std::atomic<uint8_t> s_pump{0};

SerialMode modeOf(const SerialCfg& c)
{
    return !c.console ? SerialMode::Off : c.terminal ? SerialMode::Terminal : SerialMode::Printer;
}

uint8_t pumpOf(const SerialCfg& c) { return !c.console ? 0 : c.terminal ? 2 : 1; }

void logCfg(const char* what, const SerialCfg& c)
{
    logPrintf("%s: port %s, mode %s, %u baud 8N1, dest %s%s\n", what, c.console ? "console" : "off",
              c.terminal ? "terminal" : "printer", unsigned(c.baud), serialDestCode(c.dest),
              c.console ? "; log lines now only at /api/log" : "");
}

struct ApplyCtx {
    SerialMode mode;
    uint32_t baud;
};
void applyOnCore1(void* p)
{
    const ApplyCtx& a = *static_cast<const ApplyCtx*>(p);
    g_machine.setSerial(a.mode, a.baud);
}

} // namespace

void serialConfigLoad()
{
    s_cfg = SerialCfg{};
    if (sdMount()) {
        char buf[kSerialCfgMax + 1];
        bool fromTmp;
        const int n = sdConfigRead(kFile, buf, kSerialCfgMax, &fromTmp);
        const char* used = fromTmp ? "serial.cfg.tmp" : kFile;
        if (n == 0) {
            logPrintln("serial.cfg: not found, port off");
        } else if (n < 0) {
            logPrintf("%s: unreadable, port off\n", used);
        } else {
            const int bad = serialCfgParse(buf, &s_cfg);
            if (bad) logPrintf("%s: %d bad value(s), their defaults taken\n", used, bad);
        }
    }
    // Core 1 isn't running yet: straight to the machine (Coco3::setSerial's rule).
    g_machine.setSerial(modeOf(s_cfg), s_cfg.baud);
    logCfg("serial", s_cfg);
    s_pump.store(pumpOf(s_cfg), std::memory_order_release);
    logSetMuted(s_cfg.console);
}

const SerialCfg& serialConfig() { return s_cfg; }

SerialApply serialConfigSet(const SerialCfg& cfg)
{
    ApplyCtx a{modeOf(cfg), cfg.baud};
    const uint32_t t0 = millis();
    bool applied = false;
    while (!(applied = debugRunOnCore1(applyOnCore1, &a, kCore1Ms)) && millis() - t0 < kCore1Ms) vTaskDelay(1);
    if (!applied) {
        logPrintln("serial: core 1 did not take the settings, nothing changed");
        return SerialApply::NotApplied;
    }
    const bool wasConsole = s_cfg.console;
    s_cfg = cfg;
    // Off: the pump stops and throws away what is left, then the log comes back. On: the log
    // line goes out first, then the console is the CoCo's.
    s_pump.store(pumpOf(cfg), std::memory_order_release);
    if (!cfg.console && wasConsole) logSetMuted(false);
    logCfg("serial", cfg);
    if (cfg.console && !wasConsole) logSetMuted(true);
    char text[96];                  // the file at its longest is 51 bytes; inputTask's stack is small
    const bool saved = serialCfgSerialize(cfg, text, sizeof text) && sdConfigWrite(kFile, text);
    if (!saved) logPrintln("serial.cfg: save FAILED");
    return saved ? SerialApply::Ok : SerialApply::NotSaved;
}

void serialPump()
{
    const uint8_t pump = s_pump.load(std::memory_order_acquire);
    Bitbanger& s = g_machine.serial;
    uint8_t buf[kPumpChunk];
    if (pump == 0) {
        // Off: the bytes core 1 decoded before it took the setting go nowhere.
        while (s.txPending()) s.txPop(buf, sizeof buf);
        return;
    }
    // CoCo -> host: only what UART0 takes now, so this never waits on it. The rest stays in
    // the ring for the next step (a full ring is core 1's, counted as txDropped).
    while (s.txPending()) {
        const int room = Serial.availableForWrite();
        if (room <= 0) break;
        const size_t n = s.txPop(buf, size_t(room) < sizeof buf ? size_t(room) : sizeof buf);
        if (!n) break;
        Serial.write(buf, n);
    }
    // Host -> CoCo, Terminal only: while the ring has room; the rest waits in UART0's buffer.
    // Printer: the console's input is thrown away, so none of it reaches a later Terminal.
    for (;;) {
        const int avail = Serial.available();
        if (avail <= 0) break;
        size_t n = size_t(avail) < sizeof buf ? size_t(avail) : sizeof buf;
        if (pump == 2) {
            const size_t space = s.rxSpace();
            if (space < n) n = space;
            if (!n) break;
        }
        n = Serial.read(buf, n);
        if (!n) break;
        if (pump == 2) s.rxPush(buf, n);
    }
}
