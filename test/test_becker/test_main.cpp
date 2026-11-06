// license:BSD-3-Clause
// copyright-holders:reyco
// The Becker port's registers (MAME's beckerport_device, coco_dwsock.cpp, but with the server
// absent as real hardware and TTGO-VGA32-COCO: nothing waiting, writes kept), and its two
// rings: order, wrap, full, flushes, and both sides on two threads.
#include <unity.h>
#include <atomic>
#include <cstring>
#include <memory>
#include <thread>
#include "emu/becker.h"

using namespace emu;

static std::unique_ptr<Becker> g_b;

void setUp() { g_b.reset(new Becker); }
void tearDown() { g_b.reset(); }

// No server yet: nothing waiting (status 0, data 0, not MAME's $5A), and what the CoCo
// writes waits in the ring and is there for the client once it connects.
void test_link_down_reads_empty_and_keeps_writes()
{
    Becker& b = *g_b;
    TEST_ASSERT_FALSE(b.linkUp());
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readData());
    TEST_ASSERT_EQUAL_UINT(1, b.underruns());
    const uint8_t req[] = {0xD2, 0x00, 0x00, 0x03, 0xAA};
    for (uint8_t v : req) b.writeData(v);
    TEST_ASSERT_TRUE(b.txPending());
    TEST_ASSERT_EQUAL_UINT(5, b.bytesFromCoco());
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());   // the CoCo waits...
    b.setLinkUp(true);                              // ...the server comes...
    uint8_t out[8];
    TEST_ASSERT_EQUAL_UINT(5, b.txPop(out, sizeof out));
    TEST_ASSERT_EQUAL_MEMORY(req, out, 5);
    const uint8_t reply[] = {0x42};
    b.rxPush(reply, 1);                             // ...and it carries on
    TEST_ASSERT_EQUAL_HEX8(0x02, b.readStatus());
    TEST_ASSERT_EQUAL_HEX8(0x42, b.readData());
}

// A drop keeps the request the CoCo waits on; a full ring still drops and counts.
void test_drop_keeps_queued_writes_and_full_still_drops()
{
    Becker& b = *g_b;
    b.setLinkUp(true);
    b.writeData(0x01);
    b.setLinkUp(false);
    b.writeData(0x02);
    b.setLinkUp(true);
    uint8_t out[Becker::kTxSize + 4];
    TEST_ASSERT_EQUAL_UINT(2, b.txPop(out, sizeof out));
    TEST_ASSERT_EQUAL_HEX8(0x01, out[0]);
    TEST_ASSERT_EQUAL_HEX8(0x02, out[1]);
    b.setLinkUp(false);
    for (uint32_t i = 0; i < Becker::kTxSize + 3; i++) b.writeData(uint8_t(i));
    TEST_ASSERT_EQUAL_UINT(3, b.txDropped());
    TEST_ASSERT_EQUAL_UINT(Becker::kTxSize, b.txPop(out, sizeof out));
}

// Status 2 with bytes pending else 0 (MAME); data pops in order; underrun gives 0, counted.
void test_status_and_data()
{
    Becker& b = *g_b;
    b.setLinkUp(true);
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readData());
    TEST_ASSERT_EQUAL_UINT(1, b.underruns());
    const uint8_t in[] = {0x00, 0xFF, 0x5A, 0x02};
    TEST_ASSERT_EQUAL_UINT(4, b.rxPush(in, 4));
    TEST_ASSERT_EQUAL_UINT(4, b.rxPending());
    for (uint8_t v : in) {
        TEST_ASSERT_EQUAL_HEX8(0x02, b.readStatus());
        TEST_ASSERT_EQUAL_HEX8(v, b.readData());
    }
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());
    TEST_ASSERT_EQUAL_UINT(4, b.bytesToCoco());
    TEST_ASSERT_EQUAL_UINT(0, b.rxPending());
}

