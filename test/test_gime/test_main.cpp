// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_gime/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: the GIME (MMU, task select, ROM modes).
// ============================================================================
#include <unity.h>
#include <cstring>
#include <initializer_list>
#include "emu/gime.h"

using namespace emu;

static uint8_t g_blocks[256][0x2000];   // 2 MB: every block the 2M mode has
static uint8_t g_rom[0x8000];
static uint8_t g_cart[0x2000];
static Memory  g_mem;
static RomBuffers g_romBuf;
static Gime    g_gime(g_mem);

void setUp()
{
    g_mem.attachRomBuffers(&g_romBuf);
    g_mem.setBlockCount(64);
    for (int i = 0; i < 256; i++) {
        memset(g_blocks[i], i, sizeof g_blocks[i]);
        g_mem.attachBlock(i, g_blocks[i]);
    }
    memset(g_rom, 0xA0, sizeof g_rom);
    memset(g_cart, 0xC0, sizeof g_cart);
    g_mem.loadRoms(g_rom, g_cart, sizeof g_cart);
    g_gime.reset();
}
void tearDown() {}

// Programs the reload in the order that starts the timer: only an FF94 write
// reloads it, so FF95 has to be written first (MAME write_gime_register).
static void setTimer(uint16_t reload)
{
    g_gime.write(0xFF95, reload & 0xFF);
    g_gime.write(0xFF94, reload >> 8);
}

// lineTicks until irq() goes high, or -1 within the limit.
static int ticksToIrq(int limit)
{
    for (int i = 1; i <= limit; i++) {
        g_gime.lineTick(false, false);
        if (g_gime.irq()) return i;
    }
    return -1;
}

// ---- memory ----

void test_mmu_write_remaps_memory()
{
    g_gime.write(0xFF90, 0x40);
    g_gime.write(0xFFA0, 0x05);
    TEST_ASSERT_EQUAL_UINT8(5, g_mem.read(0x0000));
}

void test_reset_mmu_is_top_64k()
{
    TEST_ASSERT_EQUAL_UINT8(0x38, g_gime.read(0xFFA0) & 0x3F);
    TEST_ASSERT_EQUAL_UINT8(0x3F, g_gime.read(0xFFA7) & 0x3F);
    TEST_ASSERT_EQUAL_UINT8(0x38, g_gime.read(0xFFA8) & 0x3F);
    TEST_ASSERT_EQUAL_UINT8(0x38, g_mem.read(0x0000));
}

void test_task_select_switches_mmu_set()
{
    g_gime.write(0xFF90, 0x40);
    g_gime.write(0xFFA0, 0x05);
    g_gime.write(0xFFA8, 0x07);
    TEST_ASSERT_EQUAL_UINT8(5, g_mem.read(0x0000));
    g_gime.write(0xFF91, 0x01);
    TEST_ASSERT_EQUAL_UINT8(7, g_mem.read(0x0000));
    g_gime.write(0xFFA8, 0x09);          // the active set remaps at once
    TEST_ASSERT_EQUAL_UINT8(9, g_mem.read(0x0000));
    g_gime.write(0xFFA0, 0x0B);          // the inactive set is only latched
    TEST_ASSERT_EQUAL_UINT8(9, g_mem.read(0x0000));
    g_gime.write(0xFF91, 0x00);
    TEST_ASSERT_EQUAL_UINT8(0x0B, g_mem.read(0x0000));
}

void test_sam_ty_all_ram()
{
    TEST_ASSERT_EQUAL_UINT8(0xA0, g_mem.read(0x8000));
    g_gime.write(0xFFDF, 0);
    TEST_ASSERT_EQUAL_UINT8(0x3C, g_mem.read(0x8000));
    g_gime.write(0xFFDE, 0);
    TEST_ASSERT_EQUAL_UINT8(0xA0, g_mem.read(0x8000));
}

void test_rom_mode_from_ff90()
{
    g_gime.write(0xFF90, 0x03);          // 32K cart
    TEST_ASSERT_EQUAL_UINT8(0xC0, g_mem.read(0x8000));
    g_gime.write(0xFF90, 0x02);          // 32K internal
    TEST_ASSERT_EQUAL_UINT8(0xA0, g_mem.read(0xC000));
}

