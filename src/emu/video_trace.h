// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/video_trace.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  GIME_TRACE debug builds: a trace of the writes that decide the picture.
// ============================================================================

// GIME_TRACE debug builds: a trace of the writes that decide the picture, with the PC
// and the frame and line they fell on, and of the video state each frame starts with.
// The emulation core produces it (Coco3, under #ifdef GIME_TRACE); core 0 drains it to
// the serial port. Header only and no platform headers: the host tests build it.
//
// What is traced: GIME $FF90-$FF9F, palette $FFB0-$FFBF, SAM $FFC0-$FFDF, PIA1 $FF22
// and $FF23. Not the MMU. A register write is logged only when its value differs from
// the last value written to that address since the last reset (forget()); a SAM write,
// a strobe, only when it changes the SAM bit it addresses. Every other traced write
// counts as suppressed.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>

namespace emu {

enum : uint8_t { kTraceWrite = 1, kTraceFrameA = 2, kTraceFrameB = 3 };

// One ring slot. A write fills frame, pc, addr, line and val. A frame snapshot takes
// two slots pushed together (FrameA then FrameB), packed by packFrame().
struct TraceEntry {
    uint32_t frame;
    uint32_t data;
    uint16_t pc;
    uint16_t addr;
    uint16_t line;
    uint8_t  val;
    uint8_t  kind;
};

// The video state a frame starts with: what newFrame() latched for it.
struct FrameSnap {
    uint8_t  coco = 0;              // FF90 bit7 as latched for the frame (Gime legacy_)
    uint8_t  r98 = 0, r99 = 0, r9c = 0, r9d = 0, r9e = 0, r9f = 0;
    uint8_t  samV = 0;              // SAM V0-V2
    uint8_t  samF = 0;              // SAM F0-F6
    uint8_t  pb = 0;                // PIA1 port B output latch (the VDG bits)
    int16_t  vbl = 0;               // Gime::vblankStartLine(), -1 for none
    uint32_t base = 0;              // Gime::videoBase()

    bool operator==(const FrameSnap& o) const
    {
        return coco == o.coco && r98 == o.r98 && r99 == o.r99 && r9c == o.r9c && r9d == o.r9d &&
               r9e == o.r9e && r9f == o.r9f && samV == o.samV && samF == o.samF && pb == o.pb &&
               vbl == o.vbl && base == o.base;
    }
    bool operator!=(const FrameSnap& o) const { return !(*this == o); }
};

inline void packFrame(uint32_t frame, const FrameSnap& s, TraceEntry& a, TraceEntry& b)
{
    a = TraceEntry{};
    b = TraceEntry{};
    a.kind = kTraceFrameA;
    a.frame = frame;
    a.data = uint32_t(s.r98) | uint32_t(s.r99) << 8 | uint32_t(s.r9c) << 16 | uint32_t(s.r9d) << 24;
    a.pc = uint16_t(s.r9e | s.r9f << 8);
    a.addr = uint16_t((s.samV & 7) | (s.samF & 0x7F) << 3 | (s.coco ? 0x8000 : 0));
    a.val = s.pb;
    b.kind = kTraceFrameB;
    b.frame = frame;
    b.data = s.base;
    b.pc = uint16_t(s.vbl);
}

inline FrameSnap unpackFrame(const TraceEntry& a, const TraceEntry& b)
{
    FrameSnap s;
    s.r98 = uint8_t(a.data);
    s.r99 = uint8_t(a.data >> 8);
    s.r9c = uint8_t(a.data >> 16);
    s.r9d = uint8_t(a.data >> 24);
    s.r9e = uint8_t(a.pc);
    s.r9f = uint8_t(a.pc >> 8);
    s.samV = uint8_t(a.addr & 7);
    s.samF = uint8_t((a.addr >> 3) & 0x7F);
    s.coco = (a.addr & 0x8000) ? 1 : 0;
    s.pb = a.val;
    s.base = b.data;
    s.vbl = int16_t(b.pc);
    return s;
}

// Single producer, single consumer. push never blocks: a full ring refuses the entry.
// The N entries are the caller's (on the board, PSRAM: internal RAM has no room for
// them), attached before the producer starts; until then every push is refused.
template<uint32_t N>
class TraceRing {
    static_assert(N != 0 && (N & (N - 1)) == 0, "N must be a power of two");

public:
    void attach(TraceEntry* storage) { buf_ = storage; }
    bool push(const TraceEntry& e)
    {
        const uint32_t h = head_.load(std::memory_order_relaxed);
        if (!buf_ || h - tail_.load(std::memory_order_acquire) >= N) return false;
        buf_[h & (N - 1)] = e;
        head_.store(h + 1, std::memory_order_release);
        return true;
    }
    // Both or neither, published together.
    bool push2(const TraceEntry& a, const TraceEntry& b)
    {
        const uint32_t h = head_.load(std::memory_order_relaxed);
        if (!buf_ || h - tail_.load(std::memory_order_acquire) > N - 2) return false;
        buf_[h & (N - 1)] = a;
        buf_[(h + 1) & (N - 1)] = b;
        head_.store(h + 2, std::memory_order_release);
        return true;
    }
    bool pop(TraceEntry& e)
    {
        const uint32_t t = tail_.load(std::memory_order_relaxed);
        if (head_.load(std::memory_order_acquire) == t) return false;
        e = buf_[t & (N - 1)];
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }
    uint32_t size() const { return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire); }

private:
    TraceEntry* buf_ = nullptr;     // N entries
    std::atomic<uint32_t> head_{0}, tail_{0};   // free-running
};

