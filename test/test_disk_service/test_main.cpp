// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_disk_service/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The parts of the disk service that need neither FreeRTOS nor a card. The rest is
//  checked on the board: docs/perf.md.
// ============================================================================
#include <unity.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "emu/jvc.h"
#include "emu/vhd.h"
#include "emu/wd1793.h"
#include "platform/sd_backend.h"
#include "platform/sector_cache.h"

using namespace emu;

// Counts what reaches the file, so a hit can be told from a read.
struct MemBackend : DiskBackend {
    std::vector<uint8_t> d;
    bool failRead = false, failWrite = false, partialWrite = false;
    int reads = 0, writes = 0;
    uint32_t size() const override { return uint32_t(d.size()); }
    bool readAt(uint32_t off, uint8_t* b, uint32_t n) override {
        reads++;
        if (failRead || uint64_t(off) + n > d.size()) return false;
        memcpy(b, &d[off], n);
        return true;
    }
    bool writeAt(uint32_t off, const uint8_t* b, uint32_t n) override {
        writes++;
        if (partialWrite) { memcpy(&d[off], b, n / 2); return false; }
        if (failWrite || uint64_t(off) + n > d.size()) return false;
        memcpy(&d[off], b, n);
        return true;
    }
    bool readOnly() const override { return false; }
};

static MemBackend mb, mb2;
static DiskImage img, img2;
static SectorCache cache;
static std::string tmpDir;

static uint32_t offsetOf(int t, int sec) { return (uint32_t(t) * 18 + (sec - 1)) * 256; }

static void fill(MemBackend& b, uint8_t base)
{
    b = MemBackend();
    b.d.resize(35 * 18 * 256);
    for (int t = 0; t < 35; t++)
        for (int s = 1; s <= 18; s++)
            memset(&b.d[offsetOf(t, s)], uint8_t(base + t * 18 + s), 256);
}

static SectorResult rd(DiskImage& im, uint8_t drive, uint8_t t, uint8_t s, uint8_t* buf)
{
    return serveSector(cache, im, DiskRequest{drive, t, 0, s, false, buf});
}

static SectorResult wr(DiskImage& im, uint8_t drive, uint8_t t, uint8_t s, uint8_t value)
{
    uint8_t buf[256];
    memset(buf, value, sizeof buf);
    return serveSector(cache, im, DiskRequest{drive, t, 0, s, true, buf});
}

static std::string tmpFile(const char* name) { return tmpDir + "/" + name; }

void setUp()
{
    fill(mb, 0);
    fill(mb2, 0x80);
    TEST_ASSERT_TRUE(img.mount(&mb));
    TEST_ASSERT_TRUE(img2.mount(&mb2));
    cache = SectorCache();
}
void tearDown() {}

// --- Cache ------------------------------------------------------------------

void test_second_read_is_a_hit()
{
    uint8_t a[256], b[256];
    TEST_ASSERT_TRUE(rd(img, 0, 5, 3, a) == SectorResult::Read);
    TEST_ASSERT_TRUE(rd(img, 0, 5, 3, b) == SectorResult::Hit);
    TEST_ASSERT_EQUAL(1, mb.reads);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&mb.d[offsetOf(5, 3)], b, 256);
}

void test_key_is_drive_track_side_sector()
{
    uint8_t buf[256];
    rd(img, 0, 5, 3, buf);
    TEST_ASSERT_TRUE(rd(img2, 1, 5, 3, buf) == SectorResult::Read);    // drive
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&mb2.d[offsetOf(5, 3)], buf, 256);
    TEST_ASSERT_TRUE(rd(img, 0, 6, 3, buf) == SectorResult::Read);     // track
    TEST_ASSERT_TRUE(rd(img, 0, 5, 4, buf) == SectorResult::Read);     // sector

    MemBackend two;
    two.d.resize(2 + 35 * 2 * 18 * 256, 0x11);
    two.d[0] = 18;
    two.d[1] = 2;
    memset(&two.d[2 + (5u * 2 + 1) * 18 * 256 + 2 * 256], 0x22, 256);
    DiskImage twoImg;
    TEST_ASSERT_TRUE(twoImg.mount(&two));
    SectorCache c;
    TEST_ASSERT_TRUE(serveSector(c, twoImg, DiskRequest{2, 5, 0, 3, false, buf}) == SectorResult::Read);   // side
    TEST_ASSERT_EQUAL_HEX8(0x11, buf[0]);
    TEST_ASSERT_TRUE(serveSector(c, twoImg, DiskRequest{2, 5, 1, 3, false, buf}) == SectorResult::Read);
    TEST_ASSERT_EQUAL_HEX8(0x22, buf[0]);
}

