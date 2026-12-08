// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_vhd/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The virtual hard disk against MAME coco_vhd.cpp and coco.cpp ff60_read/ff60_write:
//  first the device on a flat 64K bus, then wired into the machine.
// ============================================================================
#include <unity.h>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "emu/coco3.h"
#include "emu/vhd.h"
#include "platform/sector_cache.h"

using namespace emu;

// An image file as SdDiskBackend behaves: a write past the end fills the gap with zeros.
struct GrowBackend : DiskBackend {
    std::vector<uint8_t> d;
    bool ro = false, failRead = false;
    int reads = 0;
    uint32_t size() const override { return uint32_t(d.size()); }
    bool readAt(uint32_t off, uint8_t* b, uint32_t n) override
    {
        reads++;
        if (failRead || uint64_t(off) + n > d.size()) return false;
        memcpy(b, &d[off], n);
        return true;
    }
    bool writeAt(uint32_t off, const uint8_t* b, uint32_t n) override
    {
        if (ro) return false;
        if (off + n > d.size()) d.resize(off + n, 0);
        memcpy(&d[off], b, n);
        return true;
    }
    bool readOnly() const override { return ro; }
};

// Answers after `delay` polls, through the real cache and sector code, as diskTask would.
struct FakePort : VhdPort {
    GrowBackend files[2];
    bool present[2] = {true, true};
    SectorCache cache;
    int delay = 0, left = 0, refuse = 0, submits = 0, flushes = 0;
    bool pending = false;
    VhdRequest last{};
    bool submit(const VhdRequest& r) override
    {
        TEST_ASSERT_FALSE_MESSAGE(pending, "submit with a request in flight");
        if (refuse > 0) {
            refuse--;
            return false;
        }
        last = r;
        submits++;
        pending = true;
        left = delay;
        return true;
    }
    bool poll(bool& ok) override
    {
        if (!pending) return false;
        if (left-- > 0) return false;
        pending = false;
        if (last.cmd == kVhdFlush) {
            flushes++;
            ok = true;
        } else {
            ok = serveVhd(cache, present[last.unit] ? &files[last.unit] : nullptr, last) != SectorResult::Failed;
        }
        return true;
    }
};

static FakePort g_port;
static uint8_t g_mem[0x10000];
static uint8_t busRead(void*, uint16_t a) { return g_mem[a]; }
static void busWrite(void*, uint16_t a, uint8_t v) { g_mem[a] = v; }

static std::vector<uint8_t> pattern(size_t n, uint8_t seed)
{
    std::vector<uint8_t> v(n);
    for (size_t i = 0; i < n; i++) v[i] = uint8_t(seed + i * 7 + (i >> 8));
    return v;
}

static void setLrn(Vhd& v, uint32_t lrn)
{
    v.write(0, uint8_t(lrn >> 16));
    v.write(1, uint8_t(lrn >> 8));
    v.write(2, uint8_t(lrn));
}
static void setBuffer(Vhd& v, uint16_t a)
{
    v.write(4, uint8_t(a >> 8));
    v.write(5, uint8_t(a));
}
static void runUntilIdle(Vhd& v)
{
    for (int i = 0; i < 1000 && v.busy(); i++) v.tick();
    TEST_ASSERT_FALSE(v.busy());
}

void setUp()
{
    g_port = FakePort();
    g_port.files[0].d = pattern(256 * 8, 0x10);
    g_port.files[1].d = pattern(256 * 8, 0x80);
    memset(g_mem, 0xEE, sizeof g_mem);
}
void tearDown() {}

// --- the device -------------------------------------------------------------

void test_nothing_mounted_says_02_and_other_registers_read_0()
{
    Vhd v(g_port);
    TEST_ASSERT_TRUE(v.selected());
    TEST_ASSERT_EQUAL_HEX8(kVhdNoImage, v.read(3));
    setLrn(v, 0x123456);
    setBuffer(v, 0x4000);
    for (uint8_t r : {0, 1, 2, 4, 5}) TEST_ASSERT_EQUAL_HEX8(0, v.read(r));
    v.write(3, kVhdRead);
    TEST_ASSERT_FALSE(v.busy());
    TEST_ASSERT_EQUAL(0, g_port.submits);
    TEST_ASSERT_EQUAL_HEX8(kVhdNoImage, v.read(3));
}

