// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_memory/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: the memory map, MMU and ROM modes.
// ============================================================================
#include <unity.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "emu/memory.h"

using namespace emu;

static uint8_t g_blocks[256][0x2000];   // 2 MB: every block the 2M mode has
static uint8_t g_rom[0x8000];
static uint8_t g_cart[0x2000];
static Memory  g_mem;
static RomBuffers g_romBuf;

static void fillBlocks()
{
    for (int i = 0; i < 256; i++) {
        memset(g_blocks[i], i, sizeof g_blocks[i]);
        g_mem.attachBlock(i, g_blocks[i]);
    }
}

void setUp()
{
    g_mem.attachPak(nullptr, 0, PakKind::None);
    g_mem.attachRomBuffers(&g_romBuf);
    g_mem.setBlockCount(64);
    fillBlocks();
    memset(g_rom, 0, sizeof g_rom);
    memset(g_rom, 0xA0, 0x4000);        // $8000-$BFFF internal
    memset(g_rom + 0x4000, 0xB0, 0x4000); // $C000-$FFFF internal (32K mode)
    memset(g_cart, 0xC0, sizeof g_cart);
    g_mem.loadRoms(g_rom, g_cart, sizeof g_cart);
}
void tearDown() {}

void test_mmu_off_maps_top_64k()
{
    MapState s{};
    s.mmuEnable = false; s.allRam = true;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0x38, g_mem.read(0x0000));
    TEST_ASSERT_EQUAL_UINT8(0x3F, g_mem.read(0xE000));
}

void test_mmu_task_select()
{
    MapState s{};
    s.mmuEnable = true; s.allRam = true;
    s.mmu[0] = 0x05; s.mmu[8] = 0x07;
    s.taskSelect = false;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(5, g_mem.read(0x0000));
    s.taskSelect = true;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(7, g_mem.read(0x0000));
}

void test_rom_mode_16_16()
{
    MapState s{};
    s.allRam = false; s.romMode = 0;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0xA0, g_mem.read(0x8000));
    TEST_ASSERT_EQUAL_UINT8(0xC0, g_mem.read(0xC000));
    TEST_ASSERT_EQUAL_UINT8(0xC0, g_mem.read(0xE000));
}

void test_rom_mode_32_internal()
{
    MapState s{};
    s.allRam = false; s.romMode = 2;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0xB0, g_mem.read(0xC000));
}

void test_rom_mode_32_cart()
{
    MapState s{};
    s.allRam = false; s.romMode = 3;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0xC0, g_mem.read(0x8000));
    TEST_ASSERT_EQUAL_UINT8(0xC0, g_mem.read(0xFFFF));
}

// The ROM, cart and ROM-write scratch live in the attached RomBuffers (Task 40), not in Memory.
void test_rom_buffers_are_the_attached_ones()
{
    MapState s{};
    s.allRam = false; s.romMode = 0;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0xA0, g_romBuf.rom[0]);
    TEST_ASSERT_EQUAL_UINT8(0xB0, g_mem.romVector(0xFFFF));
    TEST_ASSERT_EQUAL_UINT8(0xC0, g_romBuf.cart[0]);
    g_mem.write(0x8000, 0x5A);                       // a ROM page: lands in scratch
    TEST_ASSERT_EQUAL_UINT8(0x5A, g_romBuf.scratch[0]);
    TEST_ASSERT_EQUAL_UINT8(0xA0, g_romBuf.rom[0]);
    g_romBuf.rom[0x7FE0 | 0x1F] = 0x77;              // romVector reads the buffer
    TEST_ASSERT_EQUAL_UINT8(0x77, g_mem.romVector(0xFFFF));
}

void test_rom_write_ignored()
{
    MapState s{};
    s.allRam = false; s.romMode = 0;
    g_mem.remap(s);
    g_mem.write(0x8000, 0x55);
    TEST_ASSERT_EQUAL_UINT8(0xA0, g_mem.read(0x8000));
    for (int i = 0; i < 64; i++) TEST_ASSERT_EQUAL_UINT8(i, g_blocks[i][0]);
}