void test_write_goes_to_file_and_read_sees_it_without_the_file()
{
    TEST_ASSERT_TRUE(wr(img, 0, 2, 2, 0xA5) == SectorResult::Written);
    TEST_ASSERT_EQUAL_HEX8(0xA5, mb.d[offsetOf(2, 2)]);
    TEST_ASSERT_EQUAL_HEX8(0xA5, mb.d[offsetOf(2, 2) + 255]);
    uint8_t buf[256];
    TEST_ASSERT_TRUE(rd(img, 0, 2, 2, buf) == SectorResult::Hit);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&mb.d[offsetOf(2, 2)], buf, 256);
    TEST_ASSERT_EQUAL(0, mb.reads);
}

void test_write_replaces_a_cached_copy()
{
    uint8_t buf[256];
    rd(img, 0, 2, 2, buf);
    wr(img, 0, 2, 2, 0x5A);
    TEST_ASSERT_TRUE(rd(img, 0, 2, 2, buf) == SectorResult::Hit);
    TEST_ASSERT_EQUAL_HEX8(0x5A, buf[100]);
    TEST_ASSERT_EQUAL_HEX8(0x5A, mb.d[offsetOf(2, 2) + 100]);
}

void test_failed_write_leaves_nothing_cached_for_that_sector()
{
    uint8_t buf[256];
    rd(img, 0, 2, 2, buf);
    const uint8_t was = mb.d[offsetOf(2, 2)];
    mb.failWrite = true;
    TEST_ASSERT_TRUE(wr(img, 0, 2, 2, uint8_t(was + 1)) == SectorResult::Failed);
    mb.failWrite = false;
    TEST_ASSERT_TRUE(rd(img, 0, 2, 2, buf) == SectorResult::Read);
    TEST_ASSERT_EQUAL_HEX8(was, buf[0]);
}

// What the file holds after a half-done write, and not what was asked for or what was
// there, is what the next read must return.
void test_partial_write_then_read_returns_the_file()
{
    uint8_t buf[256];
    rd(img, 0, 2, 2, buf);
    mb.partialWrite = true;
    TEST_ASSERT_TRUE(wr(img, 0, 2, 2, 0xEE) == SectorResult::Failed);
    mb.partialWrite = false;
    TEST_ASSERT_TRUE(rd(img, 0, 2, 2, buf) == SectorResult::Read);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&mb.d[offsetOf(2, 2)], buf, 256);
    TEST_ASSERT_EQUAL_HEX8(0xEE, buf[0]);
    TEST_ASSERT_NOT_EQUAL(0xEE, buf[255]);
}

// A card error can surface on a later request than the write that it lost.
void test_any_failure_drops_the_whole_drive_only()
{
    uint8_t buf[256];
    rd(img, 0, 1, 1, buf);
    rd(img, 0, 1, 2, buf);
    rd(img2, 1, 1, 1, buf);
    mb.failWrite = true;
    wr(img, 0, 9, 9, 1);
    mb.failWrite = false;
    TEST_ASSERT_TRUE(rd(img, 0, 1, 1, buf) == SectorResult::Read);
    TEST_ASSERT_TRUE(rd(img, 0, 1, 2, buf) == SectorResult::Read);
    TEST_ASSERT_TRUE(rd(img2, 1, 1, 1, buf) == SectorResult::Hit);

    mb.failRead = true;
    TEST_ASSERT_TRUE(rd(img, 0, 3, 3, buf) == SectorResult::Failed);
    TEST_ASSERT_TRUE(rd(img, 0, 1, 1, buf) == SectorResult::Failed);   // not served from memory
    mb.failRead = false;
}

void test_failed_read_caches_nothing()
{
    uint8_t buf[256];
    mb.failRead = true;
    TEST_ASSERT_TRUE(rd(img, 0, 4, 4, buf) == SectorResult::Failed);
    mb.failRead = false;
    TEST_ASSERT_TRUE(rd(img, 0, 4, 4, buf) == SectorResult::Read);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&mb.d[offsetOf(4, 4)], buf, 256);
}