void test_mount_gives_ff_and_clears_lrn_and_buffer()
{
    Vhd v(g_port);
    setLrn(v, 0xABCDEF);
    setBuffer(v, 0x1234);
    v.setMounted(0, true);
    TEST_ASSERT_EQUAL_HEX8(kVhdPowerOn, v.read(3));
    TEST_ASSERT_EQUAL_HEX32(0, v.lrn(0));
    TEST_ASSERT_EQUAL_HEX16(0, v.bufferAddress(0));
    // Ejected: no register changes, the next command finds nothing.
    v.setMounted(0, false);
    TEST_ASSERT_EQUAL_HEX8(kVhdPowerOn, v.read(3));
    v.write(3, kVhdRead);
    TEST_ASSERT_EQUAL_HEX8(kVhdNoImage, v.read(3));
}

void test_lrn_and_buffer_bytes_as_mame()
{
    Vhd v(g_port);
    setLrn(v, 0x123456);
    TEST_ASSERT_EQUAL_HEX32(0x123456, v.lrn(0));
    v.write(1, 0xA5);                                   // only the middle byte
    TEST_ASSERT_EQUAL_HEX32(0x12A556, v.lrn(0));
    v.write(0, 0xFF);
    TEST_ASSERT_EQUAL_HEX32(0xFFA556, v.lrn(0));
    setBuffer(v, 0xBEEF);
    TEST_ASSERT_EQUAL_HEX16(0xBEEF, v.bufferAddress(0));
    v.write(5, 0x01);
    TEST_ASSERT_EQUAL_HEX16(0xBE01, v.bufferAddress(0));
}

void test_unknown_command_says_fe_without_io()
{
    Vhd v(g_port);
    v.setMounted(0, true);
    for (uint8_t c : {3, 0x80, 0xFF}) {
        v.write(3, c);
        TEST_ASSERT_FALSE(v.busy());
        TEST_ASSERT_EQUAL_HEX8(kVhdBadCommand, v.read(3));
    }
    TEST_ASSERT_EQUAL(0, g_port.submits);
}

void test_read_holds_until_the_answer_then_copies_and_says_00()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    g_port.delay = 3;
    setLrn(v, 5);
    setBuffer(v, 0x3000);
    v.write(3, kVhdRead);
    TEST_ASSERT_TRUE(v.busy());
    TEST_ASSERT_EQUAL(1, g_port.submits);
    TEST_ASSERT_EQUAL_HEX32(5, g_port.last.lrn);
    for (int i = 0; i < 3; i++) {
        v.tick();
        TEST_ASSERT_TRUE(v.busy());
        TEST_ASSERT_EQUAL_HEX8(0xEE, g_mem[0x3000]);
    }
    v.tick();
    TEST_ASSERT_FALSE(v.busy());
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.read(3));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[0].d[5 * 256], &g_mem[0x3000], 256);
    TEST_ASSERT_EQUAL_HEX8(0xEE, g_mem[0x3100]);
    TEST_ASSERT_EQUAL_HEX8(0xEE, g_mem[0x2FFF]);
}

void test_write_takes_memory_and_says_00()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    for (int i = 0; i < 256; i++) g_mem[0x5000 + i] = uint8_t(255 - i);
    setLrn(v, 2);
    setBuffer(v, 0x5000);
    v.write(3, kVhdWrite);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.read(3));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_mem[0x5000], &g_port.files[0].d[2 * 256], 256);
    TEST_ASSERT_EQUAL(256 * 8, g_port.files[0].d.size());
}

void test_read_past_the_end_gives_zeros_and_a_short_last_sector_is_padded()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    g_port.files[0].d = pattern(256 * 2 + 100, 0x33);
    setBuffer(v, 0x1000);
    setLrn(v, 2);
    v.write(3, kVhdRead);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.read(3));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[0].d[512], &g_mem[0x1000], 100);
    for (int i = 100; i < 256; i++) TEST_ASSERT_EQUAL_HEX8(0, g_mem[0x1000 + i]);

    memset(g_mem + 0x1000, 0xEE, 256);
    setLrn(v, 0x100000);
    v.write(3, kVhdRead);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.read(3));
    for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_HEX8(0, g_mem[0x1000 + i]);
    TEST_ASSERT_EQUAL(256 * 2 + 100, g_port.files[0].d.size());    // a read never grows it
}

