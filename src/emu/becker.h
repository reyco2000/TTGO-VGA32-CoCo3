// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/becker.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The Becker port, the emulator-only DriveWire byte pipe at $FF41/$FF42.
// ============================================================================

// The Becker port, the emulator-only DriveWire byte pipe at $FF41/$FF42, after MAME
// bus/coco/coco_dwsock.cpp (beckerport_device: the register semantics) and coco.cpp
// ff40_read/ff40_write (the decode, in Coco3::readScs/writeScs).
//
//   $FF41 read   status: 2 when a byte from the server is waiting, else 0
//   $FF42 read   data: the next byte from the server
//   $FF42 write  data: a byte to the server ($FF41 writes are ignored)
//
// Unlike MAME with no socket ($5A from both registers, writes dropped), the port here is
// always there and only the server may be absent, so it behaves as real Becker hardware
// and TTGO-VGA32-COCO's port do: status is 2 when a byte is waiting and 0 otherwise, link up
// or down; a data read with nothing waiting gives 0 (counted as an underrun); writes go into
// the tx ring whether a server is connected or not (dropped and counted only when it is
// full) and are sent once it is. So with the server down the standard HDB-DOS waits in
// DWRead, as on the real thing, and carries on when the server comes; the timeout HDB-DOS
// gives its own I/O error after 2 s.
//
// The machine (core 1) and the DriveWire client (core 0, src/platform/dw_client.cpp) meet
// in two single-producer single-consumer rings, free-running indices with acquire/release:
//   rx  server -> CoCo   producer core 0, consumer core 1
//   tx  CoCo -> server   producer core 1, consumer core 0
// Nothing here waits. An index is only moved by its own side, so a flush of the other side's
// ring is a request: link down records rx's head in a mark and bumps a sequence in state_,
// and core 1 skips its tail to that mark at its next access. Bytes the server sends on a new
// connection, past the mark, are kept. A CoCo reset records tx's head in txResetMark_, and
// core 0 (clearReset) skips its tail to it: the old request goes, what the CoCo writes after
// the reset is kept.
//
// The sizes: DriveWire is request/response, the CoCo asks and then waits, so neither ring
// holds more than one exchange. The longest reply is a 256-byte sector (OP_READEX) and the
// longest request OP_WRITE, 1 + 1 + 3 + 256 + 2 = 263 bytes. rx 2 KB is many replies of
// room and lets the client take a whole TCP segment at a time (it reads only what fits, so
// TCP flow control holds the rest); tx 512 B holds a whole OP_WRITE, which core 0 drains
// within ~1 ms. Both live in the machine (internal RAM on the board): 2.5 KB.
//
// The byte trace (Task 45e, the debug API's /api/becker): with a ring set, each $FF42 write
// (Write), $FF42 read (Read, or ReadEmpty with nothing waiting: 0 returned) and each $FF41
// read whose value differs from the last one recorded (Status) goes into it, with *stamp as
// it is at the access. Core 0 sets and clears it; core 1 loads the pointer once per access
// and does nothing more when it is null. After clearing it, core 0 must wait for core 1 to
// pass a frame boundary before it frees the ring (a push may be under way): dw_client.cpp.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include "emu/trace_ring.h"

namespace emu {

class Becker {
public:
    static constexpr uint32_t kRxSize = 2048, kTxSize = 512;
    static constexpr uint8_t kEmpty = 0x00;         // a data read with nothing waiting
    static_assert((kRxSize & (kRxSize - 1)) == 0 && (kTxSize & (kTxSize - 1)) == 0, "powers of two");

    // --- core 1 (the machine) --------------------------------------------------------
    // Out of line, in flash: only $FF41/$FF42 accesses with the port enabled get here.
    uint8_t readStatus();
    uint8_t readData();
    void writeData(uint8_t v);
    // A CoCo reset (soft or hard): what the CoCo had not read is dropped, and core 0 is
    // asked to drop what the CoCo wrote before the reset and the rest of the old reply (it
    // keeps the connection: dw_client.cpp). Until core 0 has cleared the request, reads see
    // nothing waiting (status 0, data 0), so a straggling byte of the old reply is never
    // read; writes are kept, as the new session's.
    void coreReset();