template<uint32_t N>
class VideoTraceT {
public:
    static constexpr uint32_t kSize = N;

    VideoTraceT() { forget(); }

    // kSize entries; before the producer runs.
    void attach(TraceEntry* storage) { ring_.attach(storage); }

    // Producer. After a reset: the next write to each address and the next snapshot
    // are logged whatever their value.
    void forget()
    {
        for (auto& v : last_) v = 0xFFFF;
        havePrev_ = false;
    }

    // A register write ($FF90-$FF9F, $FFB0-$FFBF, $FF22, $FF23): logged if v differs
    // from the last value written to addr.
    void write(uint32_t frame, uint16_t line, uint16_t pc, uint16_t addr, uint8_t v)
    {
        bump(writes_);
        uint16_t& last = last_[addr & 0xFF];
        if (last == v) {
            bump(suppressed_);
            return;
        }
        last = v;
        push(frame, line, pc, addr, v);
    }

    // A SAM strobe ($FFC0-$FFDF): logged if it changes the SAM bit it addresses
    // (`changes`, which the caller reads from the SAM before the write).
    void samWrite(uint32_t frame, uint16_t line, uint16_t pc, uint16_t addr, uint8_t v, bool changes)
    {
        bump(writes_);
        if (!changes) {
            bump(suppressed_);
            return;
        }
        push(frame, line, pc, addr, v);
    }

    // Once per frame, with the state it starts with: pushed only when it differs from
    // the last snapshot pushed. A dropped one is tried again next frame.
    void frame(uint32_t frame, const FrameSnap& s)
    {
        if (havePrev_ && s == prev_) return;
        TraceEntry a, b;
        packFrame(frame, s, a, b);
        if (!ring_.push2(a, b)) {
            bump(dropped_, 2);
            return;
        }
        prev_ = s;
        havePrev_ = true;
    }

    // Consumer.
    bool pop(TraceEntry& e) { return ring_.pop(e); }
    uint32_t writes() const { return writes_.load(std::memory_order_relaxed); }
    uint32_t suppressed() const { return suppressed_.load(std::memory_order_relaxed); }
    uint32_t dropped() const { return dropped_.load(std::memory_order_relaxed); }

private:
    // Only the producer writes the counters: no read-modify-write needed.
    static void bump(std::atomic<uint32_t>& c, uint32_t n = 1)
    {
        c.store(c.load(std::memory_order_relaxed) + n, std::memory_order_relaxed);
    }
    void push(uint32_t frame, uint16_t line, uint16_t pc, uint16_t addr, uint8_t v)
    {
        TraceEntry e{};
        e.kind = kTraceWrite;
        e.frame = frame;
        e.line = line;
        e.pc = pc;
        e.addr = addr;
        e.val = v;
        if (!ring_.push(e)) bump(dropped_);
    }

    TraceRing<N> ring_;
    uint16_t  last_[256];           // per $FFxx; 0xFFFF = nothing written since forget()
    FrameSnap prev_;
    bool      havePrev_ = false;
    std::atomic<uint32_t> writes_{0}, suppressed_{0}, dropped_{0};
};

using VideoTrace = VideoTraceT<2048>;

// Consumer side: one text line per write, one per snapshot (its FrameB), none for a
// FrameA, which it keeps until its FrameB. Returns the length written into buf, 0 for
// no line.
class TracePrinter {
public:
    int format(const TraceEntry& e, char* buf, size_t n)
    {
        switch (e.kind) {
        case kTraceWrite:
            return clamp(snprintf(buf, n, "T f=%u l=%u pc=%04X %04X<-%02X\n", unsigned(e.frame), unsigned(e.line),
                                  unsigned(e.pc), unsigned(e.addr), unsigned(e.val)), n);
        case kTraceFrameA:
            a_ = e;
            haveA_ = true;
            return 0;
        case kTraceFrameB: {
            if (!haveA_ || a_.frame != e.frame) return 0;
            haveA_ = false;
            const FrameSnap s = unpackFrame(a_, e);
            return clamp(snprintf(buf, n,
                                  "F f=%u coco=%u 98=%02X 99=%02X 9C=%02X 9D=%02X 9E=%02X 9F=%02X samV=%u samF=%02X"
                                  " pb=%02X base=%05X vbl=%d\n",
                                  unsigned(e.frame), unsigned(s.coco), unsigned(s.r98), unsigned(s.r99),
                                  unsigned(s.r9c), unsigned(s.r9d), unsigned(s.r9e), unsigned(s.r9f),
                                  unsigned(s.samV), unsigned(s.samF), unsigned(s.pb), unsigned(s.base), int(s.vbl)), n);
        }
        default:
            return 0;
        }
    }

private:
    static int clamp(int r, size_t n)
    {
        if (r < 0) return 0;
        return size_t(r) >= n ? int(n ? n - 1 : 0) : r;
    }
    TraceEntry a_{};
    bool haveA_ = false;
};

} // namespace emu