void test_write_past_the_end_grows_the_image_with_zeros()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    g_port.files[0].d = pattern(256 + 10, 0x44);
    memset(g_mem + 0x2000, 0x99, 256);
    setBuffer(v, 0x2000);
    setLrn(v, 4);
    v.write(3, kVhdWrite);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.read(3));
    TEST_ASSERT_EQUAL(5 * 256, g_port.files[0].d.size());
    for (size_t i = 256 + 10; i < 4 * 256; i++) TEST_ASSERT_EQUAL_HEX8(0, g_port.files[0].d[i]);
    for (size_t i = 4 * 256; i < 5 * 256; i++) TEST_ASSERT_EQUAL_HEX8(0x99, g_port.files[0].d[i]);
    // and the partial sector before the gap read back through the cache, padded
    setLrn(v, 1);
    setBuffer(v, 0x6000);
    v.write(3, kVhdRead);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[0].d[256], &g_mem[0x6000], 256);
}

void test_read_only_image_refuses_writes_with_05_and_still_reads()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    g_port.files[0].ro = true;
    const std::vector<uint8_t> before = g_port.files[0].d;
    setBuffer(v, 0x2000);
    setLrn(v, 1);
    v.write(3, kVhdWrite);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL_HEX8(kVhdDenied, v.read(3));
    TEST_ASSERT_TRUE(before == g_port.files[0].d);
    v.write(3, kVhdRead);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.read(3));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&before[256], &g_mem[0x2000], 256);
}

void test_failed_read_says_05_and_copies_nothing()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    g_port.files[0].failRead = true;
    setBuffer(v, 0x2000);
    v.write(3, kVhdRead);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL_HEX8(kVhdDenied, v.read(3));
    TEST_ASSERT_EQUAL_HEX8(0xEE, g_mem[0x2000]);
}

void test_flush_goes_to_the_port_and_says_00()
{
    Vhd v(g_port);
    v.setMounted(0, true);
    v.write(3, kVhdFlush);
    TEST_ASSERT_TRUE(v.busy());
    runUntilIdle(v);
    TEST_ASSERT_EQUAL(1, g_port.flushes);
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.read(3));
}

void test_two_drives_and_ff86_select()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(1, true);
    TEST_ASSERT_EQUAL(0, v.select());
    TEST_ASSERT_EQUAL_HEX8(kVhdNoImage, v.read(3));
    v.write(6, 1);
    TEST_ASSERT_EQUAL_HEX8(kVhdPowerOn, v.read(3));
    setLrn(v, 3);
    setBuffer(v, 0x0400);
    TEST_ASSERT_EQUAL_HEX32(0, v.lrn(0));               // each drive its own registers
    v.write(3, kVhdRead);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL(1, g_port.last.unit);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[1].d[3 * 256], &g_mem[0x0400], 256);
    TEST_ASSERT_EQUAL_HEX8(kVhdNoImage, v.status(0));
    v.write(6, 0);
    TEST_ASSERT_EQUAL_HEX8(kVhdNoImage, v.read(3));
    v.write(6, 2);
    TEST_ASSERT_FALSE(v.selected());
    v.write(6, 0xFF);
    TEST_ASSERT_FALSE(v.selected());
    v.write(6, 1);
    TEST_ASSERT_TRUE(v.selected());
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.read(3));
}

void test_buffer_address_wraps_at_64k()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    setBuffer(v, 0xFF80);
    v.write(3, kVhdRead);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[0].d[0], &g_mem[0xFF80], 0x80);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[0].d[0x80], &g_mem[0], 0x80);
}