void test_oldest_used_is_evicted_at_nine()
{
    uint8_t buf[256];
    for (int s = 1; s <= SectorCache::kEntries; s++) rd(img, 0, 0, uint8_t(s), buf);
    TEST_ASSERT_EQUAL(SectorCache::kEntries, mb.reads);
    TEST_ASSERT_TRUE(rd(img, 0, 0, 1, buf) == SectorResult::Hit);      // now 2 is the oldest
    TEST_ASSERT_TRUE(rd(img, 0, 0, 9, buf) == SectorResult::Read);     // evicts 2
    TEST_ASSERT_TRUE(rd(img, 0, 0, 1, buf) == SectorResult::Hit);
    TEST_ASSERT_TRUE(rd(img, 0, 0, 3, buf) == SectorResult::Hit);
    TEST_ASSERT_TRUE(rd(img, 0, 0, 2, buf) == SectorResult::Read);
}

void test_written_sector_counts_as_used()
{
    uint8_t buf[256];
    for (int s = 1; s <= SectorCache::kEntries; s++) rd(img, 0, 0, uint8_t(s), buf);
    wr(img, 0, 0, 1, 0x77);                                             // now 2 is the oldest
    rd(img, 0, 0, 9, buf);
    TEST_ASSERT_TRUE(rd(img, 0, 0, 1, buf) == SectorResult::Hit);
    TEST_ASSERT_EQUAL_HEX8(0x77, buf[0]);
}

void test_invalidate_drive_forgets_it_and_entries_come_back()
{
    uint8_t buf[256];
    for (int s = 1; s <= SectorCache::kEntries; s++) rd(img, 0, 0, uint8_t(s), buf);
    cache.invalidateDrive(0);
    for (int s = 1; s <= SectorCache::kEntries; s++) TEST_ASSERT_TRUE(rd(img, 0, 0, uint8_t(s), buf) == SectorResult::Read);
    for (int s = 1; s <= SectorCache::kEntries; s++) TEST_ASSERT_TRUE(rd(img, 0, 0, uint8_t(s), buf) == SectorResult::Hit);
}

// A random run against the file: every read must equal it, whatever failed before.
void test_soak_cache_always_matches_file()
{
    srand(20);
    uint8_t buf[256];
    int fails = 0;
    for (int i = 0; i < 100000; i++) {
        const uint8_t t = uint8_t(rand() % 3), s = uint8_t(1 + rand() % 18);
        const int op = rand() % 100;
        if (op < 40) {
            if (rd(img, 0, t, s, buf) == SectorResult::Failed) TEST_FAIL();
            TEST_ASSERT_EQUAL_UINT8_ARRAY(&mb.d[offsetOf(t, s)], buf, 256);
        } else if (op < 80) {
            wr(img, 0, t, s, uint8_t(rand()));
        } else if (op < 90) {
            mb.failWrite = true;
            wr(img, 0, t, s, uint8_t(rand()));
            mb.failWrite = false;
            fails++;
        } else {
            mb.partialWrite = true;
            wr(img, 0, t, s, uint8_t(rand()));
            mb.partialWrite = false;
            fails++;
        }
    }
    TEST_ASSERT_TRUE(fails > 0);
}

// --- Backend on real files ---------------------------------------------------

static void writeFile(const std::string& path, const std::vector<uint8_t>& data)
{
    FILE* f = fopen(path.c_str(), "wb");
    TEST_ASSERT_NOT_NULL(f);
    if (!data.empty()) TEST_ASSERT_EQUAL(data.size(), fwrite(data.data(), 1, data.size(), f));
    fclose(f);
}

static std::vector<uint8_t> readFile(const std::string& path)
{
    std::vector<uint8_t> d;
    FILE* f = fopen(path.c_str(), "rb");
    TEST_ASSERT_NOT_NULL(f);
    int c;
    while ((c = fgetc(f)) != EOF) d.push_back(uint8_t(c));
    fclose(f);
    return d;
}

void test_backend_create_blank_extends_the_file()
{
    const std::string p = tmpFile("blank.dsk");
    writeFile(p, {});
    SdDiskBackend b;
    TEST_ASSERT_TRUE(b.open(p.c_str()));
    TEST_ASSERT_EQUAL_UINT32(0, b.size());
    TEST_ASSERT_TRUE(jvcCreateBlank(b, 35, 1));
    TEST_ASSERT_EQUAL_UINT32(35 * 18 * 256, b.size());
    b.close();
    const auto d = readFile(p);
    TEST_ASSERT_EQUAL(35 * 18 * 256, d.size());
    TEST_ASSERT_EQUAL_HEX8(0xFF, d[0]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, d.back());

    SdDiskBackend again;
    TEST_ASSERT_TRUE(again.open(p.c_str()));
    DiskImage im;
    TEST_ASSERT_TRUE(im.mount(&again));
    TEST_ASSERT_EQUAL(35, im.geo().tracks);
    TEST_ASSERT_FALSE(im.readOnly());
    im.unmount();
}