void test_tx_order_and_full_drop()
{
    Becker& b = *g_b;
    b.setLinkUp(true);
    for (uint32_t i = 0; i < Becker::kTxSize; i++) b.writeData(uint8_t(i * 7));
    TEST_ASSERT_EQUAL_UINT(0, b.txDropped());
    b.writeData(0xEE);
    b.writeData(0xEF);
    TEST_ASSERT_EQUAL_UINT(2, b.txDropped());
    TEST_ASSERT_EQUAL_UINT(Becker::kTxSize, b.bytesFromCoco());
    TEST_ASSERT_TRUE(b.txPending());
    uint8_t out[Becker::kTxSize + 8];
    TEST_ASSERT_EQUAL_UINT(100, b.txPop(out, 100));
    TEST_ASSERT_EQUAL_UINT(Becker::kTxSize - 100, b.txPop(out + 100, sizeof out - 100));
    for (uint32_t i = 0; i < Becker::kTxSize; i++) TEST_ASSERT_EQUAL_HEX8(uint8_t(i * 7), out[i]);
    TEST_ASSERT_FALSE(b.txPending());
    TEST_ASSERT_EQUAL_UINT(0, b.txPop(out, sizeof out));
}

void test_rx_takes_only_what_fits()
{
    Becker& b = *g_b;
    b.setLinkUp(true);
    static uint8_t big[Becker::kRxSize + 100];
    for (size_t i = 0; i < sizeof big; i++) big[i] = uint8_t(i);
    TEST_ASSERT_EQUAL_UINT(Becker::kRxSize, b.rxPush(big, sizeof big));
    TEST_ASSERT_EQUAL_UINT(0, b.rxSpace());
    TEST_ASSERT_EQUAL_UINT(0, b.rxPush(big, 1));
    TEST_ASSERT_EQUAL_HEX8(0, b.readData());
    TEST_ASSERT_EQUAL_UINT(1, b.rxSpace());
}

// Many rounds of odd sizes, so the indices wrap both rings many times.
void test_rings_wrap_in_order()
{
    Becker& b = *g_b;
    b.setLinkUp(true);
    uint8_t buf[300], out[300];
    uint8_t rxNext = 0, rxWant = 0, txNext = 0, txWant = 0;
    for (int round = 0; round < 200; round++) {
        const size_t n = 1 + size_t(round * 37) % 299;
        for (size_t i = 0; i < n; i++) buf[i] = rxNext++;
        TEST_ASSERT_EQUAL_UINT(n, b.rxPush(buf, n));
        for (size_t i = 0; i < n; i++) TEST_ASSERT_EQUAL_HEX8(rxWant++, b.readData());
        for (size_t i = 0; i < n; i++) b.writeData(txNext++);
        size_t got = 0;
        while (got < n) got += b.txPop(out + got, n - got);
        for (size_t i = 0; i < n; i++) TEST_ASSERT_EQUAL_HEX8(txWant++, out[i]);
    }
    TEST_ASSERT_EQUAL_UINT(0, b.txDropped());
    TEST_ASSERT_EQUAL_UINT(0, b.underruns());
}

// Down: what the old connection sent is gone, even though core 1 only looks later; a new
// connection's bytes, pushed before core 1 looked, are kept. tx is kept.
void test_link_down_flushes_both_rings()
{
    Becker& b = *g_b;
    b.setLinkUp(true);
    const uint8_t old[] = {1, 2, 3, 4, 5};
    b.rxPush(old, 5);
    TEST_ASSERT_EQUAL_HEX8(1, b.readData());
    b.writeData(0x77);
    b.setLinkUp(false);
    TEST_ASSERT_TRUE(b.txPending());
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());   // the old reply's rest is gone
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readData());
    b.setLinkUp(true);
    uint8_t got;
    TEST_ASSERT_EQUAL_UINT(1, b.txPop(&got, 1));
    TEST_ASSERT_EQUAL_HEX8(0x77, got);
    const uint8_t fresh[] = {0x90, 0x91};
    b.rxPush(fresh, 2);
    TEST_ASSERT_EQUAL_HEX8(0x02, b.readStatus());
    TEST_ASSERT_EQUAL_HEX8(0x90, b.readData());
    TEST_ASSERT_EQUAL_HEX8(0x91, b.readData());
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());
    // Twice down before core 1 looks: the later mark counts.
    b.rxPush(old, 5);
    b.setLinkUp(false);
    b.setLinkUp(true);
    b.rxPush(old, 3);
    b.setLinkUp(false);
    b.setLinkUp(true);
    b.rxPush(fresh, 1);
    TEST_ASSERT_EQUAL_HEX8(0x90, b.readData());
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());
}

