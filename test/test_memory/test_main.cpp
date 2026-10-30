// license:BSD-3-Clause
// copyright-holders:reyco
#include <unity.h>
#include <cstring>
#include <vector>
#include "emu/memory.h"

using namespace emu;

static uint8_t g_blocks[64][0x2000];
static uint8_t g_rom[0x8000];
static uint8_t g_cart[0x2000];
static Memory  g_mem;

static void fillBlocks()
{
    for (int i = 0; i < 64; i++) {
        memset(g_blocks[i], i, sizeof g_blocks[i]);
        g_mem.attachBlock(i, g_blocks[i]);
    }
}

void setUp()
{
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

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_mmu_off_maps_top_64k);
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
    return UNITY_END();
}
