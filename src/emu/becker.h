// license:BSD-3-Clause
// copyright-holders:Nathan Woods, reyco
// The Becker port, the emulator-only DriveWire byte pipe at $FF41/$FF42, after MAME
// bus/coco/coco_dwsock.cpp (beckerport_device: the register semantics) and coco.cpp
// ff40_read/ff40_write (the decode, in Coco3::readScs/writeScs).
//
//   $FF41 read   status: 2 when a byte from the server is waiting, else 0
//   $FF42 read   data: the next byte from the server
//   $FF42 write  data: a byte to the server ($FF41 writes are ignored)
//
// MAME with no socket: every read is $5A and writes are dropped. Here that is the link
// being down (no server connected), or a CoCo reset core 0 has not dealt with yet. A data read with nothing waiting is MAME's underrun:
// $5A too.
//
// The machine (core 1) and the DriveWire client (core 0, src/platform/dw_client.cpp) meet
// in two single-producer single-consumer rings, free-running indices with acquire/release:
//   rx  server -> CoCo   producer core 0, consumer core 1
//   tx  CoCo -> server   producer core 1, consumer core 0
// Nothing here waits. An index is only moved by its own side, so a flush of the other side's
// ring is a request: link down records rx's head in a mark and bumps a sequence in state_,
// and core 1 skips its tail to that mark at its next access with the link up. Bytes the
// server sends on a new connection, past the mark, are kept.
//
// The sizes: DriveWire is request/response, the CoCo asks and then waits, so neither ring
// holds more than one exchange. The longest reply is a 256-byte sector (OP_READEX) and the
// longest request OP_WRITE, 1 + 1 + 3 + 256 + 2 = 263 bytes. rx 2 KB is many replies of
// room and lets the client take a whole TCP segment at a time (it reads only what fits, so
// TCP flow control holds the rest); tx 512 B holds a whole OP_WRITE, which core 0 drains
// within ~1 ms. Both live in the machine (internal RAM on the board): 2.5 KB.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace emu {

class Becker {
public:
    static constexpr uint32_t kRxSize = 2048, kTxSize = 512;
    static constexpr uint8_t kNoSocket = 0x5A;      // MAME: what reads give with no socket / underrun
    static_assert((kRxSize & (kRxSize - 1)) == 0 && (kTxSize & (kTxSize - 1)) == 0, "powers of two");

    // --- core 1 (the machine) --------------------------------------------------------
    // Out of line, in flash: only $FF41/$FF42 accesses with the port enabled get here.
    uint8_t readStatus();
    uint8_t readData();
    void writeData(uint8_t v);
    // A CoCo reset (soft or hard): what the CoCo had not read is dropped, and core 0 is
    // asked to close the connection and reconnect (a reply still on its way belongs to the
    // old session) and to drop what the CoCo wrote before the reset. Until core 0 has
    // cleared the request the port reads as link down ($5A, writes dropped).
    void coreReset();

    // --- core 0 (the client) ---------------------------------------------------------
    // The CoCo's bytes, at most max of them.
    size_t txPop(uint8_t* buf, size_t max);
    bool txPending() const { return txHead_.load(std::memory_order_acquire) != txTail_.load(std::memory_order_relaxed); }
    // Bytes from the server, as many as fit (rxSpace); the count taken.
    size_t rxPush(const uint8_t* buf, size_t n);
    size_t rxSpace() const;
    size_t rxPending() const;   // what the CoCo has not read yet (a flush not yet done counts)
    // Down flushes both rings (rx through the mark, tx at once) and makes the port read as
    // MAME's no socket. Up starts from empty rings.
    void setLinkUp(bool up);
    bool linkUp() const { return state_.load(std::memory_order_acquire) & 1u; }
    // A coreReset since the last clearReset. The client then drops the connection (if any),
    // goes down, and calls clearReset before it is up again.
    bool resetRequested() const { return resetReq_.load(std::memory_order_acquire); }
    void clearReset() { resetReq_.store(false, std::memory_order_release); }

    // Counters, from core 1, for any core to read.
    uint32_t bytesToCoco() const { return toCoco_.load(std::memory_order_relaxed); }
    uint32_t bytesFromCoco() const { return fromCoco_.load(std::memory_order_relaxed); }
    uint32_t txDropped() const { return txDropped_.load(std::memory_order_relaxed); }  // tx full
    uint32_t underruns() const { return underruns_.load(std::memory_order_relaxed); }  // data read, nothing there

private:
    // Core 1: true with the link up, after any flush asked for since its last look.
    bool upAndFlushed();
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
    std::atomic<uint32_t> toCoco_{0}, fromCoco_{0}, txDropped_{0}, underruns_{0};
};

} // namespace emu
