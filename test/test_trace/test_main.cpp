// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_trace/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The GIME_TRACE ring and its rules (emu/video_trace.h). The flag is defined for this
//  test only; the header itself doesn't depend on it, and src/emu is built without it.
// ============================================================================
#define GIME_TRACE 1
#include <unity.h>
#include <cstring>
#include "emu/video_trace.h"

using namespace emu;

static TraceEntry g_store[16];

void setUp() {}
void tearDown() {}

static void test_ring_order()
{
    TraceRing<8> r;
    r.attach(g_store);
    for (uint16_t i = 0; i < 5; i++) {
        TraceEntry e{};
        e.addr = uint16_t(0xFF90 + i);
        TEST_ASSERT_TRUE(r.push(e));
    }
    TEST_ASSERT_EQUAL_UINT32(5, r.size());
    TraceEntry e;
    for (uint16_t i = 0; i < 5; i++) {
        TEST_ASSERT_TRUE(r.pop(e));
        TEST_ASSERT_EQUAL_HEX16(0xFF90 + i, e.addr);
    }
    TEST_ASSERT_FALSE(r.pop(e));
}

static void test_ring_wraps()
{
    TraceRing<4> r;
    r.attach(g_store);
    TraceEntry e{};
    for (uint32_t i = 0; i < 20; i++) {
        e.frame = i;
        TEST_ASSERT_TRUE(r.push(e));
        TraceEntry o;
        TEST_ASSERT_TRUE(r.pop(o));
        TEST_ASSERT_EQUAL_UINT32(i, o.frame);
    }
}

static void test_full_ring_drops_and_counts()
{
    VideoTraceT<4> t;
    t.attach(g_store);
    for (uint8_t i = 0; i < 6; i++) t.write(1, 10, 0xE000, 0xFF98, i);   // all different values
    TEST_ASSERT_EQUAL_UINT32(6, t.writes());
    TEST_ASSERT_EQUAL_UINT32(0, t.suppressed());
    TEST_ASSERT_EQUAL_UINT32(2, t.dropped());
    TraceEntry e;
    for (uint8_t i = 0; i < 4; i++) {
        TEST_ASSERT_TRUE(t.pop(e));
        TEST_ASSERT_EQUAL_UINT8(kTraceWrite, e.kind);
        TEST_ASSERT_EQUAL_HEX8(i, e.val);   // the oldest kept, the newest dropped
    }
    TEST_ASSERT_FALSE(t.pop(e));
}

static void test_unchanged_value_suppressed()
{
    VideoTraceT<16> t;
    t.attach(g_store);
    t.write(1, 0, 0x1000, 0xFF98, 0x80);
    t.write(1, 1, 0x1002, 0xFF98, 0x80);   // same value, same address: suppressed
    t.write(1, 2, 0x1004, 0xFF99, 0x80);   // same value, other address: logged
    t.write(1, 3, 0x1006, 0xFF98, 0x00);
    t.write(1, 4, 0x1008, 0xFF98, 0x00);
    TEST_ASSERT_EQUAL_UINT32(5, t.writes());
    TEST_ASSERT_EQUAL_UINT32(2, t.suppressed());
    TraceEntry e;
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_EQUAL_HEX16(0xFF98, e.addr);
    TEST_ASSERT_EQUAL_HEX16(0x1000, e.pc);
    TEST_ASSERT_EQUAL_UINT16(0, e.line);
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_EQUAL_HEX16(0xFF99, e.addr);
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_EQUAL_HEX16(0x1006, e.pc);
    TEST_ASSERT_EQUAL_HEX8(0x00, e.val);
    TEST_ASSERT_FALSE(t.pop(e));

    // After a reset the first write is logged whatever its value.
    t.forget();
    t.write(2, 0, 0x2000, 0xFF98, 0x00);
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_EQUAL_UINT32(2, e.frame);
}

static void test_sam_logged_on_change_only()
{
    VideoTraceT<16> t;
    t.attach(g_store);
    t.samWrite(1, 5, 0x3000, 0xFFC9, 0x00, true);
    t.samWrite(1, 6, 0x3003, 0xFFC9, 0x00, false);
    TEST_ASSERT_EQUAL_UINT32(2, t.writes());
    TEST_ASSERT_EQUAL_UINT32(1, t.suppressed());
    TraceEntry e;
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_EQUAL_HEX16(0xFFC9, e.addr);
    TEST_ASSERT_FALSE(t.pop(e));
}