void test_all_ram()
{
    MapState s{};
    s.allRam = true;
    g_mem.remap(s);
    g_mem.write(0x8000, 0x77);
    TEST_ASSERT_EQUAL_UINT8(0x77, g_mem.read(0x8000));
    TEST_ASSERT_EQUAL_UINT8(0x77, g_blocks[0x3C][0]);
    TEST_ASSERT_EQUAL_UINT8(0x77, g_mem.readPhys(0x3C * 0x2000));
    TEST_ASSERT_TRUE(g_mem.blockPtr(0x3C) == g_blocks[0x3C]);
}

void test_mmu_on_page4_low_block_is_ram()
{
    MapState s{};
    s.mmuEnable = true; s.allRam = false; s.romMode = 0;
    for (int i = 0; i < 8; i++) s.mmu[i] = 0x38 + i;
    s.mmu[4] = 0x10;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0x10, g_mem.read(0x8000));
    g_mem.write(0x8000, 0x66);
    TEST_ASSERT_EQUAL_UINT8(0x66, g_blocks[0x10][0]);
}

void test_mmu_on_page0_rom_block_is_rom()
{
    MapState s{};
    s.mmuEnable = true; s.allRam = false; s.romMode = 0;
    s.mmu[0] = 0x3C;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0xA0, g_mem.read(0x0000));
}

void test_cart_16k_halves_and_8k_mirror()
{
    static uint8_t c16[0x4000];
    memset(c16, 0xD0, 0x2000);
    memset(c16 + 0x2000, 0xD1, 0x2000);
    g_mem.loadRoms(g_rom, c16, sizeof c16);
    MapState s{};
    s.allRam = false; s.romMode = 0;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0xD0, g_mem.read(0xC000));
    TEST_ASSERT_EQUAL_UINT8(0xD1, g_mem.read(0xE000));
    s.romMode = 3;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0xD0, g_mem.read(0x8000));
    TEST_ASSERT_EQUAL_UINT8(0xD1, g_mem.read(0xA000));
}

void test_cart_8k_mirror()
{
    static uint8_t c8[0x2000];
    memset(c8, 0xE0, sizeof c8);
    memset(c8 + 0x1000, 0xE1, 0x1000); // offsets 0x0000 and 0x1000 differ
    g_mem.loadRoms(g_rom, c8, sizeof c8);
    MapState s{};
    s.allRam = false; s.romMode = 0;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0xE0, g_mem.read(0xC000));
    TEST_ASSERT_EQUAL_UINT8(0xE1, g_mem.read(0xD000));
    TEST_ASSERT_EQUAL_UINT8(0xE0, g_mem.read(0xE000));
    TEST_ASSERT_EQUAL_UINT8(0xE1, g_mem.read(0xF000));
}

void test_rom_page_pinned_to_slot()
{
    static uint8_t rom[0x8000], c16[0x4000];
    for (int i = 0; i < 4; i++) memset(rom + i * 0x2000, 0x10 + i, 0x2000);
    memset(c16, 0xD0, 0x2000);
    memset(c16 + 0x2000, 0xD1, 0x2000);
    g_mem.loadRoms(rom, c16, sizeof c16);
    MapState s{};
    s.mmuEnable = true; s.allRam = false; s.romMode = 2;
    for (int i = 0; i < 8; i++) s.mmu[i] = 0x38 + i;
    s.mmu[0] = 0x3F;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0x10, g_mem.read(0x0000));
    s.romMode = 3;
    s.mmu[0] = 0x38;
    s.mmu[1] = 0x3E;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0xD1, g_mem.read(0x2000));
}

// --- 512K or 2 MB: MAME memory_pointer(), the address mod the RAM size -------

static MapState mmuMap(uint8_t slot0)
{
    MapState s{};
    s.mmuEnable = true; s.allRam = true;
    for (int i = 0; i < 8; i++) s.mmu[i] = uint8_t(0x38 + i);
    s.mmu[0] = slot0;
    return s;
}

void test_power_on_is_512k()
{
    Memory m;
    TEST_ASSERT_EQUAL_UINT32(64, m.blockCount());
    TEST_ASSERT_EQUAL_UINT32(64, kBlockCount);
    TEST_ASSERT_EQUAL_UINT32(256, kMaxBlockCount);
}