    // --- core 0 (the client) ---------------------------------------------------------
    // The CoCo's bytes, at most max of them.
    size_t txPop(uint8_t* buf, size_t max);
    bool txPending() const { return txHead_.load(std::memory_order_acquire) != txTail_.load(std::memory_order_relaxed); }
    // Bytes from the server, as many as fit (rxSpace); the count taken.
    size_t rxPush(const uint8_t* buf, size_t n);
    size_t rxSpace() const;
    size_t rxPending() const;   // what the CoCo has not read yet (a flush not yet done counts)
    // Down flushes rx (through the mark: a half-delivered reply is useless) and keeps tx: what
    // the CoCo wrote is the request it waits on, sent when the link is up again.
    void setLinkUp(bool up);
    bool linkUp() const { return state_.load(std::memory_order_acquire) & 1u; }
    // A coreReset since the last clearReset. The client flushes rx (link down), drains the old
    // reply and calls clearReset, which drops the tx bytes from before the reset. True when
    // it consumed a reset (the caller then drops what it holds of the old request too).
    bool resetRequested() const { return resetReq_.load(std::memory_order_acquire); }
    // Its exchange is a read-modify-write (on the ESP32 an S32C1I loop), which is atomic only
    // in internal RAM, not in PSRAM: the Becker object (in g_machine) must stay in internal RAM.
    bool clearReset();

    // Counters, from core 1, for any core to read.
    uint32_t bytesToCoco() const { return toCoco_.load(std::memory_order_relaxed); }
    uint32_t bytesFromCoco() const { return fromCoco_.load(std::memory_order_relaxed); }
    uint32_t txDropped() const { return txDropped_.load(std::memory_order_relaxed); }  // tx full
    uint32_t underruns() const { return underruns_.load(std::memory_order_relaxed); }  // data read, nothing there

    // The trace, from core 0: t null turns it off. stamp is read at each event; it must
    // outlive the ring's use (the machine's traceStamp()).
    void setTrace(TraceRing<BeckerEvent>* t, const uint32_t* stamp);

private:
    // Core 1: false while a reset waits for core 0; else true, after any rx flush asked for
    // since its last look.
    bool rxUsable();
    static void bump(std::atomic<uint32_t>& c) { c.store(c.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed); }

    uint8_t rx_[kRxSize] = {};
    uint8_t tx_[kTxSize] = {};
    std::atomic<uint32_t> rxHead_{0}, rxTail_{0}, txHead_{0}, txTail_{0};
    // Bit 0: link up. Bits 1-31: link downs so far, each one a flush of rx up to rxMark_.
    // Written by core 0 only.
    std::atomic<uint32_t> state_{0};
    std::atomic<uint32_t> rxMark_{0};
    uint32_t seen_ = 0;                 // core 1: the state_ it last flushed for
    std::atomic<bool> resetReq_{false};
    std::atomic<uint32_t> txResetMark_{0};  // written by core 1 before resetReq_
    std::atomic<uint32_t> toCoco_{0}, fromCoco_{0}, txDropped_{0}, underruns_{0};

    void trace(TraceRing<BeckerEvent>* t, BeckerEv kind, uint8_t v);
    void traceStatus(TraceRing<BeckerEvent>* t, uint8_t v);
    std::atomic<TraceRing<BeckerEvent>*> trace_{nullptr};
    // Written by core 0 before trace_ (release). traceGen_ counts the setTrace calls that
    // turn it on, so a trace (a new ring, or the same one again) starts with a Status.
    const uint32_t* stamp_ = nullptr;
    std::atomic<uint32_t> traceGen_{0};
    uint32_t statusGen_ = 0;            // core 1: the traceGen_ of the last Status, and its value
    uint8_t lastStatus_ = 0;
};

} // namespace emu
