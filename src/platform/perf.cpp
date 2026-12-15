// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/perf.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Performance counters for core 0 to read, and the VGA_STATS overlay.
// ============================================================================
#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include "platform/platform.h"
#ifdef VGA_STATS
#include "esp_freertos_hooks.h"
#endif

PerfStats g_perf;

namespace {

// Seqlock: odd while core 1 writes g_perf. Readers on core 0 retry, the writer
// never waits.
std::atomic<uint32_t> s_seq{0};

constexpr uint64_t kWindowUs = 1000000;

uint32_t s_frames;              // since boot
uint32_t s_winFrames;
uint64_t s_winEmuUs, s_winWaitUs, s_winCycles;

// Internal RAM, as vgaSetOverlay wants. Only the top row is used, over the top border
// in the usual modes; the other rows stay 0 and let the picture through.
uint8_t s_overlayCells[kVgaOverlayCols * kVgaOverlayRows];
std::atomic<bool> s_overlayOn{false};
bool s_overlaySuspended;        // inputTask's only, as are the toggle and the suspend

#ifdef VGA_STATS
std::atomic<uint32_t> s_worstEmuUs{0}, s_backlogCaps{0};
std::atomic<uint32_t> s_fillMin{UINT32_MAX}, s_fillMax{0};

// The idle task calls this over and over while it has the core, each loop taking well
// under this. A longer gap means something else ran, a task or an interrupt. Run-time
// stats are off in this sdkconfig, and would charge an interrupt to the task it hit.
constexpr uint32_t kIdleLoopCycles = 800;
uint32_t s_idleLast;
std::atomic<uint32_t> s_idleCycles{0};
uint32_t s_loadT0;

bool idleCount()
{
    const uint32_t t = ESP.getCycleCount();
    const uint32_t gap = t - s_idleLast;
    s_idleLast = t;
    if (gap < kIdleLoopCycles) s_idleCycles.fetch_add(gap, std::memory_order_relaxed);
    return false;       // no waiti: keep counting
}
#endif

void formatOverlay()
{
    const PerfStats p = perfSnapshot();
    char text[kVgaOverlayCols + 1];
    snprintf(text, sizeof text, "MHZ %.3f FRM %u EMU %u IDLE %u%%", p.emuMhz, unsigned(p.frameUs),
             unsigned(p.emuUsPerFrame), unsigned(p.idlePct));
    // The interrupt may read this meanwhile, which can only tear one row for a frame.
    memset(s_overlayCells, 0, kVgaOverlayCols);
    memcpy(s_overlayCells, text, strlen(text));
}

} // namespace

void perfFrame(uint32_t emuUs, uint32_t waitUs, uint32_t cpuCycles)
{
    s_frames++;
    s_winFrames++;
#ifdef VGA_STATS
    if (emuUs > s_worstEmuUs.load(std::memory_order_relaxed)) s_worstEmuUs.store(emuUs, std::memory_order_relaxed);
#endif
    s_winEmuUs += emuUs;
    s_winWaitUs += waitUs;
    s_winCycles += cpuCycles;

    const uint64_t wallUs = s_winEmuUs + s_winWaitUs;
    if (wallUs < kWindowUs) return;

    s_seq.fetch_add(1, std::memory_order_acquire);
    g_perf.frameUs = uint32_t(wallUs / s_winFrames);
    g_perf.emuUsPerFrame = uint32_t(s_winEmuUs / s_winFrames);
    g_perf.idlePct = uint32_t(s_winWaitUs * 100 / wallUs);
    g_perf.emuMhz = float(s_winCycles) / float(wallUs);
    g_perf.frames = s_frames;
    s_seq.fetch_add(1, std::memory_order_release);

    s_winFrames = 0;
    s_winEmuUs = s_winWaitUs = s_winCycles = 0;
}

PerfStats perfSnapshot()
{
    for (;;) {
        const uint32_t before = s_seq.load(std::memory_order_acquire);
        PerfStats copy = g_perf;
        std::atomic_thread_fence(std::memory_order_acquire);
        if (!(before & 1) && s_seq.load(std::memory_order_relaxed) == before) return copy;
    }
}

#ifndef NO_PERF_LOG
void perfPrint()
{
    const PerfStats p = perfSnapshot();
    logPrintf("perf frames=%u frameUs=%u emuUsPerFrame=%u idlePct=%u emuMhz=%.3f\n",
                  unsigned(p.frames), unsigned(p.frameUs), unsigned(p.emuUsPerFrame),
                  unsigned(p.idlePct), p.emuMhz);
}
#endif

#ifdef VGA_STATS
void perfNoteFill(size_t fill)
{
    if (fill < s_fillMin.load(std::memory_order_relaxed)) s_fillMin.store(uint32_t(fill), std::memory_order_relaxed);
    if (fill > s_fillMax.load(std::memory_order_relaxed)) s_fillMax.store(uint32_t(fill), std::memory_order_relaxed);
}

void perfNoteBacklogCap() { s_backlogCaps.fetch_add(1, std::memory_order_relaxed); }

void perfStartIdleCount()
{
    s_idleLast = ESP.getCycleCount();
    s_loadT0 = s_idleLast;
    esp_register_freertos_idle_hook_for_cpu(idleCount, 0);
}

void perfPrintStats()
{
    const uint32_t now = ESP.getCycleCount();
    const uint32_t idle = s_idleCycles.exchange(0, std::memory_order_relaxed);
    const uint32_t total = now - s_loadT0;
    s_loadT0 = now;
    const uint32_t fillMin = s_fillMin.exchange(UINT32_MAX, std::memory_order_relaxed);
    const uint32_t fillMax = s_fillMax.exchange(0, std::memory_order_relaxed);
    const uint32_t loadTenths = total && idle < total ? uint32_t(uint64_t(total - idle) * 1000 / total) : 0;
    logPrintf("stats core0Load=%u.%u%% worstEmuUs=%u backlogCaps=%u\n", unsigned(loadTenths / 10),
                  unsigned(loadTenths % 10), unsigned(s_worstEmuUs.exchange(0, std::memory_order_relaxed)),
                  unsigned(s_backlogCaps.load(std::memory_order_relaxed)));
    audioPrintStats(g_machine.audio, fillMin, fillMax);
}
#endif

void perfToggleOverlay()
{
    const bool on = !s_overlayOn.load(std::memory_order_relaxed);
    if (on) formatOverlay();
    s_overlayOn.store(on, std::memory_order_relaxed);
    if (!s_overlaySuspended) vgaSetOverlay(s_overlayCells, on);
}

bool perfOverlayOn() { return s_overlayOn.load(std::memory_order_relaxed); }

void perfOverlaySuspend(bool suspended)
{
    s_overlaySuspended = suspended;
    if (!suspended && perfOverlayOn()) {
        formatOverlay();
        vgaSetOverlay(s_overlayCells, true);
    }
}

void perfOverlayUpdate()
{
    if (s_overlayOn.load(std::memory_order_relaxed)) formatOverlay();
}