void test_core_reset_flags_and_drops_rx()
{
    Becker& b = *g_b;
    b.setLinkUp(true);
    TEST_ASSERT_FALSE(b.resetRequested());
    const uint8_t in[] = {1, 2, 3};
    b.rxPush(in, 3);
    b.coreReset();
    TEST_ASSERT_TRUE(b.resetRequested());
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());
    TEST_ASSERT_EQUAL_UINT(0, b.rxPending());
    b.clearReset();
    TEST_ASSERT_FALSE(b.resetRequested());
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());
}

// Review M1: between a CoCo reset and core 0 acting on it, the old session's bytes still
// landing are not read. The old request is dropped; what the CoCo writes after the reset is
// kept (fix round 3).
void test_reset_shows_nothing_until_core0_acts()
{
    Becker& b = *g_b;
    b.setLinkUp(true);
    const uint8_t old[] = {0x11, 0x22, 0x33};
    b.rxPush(old, 1);
    b.writeData(0xD2);                          // the old request, not yet taken by core 0
    b.coreReset();
    b.rxPush(old + 1, 2);                       // still coming in on the old socket
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readData());
    b.writeData(0x44);                          // the new session's first byte
    // Core 0's resync: down (rx flush), drain, clearReset (the old request goes), up.
    b.setLinkUp(false);
    b.clearReset();
    b.setLinkUp(true);
    uint8_t got[4];
    TEST_ASSERT_EQUAL_UINT(1, b.txPop(got, sizeof got));
    TEST_ASSERT_EQUAL_HEX8(0x44, got[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());
    const uint8_t fresh[] = {0x90};
    b.rxPush(fresh, 1);
    TEST_ASSERT_EQUAL_HEX8(0x02, b.readStatus());
    TEST_ASSERT_EQUAL_HEX8(0x90, b.readData());
    TEST_ASSERT_EQUAL_HEX8(0x00, b.readStatus());
}

// Core 0 and core 1 as two threads: every byte arrives, once and in order, both ways.
void test_spsc_two_threads()
{
    Becker& b = *g_b;
    b.setLinkUp(true);
    constexpr uint32_t kBytes = 400000;
    std::atomic<bool> fail{false};
    std::thread core0([&] {
        uint8_t buf[257], out[512];
        uint32_t sent = 0, want = 0;
        while ((sent < kBytes || want < kBytes) && !fail.load()) {
            if (sent < kBytes) {
                size_t n = 1 + sent % 257;
                if (n > kBytes - sent) n = kBytes - sent;
                for (size_t i = 0; i < n; i++) buf[i] = uint8_t((sent + i) * 13);
                sent += uint32_t(b.rxPush(buf, n));
            }
            const size_t got = b.txPop(out, sizeof out);
            for (size_t i = 0; i < got; i++, want++)
                if (out[i] != uint8_t(want * 5)) fail = true;
        }
    });
    uint32_t read = 0, wrote = 0;
    while ((read < kBytes || wrote < kBytes) && !fail.load()) {
        if (read < kBytes && b.readStatus() == 2) {
            if (b.readData() != uint8_t(read * 13)) fail = true;
            read++;
        }
        if (wrote < kBytes) {
            const uint32_t before = b.txDropped();
            b.writeData(uint8_t(wrote * 5));
            if (b.txDropped() == before) wrote++;
        }
    }
    core0.join();
    TEST_ASSERT_FALSE(fail.load());
    TEST_ASSERT_EQUAL_UINT(kBytes, b.bytesToCoco());
    TEST_ASSERT_EQUAL_UINT(0, b.underruns());
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_link_down_reads_empty_and_keeps_writes);
    RUN_TEST(test_drop_keeps_queued_writes_and_full_still_drops);
    RUN_TEST(test_status_and_data);
    RUN_TEST(test_tx_order_and_full_drop);
    RUN_TEST(test_rx_takes_only_what_fits);
    RUN_TEST(test_rings_wrap_in_order);
    RUN_TEST(test_link_down_flushes_both_rings);
    RUN_TEST(test_core_reset_flags_and_drops_rx);
    RUN_TEST(test_reset_shows_nothing_until_core0_acts);
    RUN_TEST(test_spsc_two_threads);
    return UNITY_END();
}
