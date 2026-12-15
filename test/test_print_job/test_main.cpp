// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_print_job/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Print to file (Task 71, print_logic.h): names, numbering, the job's states, the 5 s rule,
//  512-byte writes, the 999 limit, card errors and the ring.
// ============================================================================
#include <unity.h>
#include <strings.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "platform/print_logic.h"

using namespace printjob;

void setUp() {}
void tearDown() {}

namespace {

// A card in memory: the print folder's names, the files written, and failures to order.
struct Card {
    std::vector<std::string> names;             // the folder, in directory order
    size_t listed = SIZE_MAX;                   // how many of names a scan sees (a read error)
    std::vector<std::string> files;             // what each file opened holds, in open order
    std::vector<size_t> writes;                 // each write's length
    bool open = false;
    int opensOver = 0;
    size_t scanAt = 0;
    int scans = 0;
    bool failScan = false, failOpen = false, failWrite = false, failClose = false;
    std::vector<Event> events;

    Result run(Job& j, const Request& q)
    {
        switch (q.op) {
        case Op::Scan: {
            if (q.first) scanAt = 0;
            scans++;
            if (failScan) return Result::Failed;
            const size_t end = std::min(listed, names.size());
            for (int k = 0; k < kScanStep; k++) {
                if (scanAt >= end) return Result::Ok;
                j.used().markName(names[scanAt++].c_str());
            }
            return scanAt >= end ? Result::Ok : Result::More;
        }
        case Op::Open: {
            TEST_ASSERT_FALSE(open);
            char n[kNameSize];
            fileName(q.number, n, sizeof n);
            for (const std::string& s : names)
                if (strcasecmp(s.c_str(), n) == 0) {
                    opensOver++;
                    return Result::Exists;      // O_EXCL: never over a file there
                }
            if (failOpen) return Result::Failed;
            names.push_back(n);
            files.emplace_back();
            open = true;
            return Result::Ok;
        }
        case Op::Write:
            TEST_ASSERT_TRUE(open);
            TEST_ASSERT_TRUE(q.len > 0 && q.len <= kChunk);
            TEST_ASSERT_EQUAL_INT(j.number(), q.number);
            if (failWrite) return Result::Failed;
            files.back().append(reinterpret_cast<const char*>(q.data), q.len);
            writes.push_back(q.len);
            return Result::Ok;
        case Op::Close:
            TEST_ASSERT_TRUE(open);
            open = false;
            return failClose ? Result::Failed : Result::Ok;
        default:
            return Result::Ok;
        }
    }

    // What the board's tick does: every operation now runs to its end, until none is left.
    void pump(Job& j, uint32_t now)
    {
        for (int guard = 0; guard < 5000; guard++) {
            const Request q = j.next(now);
            if (q.op == Op::None) return;
            j.done(run(j, q));
            const Event e = j.takeEvent();
            if (e != Event::None) events.push_back(e);
        }
        TEST_FAIL_MESSAGE("the job never settled");
    }
};

struct Rig {
    uint8_t ring[4096];
    Job job;
    Card card;
    explicit Rig(size_t cap = sizeof ring) { job.attach(ring, cap); }
    void feed(const char* s, uint32_t now) { job.feed(reinterpret_cast<const uint8_t*>(s), strlen(s), now); }
    void feed(const std::string& s, uint32_t now)
    {
        job.feed(reinterpret_cast<const uint8_t*>(s.data()), s.size(), now);
    }
};

std::string bytes(size_t n, uint32_t seed = 1)
{
    std::string s(n, '\0');
    for (size_t i = 0; i < n; i++) {
        seed = seed * 1103515245u + 12345u;
        s[i] = char(seed >> 16);
    }
    return s;
}

} // namespace

