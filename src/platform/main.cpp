// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Boot, the emulation task on core 1, the system task on core 0, and resets.
// ============================================================================
#include <Arduino.h>
#include <new>
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "emu/clear_pacer.h"
#include "emu/keymap.h"
#include "platform/build_target.h"
#include "platform/platform.h"

using namespace emu;

std::atomic<bool> g_pauseRequest{false}, g_paused{false};
std::atomic<int> g_resetRequest{kResetNone};
std::atomic<uint32_t> g_ramBlocks{kBlockCount};
std::atomic<CpuModel> g_cpuModel{CpuModel::MC6809};

namespace {
// Who holds the pause (PauseHolders' mask). g_pauseRequest follows it: see pauseHold.
std::atomic<uint8_t> s_pauseMask{0};
// What the machine runs now (set at each reset), for core 0; and core 1's own cycle count.
std::atomic<uint32_t> s_runBlocks{kBlockCount};
std::atomic<bool> s_run6309{false};
uint64_t s_cpuCycles;
std::atomic<uint32_t> s_resets{0};  // serviceReset's resets, soft and hard: a dump's reset watch
std::atomic<bool> s_resetBusy{false};   // serviceReset between taking a request and finishing it
std::atomic<bool> s_clearing{false};    // a hard reset's RAM clear under way (set by serviceReset, cleared by runClear)
} // namespace

void pauseHold(PauseOwner who, bool on)
{
    uint8_t m = s_pauseMask.load();
    PauseHolders h;
    do {
        h.mask = m;
        h.hold(who, on);
    } while (!s_pauseMask.compare_exchange_weak(m, h.mask));
    // Two holders on two tasks can store in the other order than their CASes ran: each one
    // stores what the mask says, then looks again, and stores again if it moved meanwhile.
    // The last to store saw the mask unchanged after its store, so the request matches it.
    for (;;) {
        const uint8_t now = s_pauseMask.load();
        g_pauseRequest.store(now != 0);
        if (s_pauseMask.load() == now) break;
    }
    // The caller's next read of g_paused stays after the store (emuTask's side: see there).
    std::atomic_thread_fence(std::memory_order_seq_cst);
}

bool pauseHeld(PauseOwner who)
{
    PauseHolders h;
    h.mask = s_pauseMask.load();
    return h.held(who);
}

void emuMachineNow(uint32_t* blocks, bool* hd6309)
{
    *blocks = s_runBlocks.load(std::memory_order_relaxed);
    *hd6309 = s_run6309.load(std::memory_order_relaxed);
}

uint64_t emuCpuCycles() { return s_cpuCycles; }

uint32_t emuResetCount() { return s_resets.load(std::memory_order_acquire); }

// seq_cst all: busy is set before the exchange that takes a request; clearing is set before
// busy drops, and drops only once the hard reset's RAM is all zero.
bool emuResetPending()
{
    return g_resetRequest.load() != kResetNone || s_resetBusy.load() || s_clearing.load();
}

