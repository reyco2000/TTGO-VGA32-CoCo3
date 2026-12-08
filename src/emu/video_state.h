// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/video_state.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  What the video core needs to draw one scanline, double buffered per frame.
// ============================================================================
#pragma once
#include <atomic>
#include <cstdint>

namespace emu {

constexpr int kVisibleLines = 240;       // CoCo lines 0..239 shown; VGA line = 2x

struct LineState {
    uint32_t addr;          // physical start of this row, before the FF9F offset
    uint8_t  ff98, ff99;    // mode, resolution
    uint8_t  ff9a;          // border as a 6-bit colour: FF9A, or the VDG-derived one
    uint8_t  ff9f;          // horizontal offset
    uint8_t  rowInChar;     // 0..lines_per_row-1
    uint8_t  vdgMode;       // bits 7-3 PIA1 PB7-3, bits 2-0 SAM V2-V0
    uint8_t  bank;          // FF9B bits 3-0: the 512K bank ORed into addr, mod the RAM size
    bool     cocoCompat;    // FF90 bit7 SET, latched per frame (MAME m_legacy_video)
    bool     border;        // whole line is border
    bool     blink;         // attribute blink phase (MAME m_is_blinking)
    uint8_t  palette[16];
};

// Core 1 writes the back buffer, then publish() hands it to core 0: everything
// written before the release store is visible after the acquire load. The core
// that reads takes the front index once per line or frame and uses that pointer.
// If it holds a buffer across a publish the next frame may overwrite lines under
// it. That only tears the picture: renderLine accepts any field values.
static_assert(sizeof(LineState) == 32, "a line's state stays 32 bytes");

struct FrameVideo {
    LineState lines[2][kVisibleLines];
    std::atomic<uint8_t> front{0};

    LineState* backLines() { return lines[front.load(std::memory_order_relaxed) ^ 1]; }
    const LineState* frontLines() const { return lines[front.load(std::memory_order_acquire) & 1]; }
    void publish() { front.store(front.load(std::memory_order_relaxed) ^ 1, std::memory_order_release); }
};

static_assert(std::atomic<uint8_t>::is_always_lock_free, "front is shared between cores");

} // namespace emu