void test_names()
{
    TEST_ASSERT_EQUAL_INT(1, fileNumber("PRINT001.TXT"));
    TEST_ASSERT_EQUAL_INT(42, fileNumber("print042.txt"));
    TEST_ASSERT_EQUAL_INT(999, fileNumber("Print999.Txt"));
    TEST_ASSERT_EQUAL_INT(0, fileNumber("PRINT000.TXT"));
    TEST_ASSERT_EQUAL_INT(0, fileNumber("PRINT1.TXT"));
    TEST_ASSERT_EQUAL_INT(0, fileNumber("PRINT0001.TXT"));
    TEST_ASSERT_EQUAL_INT(0, fileNumber("PRINT01A.TXT"));
    TEST_ASSERT_EQUAL_INT(0, fileNumber("PRINT001.BIN"));
    TEST_ASSERT_EQUAL_INT(0, fileNumber("PRONT001.TXT"));
    TEST_ASSERT_EQUAL_INT(0, fileNumber(""));
    TEST_ASSERT_EQUAL_INT(0, fileNumber(nullptr));
    char n[kNameSize];
    fileName(7, n, sizeof n);
    TEST_ASSERT_EQUAL_STRING("PRINT007.TXT", n);
    fileName(999, n, sizeof n);
    TEST_ASSERT_EQUAL_STRING("PRINT999.TXT", n);
}

void test_first_free_number()
{
    Used u;
    u.clear();
    TEST_ASSERT_EQUAL_INT(1, u.firstFree());
    u.markName("PRINT001.TXT");
    u.markName("print003.txt");
    u.markName("README.TXT");
    u.markName("PRINT000.TXT");
    TEST_ASSERT_EQUAL_INT(2, u.firstFree());
    u.mark(2);
    TEST_ASSERT_EQUAL_INT(4, u.firstFree());
    for (int n = 1; n <= kMaxFiles; n++) u.mark(n);
    TEST_ASSERT_EQUAL_INT(0, u.firstFree());
    u.mark(0);
    u.mark(1000);
    u.clear();
    TEST_ASSERT_EQUAL_INT(1, u.firstFree());
}

// LLIST's few bytes: the file opens at the first byte and is written and closed 5 s after the
// last, raw.
void test_a_short_job_closes_after_5_s()
{
    Rig r;
    r.feed("10 PRINT \"HI\"\r", 1000);
    TEST_ASSERT_TRUE(r.job.active());
    r.card.pump(r.job, 1000);
    TEST_ASSERT_TRUE(r.job.state() == State::Open);
    TEST_ASSERT_EQUAL_STRING("PRINT001.TXT", r.job.name());
    TEST_ASSERT_EQUAL_size_t(0, r.card.writes.size());          // under 512 B: kept for now
    r.feed("20 GOTO 10\r", 3000);
    r.card.pump(r.job, 7999);                                  // 4.999 s after the last byte
    TEST_ASSERT_EQUAL_size_t(0, r.card.writes.size());
    TEST_ASSERT_TRUE(r.card.open);
    r.card.pump(r.job, 8000);
    TEST_ASSERT_FALSE(r.card.open);
    TEST_ASSERT_TRUE(r.job.state() == State::Idle);
    TEST_ASSERT_FALSE(r.job.active());
    TEST_ASSERT_EQUAL_STRING("10 PRINT \"HI\"\r20 GOTO 10\r", r.card.files[0].c_str());
    TEST_ASSERT_EQUAL_UINT32(25, r.job.fileBytes());
    TEST_ASSERT_EQUAL_UINT32(0, r.job.drops());
    TEST_ASSERT_EQUAL_STRING("PRINT001.TXT", r.job.name());     // the last one, after the close
    TEST_ASSERT_EQUAL_INT(2, int(r.card.events.size()));
    TEST_ASSERT_TRUE(r.card.events[0] == Event::Opened);
    TEST_ASSERT_TRUE(r.card.events[1] == Event::Closed);
}

// Every byte value goes out as it came, in 512-byte writes while the job runs and the rest
// at its end.
void test_writes_are_512_byte_chunks_and_raw()
{
    Rig r;
    std::string all;
    for (int i = 0; i < 1300; i++) all += char(i & 0xFF);
    r.feed(all, 0);
    r.card.pump(r.job, 10);
    TEST_ASSERT_EQUAL_size_t(2, r.card.writes.size());
    TEST_ASSERT_EQUAL_size_t(512, r.card.writes[0]);
    TEST_ASSERT_EQUAL_size_t(512, r.card.writes[1]);
    TEST_ASSERT_EQUAL_size_t(276, r.job.pending());
    r.card.pump(r.job, 5000);
    TEST_ASSERT_EQUAL_size_t(3, r.card.writes.size());
    TEST_ASSERT_EQUAL_size_t(276, r.card.writes[2]);
    TEST_ASSERT_TRUE(all == r.card.files[0]);
    TEST_ASSERT_EQUAL_UINT32(1300, r.job.fileBytes());
}