void test_512k_block_0x40_aliases_0x00()
{
    g_mem.remap(mmuMap(0x40));
    TEST_ASSERT_EQUAL_UINT8(0x00, g_mem.read(0x0000));
    g_mem.write(0x0000, 0x99);
    TEST_ASSERT_EQUAL_UINT8(0x99, g_blocks[0x00][0]);
    TEST_ASSERT_EQUAL_UINT8(0x40, g_blocks[0x40][0]);
    TEST_ASSERT_TRUE(g_mem.blockPtr(0x40) == g_blocks[0x00]);
    TEST_ASSERT_EQUAL_UINT8(0x99, g_mem.readPhys(0x80000));
}

void test_512k_mmu_bits_7_6_ignored()
{
    g_mem.remap(mmuMap(0xC5));
    TEST_ASSERT_EQUAL_UINT8(0x05, g_mem.read(0x0000));
    g_mem.remap(mmuMap(0x85));
    TEST_ASSERT_EQUAL_UINT8(0x05, g_mem.read(0x0000));
    // ROM is decided on the same 6 bits: 0x7C is 0x3C.
    MapState s = mmuMap(0x7C);
    s.allRam = false;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0xA0, g_mem.read(0x0000));
}

void test_512k_ff9b_ignored()
{
    MapState s = mmuMap(0x05);
    s.ff9b = 0x3F;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0x05, g_mem.read(0x0000));
    TEST_ASSERT_EQUAL_UINT8(0x3F, g_mem.read(0xE000));
}

void test_2m_high_blocks_are_distinct()
{
    g_mem.setBlockCount(256);
    TEST_ASSERT_EQUAL_UINT32(256, g_mem.blockCount());
    for (int b : {0x00, 0x40, 0x80, 0xC0, 0xC5, 0xFF}) {
        g_mem.remap(mmuMap(uint8_t(b)));
        TEST_ASSERT_EQUAL_UINT8(b, g_mem.read(0x0000));
        TEST_ASSERT_TRUE(g_mem.blockPtr(b) == g_blocks[b]);
    }
    g_mem.remap(mmuMap(0x40));
    g_mem.write(0x1FFF, 0x5A);
    TEST_ASSERT_EQUAL_UINT8(0x5A, g_blocks[0x40][0x1FFF]);
    TEST_ASSERT_EQUAL_UINT8(0x00, g_blocks[0x00][0x1FFF]);
    TEST_ASSERT_EQUAL_UINT8(0x5A, g_mem.readPhys(0x81FFF));
}

void test_2m_phys_wraps_at_2m()
{
    g_mem.setBlockCount(256);
    TEST_ASSERT_EQUAL_UINT8(0xFF, g_mem.readPhys(0x1FFFFF));
    TEST_ASSERT_EQUAL_UINT8(0x00, g_mem.readPhys(0x200000));
    TEST_ASSERT_TRUE(g_mem.blockPtr(0x100) == g_blocks[0x00]);
}

// MAME: ROM where (block & 0x3f) >= 0x3c, so in every 512K bank.
void test_2m_rom_where_the_low_six_bits_say()
{
    g_mem.setBlockCount(256);
    MapState s = mmuMap(0x7C);
    s.allRam = false; s.romMode = 0;
    s.mmu[1] = 0x7B;
    s.mmu[6] = 0xBE;
    s.mmu[7] = 0xFF;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0xA0, g_mem.read(0x0000));      // internal ROM
    TEST_ASSERT_EQUAL_UINT8(0x7B, g_mem.read(0x2000));      // RAM
    TEST_ASSERT_EQUAL_UINT8(0xC0, g_mem.read(0xC000));      // cart
    TEST_ASSERT_EQUAL_UINT8(0xC0, g_mem.read(0xE000));
    g_mem.write(0x0000, 0x11);
    TEST_ASSERT_EQUAL_UINT8(0x7C, g_blocks[0x7C][0]);
    s.allRam = true;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0x7C, g_mem.read(0x0000));
    TEST_ASSERT_EQUAL_UINT8(0xBE, g_mem.read(0xC000));
}

// MAME ORs FF9B bits 5-4 in as block bits 9-8, which the modulo of 2 MB drops.
void test_2m_ff9b_bits_5_4_wrap_away()
{
    g_mem.setBlockCount(256);
    MapState s = mmuMap(0x85);
    s.ff9b = 0x30;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0x85, g_mem.read(0x0000));
}

