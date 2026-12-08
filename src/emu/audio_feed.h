// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/audio_feed.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The consumer's side of the audio ring: what goes in the DMA buffers.
// ============================================================================
#pragma once
#include <cstddef>
#include <cstdint>
#include "emu/audio_ring.h"
#include "emu/config.h"

namespace emu {

// Samples leave at a steady rate and arrive a frame's worth at a time, so what the ring
// holds is a sawtooth. Output starts, and starts again after running dry, at the top of
// it: once the fill has stopped rising it is cut to exactly startFill, so that the level
// is the same every time and is known, one long hold and not a short one each frame. If
// it never stops rising, the frame taking all its time, highFill starts it anyway. Over
// highFill one sample per call is dropped, which takes the fill back down after a backlog
// was repaid, or if the output clock is slower than the producer.
template<size_t N>
class AudioFeed {
public:
    static constexpr uint8_t kMidpoint = kAudioIdle;

    AudioFeed(AudioRing<N>& ring, size_t startFill, size_t highFill)
        : ring_(ring), startFill_(startFill), highFill_(highFill) {}

    // Forgets what is queued and waits for startFill again.
    void restart()
    {
        uint8_t v;
        while (ring_.pop(v)) {}
        buffering_ = true;
        lastHave_ = 0;
    }

    // count even. Each word is for the built-in DAC, which plays its high byte, and the
    // I2S FIFO takes the two halves of each 32-bit word in the other order.
    //
    // muted: the output stays where it last was, so stopping makes no thump, and what is
    // queued is thrown away. The machine is paused then, so once unmuted this starts as it
    // does at power-on, none of which counts as running dry.
    void fill(uint16_t* words, int count, bool muted)
    {
        uint8_t v;
        if (muted) {
            while (ring_.pop(v)) {}
            buffering_ = true;
            lastHave_ = 0;
            for (int i = 0; i < count; i++) words[i ^ 1] = uint16_t(uint16_t(last_) << 8);
            return;
        }
        size_t have = ring_.size();
        if (buffering_) {
            const bool settled = have >= startFill_ && have == lastHave_;
            lastHave_ = have;
            if (settled || have > highFill_) {
                buffering_ = false;
                for (; settled && have > startFill_; have--) ring_.pop(v);
            }
        }
        if (!buffering_ && have > highFill_) {
            ring_.pop(v);
            dropped_++;
        }
        for (int i = 0; i < count; i++) {
            if (!buffering_ && !ring_.pop(last_)) {
                buffering_ = true;
                lastHave_ = 0;
                underruns_++;
            }
            if (buffering_ && started_) held_++;
            words[i ^ 1] = uint16_t(uint16_t(last_) << 8);
            if (!buffering_) started_ = true;
        }
    }

    uint32_t underruns() const { return underruns_; }       // times it ran dry
    uint32_t heldSamples() const { return held_; }          // output with the last one repeated, since then
    uint32_t dropped() const { return dropped_; }           // over the high mark

private:
    AudioRing<N>& ring_;
    const size_t startFill_, highFill_;
    uint8_t last_ = kMidpoint;
    bool buffering_ = true;
    bool started_ = false;
    size_t lastHave_ = 0;
    uint32_t underruns_ = 0, held_ = 0, dropped_ = 0;
};

// The DMA loops over its buffers for good, and the audio task polls I2S0's out_link_dscr
// to see where it has got to. That register runs two descriptors ahead of the one whose
// data the DMA is fetching: it names the one the DMA has prefetched. Measured on the board
// (Task 22c), it moves on as a buffer's last word goes into the FIFO; the FIFO is then
// about 8 samples from playing that buffer out, so what is fetched is what is heard.
// With 4 buffers, 2 ahead and 2 behind are the same buffer, so that measurement cannot
// give the sign. The sign rests on the VGA chain, which has many descriptors: at the
// callback, I2S1's out_link_dscr is 3 descriptors past out_eof_des_addr in about 99% of
// calls (docs/perf.md, VGA entry delay), so the register leads, it does not lag.
constexpr int kDmaDscrAhead = 2;

// The buffer the DMA is fetching, given the one out_link_dscr names.
inline int dmaFetching(int dscr, int bufs) { return (dscr - kDmaDscrAhead + bufs) % bufs; }

// The first buffer to refill at start: the one after that being fetched.
inline int dmaFirstRefill(int fetching, int bufs) { return (fetching + 1) % bufs; }

// Refills, in order from next, every buffer the DMA has finished fetching since: all up to
// the one it is fetching, which is never written. In the steady state that is one buffer,
// the one just fetched, and the DMA comes back to it bufs - 1 buffers later. Returns the
// new next.
template<class Fill>
int dmaRefill(int next, int dscr, int bufs, Fill&& fill)
{
    const int fetching = dmaFetching(dscr, bufs);
    while (next != fetching) {
        fill(next);
        next = (next + 1) % bufs;
    }
    return next;
}

} // namespace emu