void test_registers_ignore_writes_while_busy()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    g_port.delay = 2;
    setLrn(v, 1);
    setBuffer(v, 0x2000);
    v.write(3, kVhdRead);
    setLrn(v, 7);
    v.write(6, 1);
    v.write(3, kVhdWrite);
    TEST_ASSERT_EQUAL_HEX32(1, v.lrn(0));
    TEST_ASSERT_EQUAL(0, v.select());
    runUntilIdle(v);
    TEST_ASSERT_EQUAL(1, g_port.submits);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[0].d[256], &g_mem[0x2000], 256);
}

void test_refused_submit_is_tried_again()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    g_port.refuse = 2;
    setBuffer(v, 0x2000);
    v.write(3, kVhdRead);
    TEST_ASSERT_TRUE(v.busy());
    TEST_ASSERT_EQUAL(0, g_port.submits);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL(1, g_port.submits);
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.read(3));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[0].d[0], &g_mem[0x2000], 256);
}

void test_reset_during_a_command_drops_the_hold_and_copies_nothing()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    v.setMounted(1, true);
    g_port.delay = 5;
    v.write(6, 1);
    setLrn(v, 2);
    setBuffer(v, 0x2000);
    v.write(3, kVhdRead);
    TEST_ASSERT_TRUE(v.busy());
    v.reset();
    TEST_ASSERT_FALSE(v.busy());
    TEST_ASSERT_EQUAL(0, v.select());                   // machine_reset
    TEST_ASSERT_EQUAL_HEX32(2, v.lrn(1));               // the drives keep their registers

    // A new command on drive 0 waits for the old answer: buf_ is still the port's.
    setBuffer(v, 0x3000);
    v.write(3, kVhdRead);
    TEST_ASSERT_TRUE(v.busy());
    TEST_ASSERT_EQUAL(1, g_port.submits);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL(2, g_port.submits);
    TEST_ASSERT_EQUAL_HEX8(0xEE, g_mem[0x2000]);        // the dropped read copied nothing
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[0].d[0], &g_mem[0x3000], 256);
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.status(0));
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.status(1));        // what the dropped one found
}

// A remount drops the unit's held command: its answer, landing later, copies nothing and
// leaves the remount's $FF. The other unit's command is not touched.
void test_remount_drops_a_held_command_of_that_unit_only()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    v.setMounted(1, true);
    g_port.delay = 3;
    setLrn(v, 5);
    setBuffer(v, 0x3000);
    v.write(3, kVhdRead);
    v.setMounted(1, true);                              // the other unit: nothing changes
    TEST_ASSERT_TRUE(v.busy());
    v.setMounted(0, true);                              // remounted under the command
    TEST_ASSERT_FALSE(v.busy());
    TEST_ASSERT_EQUAL_HEX8(kVhdPowerOn, v.status(0));
    for (int i = 0; i < 10; i++) v.tick();
    TEST_ASSERT_FALSE(g_port.pending);
    TEST_ASSERT_EQUAL_HEX8(kVhdPowerOn, v.status(0));   // not the dropped answer's $00
    TEST_ASSERT_EQUAL_HEX8(0xEE, g_mem[0x3000]);
    TEST_ASSERT_EQUAL_HEX32(0, v.lrn(0));

    // Ejected under a command that was refused and not yet sent: just dropped.
    g_port.refuse = 5;
    v.write(3, kVhdRead);
    TEST_ASSERT_TRUE(v.busy());
    v.setMounted(0, false);
    TEST_ASSERT_FALSE(v.busy());
    for (int i = 0; i < 10; i++) v.tick();
    TEST_ASSERT_EQUAL(1, g_port.submits);
}

// The command is taken as written: LRN and buffer can't move under it.
void test_a_held_command_keeps_its_lrn_and_buffer()
{
    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(1, true);
    v.write(6, 1);
    g_port.refuse = 2;
    setLrn(v, 4);
    setBuffer(v, 0x4400);
    v.write(3, kVhdRead);
    v.setMounted(0, true);                              // the other unit's registers reset
    runUntilIdle(v);
    TEST_ASSERT_EQUAL_HEX32(4, g_port.last.lrn);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[1].d[4 * 256], &g_mem[0x4400], 256);
}

