// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/bitbanger.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The bitbanger serial port: PIA1 PA1 (TXD) out, PIA1 PB0 (RXD) in, after MAME
//  coco.cpp pia1_pa_w / pia1_pb_r, bus/rs232/printer.cpp and emu/diserial.cpp.
// ============================================================================

// The CoCo's serial port has no UART: software toggles TXD (PIA1 PA1) and polls RXD (PIA1 PB0)
// with timing loops. This side turns those levels into bytes and back, 8N1 (1 start bit, 8 data
// bits LSB first, 1 stop bit, no parity, as MAME's rs_printer defaults in coco3.cpp), at a baud
// the caller sets.
//
// Time is E-clock time in 16.16 fixed point, free-running and wrapping (only differences are
// used), so the CPU's speed doesn't matter, as on the real thing: Coco3 advances it by the CPU
// cycles it runs, one E clock each at the normal rate and half of one at the fast rate. A bit
// cell is 894886 / baud E clocks (600 baud: 1491.5). The longest frame, 10 cells at 300 baud,
// is under 2^31 in 16.16.
//
// TX: a decoder from the line's edges (txEdge), each stamped with its exact time. A falling edge
// while idle starts a frame; each bit is sampled mid-cell from the level the edges left there.
// The start bit is checked too: high at its middle is a glitch, and the decoder goes back to
// idle with nothing counted (MAME diserial doesn't check it; a real UART does, and BASIC's own
// setup of PIA1, DDR before data, makes one such glitch at power-on). A low stop bit is a
// framing error: the byte is dropped and counted. Samples that fall between edges are taken
// when the next edge comes or at txPoll(), which Coco3 calls at the end of a line while a frame
// is under way.
//
// RX: bytes from core 0 are framed into bit cells (rxStart/rxStep); Coco3 puts rxLevel() on
// PB0 and runs a line's CPU budget in pieces that end at each cell edge while a frame is in
// flight. When a frame ends, the next waiting byte starts at once: one stop bit between bytes,
// no more and no less.
//
// The rings: single producer, single consumer, free-running indices with acquire/release, as
// Becker's (becker.h).
//   tx  CoCo -> host   producer core 1, consumer core 0
//   rx  host -> CoCo   producer core 0, consumer core 1
// A full tx ring drops the byte and counts it as txDropped; a full rx ring drops what doesn't fit
// in rxPush and counts it as rxDropped. No flow control.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace emu {

// Off: today's machine, PB0 reads 0 and TXD goes nowhere. Printer: TXD decoded, RXD held at 0,
// "ready" (MAME radio_shack_serial_printer_device, m_initial_rx_state = 0), so BASIC's printer
// loop at $A2C3 never waits. Terminal: TXD decoded, RXD idles at 1 (mark) and carries the rx
// ring's bytes.
enum class SerialMode : uint8_t { Off, Printer, Terminal };

class Bitbanger {
public:
    static constexpr uint32_t kRingSize = 256;
    static constexpr uint32_t kEClockHz = 894886;       // 14.31818 MHz / 16
    static constexpr uint32_t kDefaultBaud = 600;
    static_assert((kRingSize & (kRingSize - 1)) == 0, "power of two");

    // --- set-up (core 1, or before the emulation task runs) -------------------------
    void setMode(SerialMode m) { mode_ = m; }
    SerialMode mode() const { return mode_; }
    // 300..19200 (clamped). Takes effect at the next frame either side starts.
    void setBaud(uint32_t baud);
    uint32_t baud() const { return baud_; }
    uint32_t cell() const { return cell_; }             // 16.16 E clocks
    // A CoCo reset: the decoder idles with TXD high, a byte half received is dropped, a byte
    // half sent stops (RXD back to idle). The rings are kept. txd: TXD's level now.
    void lineReset(bool txd = true);

    // --- TX, core 1 ------------------------------------------------------------------
    // TXD changed to level at time t (16.16 E clocks).
    void txEdge(uint32_t t, bool level);
    // Takes every sample due before now. Only does anything while txBusy(). now must be within
    // 2^31 (32768 E clocks) of the next sample: Coco3 polls every line.
    void txPoll(uint32_t now);
    bool txBusy() const { return txBit_ >= 0; }
    bool txLevel() const { return txLevel_; }

    // --- RX, core 1 ------------------------------------------------------------------
    // Starts the next waiting byte at time t, its start bit on the line. False with none.
    bool rxStart(uint32_t t);
    // Moves the frame to time now: every cell edge at or before now is passed (a finished frame
    // chains the next waiting byte). Returns rxBusy().
    bool rxStep(uint32_t now);
    bool rxBusy() const { return rxCells_ != 0; }
    bool rxLevel() const { return rxLevel_; }
    uint32_t rxEdgeAt() const { return rxEdge_; }       // the next cell edge, while rxBusy()
    bool rxWaiting() const { return rxHead_.load(std::memory_order_acquire) != rxTail_.load(std::memory_order_relaxed); }

    // --- core 0 ----------------------------------------------------------------------
    // The CoCo's bytes, at most max of them.
    size_t txPop(uint8_t* buf, size_t max);
    bool txPending() const { return txHead_.load(std::memory_order_acquire) != txTail_.load(std::memory_order_relaxed); }
    // Bytes for the CoCo: what fits goes in, the rest is dropped and counted. The count taken.
    size_t rxPush(const uint8_t* buf, size_t n);
    size_t rxSpace() const;

    // Counters, each written by one side (rxDropped by core 0, the rest by core 1), for any
    // core to read.
    uint32_t txBytes() const { return txBytes_.load(std::memory_order_relaxed); }
    uint32_t rxBytes() const { return rxBytes_.load(std::memory_order_relaxed); }
    uint32_t framingErrors() const { return framingErrors_.load(std::memory_order_relaxed); }
    uint32_t txDropped() const { return txDropped_.load(std::memory_order_relaxed); }  // tx ring full
    uint32_t rxDropped() const { return rxDropped_.load(std::memory_order_relaxed); }  // rx ring full (core 0)

private:
    static void bump(std::atomic<uint32_t>& c) { c.store(c.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed); }
    void txSample(bool bit);
    void txPush(uint8_t v);

    SerialMode mode_ = SerialMode::Off;
    uint32_t baud_ = kDefaultBaud;
    uint32_t cell_ = uint32_t((uint64_t(kEClockHz) << 16) / kDefaultBaud);

    // TX decoder (core 1)
    int8_t   txBit_ = -1;           // the next bit to sample, 0 start .. 9 stop; -1 idle
    bool     txLevel_ = true;       // TXD as the last edge left it
    uint16_t txData_ = 0;
    uint32_t txCell_ = 0;           // this frame's cell
    uint32_t txNext_ = 0;           // when the next sample is due

    // RX framer (core 1)
    uint8_t  rxCells_ = 0;          // cells of this frame still to end, 0 idle
    bool     rxLevel_ = true;
    uint16_t rxBits_ = 0;           // the cells after the current one, LSB next
    uint32_t rxCell_ = 0;
    uint32_t rxEdge_ = 0;           // when the current cell ends

    uint8_t tx_[kRingSize] = {};
    uint8_t rx_[kRingSize] = {};
    std::atomic<uint32_t> txHead_{0}, txTail_{0}, rxHead_{0}, rxTail_{0};
    std::atomic<uint32_t> txBytes_{0}, rxBytes_{0}, framingErrors_{0}, txDropped_{0}, rxDropped_{0};
};

} // namespace emu