void test_const_page_bit()
{
    TEST_ASSERT_FALSE(g_gime.constPage());
    g_gime.write(0xFF90, 0x08);
    TEST_ASSERT_TRUE(g_gime.constPage());
}

// ---- SAM ----

void test_fast_clock()
{
    TEST_ASSERT_FALSE(g_gime.fastClock());
    g_gime.write(0xFFD9, 0);
    TEST_ASSERT_TRUE(g_gime.fastClock());
    g_gime.write(0xFFD8, 0);
    TEST_ASSERT_FALSE(g_gime.fastClock());
}

// MAME sam6883_friend_device_interface::update_cpu_clock(): speed = R1|R0 != 0.
void test_fast_clock_r0_also_counts()
{
    g_gime.write(0xFFD7, 0);
    TEST_ASSERT_TRUE(g_gime.fastClock());
    g_gime.write(0xFFD6, 0);
    TEST_ASSERT_FALSE(g_gime.fastClock());
}

void test_sam_vdg_mode_bits()
{
    TEST_ASSERT_EQUAL_UINT8(0, g_gime.samVdgMode());
    g_gime.write(0xFFC1, 0);             // V0
    g_gime.write(0xFFC5, 0);             // V2
    TEST_ASSERT_EQUAL_UINT8(0x05, g_gime.samVdgMode());
    g_gime.write(0xFFC0, 0);
    TEST_ASSERT_EQUAL_UINT8(0x04, g_gime.samVdgMode());
}

void test_sam_video_offset_is_byte_address()
{
    g_gime.write(0xFFC7, 0);             // F0
    TEST_ASSERT_EQUAL_UINT16(0x0200, g_gime.samVideoOffset());
    g_gime.write(0xFFD3, 0);             // F6
    TEST_ASSERT_EQUAL_UINT16(0x8200, g_gime.samVideoOffset());
    g_gime.write(0xFFD2, 0);
    g_gime.write(0xFFC6, 0);
    TEST_ASSERT_EQUAL_UINT16(0, g_gime.samVideoOffset());
}

// ---- interrupts ----

void test_vbord_irq()
{
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_VBORD);
    g_gime.lineTick(false, true);
    TEST_ASSERT_TRUE(g_gime.irq());
    TEST_ASSERT_EQUAL_UINT8(GI_VBORD, g_gime.read(0xFF92));
    TEST_ASSERT_FALSE(g_gime.irq());
    TEST_ASSERT_EQUAL_UINT8(0, g_gime.read(0xFF92));
}

void test_hbord_firq()
{
    g_gime.write(0xFF90, 0x10);
    g_gime.write(0xFF93, GI_HBORD);
    g_gime.lineTick(true, false);
    TEST_ASSERT_TRUE(g_gime.firq());
    TEST_ASSERT_FALSE(g_gime.irq());
    TEST_ASSERT_EQUAL_UINT8(GI_HBORD, g_gime.read(0xFF93));
    TEST_ASSERT_FALSE(g_gime.firq());
}

void test_firq_disabled_by_ff90()
{
    g_gime.write(0xFF93, GI_VBORD);
    g_gime.lineTick(false, true);
    TEST_ASSERT_FALSE(g_gime.firq());
    // The source still latched: turning the master switch on asserts the line.
    g_gime.write(0xFF90, 0x10);
    TEST_ASSERT_TRUE(g_gime.firq());
    g_gime.write(0xFF90, 0x00);
    TEST_ASSERT_FALSE(g_gime.firq());
    TEST_ASSERT_EQUAL_UINT8(GI_VBORD, g_gime.read(0xFF93));
}

void test_edge_ignored_when_source_not_enabled()
{
    g_gime.write(0xFF90, 0x30);
    g_gime.write(0xFF92, GI_TMR);
    g_gime.read(0xFF92);                 // drop the reload-0 pulse, see below
    g_gime.lineTick(false, true);
    TEST_ASSERT_FALSE(g_gime.irq());
    g_gime.write(0xFF92, GI_TMR | GI_VBORD);
    TEST_ASSERT_FALSE(g_gime.irq());     // the missed edge is not remembered
}

