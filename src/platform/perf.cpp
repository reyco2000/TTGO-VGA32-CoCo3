// license:BSD-3-Clause
// copyright-holders:reyco
#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include "platform/platform.h"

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

void perfPrint()
{
    const PerfStats p = perfSnapshot();
    Serial.printf("perf frames=%u frameUs=%u emuUsPerFrame=%u idlePct=%u emuMhz=%.3f\n",
                  unsigned(p.frames), unsigned(p.frameUs), unsigned(p.emuUsPerFrame),
                  unsigned(p.idlePct), p.emuMhz);
}

void perfToggleOverlay()
{
    const bool on = !s_overlayOn.load(std::memory_order_relaxed);
    if (on) formatOverlay();
    s_overlayOn.store(on, std::memory_order_relaxed);
    vgaSetOverlay(s_overlayCells, on);
}

void perfOverlayUpdate()
{
    if (s_overlayOn.load(std::memory_order_relaxed)) formatOverlay();
}