void test_backend_create_two_sided_keeps_the_header()
{
    const std::string p = tmpFile("two.dsk");
    writeFile(p, {});
    SdDiskBackend b;
    TEST_ASSERT_TRUE(b.open(p.c_str()));
    TEST_ASSERT_TRUE(jvcCreateBlank(b, 40, 2));
    DiskImage im;
    TEST_ASSERT_TRUE(im.mount(&b));
    TEST_ASSERT_EQUAL(2, im.geo().sides);
    TEST_ASSERT_EQUAL(2, im.geo().headerSize);
    im.unmount();
}

void test_backend_write_past_the_end_fills_the_gap_with_zeros()
{
    const std::string p = tmpFile("gap.dsk");
    writeFile(p, {1, 2, 3});
    SdDiskBackend b;
    TEST_ASSERT_TRUE(b.open(p.c_str()));
    const uint8_t v[2] = {9, 8};
    TEST_ASSERT_TRUE(b.writeAt(300, v, 2));
    TEST_ASSERT_EQUAL_UINT32(302, b.size());
    b.close();
    const auto d = readFile(p);
    TEST_ASSERT_EQUAL(302, d.size());
    TEST_ASSERT_EQUAL_HEX8(3, d[2]);
    for (int i = 3; i < 300; i++) TEST_ASSERT_EQUAL_HEX8(0, d[i]);
    TEST_ASSERT_EQUAL_HEX8(9, d[300]);
}

void test_backend_read_write_at_and_past_the_end()
{
    const std::string p = tmpFile("rw.dsk");
    writeFile(p, std::vector<uint8_t>(512, 0x33));
    SdDiskBackend b;
    TEST_ASSERT_TRUE(b.open(p.c_str()));
    uint8_t buf[256];
    TEST_ASSERT_TRUE(b.readAt(256, buf, 256));
    TEST_ASSERT_EQUAL_HEX8(0x33, buf[255]);
    TEST_ASSERT_FALSE(b.readAt(257, buf, 256));
    memset(buf, 0x44, sizeof buf);
    TEST_ASSERT_TRUE(b.writeAt(128, buf, 256));
    uint8_t back[256];
    TEST_ASSERT_TRUE(b.readAt(128, back, 256));     // before any flush
    TEST_ASSERT_EQUAL_HEX8(0x44, back[0]);
    TEST_ASSERT_TRUE(b.dirty());
    b.flush();
    TEST_ASSERT_FALSE(b.dirty());
    TEST_ASSERT_FALSE(b.flushFailed());
    TEST_ASSERT_EQUAL_HEX8(0x44, readFile(p)[128]);
}

void test_backend_directory_or_missing_will_not_open()
{
    SdDiskBackend b;
    TEST_ASSERT_FALSE(b.open(tmpDir.c_str()));
    if (access("/dev/null", R_OK) == 0) TEST_ASSERT_FALSE(b.open("/dev/null"));
    TEST_ASSERT_FALSE(b.open(tmpFile("missing.dsk").c_str()));
    uint8_t buf[4] = {};
    TEST_ASSERT_FALSE(b.readAt(0, buf, 4));
    TEST_ASSERT_FALSE(b.writeAt(0, buf, 4));
}

void test_backend_read_only_file_opens_and_refuses_writes()
{
    if (geteuid() == 0) TEST_IGNORE_MESSAGE("root ignores file modes");
    const std::string p = tmpFile("ro.dsk");
    writeFile(p, std::vector<uint8_t>(35 * 18 * 256, 0x55));
    chmod(p.c_str(), 0444);
    SdDiskBackend b;
    TEST_ASSERT_TRUE(b.open(p.c_str()));
    TEST_ASSERT_TRUE(b.readOnly());
    DiskImage im;
    TEST_ASSERT_TRUE(im.mount(&b));
    TEST_ASSERT_TRUE(im.readOnly());
    uint8_t buf[256];
    TEST_ASSERT_TRUE(im.readSector(0, 0, 1, buf));
    TEST_ASSERT_EQUAL_HEX8(0x55, buf[0]);
    memset(buf, 0, sizeof buf);
    TEST_ASSERT_FALSE(im.writeSector(0, 0, 1, buf));
    im.unmount();
    b.close();
    TEST_ASSERT_EQUAL_HEX8(0x55, readFile(p)[0]);
    chmod(p.c_str(), 0644);
}