void test_disabling_source_clears_pending()
{
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_VBORD | GI_HBORD);
    g_gime.lineTick(true, true);
    TEST_ASSERT_TRUE(g_gime.irq());
    g_gime.write(0xFF92, GI_HBORD);
    TEST_ASSERT_TRUE(g_gime.irq());
    TEST_ASSERT_EQUAL_UINT8(GI_HBORD, g_gime.read(0xFF92));
}

void test_irq_and_firq_latch_independently()
{
    g_gime.write(0xFF90, 0x30);
    g_gime.write(0xFF92, GI_VBORD);
    g_gime.write(0xFF93, GI_VBORD);
    g_gime.lineTick(false, true);
    g_gime.read(0xFF92);
    TEST_ASSERT_FALSE(g_gime.irq());
    TEST_ASSERT_TRUE(g_gime.firq());
}

void test_keyboard_edge_is_ei1()
{
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_EI1);
    g_gime.keyboardEdge();
    TEST_ASSERT_TRUE(g_gime.irq());
    TEST_ASSERT_EQUAL_UINT8(GI_EI1, g_gime.read(0xFF92));
    g_gime.keyboardEdge();               // pulses, so each call is a new edge
    TEST_ASSERT_TRUE(g_gime.irq());
}

// ---- timer ----

// The brief asks for 3 ticks with a reload of 3; MAME's 1986 GIME counts
// reload + 2 (reset_timer, GIME_TYPE_1987 == 0), hence 5.
void test_timer_hsync_source()
{
    setTimer(3);
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_TMR);
    TEST_ASSERT_EQUAL_INT(5, ticksToIrq(10));
    g_gime.read(0xFF92);
    TEST_ASSERT_EQUAL_INT(5, ticksToIrq(10));   // reloads and keeps running
}

// The brief asks for 2 ticks with a reload of 455. 227.5 ticks per line, so
// 453 + 2 = 455 ticks takes exactly 2 lines and 455 + 2 spills into the third.
void test_timer_fast_source()
{
    g_gime.write(0xFF91, 0x20);
    setTimer(453);
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_TMR);
    TEST_ASSERT_EQUAL_INT(2, ticksToIrq(10));

    g_gime.read(0xFF92);
    setTimer(455);
    TEST_ASSERT_EQUAL_INT(3, ticksToIrq(10));
}

void test_timer_fast_source_expires_within_a_line()
{
    g_gime.write(0xFF91, 0x20);
    setTimer(1);
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_TMR);
    TEST_ASSERT_EQUAL_INT(1, ticksToIrq(1));
    g_gime.read(0xFF92);
    TEST_ASSERT_EQUAL_INT(1, ticksToIrq(1));
}

void test_timer_zero_stops()
{
    setTimer(3);
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_TMR);
    setTimer(0);
    TEST_ASSERT_EQUAL_INT(-1, ticksToIrq(5000));
}

// write_gime_register: with reload 0, changing the TMR enable pulses the source.
void test_timer_zero_enable_write_pulses_tmr()
{
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_TMR);
    TEST_ASSERT_TRUE(g_gime.irq());
    TEST_ASSERT_EQUAL_UINT8(GI_TMR, g_gime.read(0xFF92));
    g_gime.write(0xFF92, GI_TMR);        // unchanged enable: no pulse
    TEST_ASSERT_FALSE(g_gime.irq());
    g_gime.write(0xFF92, 0x00);          // disabling: pulse finds nothing enabled
    TEST_ASSERT_FALSE(g_gime.irq());
}

void test_timer_no_enable_pulse_when_running()
{
    setTimer(100);
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_TMR);
    TEST_ASSERT_FALSE(g_gime.irq());
}

void test_timer_ff95_write_does_not_reload()
{
    g_gime.write(0xFF95, 3);             // stays stopped until FF94 is written
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_TMR);
    g_gime.read(0xFF92);                 // the reload-0 enable pulse
    TEST_ASSERT_EQUAL_INT(-1, ticksToIrq(50));
    g_gime.write(0xFF94, 0);
    TEST_ASSERT_EQUAL_INT(5, ticksToIrq(10));
}