// A refused submit is tried again each line, but the sector is read from the bus once.
static int g_reads;
static uint8_t countingRead(void*, uint16_t a)
{
    g_reads++;
    return g_mem[a];
}
void test_a_write_reads_its_buffer_once_however_often_it_is_refused()
{
    Vhd v(g_port);
    v.setBus(countingRead, busWrite, nullptr);
    v.setMounted(0, true);
    g_port.refuse = 4;
    g_reads = 0;
    for (int i = 0; i < 256; i++) g_mem[0xFF00 + i] = uint8_t(i);
    setBuffer(v, 0xFF00);
    setLrn(v, 1);
    v.write(3, kVhdWrite);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL(256, g_reads);
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.read(3));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_mem[0xFF00], &g_port.files[0].d[256], 256);
}

// Growth past the end is capped: further than kVhdMaxGrowth is $05 and the file stays.
struct SizeOnly : DiskBackend {
    uint32_t sz = 512, wroteAt = UINT32_MAX;
    uint32_t size() const override { return sz; }
    bool readAt(uint32_t, uint8_t*, uint32_t) override { return false; }
    bool writeAt(uint32_t off, const uint8_t*, uint32_t n) override
    {
        wroteAt = off;
        if (off + n > sz) sz = off + n;
        return true;
    }
    bool readOnly() const override { return false; }
};
void test_growth_past_64mb_beyond_the_end_is_refused()
{
    uint8_t buf[256] = {};
    SizeOnly f;
    const uint32_t edge = (512 + kVhdMaxGrowth) / 256;  // starts exactly 64 MB past the end
    TEST_ASSERT_FALSE(vhdWriteSector(f, edge + 1, buf));
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, f.wroteAt);
    TEST_ASSERT_TRUE(vhdWriteSector(f, edge, buf));
    TEST_ASSERT_EQUAL_UINT32(edge * 256, f.wroteAt);
    TEST_ASSERT_FALSE(vhdWriteSector(f, 0xFFFFFF, buf)); // past 4 GB

    Vhd v(g_port);
    v.setBus(busRead, busWrite, nullptr);
    v.setMounted(0, true);
    g_port.files[0].d.assign(512, 0x11);
    setLrn(v, 0x800000);                                // 2 GB in
    v.write(3, kVhdWrite);
    runUntilIdle(v);
    TEST_ASSERT_EQUAL_HEX8(kVhdDenied, v.read(3));
    TEST_ASSERT_EQUAL(512, g_port.files[0].d.size());
}

// --- in the machine ----------------------------------------------------------

static uint8_t g_blocks[256][0x2000];
static uint8_t g_rom[0x8000];
static Coco3 g_m;
static RomBuffers g_romBuf;

static void put(uint16_t off, std::initializer_list<uint8_t> bytes)
{
    for (uint8_t b : bytes) g_rom[off++] = b;
}

static void boot(Vhd* v, uint32_t blocks = 64)
{
    for (int i = 0; i < 256; i++) g_m.attachRam(i, g_blocks[i]);
    g_m.setRamBlocks(blocks);
    g_m.fdc = nullptr;
    g_m.attachVhd(v);
    put(0x7FFE, {0x80, 0x00});
    g_m.attachRomBuffers(&g_romBuf);
    g_m.loadRoms(g_rom, nullptr);
    g_m.reset(true);
}

static void romReset()
{
    memset(g_rom, 0x12, sizeof g_rom);                  // NOP
    put(0x0000, {0x20, 0xFE});                          // BRA *
}