static FrameSnap snap()
{
    FrameSnap s;
    s.coco = 1;
    s.r98 = 0x80;
    s.r99 = 0x7E;
    s.r9c = 0x0F;
    s.r9d = 0xE0;
    s.r9e = 0x3F;
    s.r9f = 0x81;
    s.samV = 6;
    s.samF = 0x7F;
    s.pb = 0xF8;
    s.vbl = 233;
    s.base = 0x1FFFF8;
    return s;
}

static void test_frame_pack_roundtrip()
{
    FrameSnap s = snap();
    TraceEntry a, b;
    packFrame(7, s, a, b);
    TEST_ASSERT_TRUE(unpackFrame(a, b) == s);
    s.vbl = -1;
    s.coco = 0;
    packFrame(7, s, a, b);
    TEST_ASSERT_TRUE(unpackFrame(a, b) == s);
}

static void test_frame_snapshot_only_on_change()
{
    VideoTraceT<16> t;
    t.attach(g_store);
    FrameSnap s = snap();
    t.frame(1, s);                  // first one always
    t.frame(2, s);                  // unchanged: nothing
    s.r99 = 0x5E;
    t.frame(3, s);
    t.frame(4, s);
    TraceEntry e;
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_EQUAL_UINT8(kTraceFrameA, e.kind);
    TEST_ASSERT_EQUAL_UINT32(1, e.frame);
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_EQUAL_UINT8(kTraceFrameB, e.kind);
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_EQUAL_UINT32(3, e.frame);
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_FALSE(t.pop(e));
}

static void test_frame_dropped_is_retried()
{
    VideoTraceT<4> t;
    t.attach(g_store);
    for (uint8_t i = 0; i < 3; i++) t.write(1, 0, 0, 0xFFB0, i);   // one slot left: no room for two
    t.frame(2, snap());
    TEST_ASSERT_EQUAL_UINT32(2, t.dropped());
    TraceEntry e;
    while (t.pop(e)) {}
    t.frame(3, snap());             // same state, but the last one never went out
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_EQUAL_UINT8(kTraceFrameA, e.kind);
    TEST_ASSERT_EQUAL_UINT32(3, e.frame);
}

static void test_printer_lines()
{
    VideoTraceT<16> t;
    t.attach(g_store);
    t.write(12345, 210, 0xE2F1, 0xFF98, 0x80);
    t.frame(12346, snap());
    TracePrinter p;
    char buf[160];
    TraceEntry e;
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_GREATER_THAN(0, p.format(e, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("T f=12345 l=210 pc=E2F1 FF98<-80\n", buf);
    TEST_ASSERT_TRUE(t.pop(e));
    TEST_ASSERT_EQUAL(0, p.format(e, buf, sizeof buf));   // FrameA: no line yet
    TEST_ASSERT_TRUE(t.pop(e));
    const int n = p.format(e, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("F f=12346 coco=1 98=80 99=7E 9C=0F 9D=E0 9E=3F 9F=81 samV=6 samF=7F pb=F8 base=1FFFF8 vbl=233\n",
                             buf);
    TEST_ASSERT_EQUAL(int(strlen(buf)), n);
}

static void test_unattached_drops()
{
    VideoTraceT<4> t;
    t.write(1, 0, 0, 0xFF98, 1);
    t.frame(1, FrameSnap{});
    TEST_ASSERT_EQUAL_UINT32(3, t.dropped());
    TraceEntry e;
    TEST_ASSERT_FALSE(t.pop(e));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_ring_order);
    RUN_TEST(test_ring_wraps);
    RUN_TEST(test_full_ring_drops_and_counts);
    RUN_TEST(test_unchanged_value_suppressed);
    RUN_TEST(test_sam_logged_on_change_only);
    RUN_TEST(test_frame_pack_roundtrip);
    RUN_TEST(test_frame_snapshot_only_on_change);
    RUN_TEST(test_frame_dropped_is_retried);
    RUN_TEST(test_printer_lines);
    RUN_TEST(test_unattached_drops);
    return UNITY_END();
}