namespace {

constexpr size_t kMinPsram = 512 * 1024;
constexpr int64_t kTickUs = 1000000 / configTICK_RATE_HZ;
// Repaying debt makes audio faster than it drains: 2 frames is 524 samples, which fits the 1024-sample ring.
constexpr int64_t kMaxBacklogUs = 2 * int64_t(kFramePeriodUs);

constexpr int kSysCore = 0, kEmuCore = 1;
// sysTask's wake: the serial pump's period. UART0's 128-byte FIFO drains in 11 ms at 115200,
// and the CoCo's fastest rate (9600, 960 B/s) fills the 256-byte tx ring in 266 ms.
constexpr int kPumpMs = 10, kWakesPerSecond = 1000 / kPumpMs;
constexpr uint32_t kSysStack = 8192, kEmuStack = 4096;
constexpr UBaseType_t kSysPriority = 1, kEmuPriority = configMAX_PRIORITIES - 1;

// Core 1 times each reset, core 0 logs it. The hard reset's clear isn't in it: emuTask does
// that afterwards, paced (runClear), running or paused (Coco3::ClearMode::Spread).
std::atomic<uint32_t> s_resetUs{0}, s_resetBlocks{0};
std::atomic<bool> s_reset6309{false};

void printReset()
{
    const uint32_t blocks = s_resetBlocks.exchange(0, std::memory_order_acquire);
    if (blocks)
        logPrintf("reset: %uK RAM, %s, %u us\n", unsigned(blocks * 8), s_reset6309.load(std::memory_order_relaxed) ? "6309" : "6809",
                      unsigned(s_resetUs.load(std::memory_order_relaxed)));
}

#ifdef VGA_STATS
TaskHandle_t s_emuHandle;

// Read from core 0; emuTask's loop is not touched.
void taskPrintStats()
{
    logPrintf("tasks emuStackFree=%u sysStackFree=%u\n",
                  s_emuHandle ? unsigned(uxTaskGetStackHighWaterMark(s_emuHandle)) : 0u,
                  unsigned(uxTaskGetStackHighWaterMark(nullptr)));
}
#endif

#ifdef GIME_TRACE
// Core 0, from sysTask's loop: drains the video trace core 1 fills (emu/video_trace.h) to
// the serial port, a line per entry. Serial blocks sysTask, never core 1: what doesn't fit
// in the ring is dropped and counted. No task of its own: its stack would come out of the
// internal RAM the SD file browser needs.
constexpr int kTraceWakeMs = 20, kTraceBatch = 64;

void traceDrain()
{
    static TracePrinter printer;    // keeps a snapshot's first half between calls
    TraceEntry e;
    char line[160];
    for (int i = 0; i < kTraceBatch && g_machine.trace.pop(e); i++) {
        const int n = printer.format(e, line, sizeof line);
        if (n > 0) logWrite(reinterpret_cast<const uint8_t*>(line), size_t(n));
    }
}

void tracePrintCounters()
{
    logPrintf("C writes=%u suppressed=%u dropped=%u\n", unsigned(g_machine.trace.writes()),
                  unsigned(g_machine.trace.suppressed()), unsigned(g_machine.trace.dropped()));
}
#endif

void printHeap(const char* when)
{
    logPrintf("heap %s: internal free=%u largest=%u dma free=%u psram free=%u\n", when,
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                  unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_DMA)),
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

// No card and missing ROMs are the halt screens (Task 57); out of memory, not a problem with
// the card, is fatalHalt's plain line.
[[noreturn]] void fatalRom(RomError e, const halt::RomReport& report, const char* noMemName)
{
    // About 1 KB: the heap, not this task's stack or static DRAM.
    auto* screen = new (std::nothrow) halt::Screen;
    if (screen && e == RomError::NoCard) {
        halt::noCardScreen(*screen);
        bootHalt(*screen);
    }
    if (screen && e != RomError::NoMemory && report.count) {
        halt::romScreen(*screen, report, kRomDir);
        bootHalt(*screen);
    }
    char msg[96];
    if (e == RomError::NoCard) fatalHalt("SD card not found or it has an incorrect format.");
    if (e != RomError::NoMemory) {
        halt::missingLine(msg, sizeof msg, report);
        fatalHalt(msg);
    }
    snprintf(msg, sizeof msg, "Out of memory loading ROM: %s%s", kRomDir, noMemName);
    fatalHalt(msg);
}

// Everything that is not emulation stays on core 0. Serial and the card start
// here so their interrupts do too: an ESP32 interrupt stays on the core that
// installed it.
void sysTask(void*)
{
    logInit();
    Serial.begin(115200);
    logPrintln("coco3 boot");
    // GPIO15 is VSYNC and can silence the ROM's boot text, so this is the only record.
    logPrintf("reset reason %d\n", int(esp_reset_reason()));
    logPrintf("chip %s rev %u, %u MHz, flash %u bytes\n", ESP.getChipModel(), unsigned(ESP.getChipRevision()),
                  unsigned(ESP.getCpuFreqMHz()), unsigned(ESP.getFlashChipSize()));
    logPrintf("psram %u bytes\n", unsigned(ESP.getPsramSize()));
    printHeap("at boot");

    char msg[96];
    if (ESP.getPsramSize() < kMinPsram) {
        snprintf(msg, sizeof msg, "No usable PSRAM (found %u bytes, need %u)",
                 unsigned(ESP.getPsramSize()), unsigned(kMinPsram));
        fatalHalt(msg);
    }

    // The card before the memory: the Network setting on it picks the layout (ram_alloc.cpp),
    // fixed until the next boot. No card or no file is Off; loadRoms then says what is missing.
    NetWifi wifi;
    WifiCfg wifiCfg;
    NetDw dw;
    DwCfg dwCfg;
    const bool network = networkConfigLoad(&wifi, &wifiCfg, &dw, &dwCfg);
    // The bitbanger port: with its bytes on the console the log lines are muted from here on (log.h).
    serialConfigLoad();
    // The Becker port and HDB-DOS in place of Disk BASIC: Network On, drivewire=on, a dw_host.
    const bool drivewire = network && dwCfg == DwCfg::Ok;
    const char* const mode = network ? "network on" : "network off";
    if (!allocateRomBuffers(g_machine)) {
        snprintf(msg, sizeof msg, "Out of memory: ROM buffers (56K PSRAM, %s)", mode);
        fatalHalt(msg);
    }
    printHeap("after ROM buffers");

    int failedBlock = -1;
    if (!allocateCocoRam(g_machine, network, &failedBlock)) {
        snprintf(msg, sizeof msg, "Out of memory: CoCo RAM block 0x%02X (%s)", failedBlock, mode);
        fatalHalt(msg);
    }
    logPrintf("memory layout: %s, internal free=%u largest=%u dma free=%u psram free=%u\n", mode,
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                  unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_DMA)),
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
#ifdef GIME_TRACE
    // 32 KB: internal RAM can't hold it.
    auto* const traceBuf = static_cast<TraceEntry*>(heap_caps_calloc(VideoTrace::kSize, sizeof(TraceEntry), MALLOC_CAP_SPIRAM));
    if (!traceBuf) fatalHalt("Out of memory: trace ring");
    g_machine.trace.attach(traceBuf);
#endif