void test_machine_decodes_ff80_to_ff86_as_mame()
{
    romReset();
    Vhd v(g_port);
    boot(&v);
    const uint8_t floating = g_rom[0x7FFF];
    TEST_ASSERT_EQUAL_HEX8(kVhdNoImage, g_m.read(0xFF83));
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF80));
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF85));
    TEST_ASSERT_EQUAL_HEX8(floating, g_m.read(0xFF86));   // offset 38 is not the device
    TEST_ASSERT_EQUAL_HEX8(floating, g_m.read(0xFF7F));
    TEST_ASSERT_EQUAL_HEX8(floating, g_m.read(0xFF87));
    g_m.write(0xFF80, 0x01);
    g_m.write(0xFF81, 0x02);
    g_m.write(0xFF82, 0x03);
    g_m.write(0xFF84, 0x40);
    g_m.write(0xFF85, 0x10);
    TEST_ASSERT_EQUAL_HEX32(0x010203, v.lrn(0));
    TEST_ASSERT_EQUAL_HEX16(0x4010, v.bufferAddress(0));
    g_m.write(0xFF86, 1);
    TEST_ASSERT_EQUAL(1, v.select());
    g_m.write(0xFF86, 7);                               // no drive: everything floats
    TEST_ASSERT_EQUAL_HEX8(floating, g_m.read(0xFF83));
    g_m.write(0xFF82, 0x55);
    TEST_ASSERT_EQUAL_HEX32(0x010203, v.lrn(0));
    TEST_ASSERT_EQUAL_HEX32(0, v.lrn(1));
    g_m.reset(false);                                   // machine_reset selects drive 0
    TEST_ASSERT_EQUAL(0, v.select());
    TEST_ASSERT_EQUAL_HEX8(kVhdNoImage, g_m.read(0xFF83));

    g_m.attachVhd(nullptr);
    TEST_ASSERT_EQUAL_HEX8(floating, g_m.read(0xFF83));
}

// STA $FF83 then LDB $FF83: MAME has the command done inside the write, so the next
// instruction sees the final status. Here the CPU is held, with time running, until then.
void test_command_holds_the_cpu_until_done()
{
    romReset();
    put(0x0000, {
        0x86, 0x20, 0xB7, 0xFF, 0x84,   // LDA #$20 ; STA $FF84 (buffer $2000)
        0x4F, 0xB7, 0xFF, 0x85,         // CLRA ; STA $FF85
        0x86, 0x01, 0xB7, 0xFF, 0x82,   // LDA #1 ; STA $FF82 (LRN 1)
        0x4F, 0xB7, 0xFF, 0x83,         // CLRA ; STA $FF83 (read)
        0xF6, 0xFF, 0x83,               // LDB $FF83
        0xF7, 0x04, 0x00,               // STB $0400
        0xB6, 0x20, 0x00,               // LDA $2000
        0xB7, 0x04, 0x01,               // STA $0401
        0x20, 0xFE,                     // BRA *
    });
    Vhd v(g_port);
    boot(&v);
    v.setMounted(0, true);
    g_port.delay = 600;                                 // polls: lines, over two frames
    g_blocks[0x38][0x400] = 0xEE;
    g_m.runFrame();
    TEST_ASSERT_TRUE(v.busy());
    TEST_ASSERT_EQUAL_HEX16(0x8012, g_m.cpu.r.pc);      // stopped after the STA, at the LDB
    TEST_ASSERT_EQUAL_HEX8(0xEE, g_blocks[0x38][0x400]);
    TEST_ASSERT_INT_WITHIN(6, 14901, int(g_m.cpuCyclesLastFrame));  // time still runs
    g_m.runFrame();
    g_m.runFrame();
    TEST_ASSERT_FALSE(v.busy());
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, g_blocks[0x38][0x400]);
    TEST_ASSERT_EQUAL_HEX8(g_port.files[0].d[256], g_blocks[0x38][0x401]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[0].d[256], &g_blocks[0x39][0], 256);
}

// The buffer is a CPU address: through the MMU, to whatever block the task maps there.
static void mmuBufferRead(uint32_t ramBlocks, uint8_t mmuValue, int expectBlock)
{
    romReset();
    Vhd v(g_port);
    boot(&v, ramBlocks);
    v.setMounted(0, true);
    memset(g_blocks[expectBlock], 0xEE, 0x2000);
    g_m.write(0xFFA2, mmuValue);                        // task 0, $4000-$5FFF
    g_m.write(0xFF90, 0x40);                            // MMU on
    g_m.write(0xFF84, 0x5F);
    g_m.write(0xFF85, 0x00);
    g_m.write(0xFF82, 6);
    g_m.write(0xFF83, kVhdRead);
    TEST_ASSERT_TRUE(v.busy());
    g_m.runFrame();
    TEST_ASSERT_FALSE(v.busy());
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[0].d[6 * 256], &g_blocks[expectBlock][0x1F00], 256);
    TEST_ASSERT_EQUAL_HEX8(0xEE, g_blocks[expectBlock][0x1EFF]);
}

