// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/serial_port.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The CoCo's bitbanger port on the TTGO's console (Task 70, docs/serial.md): serial.cfg,
//  the settings to core 1, and the pump between the emu's rings (emu/bitbanger.h), UART0 and
//  the print job (Task 71, print_file.cpp).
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
// What the pump does: 0 off, else the mode (kPumpPrinter or kPumpTerminal) and where the
// CoCo's bytes go (kPumpConsole, kPumpFile, or both). Written by whoever applies a setting
// (sysTask at boot, inputTask from the menu), read by the pump (sysTask).
constexpr uint8_t kPumpPrinter = 1, kPumpTerminal = 2, kPumpConsole = 4, kPumpFile = 8;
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
    return !c.on ? SerialMode::Off : c.terminal ? SerialMode::Terminal : SerialMode::Printer;
}

uint8_t pumpOf(const SerialCfg& c)
{
    if (!c.on) return 0;
    return uint8_t((c.terminal ? kPumpTerminal : kPumpPrinter) | (serialToConsole(c) ? kPumpConsole : 0) |
                   (serialToFile(c) ? kPumpFile : 0));
}

void setCfg(const SerialCfg& c)
{
    portENTER_CRITICAL(&s_cfgMux);
    s_cfg = c;
    portEXIT_CRITICAL(&s_cfgMux);
}

void logCfg(const char* what, const SerialCfg& c)
{
    logPrintf("%s: port %s, output %s, mode %s, %u baud 8N1%s\n", what, c.on ? "on" : "off",
              serialDestCode(c.dest), c.terminal ? "terminal" : "printer", unsigned(c.baud),
              serialMutesLog(c) ? "; log lines now only at /api/log" : "");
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
    printFileBegin();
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
    logSetMuted(serialMutesLog(c));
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
    if (was.on || cfg.on) dropConsoleInput();
    setCfg(cfg);
    // The console the log's again (Off, or Output File): the pump stops sending there, then the
    // log comes back. The console the CoCo's: the log line goes out first. A print job under
    // way when the file goes out of the output ends at the pump's next wake.
    s_pump.store(pumpOf(cfg), std::memory_order_release);
    xSemaphoreGive(s_pumpLock);
    if (was.on != cfg.on || was.dest != cfg.dest) printFileSettingsChanged();
    const bool wasMuted = serialMutesLog(was), mute = serialMutesLog(cfg);
    if (!mute && wasMuted) logSetMuted(false);
    logCfg("serial", cfg);
    if (mute && !wasMuted) logSetMuted(true);
    return true;
}

bool serialConfigSave()
{
    const SerialCfg c = serialConfig();
    char text[96];                  // the file at its longest is 46 bytes; inputTask's stack is small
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
        // Off: the bytes core 1 decoded before it took the setting go nowhere, and a print
        // job under way ends.
        while (s.txPending()) s.txPop(buf, sizeof buf);
        printFileTick(false);
        xSemaphoreGive(s_pumpLock);
        return;
    }
    const bool toConsole = pump & kPumpConsole, toFile = pump & kPumpFile;
    // CoCo -> host: only what UART0's FIFO has room for now. UART0 has no tx ring
    // (HardwareSerial's default), and IDF 4.4.5's uart_tx_all then writes the FIFO and waits
    // only when it didn't all fit: capped here, it copies and returns (docs/serial.md). The
    // rest stays in the ring for the next step (a full ring is core 1's, counted as txDropped).
    // With Both the file gets the same bytes at the console's pace; with File alone the ring
    // is emptied at every wake into the print job's (print_file.cpp), which never waits.
    while (s.txPending()) {
        size_t lim = sizeof buf;
        if (toConsole) {
            const int room = Serial.availableForWrite();
            if (room <= 0) break;
            if (size_t(room) < lim) lim = size_t(room);
        }
        const size_t n = s.txPop(buf, lim);
        if (!n) break;
        if (toConsole) Serial.write(buf, n);
        if (toFile) printFileFeed(buf, n);
    }
    printFileTick(toFile);
    // Host -> CoCo, Terminal only: while the ring has room; the rest waits in UART0's buffer.
    // Printer: the console's input is thrown away, so none of it reaches a later Terminal.
    for (;;) {
        const int avail = Serial.available();
        if (avail <= 0) break;
        size_t n = size_t(avail) < sizeof buf ? size_t(avail) : sizeof buf;
        if (pump & kPumpTerminal) {
            const size_t space = s.rxSpace();
            if (space < n) n = space;
            if (!n) break;
        }
        n = Serial.read(buf, n);
        if (!n) break;
        if (pump & kPumpTerminal) s.rxPush(buf, n);
    }
    xSemaphoreGive(s_pumpLock);
}