    // The ROM pak saved from the menu (Task 55) takes the slot ahead of Disk BASIC and HDB-DOS.
    cartConfigLoad();
    RomSet roms{};
    halt::RomReport report;
    const char* noMemName = "";
    size_t noMemSize = 0;
    const RomError e = loadRoms(roms, &report, &noMemName, &noMemSize,
                                drivewire ? dwRomFile(dw.romTimeout) : nullptr, cartBoot());
    if (e != RomError::Ok) fatalRom(e, report, noMemName);
    cartSetBootOk(roms.pak != nullptr);
    char pakNote[64] = "";
    if (roms.pak)
        snprintf(pakNote, sizeof pakNote, " (ROM pak, %u bytes, %s)", unsigned(roms.pakFile),
                 roms.pakKind == emu::PakKind::Banked ? "banked 16K at $FF40" : "plain");
    else if (cartBoot()[0])
        snprintf(pakNote, sizeof pakNote, " (ROM pak not loaded: see the rom: line)");
    logPrintf("ROMs loaded: coco3.rom, cartridge %s%s%s\n", roms.cartName, pakNote,
                  drivewire ? ", Becker port on ($FF41/$FF42)" : "");
    if (drivewire)
        logPrintf("rom: %s %s, %s %s\n", kDwRomStandard, dwRomPresent(false) ? "present" : "missing or not 8 KB",
                      kDwRomTimeout, dwRomPresent(true) ? "present" : "missing or not 8 KB");
    g_machine.setBeckerEnabled(drivewire);