// The next number is the first free one at the job's first byte, the folder read in steps;
// a second job takes the next.
void test_numbering_from_the_folder()
{
    Rig r;
    for (int i = 0; i < 150; i++) r.card.names.push_back("OTHER" + std::to_string(i) + ".BAS");
    r.card.names.push_back("PRINT001.TXT");
    r.card.names.push_back("print002.txt");
    r.card.names.push_back("PRINT004.TXT");
    r.feed("A", 0);
    r.card.pump(r.job, 0);
    TEST_ASSERT_EQUAL_INT(3, r.card.scans);                     // 153 entries, 64 a step
    TEST_ASSERT_EQUAL_STRING("PRINT003.TXT", r.job.name());
    r.card.pump(r.job, 5000);
    r.feed("B", 6000);
    r.card.pump(r.job, 6000);
    TEST_ASSERT_EQUAL_INT(6, r.card.scans);                     // scanned again, once a job
    TEST_ASSERT_EQUAL_STRING("PRINT005.TXT", r.job.name());
    r.card.pump(r.job, 11000);
    TEST_ASSERT_EQUAL_size_t(2, r.card.files.size());
    TEST_ASSERT_EQUAL_STRING("A", r.card.files[0].c_str());
    TEST_ASSERT_EQUAL_STRING("B", r.card.files[1].c_str());
}

// 999 files: nothing is written or overwritten; the job's bytes are dropped and counted; the
// next job tries again.
void test_999_files_drops_the_job()
{
    Rig r;
    char n[kNameSize];
    for (int i = 1; i <= kMaxFiles; i++) {
        fileName(i, n, sizeof n);
        r.card.names.push_back(n);
    }
    r.feed("HELLO\r", 0);
    r.card.pump(r.job, 0);
    TEST_ASSERT_TRUE(r.job.state() == State::Dropping);
    TEST_ASSERT_TRUE(r.job.full());
    TEST_ASSERT_TRUE(r.job.active());
    TEST_ASSERT_EQUAL_UINT32(6, r.job.drops());
    TEST_ASSERT_EQUAL_size_t(0, r.card.files.size());
    TEST_ASSERT_EQUAL_INT(1, int(r.card.events.size()));
    TEST_ASSERT_TRUE(r.card.events[0] == Event::Full);
    r.feed("MORE", 3000);
    r.card.pump(r.job, 7999);
    TEST_ASSERT_EQUAL_UINT32(10, r.job.drops());
    TEST_ASSERT_TRUE(r.job.active());
    r.card.pump(r.job, 8000);
    TEST_ASSERT_FALSE(r.job.active());
    TEST_ASSERT_TRUE(r.job.full());                             // still shown until a file opens
    // A file freed: the next job uses it, and full clears.
    r.card.names.erase(r.card.names.begin() + 499);             // PRINT500.TXT
    r.feed("X", 9000);
    r.card.pump(r.job, 9000);
    TEST_ASSERT_EQUAL_STRING("PRINT500.TXT", r.job.name());
    TEST_ASSERT_FALSE(r.job.full());
}

