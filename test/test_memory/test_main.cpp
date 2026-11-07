// license:BSD-3-Clause
// copyright-holders:reyco
#include <unity.h>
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
    return UNITY_END();
}
