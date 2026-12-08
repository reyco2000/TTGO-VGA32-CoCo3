// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/trace_ring.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Fixed rings of recent events for the debug API (Task 45). The producer is one thread (core 1
//  for the Becker port, core 0 for the DriveWire socket); the HTTP handler on core 0 reads.
//  No allocation here: the board hands in a buffer when the debug API is on, none when off.
// ============================================================================
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace emu {

enum class BeckerEv : uint8_t { Status, Read, ReadEmpty, Write };
struct BeckerEvent { uint32_t stamp; BeckerEv kind; uint8_t byte; };

enum class DwNetEv : uint8_t { Recv, Send, Connect, Close, Replay };   // Replay: a Send of the unanswered request (Task 52)
struct DwNetEvent { uint32_t us; uint16_t len; DwNetEv kind; uint8_t data[8]; };

// The newest N events; the oldest is overwritten. head counts every push and is written by the
// producer only. clear() moves base (written by the reader only), so the producer never has to
// take a write from the other core.
template <class T> class TraceRing {
public:
    // n a power of two; buf null or n 0 turns the ring off.
    void attach(T* buf, uint32_t n)
    {
        buf_ = nullptr;
        n_ = 0;
        if (buf && n && (n & (n - 1)) == 0) {
            buf_ = buf;
            n_ = n;
        }
        head_.store(0, std::memory_order_relaxed);
        base_.store(0, std::memory_order_relaxed);
    }

    void push(const T& e)
    {
        if (!buf_) return;
        const uint32_t h = head_.load(std::memory_order_relaxed);
        buf_[h & (n_ - 1)] = e;
        head_.store(h + 1, std::memory_order_release);
    }

    // The newest min(count, N, max) events, oldest first. *lost: how many were overwritten
    // since clear() (so not here). A push racing with the copy may tear the oldest entry.
    size_t copy(T* out, size_t max, uint32_t* lost) const
    {
        if (lost) *lost = 0;
        if (!buf_) return 0;
        const uint32_t h = head_.load(std::memory_order_acquire);
        const uint32_t avail = h - base_.load(std::memory_order_relaxed);
        const uint32_t kept = avail > n_ ? n_ : avail;
        if (lost) *lost = avail - kept;
        const size_t cnt = kept < max ? kept : max;
        for (size_t i = 0; i < cnt; i++) out[i] = buf_[(h - cnt + i) & (n_ - 1)];
        return cnt;
    }

    void clear() { base_.store(head_.load(std::memory_order_acquire), std::memory_order_relaxed); }

private:
    T* buf_ = nullptr;
    uint32_t n_ = 0;
    std::atomic<uint32_t> head_{0};
    std::atomic<uint32_t> base_{0};
};

} // namespace emu