// The closed descriptor stands in for a card that's gone: every call fails, the cache
// serves nothing stale, and a new open works.
void test_backend_failure_through_the_cache()
{
    const std::string p = tmpFile("gone.dsk");
    writeFile(p, std::vector<uint8_t>(35 * 18 * 256, 0x66));
    SdDiskBackend b;
    TEST_ASSERT_TRUE(b.open(p.c_str()));
    DiskImage im;
    TEST_ASSERT_TRUE(im.mount(&b));
    uint8_t buf[256];
    TEST_ASSERT_TRUE(serveSector(cache, im, DiskRequest{0, 0, 0, 1, false, buf}) == SectorResult::Read);

    struct stat want;
    TEST_ASSERT_EQUAL(0, stat(p.c_str(), &want));
    int fd = -1;
    for (int i = 3; i < 64 && fd < 0; i++) {
        struct stat st;
        if (fstat(i, &st) == 0 && st.st_ino == want.st_ino) fd = i;
    }
    TEST_ASSERT_TRUE(fd >= 0);
    close(fd);

    memset(buf, 0x77, sizeof buf);
    TEST_ASSERT_TRUE(serveSector(cache, im, DiskRequest{0, 0, 0, 1, true, buf}) == SectorResult::Failed);
    TEST_ASSERT_TRUE(serveSector(cache, im, DiskRequest{0, 0, 0, 1, false, buf}) == SectorResult::Failed);
    im.unmount();
    b.close();
    TEST_ASSERT_EQUAL_HEX8(0x66, readFile(p)[0]);
}

// --- Hard disks through the same cache ---------------------------------------

static SectorResult vrd(DiskBackend* f, uint8_t unit, uint32_t lrn, uint8_t* buf)
{
    return serveVhd(cache, f, VhdRequest{unit, kVhdRead, lrn, buf});
}

// A floppy's track, side and sector packed would be 0x000001 for track 0 sector 1, the
// same number as LRN 1: the drive ids keep them apart, and the 24 bits of an LRN all count.
void test_vhd_keys_never_meet_floppy_keys()
{
    MemBackend hd;
    hd.d.resize(0x10002 * 256);
    for (size_t i = 0; i < hd.d.size(); i += 256) hd.d[i] = uint8_t(0xC0 + (i >> 8));
    hd.d[0x10001 * 256] = 0x5C;
    uint8_t a[256], b[256];
    TEST_ASSERT_TRUE(rd(img, 0, 0, 1, a) == SectorResult::Read);
    TEST_ASSERT_TRUE(vrd(&hd, 0, 1, b) == SectorResult::Read);
    TEST_ASSERT_EQUAL_HEX8(0xC1, b[0]);
    TEST_ASSERT_TRUE(rd(img, 0, 0, 1, a) == SectorResult::Hit);
    TEST_ASSERT_EQUAL_HEX8(mb.d[offsetOf(0, 1)], a[0]);
    TEST_ASSERT_TRUE(vrd(&hd, 0, 1, b) == SectorResult::Hit);
    TEST_ASSERT_EQUAL_HEX8(0xC1, b[0]);
    TEST_ASSERT_TRUE(vrd(&hd, 0, 0x10001, b) == SectorResult::Read);   // high byte of the LRN
    TEST_ASSERT_EQUAL_HEX8(0x5C, b[0]);
    TEST_ASSERT_TRUE(vrd(&hd, 1, 1, b) == SectorResult::Read);         // the other unit
    TEST_ASSERT_TRUE(vrd(&hd, 0, 1, b) == SectorResult::Hit);
    TEST_ASSERT_EQUAL_HEX8(0xC1, b[0]);
}