void test_buffer_through_the_mmu_in_a_high_block_512k() { mmuBufferRead(64, 0x3A, 0x3A); }
void test_buffer_through_the_mmu_in_a_high_block_2m() { mmuBufferRead(256, 0xC5, 0xC5); }
void test_buffer_through_the_mmu_folds_at_512k() { mmuBufferRead(64, 0xC5, 0x05); }

// Boots a program off the disk: the ROM reads LRN 1 to $2000 and jumps there.
void test_boots_a_program_from_a_vhd()
{
    romReset();
    put(0x0000, {
        0x86, 0x20, 0xB7, 0xFF, 0x84,   // LDA #$20 ; STA $FF84
        0x7F, 0xFF, 0x85,               // CLR $FF85
        0x7F, 0xFF, 0x80,               // CLR $FF80
        0x7F, 0xFF, 0x81,               // CLR $FF81
        0x86, 0x01, 0xB7, 0xFF, 0x82,   // LDA #1 ; STA $FF82
        0x7F, 0xFF, 0x83,               // CLR $FF83: read
        0xB6, 0xFF, 0x83,               // LDA $FF83
        0x26, 0xFE,                     // BNE *: an error stops here
        0x7E, 0x20, 0x00,               // JMP $2000
    });
    const uint8_t program[] = {
        0x86, 0x5A, 0xB7, 0x05, 0x00,   // LDA #$5A ; STA $0500
        0x86, 0x01, 0xB7, 0xFF, 0x82,   // LDA #1 ; STA $FF82
        0x86, 0x30, 0xB7, 0xFF, 0x84,   // LDA #$30 ; STA $FF84 (buffer $3000)
        0x86, 0x01, 0xB7, 0xFF, 0x83,   // LDA #1 ; STA $FF83: write itself back from $3000
        0xB6, 0xFF, 0x83,               // LDA $FF83
        0xB7, 0x05, 0x01,               // STA $0501
        0x20, 0xFE,                     // BRA *
    };
    Vhd v(g_port);
    boot(&v);
    g_port.files[0].d.assign(256 * 2, 0);
    memcpy(&g_port.files[0].d[256], program, sizeof program);
    v.setMounted(0, true);
    g_port.delay = 40;
    memset(g_blocks[0x39] + 0x1000, 0x77, 256);            // what the write sends: $3000
    for (int f = 0; f < 4; f++) g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(0x5A, g_blocks[0x38][0x500]);
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, g_blocks[0x38][0x501]);
    for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_HEX8(0x77, g_port.files[0].d[256 + i]);
}

void test_machine_reset_during_a_command_lets_the_cpu_run()
{
    romReset();
    put(0x0000, {0x7F, 0xFF, 0x83, 0x20, 0xFE});        // CLR $FF83 ; BRA *
    Vhd v(g_port);
    boot(&v);
    v.setMounted(0, true);
    g_port.delay = 100000;
    g_m.runFrame();
    TEST_ASSERT_TRUE(v.busy());
    TEST_ASSERT_EQUAL_HEX16(0x8003, g_m.cpu.r.pc);
    put(0x0000, {0x7C, 0x04, 0x00, 0x20, 0xFE});        // INC $0400 ; BRA *
    g_blocks[0x38][0x400] = 0;
    g_m.attachRomBuffers(&g_romBuf);
    g_m.loadRoms(g_rom, nullptr);
    g_m.reset(false);
    TEST_ASSERT_FALSE(v.busy());
    g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(1, g_blocks[0x38][0x400]);
    TEST_ASSERT_EQUAL_HEX16(0x8003, g_m.cpu.r.pc);
}