void test_timer_ff95_change_applies_at_next_expiry()
{
    setTimer(1);
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_TMR);
    g_gime.write(0xFF95, 8);
    TEST_ASSERT_EQUAL_INT(3, ticksToIrq(20));   // still the old count
    g_gime.read(0xFF92);
    TEST_ASSERT_EQUAL_INT(10, ticksToIrq(20));  // picked up on the reload
}

void test_timer_ff94_uses_low_nibble_and_restarts()
{
    setTimer(0x0F02);                    // 3842 lines
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_TMR);
    TEST_ASSERT_EQUAL_INT(-1, ticksToIrq(100));
    g_gime.write(0xFF95, 1);
    g_gime.write(0xFF94, 0xF0);          // high nibble ignored: reload is 1
    TEST_ASSERT_EQUAL_INT(3, ticksToIrq(10));
}

void test_timer_source_change_restarts()
{
    setTimer(3);
    g_gime.write(0xFF90, 0x20);
    g_gime.write(0xFF92, GI_TMR);
    TEST_ASSERT_EQUAL_INT(-1, ticksToIrq(4));
    g_gime.write(0xFF91, 0x20);          // fast source, full count again
    g_gime.write(0xFF91, 0x00);          // and back: another full count
    TEST_ASSERT_EQUAL_INT(5, ticksToIrq(10));
}

void test_timer_expiry_toggles_blink()
{
    setTimer(1);
    TEST_ASSERT_FALSE(g_gime.blink());
    for (int i = 0; i < 3; i++) g_gime.lineTick(false, false);
    TEST_ASSERT_TRUE(g_gime.blink());
    for (int i = 0; i < 3; i++) g_gime.lineTick(false, false);
    TEST_ASSERT_FALSE(g_gime.blink());
}

// ---- register file ----

void test_palette_6bit()
{
    g_gime.write(0xFFB3, 0xFF);
    TEST_ASSERT_EQUAL_UINT8(0x3F, g_gime.palette()[3]);
}

void test_regs_exposed()
{
    g_gime.write(0xFF98, 0x83);
    g_gime.write(0xFF9F, 0x12);
    TEST_ASSERT_EQUAL_UINT8(0x83, g_gime.regs()[0x08]);
    TEST_ASSERT_EQUAL_UINT8(0x12, g_gime.regs()[0x0F]);
}

void test_reads_merge_floating_bus()
{
    g_gime.setFloatingBus(0xFF);
    g_gime.write(0xFFA1, 0x05);
    g_gime.write(0xFFB1, 0x00);
    TEST_ASSERT_EQUAL_UINT8(0xC5, g_gime.read(0xFFA1));   // MMU: 6 bits + floating
    TEST_ASSERT_EQUAL_UINT8(0xC0, g_gime.read(0xFFB1));   // palette: 6 bits + floating
    g_gime.setFloatingBus(0x5A);
    TEST_ASSERT_EQUAL_UINT8(0x5A, g_gime.read(0xFF98));   // write-only register
    TEST_ASSERT_EQUAL_UINT8(0x5A, g_gime.read(0xFFD9));   // SAM
}

void test_write_above_sam_ignored()
{
    g_gime.write(0xFFE1, 0xFF);
    TEST_ASSERT_EQUAL_UINT16(0, g_gime.samVideoOffset());
    TEST_ASSERT_EQUAL_UINT8(0, g_gime.samVdgMode());
    TEST_ASSERT_FALSE(g_gime.fastClock());
}

void test_reset_clears_state()
{
    g_gime.write(0xFF90, 0x60);
    g_gime.write(0xFFA0, 0x05);
    g_gime.write(0xFFB0, 0x3F);
    g_gime.write(0xFFD9, 0);
    g_gime.write(0xFF92, GI_VBORD);
    g_gime.lineTick(false, true);
    g_gime.reset();
    TEST_ASSERT_FALSE(g_gime.irq());
    TEST_ASSERT_FALSE(g_gime.fastClock());
    TEST_ASSERT_EQUAL_UINT8(0, g_gime.regs()[0]);
    TEST_ASSERT_EQUAL_UINT8(0, g_gime.palette()[0]);
    TEST_ASSERT_EQUAL_UINT8(0x38, g_mem.read(0x0000));
}