// No card (the scan fails), a file that won't open, a write or a close that fails: one event
// a job, the bytes dropped and counted, never a stall.
void test_card_errors()
{
    {
        Rig r;
        r.card.failScan = true;
        r.feed("ABC", 0);
        r.card.pump(r.job, 0);
        TEST_ASSERT_TRUE(r.job.state() == State::Dropping);
        TEST_ASSERT_TRUE(r.job.error());
        TEST_ASSERT_EQUAL_UINT32(3, r.job.drops());
        r.feed("DE", 100);
        r.card.pump(r.job, 100);
        TEST_ASSERT_EQUAL_UINT32(5, r.job.drops());
        TEST_ASSERT_EQUAL_INT(1, int(r.card.events.size()));
        TEST_ASSERT_TRUE(r.card.events[0] == Event::Failed);
        r.card.pump(r.job, 5100);
        TEST_ASSERT_FALSE(r.job.active());
        // The next job tries again, and one more line for it.
        r.feed("F", 6000);
        r.card.pump(r.job, 6000);
        TEST_ASSERT_EQUAL_INT(2, int(r.card.events.size()));
    }
    {
        Rig r;
        r.card.failOpen = true;
        r.feed("ABC", 0);
        r.card.pump(r.job, 0);
        TEST_ASSERT_TRUE(r.job.state() == State::Dropping);
        TEST_ASSERT_EQUAL_UINT32(3, r.job.drops());
    }
    {
        Rig r;
        r.feed(bytes(600), 0);
        r.card.failWrite = true;
        r.card.pump(r.job, 0);
        TEST_ASSERT_FALSE(r.card.open);                         // closed after the failed write
        TEST_ASSERT_TRUE(r.job.state() == State::Dropping);
        TEST_ASSERT_EQUAL_UINT32(600, r.job.drops());
        TEST_ASSERT_EQUAL_INT(2, int(r.card.events.size()));    // Opened, then Failed once
        TEST_ASSERT_TRUE(r.card.events[1] == Event::Failed);
        r.feed("more", 10);
        r.card.pump(r.job, 10);
        TEST_ASSERT_EQUAL_UINT32(604, r.job.drops());
        r.card.pump(r.job, 5010);
        TEST_ASSERT_FALSE(r.job.active());
    }
    {
        Rig r;
        r.card.failClose = true;
        r.feed("ABC", 0);
        r.card.pump(r.job, 5000);
        TEST_ASSERT_FALSE(r.job.active());
        TEST_ASSERT_TRUE(r.job.error());
        TEST_ASSERT_TRUE(r.card.events.back() == Event::Failed);
    }
}

// Bytes beyond the ring are dropped and counted; no ring at all drops everything.
void test_ring_full_drops_and_counts()
{
    Rig r(1024);
    r.feed(bytes(1500), 0);
    TEST_ASSERT_EQUAL_UINT32(476, r.job.drops());
    TEST_ASSERT_EQUAL_size_t(1024, r.job.pending());
    r.card.pump(r.job, 5000);
    TEST_ASSERT_TRUE(bytes(1500).substr(0, 1024) == r.card.files[0]);

    Job none;
    none.attach(nullptr, 4096);
    const uint8_t b[3] = {1, 2, 3};
    none.feed(b, 3, 0);
    TEST_ASSERT_EQUAL_UINT32(3, none.drops());
    TEST_ASSERT_TRUE(none.next(0).op == Op::None);
}

// One operation at a time: none handed out until the last is done; bytes fed meanwhile wait.
// A long stream through a small ring that wraps comes out whole.
void test_one_operation_at_a_time_and_the_ring_wraps()
{
    Rig r(1000);                                // not a multiple of 512: writes stop at the wrap
    r.feed("AB", 0);
    const Request q = r.job.next(0);
    TEST_ASSERT_TRUE(q.op == Op::Scan && q.first);
    TEST_ASSERT_TRUE(r.job.busy());
    TEST_ASSERT_TRUE(r.job.next(0).op == Op::None);
    r.feed("CD", 1);
    r.job.done(r.card.run(r.job, q));
    r.card.pump(r.job, 1);

    const std::string all = bytes(20000, 7);
    size_t at = 0;
    uint32_t t = 2;
    for (size_t step = 1; at < all.size(); step = step * 7 % 601 + 1, t++) {
        const size_t n = std::min(step, all.size() - at);
        r.feed(all.substr(at, n), t);
        at += n;
        r.card.pump(r.job, t);
    }
    r.card.pump(r.job, t + kIdleMs);
    TEST_ASSERT_EQUAL_UINT32(0, r.job.drops());
    TEST_ASSERT_TRUE("ABCD" + all == r.card.files[0]);
    for (size_t w : r.card.writes) TEST_ASSERT_TRUE(w <= kChunk);
}