// Reset under a command: the CPU goes, and the answer, with nothing held to poll it, is
// taken between frames, so the port is free and the next command goes straight out.
void test_machine_collects_a_dropped_answer_between_frames()
{
    romReset();
    Vhd v(g_port);
    boot(&v);
    v.setMounted(0, true);
    g_port.delay = 2;                                   // polls: one a frame from here
    g_m.write(0xFF84, 0x20);
    g_m.write(0xFF83, kVhdRead);
    TEST_ASSERT_TRUE(v.busy());
    g_m.reset(false);
    for (int f = 0; f < 2; f++) {
        g_m.runFrame();
        TEST_ASSERT_TRUE(g_port.pending);
    }
    g_m.runFrame();
    TEST_ASSERT_FALSE(g_port.pending);
    TEST_ASSERT_FALSE(v.ioBusy());
    TEST_ASSERT_EQUAL_HEX8(kVhdOk, v.status(0));        // what the dropped read found
    TEST_ASSERT_EQUAL_HEX8(0x00, g_blocks[0x39][0]);    // and nothing copied
    g_m.write(0xFF83, kVhdRead);
    TEST_ASSERT_EQUAL(2, g_port.submits);
    g_m.runFrame();
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&g_port.files[0].d[0], &g_blocks[0x39][0], 256);
}

// A remount between frames (diskCore1Service) under a held command: the CPU goes on,
// the answer is taken, the unit says $FF.
void test_machine_remount_under_a_held_command()
{
    romReset();
    put(0x0000, {0x7F, 0xFF, 0x83, 0x7C, 0x04, 0x00, 0x20, 0xFE});   // CLR $FF83 ; INC $0400 ; BRA *
    Vhd v(g_port);
    boot(&v);
    v.setMounted(0, true);
    g_port.delay = 300;                                 // polls: one a line while held
    g_m.runFrame();
    TEST_ASSERT_TRUE(v.busy());
    TEST_ASSERT_EQUAL_HEX8(0, g_blocks[0x38][0x400]);
    v.setMounted(0, true);
    g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(1, g_blocks[0x38][0x400]);
    for (int f = 0; f < 40 && g_port.pending; f++) g_m.runFrame();
    TEST_ASSERT_FALSE(g_port.pending);
    TEST_ASSERT_EQUAL_HEX8(kVhdPowerOn, v.status(0));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_nothing_mounted_says_02_and_other_registers_read_0);
    RUN_TEST(test_mount_gives_ff_and_clears_lrn_and_buffer);
    RUN_TEST(test_lrn_and_buffer_bytes_as_mame);
    RUN_TEST(test_unknown_command_says_fe_without_io);
    RUN_TEST(test_read_holds_until_the_answer_then_copies_and_says_00);
    RUN_TEST(test_write_takes_memory_and_says_00);
    RUN_TEST(test_read_past_the_end_gives_zeros_and_a_short_last_sector_is_padded);
    RUN_TEST(test_write_past_the_end_grows_the_image_with_zeros);
    RUN_TEST(test_read_only_image_refuses_writes_with_05_and_still_reads);
    RUN_TEST(test_failed_read_says_05_and_copies_nothing);
    RUN_TEST(test_flush_goes_to_the_port_and_says_00);
    RUN_TEST(test_two_drives_and_ff86_select);
    RUN_TEST(test_buffer_address_wraps_at_64k);
    RUN_TEST(test_registers_ignore_writes_while_busy);
    RUN_TEST(test_refused_submit_is_tried_again);
    RUN_TEST(test_reset_during_a_command_drops_the_hold_and_copies_nothing);
    RUN_TEST(test_remount_drops_a_held_command_of_that_unit_only);
    RUN_TEST(test_a_held_command_keeps_its_lrn_and_buffer);
    RUN_TEST(test_a_write_reads_its_buffer_once_however_often_it_is_refused);
    RUN_TEST(test_growth_past_64mb_beyond_the_end_is_refused);
    RUN_TEST(test_machine_decodes_ff80_to_ff86_as_mame);
    RUN_TEST(test_command_holds_the_cpu_until_done);
    RUN_TEST(test_buffer_through_the_mmu_in_a_high_block_512k);
    RUN_TEST(test_buffer_through_the_mmu_in_a_high_block_2m);
    RUN_TEST(test_buffer_through_the_mmu_folds_at_512k);
    RUN_TEST(test_boots_a_program_from_a_vhd);
    RUN_TEST(test_machine_reset_during_a_command_lets_the_cpu_run);
    RUN_TEST(test_machine_collects_a_dropped_answer_between_frames);
    RUN_TEST(test_machine_remount_under_a_held_command);
    return UNITY_END();
}