// ---- geometry: MAME top border + body, reached in mc6847 next_scanline ----

void test_vblank_start_line()
{
    TEST_ASSERT_EQUAL_INT(217, g_gime.vblankStartLine());  // reset: 25 + 192
    g_gime.write(0xFF99, 0x00);
    TEST_ASSERT_EQUAL_INT(217, g_gime.vblankStartLine());
    g_gime.write(0xFF99, 0x20);
    TEST_ASSERT_EQUAL_INT(223, g_gime.vblankStartLine());  // 23 + 200
    g_gime.write(0xFF99, 0x60);
    TEST_ASSERT_EQUAL_INT(233, g_gime.vblankStartLine());  // 8 + 225
}

void test_vblank_start_line_ignores_other_ff99_bits_and_legacy_mode()
{
    g_gime.write(0xFF99, 0x60 | 0x1F);
    TEST_ASSERT_EQUAL_INT(233, g_gime.vblankStartLine());
    g_gime.write(0xFF90, 0x80);                            // CoCo-compatible video
    TEST_ASSERT_EQUAL_INT(233, g_gime.vblankStartLine());
}

void test_vblank_start_line_never_for_infinite_mode()
{
    g_gime.write(0xFF99, 0x40);
    TEST_ASSERT_EQUAL_INT(-1, g_gime.vblankStartLine());
}

// ---- 512K or 2 MB ----

void test_512k_mmu_bits_7_6_ignored()
{
    g_gime.write(0xFF90, 0x40);
    g_gime.write(0xFFA0, 0xC5);
    TEST_ASSERT_EQUAL_UINT8(0x05, g_mem.read(0x0000));
}

void test_2m_mmu_uses_all_eight_bits()
{
    g_mem.setBlockCount(256);
    g_gime.reset();
    g_gime.write(0xFF90, 0x40);
    g_gime.write(0xFFA0, 0xC5);
    g_gime.write(0xFFA1, 0x45);
    g_gime.write(0xFFA2, 0x05);
    TEST_ASSERT_EQUAL_UINT8(0xC5, g_mem.read(0x0000));
    TEST_ASSERT_EQUAL_UINT8(0x45, g_mem.read(0x2000));
    TEST_ASSERT_EQUAL_UINT8(0x05, g_mem.read(0x4000));
    // The other task's set too.
    g_gime.write(0xFFA8, 0x87);
    g_gime.write(0xFF91, 0x01);
    TEST_ASSERT_EQUAL_UINT8(0x87, g_mem.read(0x0000));
}

// At 512K, MAME read_mmu_register(): 6 bits, the rest the floating bus.
void test_512k_mmu_reads_back_six_bits_and_floating()
{
    g_gime.write(0xFFA3, 0xC5);
    g_gime.setFloatingBus(0x00);
    TEST_ASSERT_EQUAL_HEX8(0x05, g_gime.read(0xFFA3));
    g_gime.setFloatingBus(0x80);
    TEST_ASSERT_EQUAL_HEX8(0x85, g_gime.read(0xFFA3));
    g_gime.setFloatingBus(0xFF);
    TEST_ASSERT_EQUAL_HEX8(0xC5, g_gime.read(0xFFA3));
}

// At 2M, all 8 bits as written, whatever the floating bus (VCC GimeRead, XRoar
// tcc1014_read_mmu). NitrOS-9 gshell reads a task's MMU byte back to find a block.
void test_2m_mmu_reads_back_all_eight_bits()
{
    g_mem.setBlockCount(256);
    g_gime.reset();
    g_gime.write(0xFFA0, 0xF8);
    g_gime.write(0xFFAF, 0xC5);
    for (uint8_t bus : {0x00, 0x80, 0xFF}) {
        g_gime.setFloatingBus(bus);
        TEST_ASSERT_EQUAL_HEX8(0xF8, g_gime.read(0xFFA0));
        TEST_ASSERT_EQUAL_HEX8(0xC5, g_gime.read(0xFFAF));
        TEST_ASSERT_EQUAL_HEX8(0x38, g_gime.read(0xFFA8));   // reset value
    }
}

