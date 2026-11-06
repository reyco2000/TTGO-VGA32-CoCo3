// license:BSD-3-Clause
// copyright-holders:Nathan Woods, reyco
// MAME bus/coco/coco_dwsock.cpp beckerport_device::read/write over two rings (becker.h).
// Not EMU_HOT: flash, called only for $FF41/$FF42 with the port enabled.
#include "emu/becker.h"

namespace emu {

bool Becker::upAndFlushed()
{
    // A reset core 0 has not acted on yet is down already: the old session's bytes, still
    // coming in until core 0 closes it, are not read, and nothing is written into it.
    if (resetReq_.load(std::memory_order_acquire)) return false;
    const uint32_t st = state_.load(std::memory_order_acquire);
    if (!(st & 1u)) return false;
    if (st != seen_) {
        // A link down since the last look: what the old connection sent goes, up to the mark.
        const uint32_t mark = rxMark_.load(std::memory_order_relaxed);
        const uint32_t t = rxTail_.load(std::memory_order_relaxed);
        if (int32_t(mark - t) > 0) rxTail_.store(mark, std::memory_order_release);
        seen_ = st;
    }
    return true;
}

// DWS_STATUS. MAME reads the socket here when nothing is pending; core 0 does that for us.
uint8_t Becker::readStatus()
{
    if (!upAndFlushed()) return kNoSocket;
    return rxHead_.load(std::memory_order_acquire) != rxTail_.load(std::memory_order_relaxed) ? 2 : 0;
}

// DWS_DATA: MAME's underrun leaves data at its 0x5a.
uint8_t Becker::readData()
{
    if (!upAndFlushed()) return kNoSocket;
    const uint32_t t = rxTail_.load(std::memory_order_relaxed);
    if (rxHead_.load(std::memory_order_acquire) == t) {
        bump(underruns_);
        return kNoSocket;
    }
    const uint8_t v = rx_[t & (kRxSize - 1)];
    rxTail_.store(t + 1, std::memory_order_release);
    bump(toCoco_);
    return v;
}

// DWS_DATA write: no socket, dropped (MAME); a full ring, dropped and counted.
void Becker::writeData(uint8_t v)
{
    if (!upAndFlushed()) return;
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
    resetReq_.store(true, std::memory_order_release);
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
        // Anything a write slipped in as the link went down is stale.
        txTail_.store(txHead_.load(std::memory_order_acquire), std::memory_order_release);
        state_.store(st | 1u, std::memory_order_release);
    } else {
        rxMark_.store(rxHead_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        state_.store((st & ~1u) + 2u, std::memory_order_release);   // down, and one more flush
        txTail_.store(txHead_.load(std::memory_order_acquire), std::memory_order_release);
    }
}

} // namespace emu