void test_vhd_write_updates_the_cache_and_a_failure_drops_only_that_unit()
{
    MemBackend hd;
    hd.d.assign(16 * 256, 0x11);
    uint8_t buf[256];
    memset(buf, 0x22, sizeof buf);
    TEST_ASSERT_TRUE(serveVhd(cache, &hd, VhdRequest{0, kVhdWrite, 3, buf}) == SectorResult::Written);
    TEST_ASSERT_EQUAL_HEX8(0x22, hd.d[3 * 256]);
    const int reads = hd.reads;
    TEST_ASSERT_TRUE(vrd(&hd, 0, 3, buf) == SectorResult::Hit);
    TEST_ASSERT_EQUAL(reads, hd.reads);
    TEST_ASSERT_EQUAL_HEX8(0x22, buf[255]);
    rd(img, 0, 5, 3, buf);                                              // a floppy's sector
    hd.failWrite = true;
    TEST_ASSERT_TRUE(serveVhd(cache, &hd, VhdRequest{0, kVhdWrite, 3, buf}) == SectorResult::Failed);
    TEST_ASSERT_TRUE(vrd(&hd, 0, 3, buf) == SectorResult::Read);       // gone from the cache
    TEST_ASSERT_TRUE(rd(img, 0, 5, 3, buf) == SectorResult::Hit);      // the floppy's stayed
    TEST_ASSERT_TRUE(serveVhd(cache, nullptr, VhdRequest{1, kVhdRead, 0, buf}) == SectorResult::Failed);
}

// MAME coco_vhd_readwrite: a short last sector padded with zeros, nothing past the end.
void test_vhd_sector_reads_pad_and_writes_grow_a_real_file()
{
    const std::string p = tmpFile("hd.vhd");
    writeFile(p, std::vector<uint8_t>(256 + 40, 0x6A));
    SdDiskBackend b;
    TEST_ASSERT_TRUE(b.open(p.c_str()));
    uint8_t buf[256];
    TEST_ASSERT_TRUE(vhdReadSector(b, 1, buf));
    for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_HEX8(i < 40 ? 0x6A : 0, buf[i]);
    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_TRUE(vhdReadSector(b, 9, buf));
    for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_HEX8(0, buf[i]);
    memset(buf, 0x3C, sizeof buf);
    TEST_ASSERT_TRUE(vhdWriteSector(b, 3, buf));
    b.close();
    const std::vector<uint8_t> f = readFile(p);
    TEST_ASSERT_EQUAL(4 * 256, f.size());
    for (size_t i = 256 + 40; i < 3 * 256; i++) TEST_ASSERT_EQUAL_HEX8(0, f[i]);
    for (size_t i = 3 * 256; i < 4 * 256; i++) TEST_ASSERT_EQUAL_HEX8(0x3C, f[i]);
}

int main()
{
    char dir[] = "/tmp/t20XXXXXX";
    TEST_ASSERT_NOT_NULL(mkdtemp(dir));
    tmpDir = dir;
    UNITY_BEGIN();
    RUN_TEST(test_second_read_is_a_hit);
    RUN_TEST(test_key_is_drive_track_side_sector);
    RUN_TEST(test_write_goes_to_file_and_read_sees_it_without_the_file);
    RUN_TEST(test_write_replaces_a_cached_copy);
    RUN_TEST(test_failed_write_leaves_nothing_cached_for_that_sector);
    RUN_TEST(test_partial_write_then_read_returns_the_file);
    RUN_TEST(test_any_failure_drops_the_whole_drive_only);
    RUN_TEST(test_failed_read_caches_nothing);
    RUN_TEST(test_oldest_used_is_evicted_at_nine);
    RUN_TEST(test_written_sector_counts_as_used);
    RUN_TEST(test_invalidate_drive_forgets_it_and_entries_come_back);
    RUN_TEST(test_soak_cache_always_matches_file);
    RUN_TEST(test_backend_create_blank_extends_the_file);
    RUN_TEST(test_backend_create_two_sided_keeps_the_header);
    RUN_TEST(test_backend_write_past_the_end_fills_the_gap_with_zeros);
    RUN_TEST(test_backend_read_write_at_and_past_the_end);
    RUN_TEST(test_backend_directory_or_missing_will_not_open);
    RUN_TEST(test_backend_read_only_file_opens_and_refuses_writes);
    RUN_TEST(test_backend_failure_through_the_cache);
    RUN_TEST(test_vhd_keys_never_meet_floppy_keys);
    RUN_TEST(test_vhd_write_updates_the_cache_and_a_failure_drops_only_that_unit);
    RUN_TEST(test_vhd_sector_reads_pad_and_writes_grow_a_real_file);
    const int r = UNITY_END();
    const std::string rm = "rm -rf " + tmpDir;
    if (system(rm.c_str()) != 0) return 1;
    return r;
}