void test_2m_mmu_off_maps_the_top_of_the_first_512k()
{
    g_mem.setBlockCount(256);
    MapState s{};
    s.allRam = true;
    g_mem.remap(s);
    TEST_ASSERT_EQUAL_UINT8(0x38, g_mem.read(0x0000));
    TEST_ASSERT_EQUAL_UINT8(0x3F, g_mem.read(0xE000));
}

void test_back_to_512k_aliases_again()
{
    g_mem.setBlockCount(256);
    g_mem.setBlockCount(64);
    TEST_ASSERT_EQUAL_UINT32(64, g_mem.blockCount());
    g_mem.remap(mmuMap(0xC5));
    TEST_ASSERT_EQUAL_UINT8(0x05, g_mem.read(0x0000));
    TEST_ASSERT_EQUAL_UINT8(0x05, g_mem.readPhys(0xC5u << 13));
}

// --- ROM paks (Task 55): MAME coco_pak.cpp, cococart.cpp call_load, gime.cpp update_memory ---

static uint8_t g_pak[kPakBankRegion];
static uint8_t g_file[kPakMaxFile];

static uint8_t fileByte(uint32_t i) { return uint8_t(i ^ (i >> 8) ^ ((i >> 14) * 0x55)); }

// The file of n bytes, loaded and mirrored as the board does (rom_loader.cpp), then attached.
static uint32_t loadPak(uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) g_file[i] = g_pak[i] = fileByte(i);
    const uint32_t size = pakImageSize(n);
    pakMirror(g_pak, n, size);
    g_mem.attachPak(g_pak, size, pakKindForSize(n));
    return size;
}

static void mapRom(uint8_t mode)
{
    MapState s{};
    s.allRam = false; s.romMode = mode;
    g_mem.remap(s);
}

void test_pak_kind_and_image_size_by_file_size()
{
    TEST_ASSERT_EQUAL_INT(int(PakKind::None), int(pakKindForSize(0)));
    TEST_ASSERT_EQUAL_INT(int(PakKind::Plain), int(pakKindForSize(1)));
    TEST_ASSERT_EQUAL_INT(int(PakKind::Plain), int(pakKindForSize(0x2000)));
    TEST_ASSERT_EQUAL_INT(int(PakKind::Plain), int(pakKindForSize(0x8000)));
    TEST_ASSERT_EQUAL_INT(int(PakKind::Banked), int(pakKindForSize(0x8001)));
    TEST_ASSERT_EQUAL_INT(int(PakKind::Banked), int(pakKindForSize(0x20000)));
    TEST_ASSERT_EQUAL_INT(int(PakKind::None), int(pakKindForSize(0x20001)));
    TEST_ASSERT_EQUAL_UINT32(0x8000, pakImageSize(0x2000));
    TEST_ASSERT_EQUAL_UINT32(0x8000, pakImageSize(0x5000));
    TEST_ASSERT_EQUAL_UINT32(0x10000, pakImageSize(0x10000));
    TEST_ASSERT_EQUAL_UINT32(0xC000, pakImageSize(0xC000));     // whole banks: the file's own size
    TEST_ASSERT_EQUAL_UINT32(0x20000, pakImageSize(0x20000));
    TEST_ASSERT_EQUAL_UINT32(0x20000, pakImageSize(0x9000));    // part of a bank: the whole region
    TEST_ASSERT_EQUAL_UINT32(0, pakImageSize(0));
    TEST_ASSERT_EQUAL_UINT32(0, pakImageSize(0x20001));
}

// cococart call_load: memcpy(base + read_length, base, len) until full = byte i is file[i % n].
void test_pak_mirror_is_call_load()
{
    for (uint32_t n : {0x0800u, 0x2000u, 0x3000u, 0x5000u, 0x8000u, 0x9000u, 0x1A000u}) {
        std::vector<uint8_t> ref(pakImageSize(n));
        uint32_t len = n;
        for (uint32_t i = 0; i < n; i++) ref[i] = fileByte(i);
        while (len < ref.size()) {      // MAME's own loop
            const uint32_t step = std::min<uint32_t>(len, uint32_t(ref.size()) - len);
            memcpy(ref.data() + len, ref.data(), step);
            len += step;
        }
        loadPak(n);
        TEST_ASSERT_EQUAL_MEMORY(ref.data(), g_pak, ref.size());
    }
}