// end(): the output went elsewhere: the job writes what it has and closes now; with nothing
// to write it stays idle.
void test_end_closes_at_once()
{
    Rig r;
    r.feed("PARTIAL", 0);
    r.card.pump(r.job, 0);
    TEST_ASSERT_TRUE(r.card.open);
    r.job.end();
    r.card.pump(r.job, 1);
    TEST_ASSERT_FALSE(r.card.open);
    TEST_ASSERT_EQUAL_STRING("PARTIAL", r.card.files[0].c_str());
    TEST_ASSERT_FALSE(r.job.active());
    // Ended before the folder was read: still a file, still closed at once.
    r.feed("Q", 2);
    r.job.end();
    r.card.pump(r.job, 2);
    TEST_ASSERT_EQUAL_size_t(2, r.card.files.size());
    TEST_ASSERT_FALSE(r.card.open);
    // Then the next job keeps the 5 s rule again.
    r.feed("Z", 3);
    r.card.pump(r.job, 3);
    TEST_ASSERT_TRUE(r.card.open);
}

// A scan cut short (a read error looks like the list's end): the open finds the names it
// missed and takes the next free number each time, without a rescan; never over a file.
void test_open_collision_takes_the_next_number()
{
    Rig r;
    char n[kNameSize];
    for (int i = 1; i <= 5; i++) {
        fileName(i, n, sizeof n);
        r.card.names.push_back(n);
    }
    r.card.listed = 2;                          // the scan sees PRINT001 and PRINT002 only
    r.feed("JOB", 0);
    r.card.pump(r.job, 0);
    TEST_ASSERT_EQUAL_INT(1, r.card.scans);
    TEST_ASSERT_EQUAL_INT(3, r.card.opensOver);
    TEST_ASSERT_EQUAL_STRING("PRINT006.TXT", r.job.name());
    TEST_ASSERT_FALSE(r.job.error());
    r.card.pump(r.job, 5000);
    TEST_ASSERT_EQUAL_STRING("JOB", r.card.files[0].c_str());
    TEST_ASSERT_EQUAL_UINT32(0, r.job.drops());
    // Every name there but missed by the scan: the tries end in Full, not a loop.
    Rig f;
    for (int i = 1; i <= kMaxFiles; i++) {
        fileName(i, n, sizeof n);
        f.card.names.push_back(n);
    }
    f.card.listed = 0;
    f.feed("X", 0);
    f.card.pump(f.job, 0);
    TEST_ASSERT_EQUAL_INT(kMaxFiles, f.card.opensOver);
    TEST_ASSERT_TRUE(f.job.full());
    TEST_ASSERT_EQUAL_UINT32(1, f.job.drops());
}

// full clears as soon as a later job finds a free number, and on clearFlags (a settings
// change); error too.
void test_full_and_error_clear()
{
    Rig r;
    char n[kNameSize];
    for (int i = 1; i <= kMaxFiles; i++) {
        fileName(i, n, sizeof n);
        r.card.names.push_back(n);
    }
    r.feed("A", 0);
    r.card.pump(r.job, 0);
    TEST_ASSERT_TRUE(r.job.full());
    r.job.clearFlags();
    TEST_ASSERT_FALSE(r.job.full());
    r.card.pump(r.job, 5000);
    r.feed("B", 6000);
    r.card.pump(r.job, 6000);
    TEST_ASSERT_TRUE(r.job.full());
    r.card.pump(r.job, 11000);
    r.card.names.pop_back();                    // PRINT999 freed
    r.card.failOpen = true;                     // found a number, then the open fails
    r.feed("C", 12000);
    r.card.pump(r.job, 12000);
    TEST_ASSERT_FALSE(r.job.full());
    TEST_ASSERT_TRUE(r.job.error());
    r.job.clearFlags();
    TEST_ASSERT_FALSE(r.job.error());
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_names);
    RUN_TEST(test_first_free_number);
    RUN_TEST(test_a_short_job_closes_after_5_s);
    RUN_TEST(test_writes_are_512_byte_chunks_and_raw);
    RUN_TEST(test_numbering_from_the_folder);
    RUN_TEST(test_999_files_drops_the_job);
    RUN_TEST(test_card_errors);
    RUN_TEST(test_ring_full_drops_and_counts);
    RUN_TEST(test_one_operation_at_a_time_and_the_ring_wraps);
    RUN_TEST(test_end_closes_at_once);
    RUN_TEST(test_open_collision_takes_the_next_number);
    RUN_TEST(test_full_and_error_clear);
    return UNITY_END();
}
