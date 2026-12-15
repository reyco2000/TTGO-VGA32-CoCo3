// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/bitbanger.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The bitbanger's TX decoder, RX framer and rings (bitbanger.h). All in flash, as Becker's:
//  they run only while a byte is moving, from the CPU's cycle note and the line loop; the
//  per-line and per-PA-write checks are inline in Coco3's IRAM code.
// ============================================================================
#include "emu/bitbanger.h"

namespace emu {

void Bitbanger::setBaud(uint32_t baud)
{
    if (baud < 300) baud = 300;
    if (baud > 19200) baud = 19200;
    baud_ = baud;
    cell_ = uint32_t((uint64_t(kEClockHz) << 16) / baud);
}

void Bitbanger::lineReset(bool txd)
{
    txBit_ = -1;
    txLevel_ = txd;
    rxCells_ = 0;
    rxLevel_ = true;
}

// --- TX -------------------------------------------------------------------------------

void Bitbanger::txEdge(uint32_t t, bool level)
{
    if (level == txLevel_) return;      // no change: two PA writes noted as one, say
    if (txBit_ >= 0) txPoll(t);         // the samples before this edge see the old level
    txLevel_ = level;
    if (txBit_ < 0 && !level) {         // a start bit
        txBit_ = 0;
        txData_ = 0;
        txCell_ = cell_;
        txNext_ = t + (cell_ >> 1);
    }
}

// A sample exactly at the edge takes the new level: only those strictly before now are taken.
void Bitbanger::txPoll(uint32_t now)
{
    while (txBit_ >= 0 && int32_t(now - txNext_) > 0) {
        txSample(txLevel_);
        txNext_ += txCell_;
    }
}

void Bitbanger::txSample(bool bit)
{
    const int k = txBit_;
    if (k == 0) {
        txBit_ = bit ? -1 : 1;          // high mid-start: a glitch, back to idle
        return;
    }
    if (k <= 8) {
        txData_ |= uint16_t(bit) << (k - 1);
        txBit_ = int8_t(k + 1);
        return;
    }
    txBit_ = -1;                        // the stop bit
    if (bit) txPush(uint8_t(txData_));
    else bump(framingErrors_);
}

void Bitbanger::txPush(uint8_t v)
{
    const uint32_t h = txHead_.load(std::memory_order_relaxed);
    if (h - txTail_.load(std::memory_order_acquire) >= kRingSize) {
        bump(txDropped_);
        return;
    }
    tx_[h & (kRingSize - 1)] = v;
    txHead_.store(h + 1, std::memory_order_release);
    bump(txBytes_);
}

// --- RX -------------------------------------------------------------------------------

bool Bitbanger::rxStart(uint32_t t)
{
    const uint32_t tl = rxTail_.load(std::memory_order_relaxed);
    if (rxHead_.load(std::memory_order_acquire) == tl) return false;
    const uint8_t v = rx_[tl & (kRingSize - 1)];
    rxTail_.store(tl + 1, std::memory_order_release);
    bump(rxBytes_);
    rxLevel_ = false;                   // the start bit
    rxBits_ = uint16_t(0x100 | v);      // then 8 data bits LSB first, then the stop bit
    rxCells_ = 10;
    rxCell_ = cell_;
    rxEdge_ = t + rxCell_;
    return true;
}

bool Bitbanger::rxStep(uint32_t now)
{
    while (rxCells_ && int32_t(now - rxEdge_) >= 0) {
        if (--rxCells_) {
            rxLevel_ = rxBits_ & 1;
            rxBits_ >>= 1;
            rxEdge_ += rxCell_;
        } else {
            rxLevel_ = true;            // the stop bit is over: idle, or the next byte at once
            rxStart(rxEdge_);
        }
    }
    return rxCells_ != 0;
}

// --- core 0 ---------------------------------------------------------------------------

size_t Bitbanger::txPop(uint8_t* buf, size_t max)
{
    const uint32_t t = txTail_.load(std::memory_order_relaxed);
    const uint32_t avail = txHead_.load(std::memory_order_acquire) - t;
    const size_t n = avail < max ? avail : max;
    for (size_t i = 0; i < n; i++) buf[i] = tx_[(t + i) & (kRingSize - 1)];
    txTail_.store(uint32_t(t + n), std::memory_order_release);
    return n;
}

size_t Bitbanger::rxSpace() const
{
    return kRingSize - (rxHead_.load(std::memory_order_relaxed) - rxTail_.load(std::memory_order_acquire));
}

size_t Bitbanger::rxPush(const uint8_t* buf, size_t n)
{
    const uint32_t h = rxHead_.load(std::memory_order_relaxed);
    const size_t space = kRingSize - (h - rxTail_.load(std::memory_order_acquire));
    const size_t take = n < space ? n : space;
    for (size_t i = 0; i < take; i++) rx_[(h + i) & (kRingSize - 1)] = buf[i];
    rxHead_.store(uint32_t(h + take), std::memory_order_release);
    if (take < n) rxDropped_.store(rxDropped_.load(std::memory_order_relaxed) + uint32_t(n - take), std::memory_order_relaxed);
    return take;
}

} // namespace emu