// FF9B is stored; at 2 MB its bits 5-4 wrap away, so the CPU's map never moves.
void test_ff9b_does_not_move_the_cpu_map()
{
    for (uint32_t blocks : {64u, 256u}) {
        g_mem.setBlockCount(blocks);
        g_gime.reset();
        g_gime.write(0xFF90, 0x40);
        g_gime.write(0xFF9B, 0x33);
        g_gime.write(0xFFA0, 0x85);
        TEST_ASSERT_EQUAL_UINT8(blocks == 256 ? 0x85 : 0x05, g_mem.read(0x0000));
        TEST_ASSERT_EQUAL_HEX8(0x33, g_gime.regs()[0xB]);
    }
}

// MAME record_scanline_res(): FF9B bits 3-0 latched per line for the video's 512K bank.
void test_record_line_carries_the_ff9b_bank()
{
    LineState ls{};
    g_gime.write(0xFF9B, 0x32);
    g_gime.recordLine(0, ls, 0);
    TEST_ASSERT_EQUAL_HEX8(0x02, ls.bank);
    g_gime.write(0xFF9B, 0x0D);
    g_gime.recordLine(1, ls, 0);
    TEST_ASSERT_EQUAL_HEX8(0x0D, ls.bank);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_mmu_write_remaps_memory);
    RUN_TEST(test_reset_mmu_is_top_64k);
    RUN_TEST(test_task_select_switches_mmu_set);
    RUN_TEST(test_sam_ty_all_ram);
    RUN_TEST(test_rom_mode_from_ff90);
    RUN_TEST(test_const_page_bit);
    RUN_TEST(test_fast_clock);
    RUN_TEST(test_fast_clock_r0_also_counts);
    RUN_TEST(test_sam_vdg_mode_bits);
    RUN_TEST(test_sam_video_offset_is_byte_address);
    RUN_TEST(test_vbord_irq);
    RUN_TEST(test_hbord_firq);
    RUN_TEST(test_firq_disabled_by_ff90);
    RUN_TEST(test_edge_ignored_when_source_not_enabled);
    RUN_TEST(test_disabling_source_clears_pending);
    RUN_TEST(test_irq_and_firq_latch_independently);
    RUN_TEST(test_keyboard_edge_is_ei1);
    RUN_TEST(test_timer_hsync_source);
    RUN_TEST(test_timer_fast_source);
    RUN_TEST(test_timer_fast_source_expires_within_a_line);
    RUN_TEST(test_timer_zero_stops);
    RUN_TEST(test_timer_zero_enable_write_pulses_tmr);
    RUN_TEST(test_timer_no_enable_pulse_when_running);
    RUN_TEST(test_timer_ff95_write_does_not_reload);
    RUN_TEST(test_timer_ff95_change_applies_at_next_expiry);
    RUN_TEST(test_timer_ff94_uses_low_nibble_and_restarts);
    RUN_TEST(test_timer_source_change_restarts);
    RUN_TEST(test_timer_expiry_toggles_blink);
    RUN_TEST(test_palette_6bit);
    RUN_TEST(test_regs_exposed);
    RUN_TEST(test_reads_merge_floating_bus);
    RUN_TEST(test_write_above_sam_ignored);
    RUN_TEST(test_reset_clears_state);
    RUN_TEST(test_vblank_start_line);
    RUN_TEST(test_vblank_start_line_ignores_other_ff99_bits_and_legacy_mode);
    RUN_TEST(test_vblank_start_line_never_for_infinite_mode);
    RUN_TEST(test_512k_mmu_bits_7_6_ignored);
    RUN_TEST(test_2m_mmu_uses_all_eight_bits);
    RUN_TEST(test_512k_mmu_reads_back_six_bits_and_floating);
    RUN_TEST(test_2m_mmu_reads_back_all_eight_bits);
    RUN_TEST(test_ff9b_does_not_move_the_cpu_map);
    RUN_TEST(test_record_line_carries_the_ff9b_bank);
    return UNITY_END();
}