    g_machine.loadRoms(roms.coco3, roms.disk);
    freeRoms(roms);
    // Still early enough for fatalHalt; the reset is what starts the controller.
    diskBegin(g_machine);
    // After diskBegin: a pak is the one slot, and lets go of the FD-502 diskBegin attached.
    if (roms.pak) {
        g_machine.attachPak(roms.pak, roms.pakSize, roms.pakKind);
        logPrintf("cartridge: %u bytes of PSRAM for the pak, psram free=%u\n", unsigned(roms.pakSize),
                      unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
    }
    const int64_t r0 = esp_timer_get_time();
    g_machine.reset(true);
    const uint32_t resetUs = uint32_t(esp_timer_get_time() - r0);
    logPrintf("reset: %uK RAM, %s, %u us\n", unsigned(g_machine.mem.blockCount() * 8),
                  g_machine.cpu.model() == CpuModel::HD6309 ? "6309" : "6809", unsigned(resetUs));
    s_runBlocks.store(g_machine.mem.blockCount(), std::memory_order_relaxed);
    s_run6309.store(g_machine.cpu.model() == CpuModel::HD6309, std::memory_order_relaxed);

#ifdef GIME_TRACE
    logPrintln("GIME_TRACE on: pc=instruction start, SAM on bit change, F=state at frame start");
#endif

    // WiFi here: past the memory and the ROMs, before emuTask and vgaBegin, as starting it
    // may write flash (PHY calibration), and with the cache off the VGA interrupt would
    // read PSRAM (docs/gime.md). It never halts: a failure leaves WiFi off.
    wifiBegin(network, wifiCfg, wifi);
    for (volatile char* p = wifi.password; p < wifi.password + sizeof wifi.password; p++) *p = 0;
    printHeap("after wifi");
    // Its task only waits for WiFi until emuTask runs, and starts no flash writes.
    dwBegin(network, dwCfg, dw);
    // Only records the setting: the server starts from debugTick, once WiFi is up.
    debugBegin(network, networkDebugSaved());

    // emuTask may never yield when behind, so core 1's idle task may starve. The
    // Arduino sdkconfig does not subscribe it, which reads as INVALID_ARG here;
    // ESP_OK would mean a different sdkconfig and is just as good.
    const esp_err_t wdt = esp_task_wdt_delete(xTaskGetIdleTaskHandleForCPU(kEmuCore));
    logPrintf("core 1 idle watchdog: %s\n", esp_err_to_name(wdt));

#ifdef VGA_STATS
    TaskHandle_t* const emuHandle = &s_emuHandle;
#else
    TaskHandle_t* const emuHandle = nullptr;
#endif
    if (xTaskCreatePinnedToCore(emuTask, "emu", kEmuStack, nullptr, kEmuPriority, emuHandle, kEmuCore) != pdPASS)
        fatalHalt("Cannot start emulation task");

    // Last in the boot, past every fatalHalt. Not before the first frame is out: the
    // front buffer starts zeroed.
    while (g_machine.video.front.load(std::memory_order_acquire) == 0) vTaskDelay(1);
    vgaBegin();
    printHeap("running");

#ifdef VGA_STATS
    perfStartIdleCount();
#endif
    // Before inputBegin, which can take seconds with devices missing.
    audioBegin(g_machine.audio);
    printHeap("audio up");

    // After vgaBegin, so a missing keyboard or mouse, which takes seconds to give up on,
    // doesn't hold back the picture. FabGL's PS/2 side doesn't use quietCore(), so the
    // order isn't needed for that; see task_pin.cpp for what puts its tasks on core 0.
    static KeyMapper keyMapper(g_machine.keys);
    inputBegin(g_machine, keyMapper);
    taskPinReport();
    printHeap("input up");

    // Wakes every kPumpMs for the serial pump (and the trace); the once-a-second work runs
    // every kWakesPerSecond-th wake.
    for (int wake = 1;; wake++) {
        vTaskDelay(pdMS_TO_TICKS(kPumpMs));
        serialPump();
#ifdef GIME_TRACE
        if (wake % (kTraceWakeMs / kPumpMs) == 0) traceDrain();
#endif
        if (wake < kWakesPerSecond) continue;
        wake = 0;
#ifdef GIME_TRACE
        tracePrintCounters();
#endif
        // The pump again between the steps that can wait (debugTick on the server's lock, which
        // a menu toggle holds across a card write; dwTick and wifiTick on their tasks), so one
        // slow step doesn't add to the others: at 9600 baud the CoCo's 256-byte ring lasts 266 ms.
#ifndef NO_PERF_LOG
        perfPrint();
#endif
        printReset();
        wifiTick();
        serialPump();
        dwTick();
        serialPump();
        debugTick();
        serialPump();
        perfOverlayUpdate();
#ifdef VGA_STATS
        vgaPrintStats();
        inputPrintStats();
        perfPrintStats();
        serialPump();
        diskPrintStats();
        taskPrintStats();
#endif
    }
}

// Core 1, emuTask only, between frames or in the pause loop: a reset asked for with
// menuRequestReset. Here and not on the core that asked: nothing else may touch the machine.
void serviceReset()
{
    if (g_resetRequest.load(std::memory_order_relaxed) == kResetNone) return;
    s_resetBusy.store(true);
    const int request = g_resetRequest.exchange(kResetNone);
    // A new RAM size or CPU only comes with a hard reset, which clears the RAM in
    // this task's slack or pause loop, paced (runClear), with the CPU held: one 2 MB
    // memset here starved the VGA interrupt of PSRAM (Task 27). 2 MB takes about 0.6 s.
    g_machine.setRamBlocks(g_ramBlocks.load(std::memory_order_relaxed));
    g_machine.setCpuModel(g_cpuModel.load(std::memory_order_relaxed));
    const int64_t r0 = esp_timer_get_time();
    // Before the reset: a reader on core 1 never sees the new count with the old state.
    s_resets.fetch_add(1, std::memory_order_release);
    g_machine.reset(request == kResetHard, Coco3::ClearMode::Spread);
    s_resetUs.store(uint32_t(esp_timer_get_time() - r0), std::memory_order_relaxed);
    s_reset6309.store(g_machine.cpu.model() == CpuModel::HD6309, std::memory_order_relaxed);
    s_resetBlocks.store(g_machine.mem.blockCount(), std::memory_order_release);
    s_runBlocks.store(g_machine.mem.blockCount(), std::memory_order_relaxed);
    s_run6309.store(g_machine.cpu.model() == CpuModel::HD6309, std::memory_order_relaxed);
    // Before busy drops, so emuResetPending never reads false between the two.
    if (g_machine.clearRemaining()) s_clearing.store(true);
    s_resetBusy.store(false);
}

// Core 1: the hard reset's clear, in ClearPacer's chunks with gaps, until it is done or the
// deadline; now() at the end. emuResetPending turns false once the last chunk is out.
int64_t runClear(int64_t deadline)
{
    static ClearPacer pacer;
    const int64_t t = pacer.run(g_machine, deadline, [] { return int64_t(esp_timer_get_time()); });
    if (!g_machine.clearRemaining()) s_clearing.store(false);
    return t;
}

// The pause loop's share of a tick for the clear: the rest of the tick is the yield. At
// ClearPacer's duty, 2 MB takes about 0.8 s paused.
constexpr int64_t kPauseClearUs = 4000;

} // namespace

