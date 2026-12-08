// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_audio/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: the audio ring and its feed (fill, start and underrun).
// ============================================================================
#include <unity.h>
#include <cstdint>
#include "emu/audio_feed.h"

using namespace emu;

static constexpr int kStart = 8, kHigh = 16;
using Ring = AudioRing<32>;
using Feed = AudioFeed<32>;

static uint16_t g_w[8];

void setUp() {}
void tearDown() {}

static void pushN(Ring& r, int n, uint8_t first = 1)
{
    for (int i = 0; i < n; i++) TEST_ASSERT_TRUE(r.push(uint8_t(first + i)));
}

// The sample in position i of what the DAC plays: 16-bit FIFO words go out in swapped
// pairs, and the DAC takes the high byte.
static uint8_t played(int i) { return uint8_t(g_w[i ^ 1] >> 8); }

void test_ring_counts_overflow()
{
    AudioRing<4> r;
    for (int i = 0; i < 4; i++) r.push(0);
    TEST_ASSERT_EQUAL_UINT32(0, r.overflows());
    TEST_ASSERT_FALSE(r.push(1));
    TEST_ASSERT_FALSE(r.push(1));
    TEST_ASSERT_EQUAL_UINT32(2, r.overflows());
    TEST_ASSERT_EQUAL_size_t(4, r.size());
}

// Sees the level once, which is what starts it the next time if it hasn't moved.
static void observe(Feed& f) { f.fill(g_w, 8, false); }

void test_holds_midpoint_until_start_fill()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, kStart - 1);
    observe(f);
    f.fill(g_w, 8, false);
    for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_UINT8(kAudioIdle, played(i));
    TEST_ASSERT_EQUAL_size_t(kStart - 1, r.size());     // nothing taken yet
    TEST_ASSERT_EQUAL_UINT32(0, f.underruns());         // not an underrun: never had any
    TEST_ASSERT_EQUAL_UINT32(0, f.heldSamples());
}

void test_waits_while_fill_is_still_rising()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, kStart);
    f.fill(g_w, 8, false);
    r.push(1);
    f.fill(g_w, 8, false);
    for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_UINT8(kAudioIdle, played(i));
    TEST_ASSERT_EQUAL_size_t(kStart + 1, r.size());
}

// Wherever the frames happened to leave it, it starts from the same level.
void test_starts_cut_to_start_fill_once_settled()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, kStart + 3, 10);
    observe(f);
    f.fill(g_w, 8, false);
    for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_UINT8(13 + i, played(i));
    TEST_ASSERT_EQUAL_size_t(0, r.size());
}

// A frame that takes all its time never lets the fill settle.
void test_starts_anyway_over_high_fill()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, kHigh);
    f.fill(g_w, 8, false);
    pushN(r, 1, 50);
    f.fill(g_w, 8, false);
    TEST_ASSERT_EQUAL_UINT8(2, played(0));              // the drop rule's one sample and no more
    TEST_ASSERT_EQUAL_size_t(kHigh + 1 - 9, r.size());
    TEST_ASSERT_EQUAL_UINT32(1, f.dropped());
}

void test_underrun_repeats_last_sample_and_counts_once()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, kStart, 10);
    observe(f);
    f.fill(g_w, 4, false);
    r.push(30);
    f.fill(g_w, 8, false);
    TEST_ASSERT_EQUAL_UINT8(14, played(0));
    TEST_ASSERT_EQUAL_UINT8(30, played(4));
    for (int i = 5; i < 8; i++) TEST_ASSERT_EQUAL_UINT8(30, played(i));
    TEST_ASSERT_EQUAL_UINT32(1, f.underruns());
    TEST_ASSERT_EQUAL_UINT32(3, f.heldSamples());
    f.fill(g_w, 8, false);
    for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_UINT8(30, played(i));
    TEST_ASSERT_EQUAL_UINT32(1, f.underruns());
    TEST_ASSERT_EQUAL_UINT32(11, f.heldSamples());
}

// A sawtooth starting from empty would otherwise run dry every frame, a click each time.
void test_after_underrun_waits_for_start_fill_again()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, kStart);
    observe(f);
    f.fill(g_w, 8, false);
    f.fill(g_w, 8, false);          // ran dry
    TEST_ASSERT_EQUAL_UINT32(1, f.underruns());
    const uint8_t last = played(7);
    pushN(r, kStart - 1, 100);
    f.fill(g_w, 8, false);
    f.fill(g_w, 8, false);
    for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_UINT8(last, played(i));
    TEST_ASSERT_EQUAL_size_t(kStart - 1, r.size());
    r.push(107);
    observe(f);
    f.fill(g_w, 8, false);
    for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_UINT8(100 + i, played(i));
}

void test_over_high_fill_drops_one_sample_per_call()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, kStart, 1);
    observe(f);
    f.fill(g_w, 2, false);
    pushN(r, kHigh + 1 - r.size(), 10);
    f.fill(g_w, 8, false);
    TEST_ASSERT_EQUAL_UINT32(1, f.dropped());
    TEST_ASSERT_EQUAL_UINT8(4, played(0));              // the oldest is the one lost
    TEST_ASSERT_EQUAL_size_t(kHigh + 1 - 9, r.size());
    pushN(r, kHigh - r.size());
    f.fill(g_w, 8, false);                              // exactly at the mark: left alone
    TEST_ASSERT_EQUAL_UINT32(1, f.dropped());
}

