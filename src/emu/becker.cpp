// license:BSD-3-Clause
// copyright-holders:Nathan Woods, reyco
// MAME bus/coco/coco_dwsock.cpp beckerport_device::read/write over two rings (becker.h), with
// the no-socket case as real hardware rather than MAME's $5A.
// Not EMU_HOT: flash, called only for $FF41/$FF42 with the port enabled.
#include "emu/becker.h"

namespace emu {

namespace {
// Advances an index to mark unless it is there or past it already.
uint32_t skipTo(uint32_t idx, uint32_t mark) { return int32_t(mark - idx) > 0 ? mark : idx; }
} // namespace

bool Becker::rxUsable()
{
    // A reset core 0 has not acted on yet: a byte of the old reply may still land.
    if (resetReq_.load(std::memory_order_acquire)) return false;
    const uint32_t st = state_.load(std::memory_order_acquire);
    if (st != seen_) {
        // A link down since the last look: what the old connection sent goes, up to the mark.
        const uint32_t t = rxTail_.load(std::memory_order_relaxed);
        const uint32_t to = skipTo(t, rxMark_.load(std::memory_order_relaxed));
        if (to != t) rxTail_.store(to, std::memory_order_release);
        seen_ = st;
    }
    return true;
}

// DWS_STATUS: 2 with a byte waiting, else 0, whether a server is connected or not (becker.h).
uint8_t Becker::readStatus()
{
    if (!rxUsable()) return 0;
    return rxHead_.load(std::memory_order_acquire) != rxTail_.load(std::memory_order_relaxed) ? 2 : 0;
}

// DWS_DATA: the next byte, or 0 (counted) with nothing waiting.
uint8_t Becker::readData()
{
    if (!rxUsable()) {
        bump(underruns_);
        return kEmpty;
    }
    const uint32_t t = rxTail_.load(std::memory_order_relaxed);   // after any flush
    if (rxHead_.load(std::memory_order_acquire) == t) {
        bump(underruns_);
        return kEmpty;
    }
    const uint8_t v = rx_[t & (kRxSize - 1)];
    rxTail_.store(t + 1, std::memory_order_release);
    bump(toCoco_);
    return v;
}

// DWS_DATA write: into the tx ring, server or not; a full ring drops it and counts.
void Becker::writeData(uint8_t v)
{
    const uint32_t h = txHead_.load(std::memory_order_relaxed);
    if (h - txTail_.load(std::memory_order_acquire) >= kTxSize) {
        bump(txDropped_);
        return;
    }
    tx_[h & (kTxSize - 1)] = v;
    txHead_.store(h + 1, std::memory_order_release);
    bump(fromCoco_);
}

void Becker::coreReset()
{
    rxTail_.store(rxHead_.load(std::memory_order_acquire), std::memory_order_release);
    txResetMark_.store(txHead_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    resetReq_.store(true, std::memory_order_release);
}

void Becker::clearReset()
{
    if (!resetReq_.load(std::memory_order_acquire)) return;
    const uint32_t t = txTail_.load(std::memory_order_relaxed);
    const uint32_t to = skipTo(t, txResetMark_.load(std::memory_order_relaxed));
    if (to != t) txTail_.store(to, std::memory_order_release);
    resetReq_.store(false, std::memory_order_release);
}

size_t Becker::txPop(uint8_t* buf, size_t max)
{
    const uint32_t t = txTail_.load(std::memory_order_relaxed);
    const uint32_t avail = txHead_.load(std::memory_order_acquire) - t;
    const size_t n = avail < max ? avail : max;
    for (size_t i = 0; i < n; i++) buf[i] = tx_[(t + i) & (kTxSize - 1)];
    txTail_.store(uint32_t(t + n), std::memory_order_release);
    return n;
}

size_t Becker::rxSpace() const
{
    return kRxSize - (rxHead_.load(std::memory_order_relaxed) - rxTail_.load(std::memory_order_acquire));
}

size_t Becker::rxPending() const
{
    return rxHead_.load(std::memory_order_relaxed) - rxTail_.load(std::memory_order_acquire);
}

size_t Becker::rxPush(const uint8_t* buf, size_t n)
{
    const uint32_t h = rxHead_.load(std::memory_order_relaxed);
    const size_t space = kRxSize - (h - rxTail_.load(std::memory_order_acquire));
    if (n > space) n = space;
    for (size_t i = 0; i < n; i++) rx_[(h + i) & (kRxSize - 1)] = buf[i];
    rxHead_.store(uint32_t(h + n), std::memory_order_release);
    return n;
}

void Becker::setLinkUp(bool up)
{
    const uint32_t st = state_.load(std::memory_order_relaxed);
    if (up) {
        state_.store(st | 1u, std::memory_order_release);
    } else {
        rxMark_.store(rxHead_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        state_.store((st & ~1u) + 2u, std::memory_order_release);   // down, and one more rx flush
    }
}

} // namespace emu
