// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/clear_pacer.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Paces the hard reset's RAM clear in real time.
// ============================================================================

// Paces the hard reset's RAM clear in real time (Coco3::ClearMode::Spread).
//
// Task 27: one 2 MB memset, 142 ms (about 68 ns a byte, PSRAM saturated), left the VGA
// interrupt ~430 late lines short of PSRAM. A bound per emulated line is not enough
// either: held lines cost next to nothing, so a frame's worth goes out in one burst.
// Here the clear runs in the emulation task's slack before its pacing deadline, as
// kChunkBytes (about 17 us of saturated PSRAM, half a VGA line) then at least kGapUs
// with no clearing: a duty of about a quarter, spread over the slack. About 3.8 MB/s,
// so 512K takes ~0.15 s and 2 MB ~0.6 s of slack, a little more of wall time.
//
// Header only and clock agnostic: the board passes esp_timer_get_time, the tests a fake.
#pragma once
#include <cstdint>
#include "emu/coco3.h"

namespace emu {

class ClearPacer {
public:
    static constexpr uint32_t kChunkBytes = 256;
    static constexpr int64_t kGapUs = 50;

    // Clears chunks into m until its clear is done or now() reaches deadline, with
    // kGapUs between the end of one chunk and the start of the next, and returns now()
    // at the end. At least one chunk a call when one is due, even past the deadline: a
    // late frame still makes progress (it was time without clearing).
    template<class Clock>
    int64_t run(Coco3& m, int64_t deadline, Clock now)
    {
        int64_t t = now();
        bool first = true;
        while (m.clearRemaining() && (first || t < deadline)) {
            if (t >= nextAt_) {
                m.clearStep(kChunkBytes);
                t = now();
                nextAt_ = t + kGapUs;
                first = false;
            } else {
                if (deadline <= t) break;
                t = now();
            }
        }
        return t;
    }

private:
    int64_t nextAt_ = INT64_MIN;
};

} // namespace emu