// The output doesn't move when the sound stops, so there is no thump, and the machine is
// paused then, so what is queued is old.
void test_mute_holds_the_last_output_and_discards_what_is_queued()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, kStart, 10);
    observe(f);
    f.fill(g_w, 4, false);
    const uint8_t last = played(3);
    TEST_ASSERT_EQUAL_UINT8(13, last);
    f.fill(g_w, 8, true);
    for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_UINT8(last, played(i));
    TEST_ASSERT_EQUAL_size_t(0, r.size());
}

void test_mute_holds_through_an_empty_ring_uncounted()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, kStart, 10);
    observe(f);
    f.fill(g_w, 8, false);
    const uint8_t last = played(7);
    for (int n = 0; n < 5; n++) f.fill(g_w, 8, true);
    for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_UINT8(last, played(i));
    TEST_ASSERT_EQUAL_UINT32(0, f.underruns());
    TEST_ASSERT_EQUAL_UINT32(0, f.heldSamples());
}

void test_unmute_holds_until_start_fill_then_plays()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, kStart, 10);
    observe(f);
    f.fill(g_w, 4, false);
    const uint8_t last = played(3);
    f.fill(g_w, 4, true);
    pushN(r, kStart - 1, 100);
    f.fill(g_w, 4, false);
    for (int i = 0; i < 4; i++) TEST_ASSERT_EQUAL_UINT8(last, played(i));
    r.push(99);
    observe(f);     // sees it
    f.fill(g_w, 2, false);
    TEST_ASSERT_TRUE(played(0) != last);
    TEST_ASSERT_EQUAL_UINT32(0, f.underruns());
}

void test_restart_discards_what_was_queued()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, 20);
    f.restart();
    TEST_ASSERT_EQUAL_size_t(0, r.size());
    pushN(r, kStart - 1);
    observe(f);
    f.fill(g_w, 8, false);
    TEST_ASSERT_EQUAL_size_t(kStart - 1, r.size());
}

// Output a hair slower than the producer: the fill climbs to the high mark and stays
// there, losing a sample at the rate of the mismatch and no faster.
void test_slow_consumer_settles_at_high_mark()
{
    Ring r;
    Feed f(r, kStart, kHigh);
    pushN(r, kStart);
    observe(f);
    uint8_t v = 0;
    for (int round = 0; round < 40; round++) {
        for (int i = 0; i < 9; i++) r.push(v++);
        f.fill(g_w, 8, false);
    }
    TEST_ASSERT_LESS_OR_EQUAL_size_t(kHigh + 9, r.size());
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(40, f.dropped());  // one extra sample per round came in
    TEST_ASSERT_EQUAL_UINT32(0, r.overflows());
    TEST_ASSERT_EQUAL_UINT32(0, f.underruns());
}

// A looping DMA, as on the board: while it fetches buffer f, out_link_dscr names f + 2,
// the one it has prefetched (Task 22c; the sign from the VGA chain, docs/perf.md). Each
// poll lands somewhere in a fetch. No buffer may be written while it is fetched, and each
// must be written once between two fetches of it. With 8 buffers a wrong sign shows.
static void runDma(int bufs, const int* pollsPerFetch, int fetches)
{
    int writes[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    int fetching = 0;
    int next = dmaFirstRefill(dmaFetching((fetching + 2) % bufs, bufs), bufs);
    for (int k = 0; k < fetches; k++) {
        fetching = k % bufs;
        if (k >= bufs) TEST_ASSERT_EQUAL_INT_MESSAGE(1, writes[fetching], "buffer not rewritten once between fetches");
        writes[fetching] = 0;
        const int dscr = (fetching + 2) % bufs;
        for (int p = 0; p < pollsPerFetch[k % 7]; p++) {
            next = dmaRefill(next, dscr, bufs, [&](int b) {
                TEST_ASSERT_NOT_EQUAL_INT_MESSAGE(fetching, b, "wrote the buffer being fetched");
                writes[b]++;
            });
        }
    }
}

void test_refill_never_writes_the_buffer_being_fetched()
{
    const int everyFetch[7] = {2, 2, 2, 2, 2, 2, 2};
    runDma(4, everyFetch, 200);
    runDma(8, everyFetch, 400);
}

void test_refill_catches_up_after_missed_fetches()
{
    // A stalled task: no poll at all in some fetches, never three in a row.
    const int stalled[7] = {1, 0, 0, 3, 1, 0, 2};
    runDma(4, stalled, 200);
    runDma(8, stalled, 400);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_ring_counts_overflow);
    RUN_TEST(test_holds_midpoint_until_start_fill);
    RUN_TEST(test_waits_while_fill_is_still_rising);
    RUN_TEST(test_starts_cut_to_start_fill_once_settled);
    RUN_TEST(test_starts_anyway_over_high_fill);
    RUN_TEST(test_underrun_repeats_last_sample_and_counts_once);
    RUN_TEST(test_after_underrun_waits_for_start_fill_again);
    RUN_TEST(test_over_high_fill_drops_one_sample_per_call);
    RUN_TEST(test_mute_holds_the_last_output_and_discards_what_is_queued);
    RUN_TEST(test_mute_holds_through_an_empty_ring_uncounted);
    RUN_TEST(test_unmute_holds_until_start_fill_then_plays);
    RUN_TEST(test_restart_discards_what_was_queued);
    RUN_TEST(test_slow_consumer_settles_at_high_mark);
    RUN_TEST(test_refill_never_writes_the_buffer_being_fetched);
    RUN_TEST(test_refill_catches_up_after_missed_fetches);
    return UNITY_END();
}