// Core 1. Never touches Serial, the card or anything else that can block.
void emuTask(void*)
{
    int64_t start = esp_timer_get_time();
    int64_t t0 = start;
    uint64_t n = 0;

    for (;;) {
        if (g_pauseRequest.load(std::memory_order_acquire)) {
            // Looked at again once g_paused is false: a holder that took the pause just as it
            // ended may have read the old g_paused (true) as its acknowledgement, so no frame
            // runs until the request is seen clear after that store (seq_cst both sides).
            do {
                g_paused.store(true);
                while (g_pauseRequest.load(std::memory_order_acquire)) {
                    // A reset asked for while paused happens now, as TTGO's in place: the
                    // machine stays paused (g_paused untouched). A hard reset's clear goes
                    // on here too, paced, a few ms a tick, then the yield, so a reset's
                    // reply (requestReset waits for the clear) never needs a resume.
                    serviceReset();
                    diskCore1Service();
                    debugCore1Service();
                    if (g_machine.clearRemaining()) runClear(esp_timer_get_time() + kPauseClearUs);
                    vTaskDelay(1);
                }
                g_paused.store(false);
            } while (g_pauseRequest.load());
            t0 = start = esp_timer_get_time();
            n = 0;
        }
        serviceReset();
        diskCore1Service();
        debugCore1Service();

#ifdef VGA_STATS
        perfNoteFill(g_machine.audio.size());
        g_core1Busy = 1;            // Task 56c: the frame run, for the VGA callback
#endif
        g_machine.runFrame();
#ifdef VGA_STATS
        g_core1Busy = 0;            // the rest is the services, the clear or the wait
#endif
        s_cpuCycles += g_machine.cpuCyclesLastFrame;
#ifdef VGA_STATS
        perfNoteFill(g_machine.audio.size());
#endif
        const int64_t t1 = esp_timer_get_time();

        // From the start every time, so rounding never adds up. Behind schedule
        // means no wait at all: no frame is dropped, and a small backlog is worked
        // off at full speed. Past the cap the debt is forgiven: the schedule
        // restarts from now, and only wall-clock time is lost.
        const int64_t next = start + int64_t(++n) * kFramePeriodUs;
        const int64_t remain = next - t1;
        if (remain < -kMaxBacklogUs) {
#ifdef VGA_STATS
            perfNoteBacklogCap();
#endif
            start = t1;
            n = 0;
        }
        int64_t t2;
        if (g_machine.clearRemaining()) {
            // The slack is the clear's, in chunks with gaps; no sleep until it's done.
            t2 = runClear(next);
        } else {
            if (remain > 2 * kTickUs) vTaskDelay(TickType_t(remain / kTickUs - 1));   // lets core 1's idle task run
            t2 = esp_timer_get_time();
        }
        while (t2 < next) t2 = esp_timer_get_time();

        perfFrame(uint32_t(t1 - t0), uint32_t(t2 - t1), g_machine.cpuCyclesLastFrame);
        t0 = t2;
    }
}

#if BUILD_TARGET == BUILD_TARGET_BOOTLOADER
#include "esp_partition.h"

// Hands the board back to ESP32_Bootloader on the next power-up. The pattern is the one
// ESP32_Bootloader's README asks for, as TTGO-VGA32-COCO does it. The bootloader flashes this
// app into ota_0 and points otadata at it; left alone, every boot would come straight here
// and its SD-card menu would be out of reach. With otadata blank the ROM boots the factory
// partition (the bootloader) next time; this run goes on as normal. It must come first in
// setup(): whatever can hang or halt later (the SD card, a missing ROM) would otherwise
// strand the board in this app. No otadata (some other table): nothing to do.
static void bootloader_release_otadata()
{
    const esp_partition_t* otadata =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
    if (!otadata) return;
    esp_partition_erase_range(otadata, 0, otadata->size);
}
#endif

void setup()
{
#if BUILD_TARGET == BUILD_TARGET_BOOTLOADER
    bootloader_release_otadata();   // first: see above
#endif
    xTaskCreatePinnedToCore(sysTask, "sys", kSysStack, nullptr, kSysPriority, nullptr, kSysCore);
    // Arduino's loop task sits on core 1, which belongs to emuTask.
    vTaskDelete(nullptr);
}

void loop() {}