// What the CPU reads at a: gime.cpp's m_cart_rom[(((bank & 3) ^ 2) * 0x2000) % m_cart_size],
// over MAME's region (file[i % n], 32K plain or 128K banked) at the bank's base.
static uint8_t mameCart(uint16_t a, uint32_t n, PakKind kind, uint8_t pos)
{
    const uint32_t cartSize = kind == PakKind::Plain ? 0x8000 : 0x4000;
    const uint32_t base = kind == PakKind::Plain ? 0 : (uint32_t(pos) * 0x4000) % 0x20000;
    const uint32_t bank = a >> 13;
    return fileByte((base + ((((bank & 3) ^ 2) * 0x2000) % cartSize) + (a & 0x1FFF)) % n);
}

static void checkWindow(uint32_t n, uint8_t mode, uint8_t pos)
{
    const PakKind kind = pakKindForSize(n);
    const uint16_t from = mode == 3 ? 0x8000 : 0xC000;
    for (uint32_t a = from; a < 0xFE00; a += 0x1FF) {
        char msg[64];
        snprintf(msg, sizeof msg, "n=%X mode=%u bank=%u at %04X", unsigned(n), mode, pos, unsigned(a));
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(mameCart(uint16_t(a), n, kind, pos), g_mem.read(uint16_t(a)), msg);
    }
}

void test_plain_pak_8k_16k_32k_mirror_in_both_rom_modes()
{
    for (uint32_t n : {0x2000u, 0x3000u, 0x4000u, 0x6000u, 0x8000u}) {
        loadPak(n);
        TEST_ASSERT_EQUAL_INT(int(PakKind::Plain), int(g_mem.pakKind()));
        mapRom(0);
        checkWindow(n, 0, 0);
        TEST_ASSERT_EQUAL_UINT8(0xA0, g_mem.read(0x8000));      // 16K internal + 16K external
        mapRom(3);
        checkWindow(n, 3, 0);
    }
}

// A 32K plain pak in ROM mode 3: its second half at $8000, its first at $C000 (gime.cpp).
void test_plain_32k_pak_fills_the_32k_window()
{
    loadPak(0x8000);
    mapRom(3);
    TEST_ASSERT_EQUAL_HEX8(fileByte(0x4000), g_mem.read(0x8000));
    TEST_ASSERT_EQUAL_HEX8(fileByte(0x7FFF), g_mem.read(0xBFFF));
    TEST_ASSERT_EQUAL_HEX8(fileByte(0x0000), g_mem.read(0xC000));
    TEST_ASSERT_EQUAL_HEX8(fileByte(0x2000), g_mem.read(0xE000));
    mapRom(0);
    TEST_ASSERT_EQUAL_HEX8(fileByte(0x0000), g_mem.read(0xC000));
    TEST_ASSERT_EQUAL_HEX8(fileByte(0x3DFF), g_mem.read(0xFDFF));
}

void test_plain_pak_ignores_bank_writes()
{
    loadPak(0x8000);
    mapRom(0);
    g_mem.setPakBank(3);
    TEST_ASSERT_EQUAL_UINT8(0, g_mem.pakBank());
    TEST_ASSERT_EQUAL_HEX8(fileByte(0), g_mem.read(0xC000));
}

void test_banked_64k_and_128k_paks_switch_16k_banks()
{
    for (uint32_t n : {0x10000u, 0x20000u}) {
        loadPak(n);
        TEST_ASSERT_EQUAL_INT(int(PakKind::Banked), int(g_mem.pakKind()));
        mapRom(0);
        for (int pos = 0; pos < 256; pos += 1) {
            g_mem.setPakBank(uint8_t(pos));     // remaps at once
            checkWindow(n, 0, uint8_t(pos));
        }
        g_mem.setPakBank(0);
        mapRom(3);                               // the same 16K at $8000 and at $C000
        for (int pos : {0, 1, 3, 7, 9, 255}) {
            g_mem.setPakBank(uint8_t(pos));
            checkWindow(n, 3, uint8_t(pos));
        }
    }
    loadPak(0x20000);
    mapRom(0);
    g_mem.setPakBank(7);
    TEST_ASSERT_EQUAL_HEX8(fileByte(0x1C000), g_mem.read(0xC000));
    g_mem.setPakBank(8);                         // past 128K: wraps to bank 0
    TEST_ASSERT_EQUAL_HEX8(fileByte(0), g_mem.read(0xC000));
    loadPak(0x10000);
    mapRom(0);
    g_mem.setPakBank(5);                         // 80K of the region = file 16K
    TEST_ASSERT_EQUAL_HEX8(fileByte(0x4000), g_mem.read(0xC000));
}

