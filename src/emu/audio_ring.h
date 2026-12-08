// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/audio_ring.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Single-producer single-consumer byte ring (emulation core -> audio task).
// ============================================================================
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace emu {

template<size_t N>
class AudioRing {
    static_assert(N != 0 && (N & (N - 1)) == 0, "N must be a power of two");

public:
    bool push(uint8_t v)
    {
        const uint32_t h = head_.load(std::memory_order_relaxed);
        if (h - tail_.load(std::memory_order_acquire) == N) {
            overflows_.store(overflows_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
            return false;
        }
        buf_[h & (N - 1)] = v;
        head_.store(h + 1, std::memory_order_release);
        return true;
    }
    bool pop(uint8_t& v)
    {
        const uint32_t t = tail_.load(std::memory_order_relaxed);
        if (head_.load(std::memory_order_acquire) == t) return false;
        v = buf_[t & (N - 1)];
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }
    size_t size() const
    {
        return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire);
    }
    uint32_t overflows() const { return overflows_.load(std::memory_order_relaxed); }  // pushes refused

private:
    uint8_t buf_[N] = {};
    std::atomic<uint32_t> head_{0}, tail_{0};   // free-running
    std::atomic<uint32_t> overflows_{0};        // only the producer writes it
};

} // namespace emu
