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
#include "freertos/semphr.h"
#include "platform/platform.h"

using namespace emu;

namespace {

constexpr const char* kFile = "serial.cfg";
// The menu's wait for core 1 to take the settings (the debug slot may hold a request of the
// server's first), as the Debug screen's.
constexpr uint32_t kCore1Ms = 500;
constexpr size_t kPumpChunk = 64;           // bytes a step, each way; a stack buffer

// The settings now: the boot's, then the menu's. Written by sysTask (boot) and inputTask (the
// menu), read by those and the debug server's task: copied in and out under s_cfgMux.
SerialCfg s_cfg;
portMUX_TYPE s_cfgMux = portMUX_INITIALIZER_UNLOCKED;
// What the pump does: 0 off, 1 console printer, 2 console terminal. Written by whoever applies
// a setting (sysTask at boot, inputTask from the menu), read by the pump (sysTask).
std::atomic<uint8_t> s_pump{0};
// Held by serialConfigApply across a change, and tried (never waited for) by the pump, which
// skips a wake when it can't have it: while a change is under way nothing else reads UART0
// or pushes into the CoCo's rx ring, so the stale bytes it throws away stay thrown away.
SemaphoreHandle_t s_pumpLock;
StaticSemaphore_t s_pumpLockMem;
// rx bytes thrown away on core 1 at a change, counted there by Bitbanger as received:
// serialRxBytes takes them off.
std::atomic<uint32_t> s_rxFlushed{0};

SerialMode modeOf(const SerialCfg& c)
{
    return !c.console ? SerialMode::Off : c.terminal ? SerialMode::Terminal : SerialMode::Printer;
}

uint8_t pumpOf(const SerialCfg& c) { return !c.console ? 0 : c.terminal ? 2 : 1; }

void setCfg(const SerialCfg& c)
{
    portENTER_CRITICAL(&s_cfgMux);
    s_cfg = c;
    portEXIT_CRITICAL(&s_cfgMux);
}

void logCfg(const char* what, const SerialCfg& c)
{
    logPrintf("%s: port %s, mode %s, %u baud 8N1, dest %s%s\n", what, c.console ? "console" : "off",
              c.terminal ? "terminal" : "printer", unsigned(c.baud), serialDestCode(c.dest),
              c.console ? "; log lines now only at /api/log" : "");
}

struct ApplyCtx {
    SerialMode mode;
    uint32_t baud;
    uint32_t flushed;
};
// Core 1, the rx ring's consumer: the bytes still waiting are taken (rxStart, the only way
// Task 69's API has) and dropped with the frame in flight by setSerial's line reset. A byte
// pushed before a change is never sent after it.
void applyOnCore1(void* p)
{
    ApplyCtx& a = *static_cast<ApplyCtx*>(p);
    a.flushed = 0;
    while (g_machine.serial.rxStart(0)) a.flushed++;
    g_machine.setSerial(a.mode, a.baud);
}

// Under s_pumpLock (the pump's only other reader of UART0's input): what the PC sent before
// the change.
void dropConsoleInput()
{
    uint8_t buf[kPumpChunk];
    while (Serial.available() > 0)
        if (!Serial.read(buf, sizeof buf)) break;
}

} // namespace

void serialConfigLoad()
{
    if (!s_pumpLock) s_pumpLock = xSemaphoreCreateMutexStatic(&s_pumpLockMem);
    SerialCfg c;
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
            const int bad = serialCfgParse(buf, &c);
            if (bad) logPrintf("%s: %d line(s) with a bad value skipped\n", used, bad);
        }
    }
    // Core 1 isn't running yet: straight to the machine (Coco3::setSerial's rule).
    g_machine.setSerial(modeOf(c), c.baud);
    setCfg(c);
    logCfg("serial", c);
    s_pump.store(pumpOf(c), std::memory_order_release);
    logSetMuted(c.console);
}

SerialCfg serialConfig()
{
    portENTER_CRITICAL(&s_cfgMux);
    const SerialCfg c = s_cfg;
    portEXIT_CRITICAL(&s_cfgMux);
    return c;
}

uint32_t serialRxBytes() { return g_machine.serial.rxBytes() - s_rxFlushed.load(std::memory_order_relaxed); }

bool serialConfigApply(const SerialCfg& cfg)
{
    const SerialCfg was = serialConfig();
    ApplyCtx a{modeOf(cfg), cfg.baud, 0};
    xSemaphoreTake(s_pumpLock, portMAX_DELAY);
    const uint32_t t0 = millis();
    bool applied = false;
    while (!(applied = debugRunOnCore1(applyOnCore1, &a, kCore1Ms)) && millis() - t0 < kCore1Ms) vTaskDelay(1);
    if (!applied) {
        xSemaphoreGive(s_pumpLock);
        logPrintln("serial: core 1 did not take the settings, nothing changed");
        return false;
    }
    s_rxFlushed.fetch_add(a.flushed, std::memory_order_relaxed);
    // The PC's bytes typed under the old setting don't reach the CoCo under the new one.
    if (was.console || cfg.console) dropConsoleInput();
    setCfg(cfg);
    // Off: the pump stops and throws away what is left, then the log comes back. On: the log
    // line goes out first, then the console is the CoCo's.
    s_pump.store(pumpOf(cfg), std::memory_order_release);
    xSemaphoreGive(s_pumpLock);
    if (!cfg.console && was.console) logSetMuted(false);
    logCfg("serial", cfg);
    if (cfg.console && !was.console) logSetMuted(true);
    return true;
}

bool serialConfigSave()
{
    const SerialCfg c = serialConfig();
    char text[96];                  // the file at its longest is 51 bytes; inputTask's stack is small
    const bool saved = serialCfgSerialize(c, text, sizeof text) && sdConfigWrite(kFile, text);
    logPrintf("serial.cfg: %s\n", saved ? "saved" : "save FAILED");
    return saved;
}

void serialPump()
{
    // A change under way (serialConfigApply): this wake is skipped, never waited on.
    if (!s_pumpLock || xSemaphoreTake(s_pumpLock, 0) != pdTRUE) return;
    const uint8_t pump = s_pump.load(std::memory_order_acquire);
    Bitbanger& s = g_machine.serial;
    uint8_t buf[kPumpChunk];
    if (pump == 0) {
        // Off: the bytes core 1 decoded before it took the setting go nowhere.
        while (s.txPending()) s.txPop(buf, sizeof buf);
        xSemaphoreGive(s_pumpLock);
        return;
    }
    // CoCo -> host: only what UART0's FIFO has room for now. UART0 has no tx ring
    // (HardwareSerial's default), and IDF 4.4.5's uart_tx_all then writes the FIFO and waits
    // only when it didn't all fit: capped here, it copies and returns (docs/serial.md). The
    // rest stays in the ring for the next step (a full ring is core 1's, counted as txDropped).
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
    xSemaphoreGive(s_pumpLock);
}