// Sizes that are not a power of two: MAME's region is the file over and over, cut at 128K.
void test_banked_pak_odd_sizes_match_mames_region()
{
    for (uint32_t n : {0x8001u, 0x9000u, 0xC000u, 0x14000u, 0x18000u, 0x19000u, 0x1C000u}) {
        loadPak(n);
        mapRom(0);
        for (int pos = 0; pos < 16; pos++) {
            g_mem.setPakBank(uint8_t(pos));
            checkWindow(n, 0, uint8_t(pos));
        }
    }
}

void test_attaching_no_pak_gives_back_the_cart_buffer()
{
    loadPak(0x10000);
    g_mem.setPakBank(2);
    g_mem.attachPak(nullptr, 0, PakKind::None);
    TEST_ASSERT_EQUAL_INT(int(PakKind::None), int(g_mem.pakKind()));
    mapRom(0);
    TEST_ASSERT_EQUAL_UINT8(0xC0, g_mem.read(0xC000));
    g_mem.setPakBank(1);                         // no pak: nothing
    TEST_ASSERT_EQUAL_UINT8(0, g_mem.pakBank());
    mapRom(3);
    TEST_ASSERT_EQUAL_UINT8(0xC0, g_mem.read(0x8000));
}

// A ROM page of the pak takes no writes, as any ROM page.
void test_pak_pages_ignore_writes()
{
    loadPak(0x8000);
    mapRom(3);
    g_mem.write(0x8000, uint8_t(~fileByte(0x4000)));
    TEST_ASSERT_EQUAL_HEX8(fileByte(0x4000), g_mem.read(0x8000));
    TEST_ASSERT_EQUAL_HEX8(fileByte(0x4000), g_pak[0x4000]);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_mmu_off_maps_top_64k);
    RUN_TEST(test_rom_buffers_are_the_attached_ones);
    RUN_TEST(test_mmu_task_select);
    RUN_TEST(test_rom_mode_16_16);
    RUN_TEST(test_rom_mode_32_internal);
    RUN_TEST(test_rom_mode_32_cart);
    RUN_TEST(test_rom_write_ignored);
    RUN_TEST(test_all_ram);
    RUN_TEST(test_mmu_on_page4_low_block_is_ram);
    RUN_TEST(test_mmu_on_page0_rom_block_is_rom);
    RUN_TEST(test_cart_16k_halves_and_8k_mirror);
    RUN_TEST(test_cart_8k_mirror);
    RUN_TEST(test_rom_page_pinned_to_slot);
    RUN_TEST(test_power_on_is_512k);
    RUN_TEST(test_512k_block_0x40_aliases_0x00);
    RUN_TEST(test_512k_mmu_bits_7_6_ignored);
    RUN_TEST(test_512k_ff9b_ignored);
    RUN_TEST(test_2m_high_blocks_are_distinct);
    RUN_TEST(test_2m_phys_wraps_at_2m);
    RUN_TEST(test_2m_rom_where_the_low_six_bits_say);
    RUN_TEST(test_2m_ff9b_bits_5_4_wrap_away);
    RUN_TEST(test_2m_mmu_off_maps_the_top_of_the_first_512k);
    RUN_TEST(test_back_to_512k_aliases_again);
    RUN_TEST(test_pak_kind_and_image_size_by_file_size);
    RUN_TEST(test_pak_mirror_is_call_load);
    RUN_TEST(test_plain_pak_8k_16k_32k_mirror_in_both_rom_modes);
    RUN_TEST(test_plain_32k_pak_fills_the_32k_window);
    RUN_TEST(test_plain_pak_ignores_bank_writes);
    RUN_TEST(test_banked_64k_and_128k_paks_switch_16k_banks);
    RUN_TEST(test_banked_pak_odd_sizes_match_mames_region);
    RUN_TEST(test_attaching_no_pak_gives_back_the_cart_buffer);
    RUN_TEST(test_pak_pages_ignore_writes);
    return UNITY_END();
}
