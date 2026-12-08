// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_coco3/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: the CoCo 3 machine (frame timing, IRQs, bus).
// ============================================================================
#include <unity.h>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>
#include <algorithm>
#include "emu/clear_pacer.h"
#include "emu/trace_ring.h"
#include "emu/coco3.h"
#include "emu/jvc.h"
#include "emu/wd1793.h"

using namespace emu;

static uint8_t g_blocks[256][0x2000];   // 2 MB: every block the 2M mode has
static uint8_t g_rom[0x8000];
static uint8_t g_cart[0x2000];
static Coco3   g_m;
static RomBuffers g_romBuf;

static void put(uint16_t off, std::initializer_list<uint8_t> bytes)
{
    for (uint8_t b : bytes) g_rom[off++] = b;
}

static void drainAudio()
{
    uint8_t s;
    while (g_m.audio.pop(s)) {}
}

// $8000 = ROM offset 0 in the default mode. Reset vector goes there.
static void bootTiny()
{
    g_m.loadRoms(g_rom, g_cart);
    g_m.reset(true);
    drainAudio();
}

void setUp()
{
    g_m.attachRomBuffers(&g_romBuf);
    for (int i = 0; i < 256; i++) g_m.attachRam(i, g_blocks[i]);
    g_m.setRamBlocks(64);
    g_m.setCpuModel(CpuModel::MC6809);
    memset(g_rom, 0x12, sizeof g_rom);          // NOP
    memset(g_cart, 0x12, sizeof g_cart);
    put(0x0000, {0x20, 0xFE});                  // BRA *
    put(0x7FFE, {0x80, 0x00});
    g_m.attachPak(nullptr, 0, PakKind::None);
    g_m.fdc = nullptr;
    g_m.setBeckerEnabled(false);
    g_m.becker.setLinkUp(false);
    g_m.becker.clearReset();
    g_m.keys.clear();
    g_m.joy.buttons = 0;
    for (int i = 0; i < 4; i++) g_m.joy.axis[i] = 0;
    bootTiny();
}
void tearDown() {}

// --- brief tests -----------------------------------------------------------

void test_frame_cycle_count_normal()
{
    g_m.runFrame();
    TEST_ASSERT_INT_WITHIN(6, 14901, int(g_m.cpuCyclesLastFrame));
}

void test_frame_cycle_count_fast()
{
    g_m.write(0xFFD9, 0);
    g_m.runFrame();
    TEST_ASSERT_INT_WITHIN(6, 29802, int(g_m.cpuCyclesLastFrame));
}

void test_frame_count_increments()
{
    const uint64_t before = g_m.frameCount;
    g_m.runFrame();
    g_m.runFrame();
    TEST_ASSERT_EQUAL_UINT64(before + 2, g_m.frameCount);
}

// IRQ handler increments $0200 (RAM, block 0x38) and acknowledges at $FF02.
static void loadIrqProgram()
{
    put(0x0000, {
        0x10, 0xCE, 0x10, 0x00,     // LDS #$1000
        0x86, 0x05,                 // LDA #$05: CB1 IRQ on, high-to-low, data register
        0xB7, 0xFF, 0x03,           // STA $FF03
        0x1C, 0xEF,                 // ANDCC #$EF
        0x20, 0xFE,                 // BRA *
    });
    put(0x0100, {
        0x7C, 0x02, 0x00,           // INC $0200
        0xB6, 0xFF, 0x02,           // LDA $FF02
        0x3B,                       // RTI
    });
    put(0x7FF8, {0x81, 0x00});      // IRQ vector
}

void test_vsync_irq_through_pia0()
{
    loadIrqProgram();
    bootTiny();
    for (int f = 1; f <= 5; f++) {
        g_m.runFrame();
        TEST_ASSERT_EQUAL_UINT8(f, g_blocks[0x38][0x200]);
    }
}

void test_constant_page()
{
    g_blocks[0x3F][0x1E10] = 0xA5;
    g_blocks[0x10][0x1E10] = 0x5A;
    // MMU on, slot 7 points elsewhere, constant page off: follows the MMU.
    g_m.write(0xFFA7, 0x10);
    g_m.write(0xFF90, 0x40);
    TEST_ASSERT_EQUAL_UINT8(0x5A, g_m.read(0xFE10));
    // Constant page wins over the MMU.
    g_m.write(0xFF90, 0x48);
    TEST_ASSERT_EQUAL_UINT8(0xA5, g_m.read(0xFE10));
    // and writes land in the same RAM, even with ROM mapped everywhere else.
    g_m.write(0xFE11, 0x77);
    TEST_ASSERT_EQUAL_UINT8(0x77, g_blocks[0x3F][0x1E11]);
    g_m.write(0xFF90, 0x08);
    TEST_ASSERT_EQUAL_UINT8(0xA5, g_m.read(0xFE10));
}

// Task 54: the Debug screen's read. What read() gives, through the MMU and the constant page,
// the ROM vectors included; the I/O page $FF00-$FFDF is not read, so no flag is touched.
void test_peek_reads_as_the_cpu_with_no_side_effects()
{
    g_blocks[0x10][0x0123] = 0x42;
    g_blocks[0x3F][0x1E10] = 0xA5;
    g_m.write(0xFFA0, 0x10);                    // task 0, $0000-$1FFF: block 0x10
    g_m.write(0xFF90, 0x40);                    // MMU on
    uint8_t v = 0;
    TEST_ASSERT_TRUE(g_m.peek(0x0123, &v));
    TEST_ASSERT_EQUAL_UINT8(0x42, v);
    TEST_ASSERT_EQUAL_UINT8(g_m.read(0x0123), v);
    for (uint32_t a : {0x8000u, 0xC000u, 0xFDFFu, 0xFE10u, 0xFFE0u, 0xFFFEu, 0xFFFFu}) {
        TEST_ASSERT_TRUE(g_m.peek(uint16_t(a), &v));
        TEST_ASSERT_EQUAL_UINT8(g_m.read(uint16_t(a)), v);
    }
    g_m.write(0xFF90, 0x48);                    // the constant page
    TEST_ASSERT_TRUE(g_m.peek(0xFE10, &v));
    TEST_ASSERT_EQUAL_UINT8(0xA5, v);
    v = 0x99;
    for (uint32_t a = 0xFF00; a < 0xFFE0; a++) TEST_ASSERT_FALSE(g_m.peek(uint16_t(a), &v));
    TEST_ASSERT_EQUAL_UINT8(0x99, v);           // untouched

    // A VSYNC flag in PIA0: a read of $FF02 clears it, a peek leaves it.
    g_m.write(0xFF90, 0x40);
    g_m.write(0xFF03, 0x04);                    // CB1 high-to-low, IRQ off, data register
    g_m.runFrame();
    TEST_ASSERT_TRUE(g_m.read(0xFF03) & 0x80);
    TEST_ASSERT_FALSE(g_m.peek(0xFF02, &v));
    TEST_ASSERT_TRUE(g_m.read(0xFF03) & 0x80);
    g_m.read(0xFF02);
    TEST_ASSERT_FALSE(g_m.read(0xFF03) & 0x80);
}

static void selectMux(bool sel1, bool sel2)
{
    g_m.write(0xFF01, sel1 ? 0x3C : 0x34);
    g_m.write(0xFF03, sel2 ? 0x3C : 0x34);
}

static void dacOut(uint8_t v)
{
    g_m.write(0xFF21, 0x30);    // DDR selected
    g_m.write(0xFF20, 0xFF);
    g_m.write(0xFF21, 0x34);
    g_m.write(0xFF20, v);
}

void test_dac_sample()
{
    selectMux(false, false);
    dacOut(0xFC);
    g_m.write(0xFF23, 0x3C);    // CB2 high: sound enabled
    drainAudio();
    g_m.runFrame();
    TEST_ASSERT_EQUAL_size_t(262, g_m.audio.size());
    uint8_t s;
    for (int i = 0; i < 262; i++) {
        TEST_ASSERT_TRUE(g_m.audio.pop(s));
        TEST_ASSERT_EQUAL_UINT8(0xFC, s);
    }
}

// --- sound routing per MAME coco3.cpp / mc14529.cpp ------------------------

static uint8_t oneFrameSample()
{
    drainAudio();
    g_m.runFrame();
    uint8_t s = 0, last = 0;
    while (g_m.audio.pop(s)) last = s;
    return last;
}

void test_sound_other_mux_channels_are_silent()
{
    dacOut(0xFC);
    g_m.write(0xFF23, 0x3C);
    selectMux(true, false);     // cassette, none loaded
    TEST_ASSERT_EQUAL_UINT8(kAudioIdle, oneFrameSample());
    selectMux(false, true);     // cartridge SND
    TEST_ASSERT_EQUAL_UINT8(kAudioIdle, oneFrameSample());
    selectMux(true, true);      // grounded
    TEST_ASSERT_EQUAL_UINT8(kAudioIdle, oneFrameSample());
}

void test_sound_inhibit_holds_last_value()
{
    selectMux(false, false);
    dacOut(0x80);
    g_m.write(0xFF23, 0x3C);
    TEST_ASSERT_EQUAL_UINT8(0x80, oneFrameSample());
    g_m.write(0xFF23, 0x34);    // CB2 low: mux inhibited
    dacOut(0xFC);
    TEST_ASSERT_EQUAL_UINT8(0x80, oneFrameSample());
    g_m.write(0xFF23, 0x3C);
    TEST_ASSERT_EQUAL_UINT8(0xFC, oneFrameSample());
}

void test_single_bit_sound_ignores_enable_and_mux()
{
    selectMux(true, true);
    g_m.write(0xFF23, 0x30);    // DDR selected, CB2 low
    g_m.write(0xFF22, 0x02);
    g_m.write(0xFF23, 0x34);
    g_m.write(0xFF22, 0x02);
    TEST_ASSERT_EQUAL_UINT8(0xFF, oneFrameSample());        // on top of the idle level, clipped
    g_m.write(0xFF22, 0x00);
    TEST_ASSERT_EQUAL_UINT8(kAudioIdle, oneFrameSample());
}

// PA comes out of reset high, which is 0xFC on the DAC, but the mux is on a silent channel.
void test_reset_is_at_the_idle_level()
{
    g_m.reset(false);
    TEST_ASSERT_EQUAL_UINT8(kAudioIdle, oneFrameSample());
}

// --- bus decode ------------------------------------------------------------

void test_vectors_always_internal_rom()
{
    put(0x7FE5, {0xC3});
    g_blocks[0x3F][0x1FE5] = 0x11;
    g_cart[0x1FE5] = 0x22;
    bootTiny();
    TEST_ASSERT_EQUAL_UINT8(0xC3, g_m.read(0xFFE5));
    g_m.write(0xFFDF, 0);       // TY: all RAM
    TEST_ASSERT_EQUAL_UINT8(0xC3, g_m.read(0xFFE5));
    g_m.write(0xFFDE, 0);
    g_m.write(0xFF90, 0x43);    // MMU on, all cart
    g_m.write(0xFFA7, 0x00);
    TEST_ASSERT_EQUAL_UINT8(0xC3, g_m.read(0xFFE5));
    g_m.write(0xFFE5, 0x99);    // ignored
    TEST_ASSERT_EQUAL_UINT8(0xC3, g_m.read(0xFFE5));
    TEST_ASSERT_EQUAL_UINT8(0x00, g_blocks[0x00][0x1FE5]);
}

void test_reset_reads_vector_from_rom()
{
    put(0x7FFE, {0x83, 0x21});
    bootTiny();
    TEST_ASSERT_EQUAL_HEX16(0x8321, g_m.cpu.r.pc);
}

void test_hard_reset_clears_ram_soft_keeps_it()
{
    g_blocks[0x05][0x10] = 0x5A;
    g_m.reset(false);
    TEST_ASSERT_EQUAL_UINT8(0x5A, g_blocks[0x05][0x10]);
    g_m.reset(true);
    TEST_ASSERT_EQUAL_UINT8(0x00, g_blocks[0x05][0x10]);
}

void test_gime_range_routed()
{
    g_m.write(0xFFA1, 0x05);
    TEST_ASSERT_EQUAL_UINT8(0x05, g_m.read(0xFFA1) & 0x3F);
}

void test_unmapped_io_reads_floating_writes_ignored()
{
    const uint8_t fl = g_m.read(0xFFFF);
    TEST_ASSERT_EQUAL_UINT8(fl, g_m.read(0xFF30));
    TEST_ASSERT_EQUAL_UINT8(fl, g_m.read(0xFF70));
    TEST_ASSERT_EQUAL_UINT8(fl, g_m.read(0xFF8F));
    g_m.write(0xFF40, 0x12);
    g_m.write(0xFF70, 0x12);
    // MAME cococart.cpp scs_read: an empty slot reads 0 in the SCS range.
    g_m.write(0xFF90, 0x04);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF40));
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF5F));
}

void test_pia_decode_matches_mame_map()
{
    // MAME coco3.cpp maps FF00-FF0F and FF20-FF2F only.
    g_m.write(0xFF05, 0x34);                                 // mirrors FF01
    TEST_ASSERT_EQUAL_UINT8(0x34, g_m.read(0xFF01));
    g_m.write(0xFF25, 0x35);
    TEST_ASSERT_EQUAL_UINT8(0x35, g_m.read(0xFF21));
    g_m.write(0xFF11, 0x00);                                 // unmapped
    g_m.write(0xFF31, 0x00);
    TEST_ASSERT_EQUAL_UINT8(0x34, g_m.read(0xFF01));
    TEST_ASSERT_EQUAL_UINT8(0x35, g_m.read(0xFF21));
    const uint8_t fl = g_m.read(0xFFFF);
    TEST_ASSERT_EQUAL_UINT8(fl, g_m.read(0xFF11));
    TEST_ASSERT_EQUAL_UINT8(fl, g_m.read(0xFF31));
}

// --- wiring ----------------------------------------------------------------

void test_pia_irq_line_drops_on_acknowledge_read()
{
    // A pending IRQ that software clears by reading must not retrigger:
    // handler counts entries, so a stuck line would count far beyond 1.
    loadIrqProgram();
    bootTiny();
    g_m.runFrame();
    TEST_ASSERT_EQUAL_UINT8(1, g_blocks[0x38][0x200]);
}

void test_pia1_firq_line()
{
    put(0x0000, {
        0x10, 0xCE, 0x10, 0x00,     // LDS #$1000
        0x1C, 0xBF,                 // ANDCC #$BF
        0x20, 0xFE,                 // BRA *
    });
    put(0x7FF6, {0x81, 0x00});
    put(0x0100, {0x7C, 0x02, 0x01, 0x3B});  // INC $0201; RTI (no ack: reasserts)
    bootTiny();
    g_m.pia1.setCb1(true);
    g_m.write(0xFF23, 0x07);        // CB1 IRQ on rising edge, data register
    g_m.pia1.setCb1(false);
    g_m.pia1.setCb1(true);
    g_m.runFrame();
    TEST_ASSERT_TRUE(g_blocks[0x38][0x201] > 1);
    g_m.read(0xFF22);               // acknowledge: line must drop with the read
    g_m.runFrame();                 // a handler already entered may still count
    const uint8_t n = g_blocks[0x38][0x201];
    g_m.runFrame();
    TEST_ASSERT_EQUAL_UINT8(n, g_blocks[0x38][0x201]);
}

void test_gime_irq_acknowledge_drops_line()
{
    put(0x0000, {
        0x10, 0xCE, 0x10, 0x00,     // LDS #$1000
        0x86, 0x20, 0xB7, 0xFF, 0x90,   // FF90: GIME IRQ enable
        0x86, 0x08, 0xB7, 0xFF, 0x92,   // FF92: VBORD
        0x1C, 0xEF,                     // ANDCC #$EF
        0x20, 0xFE,
    });
    put(0x0100, {0x7C, 0x02, 0x02, 0xB6, 0xFF, 0x92, 0x3B});  // INC; LDA $FF92; RTI
    put(0x7FF8, {0x81, 0x00});
    bootTiny();
    g_m.runFrame();
    g_m.runFrame();
    TEST_ASSERT_EQUAL_UINT8(2, g_blocks[0x38][0x202]);
}

void test_keyboard_scan_reaches_pia0()
{
    // PIA0 PB output, PA input: strobe column 0 low, A is row 0 col 1.
    g_m.write(0xFF03, 0x30);
    g_m.write(0xFF02, 0xFF);
    g_m.write(0xFF03, 0x34);
    g_m.write(0xFF01, 0x34);
    g_m.write(0xFF02, 0xFD);
    TEST_ASSERT_EQUAL_HEX8(0x7F, g_m.read(0xFF00) & 0x7F);
    g_m.keys.press(CocoKey::A);
    g_m.runFrame();                                 // once per line
    TEST_ASSERT_EQUAL_HEX8(0x7E, g_m.read(0xFF00) & 0x7F);
    g_m.write(0xFF02, 0xFF);                        // on port write
    TEST_ASSERT_EQUAL_HEX8(0x7F, g_m.read(0xFF00) & 0x7F);
}

void test_keyboard_edge_on_press_and_release()
{
    g_m.write(0xFF90, 0x20);
    g_m.write(0xFF92, GI_EI1);
    g_m.read(0xFF92);
    g_m.runFrame();
    TEST_ASSERT_EQUAL_UINT8(0, g_m.read(0xFF92));
    g_m.keys.press(CocoKey::A);
    g_m.runFrame();
    TEST_ASSERT_EQUAL_UINT8(GI_EI1, g_m.read(0xFF92));
    g_m.runFrame();                                 // no change: no edge
    TEST_ASSERT_EQUAL_UINT8(0, g_m.read(0xFF92));
    g_m.keys.release(CocoKey::A);
    g_m.runFrame();
    TEST_ASSERT_EQUAL_UINT8(GI_EI1, g_m.read(0xFF92));
}

void test_joystick_mux_and_comparator()
{
    g_m.joy.axis[0] = 10;   // RX
    g_m.joy.axis[1] = 20;   // RY
    g_m.joy.axis[2] = 30;   // LX
    g_m.joy.axis[3] = 40;   // LY
    const struct { bool s1, s2; uint8_t val; } cases[] = {
        {false, false, 10}, {true, false, 20}, {false, true, 30}, {true, true, 40},
    };
    for (const auto& c : cases) {
        selectMux(c.s1, c.s2);
        dacOut(uint8_t(c.val << 2));                    // axis >= dac: high
        TEST_ASSERT_EQUAL_HEX8(0x80, g_m.read(0xFF00) & 0x80);
        dacOut(uint8_t((c.val + 1) << 2));              // axis < dac: low
        TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF00) & 0x80);
    }
}

// MAME fires VBORD on entering the bottom border: after line 216 in the 192-line
// geometry, on the same tick as that line's HBORD. Counts HBORD flags until
// VBORD shows up; the final read covers a tick landing between the two polls.
void test_vbord_on_expected_line()
{
    const uint8_t prog[] = {
        0x86, 0x08,             // LDA #$08
        0xB7, 0xFF, 0x92,       // STA $FF92
        0x86, 0x10,             // LDA #$10
        0xB7, 0xFF, 0x93,       // STA $FF93
        0x8E, 0x00, 0x00,       // LDX #0
        0xB6, 0xFF, 0x93,       // loop: LDA $FF93
        0x27, 0x02,             // BEQ +2
        0x30, 0x01,             // LEAX 1,X
        0xB6, 0xFF, 0x92,       // LDA $FF92
        0x27, 0xF4,             // BEQ loop
        0xB6, 0xFF, 0x93,       // LDA $FF93
        0x27, 0x02,             // BEQ +2
        0x30, 0x01,             // LEAX 1,X
        0xBF, 0x10, 0x00,       // STX $1000
        0x20, 0xFE,             // BRA *
    };
    memcpy(g_rom, prog, sizeof prog);
    bootTiny();
    g_m.runFrame();
    TEST_ASSERT_EQUAL_UINT(217, (unsigned(g_m.read(0x1000)) << 8) | g_m.read(0x1001));
}

// MAME pia1_pa_w -> pia0_pa7_w: a DAC write only re-evaluates the comparator.
void test_dac_write_does_not_scan_keyboard()
{
    g_m.write(0xFF90, 0x20);
    g_m.write(0xFF92, GI_EI1);
    g_m.read(0xFF92);
    g_m.write(0xFF03, 0x30);
    g_m.write(0xFF02, 0xFF);
    g_m.write(0xFF03, 0x34);
    g_m.write(0xFF01, 0x34);
    g_m.write(0xFF02, 0xFD);
    g_m.joy.axis[0] = 10;       // FF01/FF03 above leave the mux at address 0
    dacOut(uint8_t(10 << 2));
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_m.read(0xFF00));

    g_m.keys.press(CocoKey::A);
    dacOut(uint8_t(11 << 2));
    // Comparator moved; the key is not seen, nor does its edge reach the GIME.
    TEST_ASSERT_EQUAL_HEX8(0x7F, g_m.read(0xFF00));
    TEST_ASSERT_EQUAL_UINT8(0, g_m.read(0xFF92));
    g_m.keys.release(CocoKey::A);
}

void test_mux_change_does_not_scan_keyboard()
{
    g_m.write(0xFF90, 0x20);
    g_m.write(0xFF92, GI_EI1);
    g_m.read(0xFF92);
    g_m.joy.axis[0] = 63;
    g_m.joy.axis[1] = 0;
    dacOut(uint8_t(10 << 2));
    selectMux(false, false);
    TEST_ASSERT_EQUAL_HEX8(0x80, g_m.read(0xFF00) & 0x80);
    g_m.keys.press(CocoKey::A);
    selectMux(true, false);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF00) & 0x80);
    TEST_ASSERT_EQUAL_UINT8(0, g_m.read(0xFF92));
    g_m.keys.release(CocoKey::A);
}

void test_joystick_button_pulls_pa()
{
    g_m.write(0xFF01, 0x34);
    g_m.joy.buttons = 0x01;
    g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF00) & 0x01);
}

void test_ram_size_sense_follows_pia0_pb6()
{
    // MAME pia1_pb_r: PB2 = RAM >= 32K && PIA0 PB6.
    g_m.write(0xFF03, 0x30);
    g_m.write(0xFF02, 0xFF);
    g_m.write(0xFF03, 0x34);
    g_m.write(0xFF23, 0x34);        // PIA1 data reg, all input
    g_m.write(0xFF02, 0x40);
    TEST_ASSERT_EQUAL_HEX8(0x04, g_m.read(0xFF22) & 0x04);
    g_m.write(0xFF02, 0x00);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF22) & 0x04);
}

void test_reset_syncs_mux_and_dac()
{
    // PIA reset: PA pulled high (DAC 0x3F), CA2 high, CB2 no call: mux address 1.
    g_m.joy.axis[0] = 0;
    g_m.joy.axis[1] = 63;
    g_m.reset(false);
    g_m.write(0xFF01, 0x04);        // data register; leaves CA2 as a pulled-up input
    TEST_ASSERT_EQUAL_HEX8(0x80, g_m.read(0xFF00) & 0x80);
    g_m.joy.axis[1] = 62;
    g_m.reset(false);
    g_m.write(0xFF01, 0x04);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF00) & 0x80);
}

void test_audio_ring_drop_when_full()
{
    AudioRing<4> r;
    uint8_t v;
    TEST_ASSERT_FALSE(r.pop(v));
    for (uint8_t i = 0; i < 4; i++) TEST_ASSERT_TRUE(r.push(i));
    TEST_ASSERT_FALSE(r.push(9));
    TEST_ASSERT_EQUAL_size_t(4, r.size());
    for (uint8_t i = 0; i < 4; i++) {
        TEST_ASSERT_TRUE(r.pop(v));
        TEST_ASSERT_EQUAL_UINT8(i, v);
    }
    TEST_ASSERT_EQUAL_size_t(0, r.size());
}


// --- FD-502 ----------------------------------------------------------------

struct TestDisk : DiskBackend {
    std::vector<uint8_t> d;
    uint32_t size() const override { return uint32_t(d.size()); }
    bool readAt(uint32_t off, uint8_t* b, uint32_t n) override {
        if (uint64_t(off) + n > d.size()) return false;
        memcpy(b, &d[off], n);
        return true;
    }
    bool writeAt(uint32_t off, const uint8_t* b, uint32_t n) override {
        if (uint64_t(off) + n > d.size()) return false;
        memcpy(&d[off], b, n);
        return true;
    }
    bool readOnly() const override { return false; }
};

// Answers after `latency` polls, like the platform's queue. hold: never answers.
struct LazyPort : DiskPort {
    DiskImage* img = nullptr;
    int latency = 8, left = 0;
    bool pending = false, hold = false;
    DiskRequest cur{};
    bool submit(const DiskRequest& r) override {
        cur = r;
        pending = true;
        left = latency;
        return true;
    }
    bool poll(bool& ok) override {
        if (!pending || hold || --left > 0) return false;
        pending = false;
        ok = cur.write ? img->writeSector(cur.track, cur.side, cur.sector, cur.buf)
                       : img->readSector(cur.track, cur.side, cur.sector, cur.buf);
        return true;
    }
};

struct FdcRig {
    TestDisk disk;
    DiskImage img;
    LazyPort port;
    Wd1793 wd;
    FdcRig() : wd(port) {
        disk.d.resize(35 * 18 * 256);
        for (size_t i = 0; i < disk.d.size(); i++) disk.d[i] = uint8_t(i ^ (i >> 8));
        TEST_ASSERT_TRUE(img.mount(&disk));
        port.img = &img;
        wd.setDrive(0, &img);
        g_m.fdc = &wd;
    }
    ~FdcRig() { g_m.fdc = nullptr; }
};

void test_scs_decode()
{
    FdcRig r;
    g_m.reset(false);
    for (int i = 0; i < 40 && r.wd.busy(); i++) r.wd.tick(57);

    // MAME coco3_m.cpp ff40_read/_write: FF90 bit 2 gates the whole range.
    g_m.write(0xFF90, 0x00);
    g_m.write(0xFF4A, 0x33);
    TEST_ASSERT_EQUAL_HEX8(1, r.wd.read(2));
    r.wd.write(2, 0x44);
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF4A));
    g_m.write(0xFF40, 0x28);
    TEST_ASSERT_EQUAL_HEX8(0, r.wd.latch());

    g_m.write(0xFF90, 0x04);
    TEST_ASSERT_EQUAL_HEX8(0x44, g_m.read(0xFF4A));
    g_m.write(0xFF49, 0x12);
    TEST_ASSERT_EQUAL_HEX8(0x12, g_m.read(0xFF49));
    g_m.write(0xFF4B, 0x34);
    TEST_ASSERT_EQUAL_HEX8(0x34, g_m.read(0xFF4B));

    // coco_fdc.cpp scs_write: 0-7 is the latch, all of it. scs_read: it reads 0.
    for (uint16_t a = 0xFF40; a < 0xFF48; a++) {
        const uint8_t v = uint8_t(0x08 + (a & 3));
        g_m.write(a, v);
        TEST_ASSERT_EQUAL_HEX8(v, r.wd.latch());
        TEST_ASSERT_EQUAL_HEX8(0, g_m.read(a));
    }
    // The registers do not mirror: FF4C-FF5F is nothing at all.
    for (uint16_t a = 0xFF4C; a < 0xFF60; a++) {
        const uint8_t before = r.wd.latch();
        g_m.write(a, 0xFF);
        TEST_ASSERT_EQUAL_HEX8(before, r.wd.latch());
        TEST_ASSERT_EQUAL_HEX8(0, g_m.read(a));
    }
    TEST_ASSERT_EQUAL_HEX8(0x12, r.wd.read(1));
}

// MAME coco.cpp ff40_read/ff40_write: with the Becker port on, $FF41/$FF42 are its own
// (before the cartridge), the rest of $FF40-$FF5F is the FDC's as before; FF90 bit 2 gates
// all of it (coco3_m.cpp). Off, $FF41/$FF42 are the DSKREG mirror they were.
void test_becker_decode_on_and_off()
{
    FdcRig r;
    g_m.write(0xFF90, 0x04);
    // Off: the latch mirror.
    g_m.write(0xFF41, 0x09);
    TEST_ASSERT_EQUAL_HEX8(0x09, r.wd.latch());
    g_m.write(0xFF42, 0x0A);
    TEST_ASSERT_EQUAL_HEX8(0x0A, r.wd.latch());
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF41));
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF42));

    g_m.setBeckerEnabled(true);
    // On, no server: nothing waiting (not MAME's $5A), the write kept for the server, and the
    // latch no longer sees those two.
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF41));
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF42));
    g_m.write(0xFF41, 0x01);
    g_m.write(0xFF42, 0x02);
    TEST_ASSERT_EQUAL_HEX8(0x0A, r.wd.latch());
    TEST_ASSERT_TRUE(g_m.becker.txPending());

    g_m.becker.setLinkUp(true);
    uint8_t queued;
    TEST_ASSERT_EQUAL_UINT(1, g_m.becker.txPop(&queued, 1));
    TEST_ASSERT_EQUAL_HEX8(0x02, queued);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF41));
    const uint8_t reply[] = {0xC3, 0x00, 0x7F};
    TEST_ASSERT_EQUAL_UINT(3, g_m.becker.rxPush(reply, 3));
    TEST_ASSERT_EQUAL_HEX8(0x02, g_m.read(0xFF41));
    TEST_ASSERT_EQUAL_HEX8(0xC3, g_m.read(0xFF42));
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF42));
    TEST_ASSERT_EQUAL_HEX8(0x02, g_m.read(0xFF41));
    TEST_ASSERT_EQUAL_HEX8(0x7F, g_m.read(0xFF42));
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF41));
    g_m.write(0xFF42, 0xD2);
    g_m.write(0xFF41, 0x55);                    // the status register takes no writes
    uint8_t got[4];
    TEST_ASSERT_EQUAL_UINT(1, g_m.becker.txPop(got, sizeof got));
    TEST_ASSERT_EQUAL_HEX8(0xD2, got[0]);
    TEST_ASSERT_EQUAL_HEX8(0x0A, r.wd.latch());

    // $FF40 and $FF43 still the latch, $FF48-$FF4B still the chip.
    g_m.write(0xFF40, 0x08);
    TEST_ASSERT_EQUAL_HEX8(0x08, r.wd.latch());
    g_m.write(0xFF43, 0x0B);
    TEST_ASSERT_EQUAL_HEX8(0x0B, r.wd.latch());
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF40));
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF43));
    g_m.write(0xFF4B, 0x34);
    TEST_ASSERT_EQUAL_HEX8(0x34, g_m.read(0xFF4B));
    // No mirrors: $FF61/$FF62 and $FF51/$FF52 are not the port.
    g_m.becker.rxPush(reply, 1);
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF51));
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF52));
    TEST_ASSERT_EQUAL_HEX8(0x02, g_m.read(0xFF41));

    // FF90 bit 2 off: nothing at all, the byte stays.
    g_m.write(0xFF90, 0x00);
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF41));
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF42));
    g_m.write(0xFF42, 0x99);
    TEST_ASSERT_FALSE(g_m.becker.txPending());
    g_m.write(0xFF90, 0x04);
    TEST_ASSERT_EQUAL_HEX8(0xC3, g_m.read(0xFF42));
}

// The port needs no cartridge: an empty slot (fdc null) still has it.
void test_becker_without_a_disk_controller()
{
    g_m.setBeckerEnabled(true);
    g_m.becker.setLinkUp(true);
    g_m.write(0xFF90, 0x04);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF41));
    g_m.write(0xFF42, 0x41);
    TEST_ASSERT_TRUE(g_m.becker.txPending());
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF48));
}

// A CoCo reset drops what the CoCo had not read and asks core 0 to start a new session.
void test_becker_reset_drops_a_half_done_exchange()
{
    g_m.setBeckerEnabled(true);
    g_m.becker.setLinkUp(true);
    g_m.becker.clearReset();
    g_m.write(0xFF90, 0x04);
    const uint8_t reply[] = {1, 2, 3};
    g_m.becker.rxPush(reply, 3);
    TEST_ASSERT_EQUAL_HEX8(1, g_m.read(0xFF42));
    g_m.reset(false);
    TEST_ASSERT_TRUE(g_m.becker.resetRequested());
    g_m.write(0xFF90, 0x04);
    TEST_ASSERT_EQUAL_UINT(0, g_m.becker.rxPending());
    // Nothing waiting until core 0 has acted on it.
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF41));
    g_m.becker.clearReset();
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFF41));
    g_m.reset(true);
    TEST_ASSERT_TRUE(g_m.becker.resetRequested());
    // Off, a reset leaves the port alone.
    g_m.becker.clearReset();
    g_m.setBeckerEnabled(false);
    g_m.reset(false);
    TEST_ASSERT_FALSE(g_m.becker.resetRequested());
}

// Task 45e: the Becker trace's stamp is (frame << 16) | scanline, set as each line starts.
void test_becker_trace_stamp_is_frame_and_line()
{
    put(0x0000, {
        0x86, 0x04, 0xB7, 0xFF, 0x90,   // LDA #4, STA $FF90
        0xB6, 0xFF, 0x42,               // loop: LDA $FF42 (nothing waiting)
        0x20, 0xFB,                     // BRA loop
    });
    g_m.setBeckerEnabled(true);
    g_m.becker.setLinkUp(true);
    bootTiny();
    g_m.becker.clearReset();
    g_m.runFrame();
    static BeckerEvent buf[4096];
    TraceRing<BeckerEvent> ring;
    ring.attach(buf, 4096);
    g_m.becker.setTrace(&ring, g_m.traceStamp());
    const uint32_t frame = uint32_t(g_m.frameCount);
    g_m.runFrame();
    g_m.becker.setTrace(nullptr, nullptr);
    static BeckerEvent out[4096];
    uint32_t lost;
    const size_t n = ring.copy(out, 4096, &lost);
    TEST_ASSERT_EQUAL_UINT(0, lost);
    TEST_ASSERT_TRUE(n > 1000);
    TEST_ASSERT_EQUAL_HEX32(frame << 16, out[0].stamp);
    TEST_ASSERT_EQUAL_HEX32((frame << 16) | uint32_t(kLinesPerFrame - 1), out[n - 1].stamp);
    for (size_t i = 0; i < n; i++) {
        TEST_ASSERT_EQUAL(int(BeckerEv::ReadEmpty), int(out[i].kind));
        if (i) TEST_ASSERT_TRUE(out[i].stamp - out[i - 1].stamp <= 1);
    }
    // Between frames: the last line's stamp stays.
    TEST_ASSERT_EQUAL_HEX32((frame << 16) | uint32_t(kLinesPerFrame - 1), *g_m.traceStamp());
}

// A CoCo program in the HDB-DOS DWRead/DWWrite style: send three bytes, wait on the status
// for each byte of the reply.
void test_becker_from_a_6809_program()
{
    put(0x0000, {
        0x86, 0x04, 0xB7, 0xFF, 0x90,   // LDA #4, STA $FF90 (SCS on; also the ROM map)
        0x8E, 0x01, 0x00,               // LDX #$0100
        0x86, 0xD2, 0xB7, 0xFF, 0x42,   // LDA #$D2, STA $FF42
        0x86, 0x00, 0xB7, 0xFF, 0x42,   // LDA #0, STA $FF42
        0x86, 0x05, 0xB7, 0xFF, 0x42,   // LDA #5, STA $FF42
        0xC6, 0x02,                     // LDB #2
        0xB6, 0xFF, 0x41,               // loop: LDA $FF41
        0x85, 0x02,                     // BITA #2
        0x27, 0xF9,                     // BEQ loop
        0xB6, 0xFF, 0x42,               // LDA $FF42
        0xA7, 0x80,                     // STA ,X+
        0x5A,                           // DECB
        0x26, 0xF1,                     // BNE loop
        0x20, 0xFE,                     // BRA *
    });
    g_m.setBeckerEnabled(true);
    g_m.becker.setLinkUp(true);
    bootTiny();
    g_m.becker.clearReset();        // core 0's part of the reset (dw_client)
    const uint32_t underruns = g_m.becker.underruns();     // the machine outlives each test
    g_m.runFrame();
    uint8_t got[8];
    TEST_ASSERT_EQUAL_UINT(3, g_m.becker.txPop(got, sizeof got));
    TEST_ASSERT_EQUAL_HEX8(0xD2, got[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, got[1]);
    TEST_ASSERT_EQUAL_HEX8(0x05, got[2]);
    const uint8_t reply[] = {0xAB, 0xCD};
    g_m.becker.rxPush(reply, 2);
    g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(0xAB, g_m.read(0x0100));
    TEST_ASSERT_EQUAL_HEX8(0xCD, g_m.read(0x0101));
    TEST_ASSERT_EQUAL_UINT(underruns, g_m.becker.underruns());
}

// What disk11.rom $D83x does: command, wait for DRQ, then HALT and NMI do the rest.
// NMI handler: stores X at $0000 and $55 at $0002.
static void loadDskconRead(uint8_t latch, uint8_t cmd)
{
    put(0x0000, {
        0x10, 0xCE, 0x10, 0x00,     // LDS #$1000
        0x86, 0x04, 0xB7, 0xFF, 0x90,   // LDA #$04, STA $FF90
        0x86, latch, 0xB7, 0xFF, 0x40,  // LDA #latch, STA $FF40
        0x86, 0x02, 0xB7, 0xFF, 0x4A,   // LDA #2, STA $FF4A
        0x8E, 0x02, 0x00,           // LDX #$0200
        0xCE, 0xFF, 0x48,           // LDU #$FF48
        0x1A, 0x50,                 // ORCC #$50
        0xC6, cmd, 0xF7, 0xFF, 0x48,    // LDB #cmd, STB $FF48
        0x86, uint8_t(latch | 0x80),    // LDA #latch|$80
        0xC6, 0x02,                 // LDB #$02
        0xE5, 0xC4,                 // wait: BITB ,U
        0x27, 0xFC,                 // BEQ wait
        0xF6, 0xFF, 0x4B,           // read: LDB $FF4B
        0xE7, 0x80,                 // STB ,X+
        0xB7, 0xFF, 0x40,           // STA $FF40
        0x20, 0xF6,                 // BRA read
    });
    put(0x0100, {
        0x9F, 0x00,                 // STX <$00
        0x86, 0x55, 0x97, 0x02,     // LDA #$55, STA <$02
        0x20, 0xFE,                 // BRA *
    });
    put(0x7FFC, {0x81, 0x00});      // NMI vector
    bootTiny();
}

static void runFrames(int frames) { for (int f = 0; f < frames; f++) g_m.runFrame(); }

void test_fdc_read_loop_last_byte_stored_nmi_ends_it()
{
    FdcRig r;
    loadDskconRead(0x29, 0x80);
    runFrames(4);
    uint8_t* ram = g_blocks[0x38];
    TEST_ASSERT_EQUAL_HEX8(0x55, ram[2]);
    // MAME coco.cpp: HALT lets one more instruction finish, so the last byte is
    // stored, then the NMI on INTRQ takes the CPU out of the loop.
    TEST_ASSERT_EQUAL_HEX16(0x0300, uint16_t((ram[0] << 8) | ram[1]));
    for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_HEX8(r.disk.d[256 + i], ram[0x200 + i]);
    TEST_ASSERT_EQUAL_HEX8(0x00, ram[0x300]);
    TEST_ASSERT_BITS_LOW(0x80, r.wd.latch());
    TEST_ASSERT_TRUE(r.wd.nmi());
}

void test_fdc_cpu_held_while_port_pending()
{
    FdcRig r;
    r.port.hold = true;
    // HALT right after the command, the way a driver without the DRQ poll does.
    put(0x0000, {
        0x10, 0xCE, 0x10, 0x00,     // LDS #$1000
        0x86, 0x04, 0xB7, 0xFF, 0x90,
        0x86, 0x29, 0xB7, 0xFF, 0x40,
        0x86, 0x01, 0xB7, 0xFF, 0x4A,
        0xC6, 0x80, 0xF7, 0xFF, 0x48,   // read sector 1
        0x86, 0xA9, 0xB7, 0xFF, 0x40,   // HALT enable
        0x12,                       // NOP: the one more instruction
        0xB6, 0xFF, 0x4B,           // LDA $FF4B
        0xB7, 0x02, 0x00,           // STA $0200
        0x20, 0xFE,                 // BRA *
    });
    put(0x0100, {0x20, 0xFE});      // NMI: BRA *
    put(0x7FFC, {0x81, 0x00});
    bootTiny();
    g_m.runFrame();
    const uint16_t held = g_m.cpu.r.pc;
    TEST_ASSERT_EQUAL_HEX16(0x801E, held);          // the LDA, after the NOP
    g_m.runFrame();
    g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX16(held, g_m.cpu.r.pc);
    TEST_ASSERT_BITS_HIGH(0x01, g_m.read(0xFF48));
    TEST_ASSERT_TRUE(r.wd.halt());
    TEST_ASSERT_TRUE(r.port.pending);

    r.port.hold = false;
    g_m.runFrame();
    TEST_ASSERT_FALSE(r.port.pending);
    TEST_ASSERT_EQUAL_HEX8(r.disk.d[0], g_blocks[0x38][0x200]);
    // The rest of the sector goes unread: Lost Data, INTRQ, NMI.
    TEST_ASSERT_EQUAL_HEX16(0x8100, g_m.cpu.r.pc);
}

void test_fdc_nmi_edge_only_once()
{
    FdcRig r;
    put(0x0000, {
        0x10, 0xCE, 0x10, 0x00,
        0x86, 0x04, 0xB7, 0xFF, 0x90,
        0x86, 0x29, 0xB7, 0xFF, 0x40,
        0x86, 0x03, 0xB7, 0xFF, 0x48,   // restore: INTRQ with bit 5 set
        0x20, 0xFE,
    });
    put(0x0100, {0x7C, 0x02, 0x00, 0x3B});  // INC $0200, RTI (INTRQ stays up)
    put(0x7FFC, {0x81, 0x00});
    bootTiny();
    runFrames(5);
    TEST_ASSERT_EQUAL_UINT8(1, g_blocks[0x38][0x200]);
    TEST_ASSERT_TRUE(r.wd.nmi());
}

void test_fdc_nmi_needs_latch_bit5()
{
    FdcRig r;
    put(0x0000, {
        0x10, 0xCE, 0x10, 0x00,
        0x86, 0x04, 0xB7, 0xFF, 0x90,
        0x86, 0x09, 0xB7, 0xFF, 0x40,   // bit 5 clear
        0x86, 0x03, 0xB7, 0xFF, 0x48,
        0x20, 0xFE,
    });
    put(0x0100, {0x7C, 0x02, 0x00, 0x3B});
    put(0x7FFC, {0x81, 0x00});
    bootTiny();
    runFrames(5);
    TEST_ASSERT_EQUAL_UINT8(0, g_blocks[0x38][0x200]);
    TEST_ASSERT_TRUE(r.wd.intrq());
}

void test_reset_releases_fdc_halt()
{
    FdcRig r;
    r.port.hold = true;
    g_m.reset(false);
    g_m.write(0xFF90, 0x04);
    g_m.write(0xFF40, 0x29);
    for (int i = 0; i < 40 && r.wd.busy(); i++) r.wd.tick(57);
    r.wd.read(0);
    g_m.write(0xFF48, 0x80);
    g_m.write(0xFF40, 0xA9);
    TEST_ASSERT_TRUE(r.wd.halt());
    g_m.reset(false);
    TEST_ASSERT_FALSE(r.wd.halt());
    g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX16(0x8000 + 0x0000, g_m.cpu.r.pc);     // BRA * at the reset address
}

// A DAC square wave of 791 cycles, 13.91 lines. Where each rising edge falls, read from
// the samples: the part of a line above the old level says how far through the line it
// came. One point sample per line can only say which line, a repeating jitter.
void test_sound_edges_keep_their_place_inside_a_line()
{
    put(0x0000, {
        0x86, 0xFC,                 // loop: LDA #$FC
        0xB7, 0xFF, 0x20,           // STA $FF20
        0xC6, 77,                   // LDB #77
        0x5A, 0x26, 0xFD,           // DECB, BNE *-1
        0x86, 0x00,                 // LDA #0
        0xB7, 0xFF, 0x20,           // STA $FF20
        0xC6, 77,                   // LDB #77
        0x5A, 0x26, 0xFD,           // DECB, BNE *-1
        0x20, 0xEA,                 // BRA loop
    });
    bootTiny();
    selectMux(false, false);
    dacOut(0x00);
    g_m.write(0xFF23, 0x3C);
    g_m.runFrame();
    drainAudio();
    std::vector<uint8_t> out;
    uint8_t s;
    for (int f = 0; f < 30; f++) {
        g_m.runFrame();
        while (g_m.audio.pop(s)) out.push_back(s);
    }
    std::vector<double> edges;
    for (size_t i = 1; i + 1 < out.size(); i++)
        if (out[i - 1] == 0 && out[i] != 0) edges.push_back(double(i) + 2.0 - (out[i] + out[i + 1]) / 252.0);
    TEST_ASSERT_GREATER_THAN_size_t(400, edges.size());
    double sum = 0, sq = 0;
    const size_t n = edges.size() - 1;
    for (size_t i = 0; i < n; i++) sum += edges[i + 1] - edges[i];
    const double mean = sum / double(n);
    for (size_t i = 0; i < n; i++) sq += (edges[i + 1] - edges[i] - mean) * (edges[i + 1] - edges[i] - mean);
    const double rms = sqrt(sq / double(n));
    char msg[80];
    snprintf(msg, sizeof msg, "period %.3f lines, rms %.3f", mean, rms);
    TEST_MESSAGE(msg);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.02f, 791.0f / 56.875f, float(mean), msg);
    TEST_ASSERT_TRUE_MESSAGE(rms < 0.05, msg);
}

// --- ROM paks (Task 55) ------------------------------------------------------

static uint8_t g_pakImg[kPakBankRegion];

static uint8_t pakByte(uint32_t i) { return uint8_t((i >> 14) * 0x11 ^ (i & 0xFF)); }

// A synthetic file of n bytes, mirrored and attached as rom_loader.cpp does, then a hard reset.
static void bootPak(uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) g_pakImg[i] = pakByte(i);
    pakMirror(g_pakImg, n, pakImageSize(n));
    g_m.attachPak(g_pakImg, pakImageSize(n), pakKindForSize(n));
    g_m.loadRoms(g_rom, nullptr);
    g_m.reset(true);
}

// coco_pak_banked scs_write offset 0, through coco3_m.cpp ff40_write (FF90 bit 2), and
// device_reset back to bank 0. A plain pak's window does not move.
void test_banked_pak_bank_at_ff40_and_reset_to_bank_0()
{
    bootPak(0x20000);
    TEST_ASSERT_EQUAL_INT(int(PakKind::Banked), int(g_m.pakKind()));
    g_m.write(0xFF90, 0x04);                    // SCS on, ROM mode 0: $C000 external
    TEST_ASSERT_EQUAL_HEX8(pakByte(0), g_m.read(0xC000));
    g_m.write(0xFF40, 3);
    TEST_ASSERT_EQUAL_HEX8(pakByte(3 * 0x4000), g_m.read(0xC000));
    TEST_ASSERT_EQUAL_HEX8(pakByte(3 * 0x4000 + 0x2001), g_m.read(0xE001));
    g_m.write(0xFF41, 6);                       // offsets 1-31 are nothing to the pak
    g_m.write(0xFF5F, 6);
    TEST_ASSERT_EQUAL_HEX8(pakByte(3 * 0x4000), g_m.read(0xC000));
    g_m.write(0xFF90, 0x00);                    // SCS off: the write does not reach it
    g_m.write(0xFF40, 5);
    TEST_ASSERT_EQUAL_HEX8(pakByte(3 * 0x4000), g_m.read(0xC000));
    g_m.write(0xFF90, 0x04);
    g_m.write(0xFF40, 5);
    TEST_ASSERT_EQUAL_HEX8(pakByte(5 * 0x4000), g_m.read(0xC000));
    g_m.reset(false);                           // soft reset: device_reset, bank 0
    TEST_ASSERT_EQUAL_HEX8(pakByte(0), g_m.read(0xC000));
    g_m.write(0xFF90, 0x04);
    g_m.write(0xFF40, 2);
    g_m.reset(true);
    TEST_ASSERT_EQUAL_HEX8(pakByte(0), g_m.read(0xC000));

    bootPak(0x10000);                           // 64K: bank 4 is bank 0 again
    g_m.write(0xFF90, 0x04);
    g_m.write(0xFF40, 4);
    TEST_ASSERT_EQUAL_HEX8(pakByte(0), g_m.read(0xC000));
    g_m.write(0xFF40, 1);
    TEST_ASSERT_EQUAL_HEX8(pakByte(0x4000), g_m.read(0xC000));

    bootPak(0x8000);                            // plain 32K
    TEST_ASSERT_EQUAL_INT(int(PakKind::Plain), int(g_m.pakKind()));
    g_m.write(0xFF90, 0x07);                    // SCS on, ROM mode 3: all 32K external
    TEST_ASSERT_EQUAL_HEX8(pakByte(0x4000), g_m.read(0x8000));
    TEST_ASSERT_EQUAL_HEX8(pakByte(0x0000), g_m.read(0xC000));
    g_m.write(0xFF40, 1);
    TEST_ASSERT_EQUAL_HEX8(pakByte(0x4000), g_m.read(0x8000));
}

// Code in bank 0 of a 128K pak switches to bank 1 with STA $FF40 and the next fetch, at the next
// address, is bank 1's code (the CPU, not g_m.read). A reset is bank 0 again.
void test_banked_pak_code_switches_bank_on_the_cpu()
{
    memset(g_pakImg, 0x12, sizeof g_pakImg);
    const uint8_t b0[] = {0x86, 0x04, 0xB7, 0xFF, 0x90,         // LDA #4; STA $FF90 (SCS on)
                          0x86, 0x01, 0xB7, 0xFF, 0x40,         // LDA #1; STA $FF40 (bank 1)
                          0x20, 0xFE};                          // bank 0 at $C00A: BRA * (never reached)
    const uint8_t b1[] = {0x86, 0x77, 0xB7, 0x01, 0x00,         // bank 1 at $C00A: LDA #$77; STA $0100
                          0x20, 0xFE};                          // BRA *
    memcpy(g_pakImg, b0, sizeof b0);
    memcpy(g_pakImg + 0x4000 + 0x0A, b1, sizeof b1);
    put(0x0000, {0x7E, 0xC0, 0x00});                            // the reset vector is the ROM's: JMP $C000
    g_m.attachPak(g_pakImg, kPakBankRegion, PakKind::Banked);
    g_m.loadRoms(g_rom, nullptr);
    g_m.reset(true);
    g_m.write(0x0100, 0);
    for (int f = 0; f < 2; f++) g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(0x77, g_m.read(0x0100));             // bank 1's code ran
    TEST_ASSERT_EQUAL_HEX8(0x86, g_m.read(0xC00A));             // and $C000.. is bank 1 now
    g_m.reset(false);                                           // device_reset: bank 0
    TEST_ASSERT_EQUAL_HEX8(0x20, g_m.read(0xC00A));
    g_m.write(0x0100, 0);
    for (int f = 0; f < 2; f++) g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(0x77, g_m.read(0x0100));             // the same switch again from bank 0
}

// $FF40 written with an empty slot (no FDC, no pak): nothing happens.
void test_ff40_write_with_no_pak_does_nothing()
{
    g_m.write(0xFF90, 0x04);
    const uint8_t c000 = g_m.read(0xC000);
    for (int a = 0xFF40; a < 0xFF60; a++) g_m.write(uint16_t(a), 0x5A);
    TEST_ASSERT_EQUAL_HEX8(c000, g_m.read(0xC000));
    for (int a = 0xFF40; a < 0xFF60; a++) TEST_ASSERT_EQUAL_HEX8(0, g_m.read(uint16_t(a)));
}

// One slot (MAME coco3: COCOCART_SLOT, "fdc" its default): with a pak in it there is no FDC,
// whatever was attached, before or after the pak. $FF48-$FF4B read 0 (coco_pak scs_read).
void test_pak_takes_the_slot_from_the_fdc()
{
    FdcRig r;
    g_m.reset(false);
    g_m.write(0xFF90, 0x04);
    g_m.write(0xFF4B, 0x34);
    TEST_ASSERT_EQUAL_HEX8(0x34, g_m.read(0xFF4B));   // the FDC is there

    bootPak(0x2000);
    TEST_ASSERT_NULL(g_m.fdc);
    g_m.fdc = &r.wd;                            // attached again after the pak: a reset lets go
    g_m.reset(false);
    TEST_ASSERT_NULL(g_m.fdc);
    g_m.write(0xFF90, 0x04);
    g_m.write(0xFF40, 0x09);
    g_m.write(0xFF4B, 0x56);
    TEST_ASSERT_EQUAL_HEX8(0x34, r.wd.read(3));
    TEST_ASSERT_NOT_EQUAL(0x09, r.wd.latch());
    for (int a = 0xFF40; a < 0xFF60; a++) TEST_ASSERT_EQUAL_HEX8(0, g_m.read(uint16_t(a)));
    g_m.runFrame();                             // no FDC ticks
}

// The Becker port keeps $FF41/$FF42 with a pak in the slot (coco.cpp ff40_read/_write take
// them before the cartridge); $FF40 is still the pak's bank.
void test_becker_port_beside_a_banked_pak()
{
    bootPak(0x10000);
    g_m.setBeckerEnabled(true);
    g_m.becker.setLinkUp(true);
    g_m.write(0xFF90, 0x04);
    g_m.write(0xFF42, 0x41);
    TEST_ASSERT_TRUE(g_m.becker.txPending());
    g_m.write(0xFF40, 2);
    TEST_ASSERT_EQUAL_HEX8(pakByte(0x8000), g_m.read(0xC000));
    const uint8_t reply[] = {0x77};
    g_m.becker.rxPush(reply, 1);
    TEST_ASSERT_EQUAL_HEX8(0x02, g_m.read(0xFF41));
    TEST_ASSERT_EQUAL_HEX8(0x77, g_m.read(0xFF42));
    TEST_ASSERT_EQUAL_HEX8(pakByte(0x8000), g_m.read(0xC000));
}

// The CART line tied to Q (coco_pak device_reset; cococart.cpp set_line): the pak's reset
// and every write to $FF20-$FF2F (ff20_write -> twiddle_q_lines) flip it 5 times, which
// sets PIA1's CB1 flag, whichever edge CRB picks, and the GIME's EI0. No pak: never.
void test_pak_cart_line_toggles_cb1_and_ei0()
{
    // No pak: CB1 never moves.
    g_m.reset(true);
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF23) & 0x80);
    g_m.write(0xFF23, 0x04);
    g_m.write(0xFF20, 0x00);
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF23) & 0x80);

    bootPak(0x2000);
    TEST_ASSERT_EQUAL_HEX8(0x80, g_m.read(0xFF23) & 0x80);   // the reset's flips
    g_m.write(0xFF23, 0x04);                    // data register, CB1 falling, no interrupt
    (void)g_m.read(0xFF22);                     // clears the flag
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF23) & 0x80);
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF23) & 0x80);      // reading CRB is no write
    g_m.write(0xFF20, 0x00);
    TEST_ASSERT_EQUAL_HEX8(0x80, g_m.read(0xFF23) & 0x80);
    (void)g_m.read(0xFF22);
    g_m.write(0xFF23, 0x06);                    // CB1 rising: set as well
    TEST_ASSERT_EQUAL_HEX8(0x80, g_m.read(0xFF23) & 0x80);
    (void)g_m.read(0xFF22);
    g_m.write(0xFF2D, 0x00);                    // a mirror of $FF21 (PIA1 $FF20-$FF2F)
    TEST_ASSERT_EQUAL_HEX8(0x80, g_m.read(0xFF23) & 0x80);
    (void)g_m.read(0xFF22);
    g_m.write(0xFF00, 0x00);                    // PIA0: not the cartridge's
    g_m.write(0xFF90, 0x04);
    TEST_ASSERT_EQUAL_HEX8(0, g_m.read(0xFF23) & 0x80);

    // CB1 with its interrupt on: PIA1's IRQB, which is the CPU's FIRQ.
    g_m.write(0xFF23, 0x05);
    TEST_ASSERT_TRUE(g_m.pia1.irqB());
    (void)g_m.read(0xFF22);
    TEST_ASSERT_FALSE(g_m.pia1.irqB());

    // GIME EI0 (coco3_m.cpp cart_w -> set_il0): FF93 bit 0 with FIRQs on at FF90.
    g_m.write(0xFF23, 0x04);
    (void)g_m.read(0xFF22);
    g_m.write(0xFF90, 0x14);
    g_m.write(0xFF93, 0x01);
    TEST_ASSERT_FALSE(g_m.gime.firq());
    g_m.write(0xFF22, 0x00);
    TEST_ASSERT_TRUE(g_m.gime.firq());
    TEST_ASSERT_EQUAL_HEX8(0x01, g_m.read(0xFF93) & 0x01);   // read clears it
    TEST_ASSERT_FALSE(g_m.gime.firq());
}

// --- real ROMs -------------------------------------------------------------

static bool readRom(const std::string& path, uint8_t* out, size_t len)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    const size_t n = fread(out, 1, len, f);
    fclose(f);
    return n == len;
}

static bool screenHasOk(uint32_t from, uint32_t to)
{
    for (uint32_t a = from; a + 1 <= to; a++)
        if (g_m.mem.readPhys(a) == 0x4F && g_m.mem.readPhys(a + 1) == 0x4B) return true;
    return false;
}

void test_boot_to_ok()
{
    const char* dir = getenv("COCO_ROMS");
    if (!dir) TEST_IGNORE_MESSAGE("COCO_ROMS not set");
    static uint8_t coco3[0x8000], disk[0x2000];
    TEST_ASSERT_TRUE_MESSAGE(readRom(std::string(dir) + "/coco3.rom", coco3, sizeof coco3), "coco3.rom");
    TEST_ASSERT_TRUE_MESSAGE(readRom(std::string(dir) + "/disk11.rom", disk, sizeof disk), "disk11.rom");
    g_m.loadRoms(coco3, disk);
    g_m.reset(true);
    for (int f = 0; f < 120; f++) g_m.runFrame();
    TEST_ASSERT_TRUE_MESSAGE(screenHasOk(0x70400, 0x705FF), "no OK in 32-column screen at phys 0x70400");
}

// The whole autostart: Color BASIC 3 with an 8K pak at $C000 and no Disk BASIC. The CART
// line's flips set PIA1's CB1 flag and BASIC jumps to $C000 (its CART FIRQ). The pak stores
// $A5 at $0600 and $5A at $0601 and spins; with no pak the bytes stay 0 and BASIC says OK.
static void bootBasicWithPak(const uint8_t* coco3, uint32_t n)
{
    memset(g_pakImg, 0x12, n);                  // NOP
    const uint8_t prog[] = {0x86, 0xA5, 0xB7, 0x06, 0x00,     // LDA #$A5; STA $0600
                            0x86, 0x5A, 0xB7, 0x06, 0x01,     // LDA #$5A; STA $0601
                            0x20, 0xFE};                      // BRA *
    memcpy(g_pakImg, prog, sizeof prog);
    pakMirror(g_pakImg, n, pakImageSize(n));
    g_m.attachPak(g_pakImg, pakImageSize(n), pakKindForSize(n));
    g_m.loadRoms(coco3, nullptr);
    g_m.reset(true);
    for (int f = 0; f < 120; f++) g_m.runFrame();
}

void test_basic_autostarts_a_pak()
{
    const char* dir = getenv("COCO_ROMS");
    if (!dir) TEST_IGNORE_MESSAGE("COCO_ROMS not set");
    static uint8_t coco3[0x8000];
    TEST_ASSERT_TRUE_MESSAGE(readRom(std::string(dir) + "/coco3.rom", coco3, sizeof coco3), "coco3.rom");
    for (uint32_t n : {0x2000u, 0x4000u, 0x20000u}) {
        bootBasicWithPak(coco3, n);
        char msg[32];
        snprintf(msg, sizeof msg, "pak of %u bytes", unsigned(n));
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xA5, g_m.mem.readPhys(0x70600), msg);
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, g_m.mem.readPhys(0x70601), msg);
    }
    // No pak: BASIC comes up (OK on the screen) and never runs $C000's code.
    g_m.attachPak(nullptr, 0, PakKind::None);
    g_m.loadRoms(coco3, nullptr);
    g_m.reset(true);
    for (int f = 0; f < 120; f++) g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(0, g_m.mem.readPhys(0x70601));
    TEST_ASSERT_TRUE_MESSAGE(screenHasOk(0x70400, 0x705FF), "no OK without a pak");
}

static std::string screenRow(int row)
{
    std::string out;
    for (int x = 0; x < 32; x++) out += char(g_m.mem.readPhys(0x70400 + row * 32 + x));
    return out;
}

// The whole path: matrix -> PIA0 -> BASIC's scan -> interpreter -> screen.
void test_boot_type_print()
{
    const char* dir = getenv("COCO_ROMS");
    if (!dir) TEST_IGNORE_MESSAGE("COCO_ROMS not set");
    static uint8_t coco3[0x8000], disk[0x2000];
    TEST_ASSERT_TRUE(readRom(std::string(dir) + "/coco3.rom", coco3, sizeof coco3));
    TEST_ASSERT_TRUE(readRom(std::string(dir) + "/disk11.rom", disk, sizeof disk));
    g_m.loadRoms(coco3, disk);
    g_m.reset(true);
    for (int f = 0; f < 120; f++) g_m.runFrame();
    const CocoKey keys[] = {CocoKey::P, CocoKey::R, CocoKey::I, CocoKey::N, CocoKey::T,
                            CocoKey::SPACE, CocoKey::K1, CocoKey::ENTER};
    for (CocoKey k : keys) {
        g_m.keys.press(k);
        for (int f = 0; f < 6; f++) g_m.runFrame();
        g_m.keys.release(k);
        for (int f = 0; f < 6; f++) g_m.runFrame();
    }
    for (int f = 0; f < 30; f++) g_m.runFrame();
    // Screen codes: ' ' = 0x60, '1' = 0x71.
    TEST_ASSERT_EQUAL_HEX8(0x60, uint8_t(screenRow(7)[0]));
    TEST_ASSERT_EQUAL_HEX8(0x71, uint8_t(screenRow(7)[1]));
    TEST_ASSERT_EQUAL_HEX8(0x4F, uint8_t(screenRow(8)[0]));
    TEST_ASSERT_EQUAL_HEX8(0x4B, uint8_t(screenRow(8)[1]));
}

// --- Disk BASIC on the real path -------------------------------------------

static std::string screenText(int row)
{
    std::string out;
    for (int x = 0; x < 32; x++) {
        const uint8_t c = g_m.mem.readPhys(0x70400 + row * 32 + x);
        char ch = ' ';
        if (c >= 0x40 && c < 0x60) ch = char(c);            // @ A-Z [ \ ] ^ _
        else if (c >= 0x61 && c < 0x80) ch = char(c - 0x40);    // digits, punctuation
        out += ch;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

static std::string screenAll()
{
    std::string all;
    for (int r = 0; r < 16; r++) all += screenText(r) + "\n";
    return all;
}

static std::string lastRow()
{
    for (int r = 15; r >= 0; r--) {
        std::string t = screenText(r);
        if (!t.empty()) return t;
    }
    return "";
}

static void tapKey(CocoKey k, bool shift)
{
    if (shift) g_m.keys.press(CocoKey::SHIFT);
    g_m.keys.press(k);
    for (int f = 0; f < 6; f++) g_m.runFrame();
    g_m.keys.release(k);
    if (shift) g_m.keys.release(CocoKey::SHIFT);
    for (int f = 0; f < 6; f++) g_m.runFrame();
}

static void typeText(const char* text)
{
    for (const char* p = text; *p; p++) {
        const char c = *p;
        if (c >= 'A' && c <= 'Z') tapKey(CocoKey(uint8_t(CocoKey::A) + (c - 'A')), false);
        else if (c >= '0' && c <= '9') tapKey(CocoKey(uint8_t(CocoKey::K0) + (c - '0')), false);
        else if (c == ' ') tapKey(CocoKey::SPACE, false);
        else if (c == '\n') tapKey(CocoKey::ENTER, false);
        else if (c == '(') tapKey(CocoKey::K8, true);
        else if (c == ')') tapKey(CocoKey::K9, true);
        else if (c == '"') tapKey(CocoKey::K2, true);
        else if (c == ',') tapKey(CocoKey::COMMA, false);
        else if (c == ':') tapKey(CocoKey::COLON, false);
        else if (c == '=') tapKey(CocoKey::MINUS, true);
        else if (c == '&') tapKey(CocoKey::K6, true);
        else TEST_FAIL_MESSAGE("typeText: no key for that character");
    }
}

// Types a line and runs until BASIC prints OK under it.
static void runLine(const char* line, int maxFrames = 12000)
{
    typeText(line);
    typeText("\n");
    for (int f = 0; f < maxFrames; f++) {
        g_m.runFrame();
        if (lastRow() == "OK") return;
    }
    TEST_FAIL_MESSAGE(("no OK after a command; screen:\n" + screenAll()).c_str());
}

static void assertNoBasicError()
{
    const std::string all = screenAll();
    if (all.find("ERROR") != std::string::npos || all.find("?") != std::string::npos)
        TEST_FAIL_MESSAGE(("BASIC reported an error:\n" + all).c_str());
}

struct BlankDiskRig {
    TestDisk disk;
    DiskImage img;
    LazyPort port;
    Wd1793 wd;
    BlankDiskRig() : wd(port) {
        disk.d.resize(35 * 18 * 256);
        TEST_ASSERT_TRUE(jvcCreateBlank(disk, 35, 1));
        TEST_ASSERT_TRUE(img.mount(&disk));
        port.img = &img;
        wd.setDrive(0, &img);
        g_m.fdc = &wd;
    }
    ~BlankDiskRig() { g_m.fdc = nullptr; }
};

static void bootDiskBasic()
{
    const char* dir = getenv("COCO_ROMS");
    if (!dir) TEST_IGNORE_MESSAGE("COCO_ROMS not set");
    static uint8_t coco3[0x8000], disk[0x2000];
    TEST_ASSERT_TRUE(readRom(std::string(dir) + "/coco3.rom", coco3, sizeof coco3));
    TEST_ASSERT_TRUE(readRom(std::string(dir) + "/disk11.rom", disk, sizeof disk));
    g_m.loadRoms(coco3, disk);
    g_m.reset(true);
    for (int f = 0; f < 120; f++) g_m.runFrame();
    TEST_ASSERT_EQUAL_STRING("OK", lastRow().c_str());
}

void test_dir_on_blank_disk()
{
    BlankDiskRig r;
    bootDiskBasic();
    runLine("DSKINI0");
    assertNoBasicError();
    runLine("DIR");
    assertNoBasicError();
    // disk11.rom's DIR lists files and nothing else. FREE() is the count it keeps.
    runLine("PRINT FREE(0)");
    assertNoBasicError();
    TEST_ASSERT_TRUE_MESSAGE(screenAll().find(" 68") != std::string::npos, screenAll().c_str());

    // DSKINI's layout: FAT on track 17 sector 2, 68 free granules.
    const uint32_t fat = (17u * 18 + 1) * 256;
    for (int i = 0; i < 68; i++) TEST_ASSERT_EQUAL_HEX8(0xFF, r.disk.d[fat + i]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, r.disk.d[(17u * 18 + 2) * 256]);
}

void test_save_load_through_the_controller()
{
    BlankDiskRig r;
    bootDiskBasic();
    runLine("DSKINI0");
    typeText("10 PRINT 1234\n");
    runLine("SAVE\"PROG\"");
    assertNoBasicError();
    runLine("NEW");
    runLine("LOAD\"PROG\"");
    assertNoBasicError();
    runLine("RUN");
    assertNoBasicError();
    TEST_ASSERT_TRUE_MESSAGE(screenAll().find("1234") != std::string::npos, screenAll().c_str());
    runLine("PRINT FREE(0)");
    TEST_ASSERT_TRUE_MESSAGE(screenAll().find(" 67") != std::string::npos, screenAll().c_str());
    runLine("DIR");
    TEST_ASSERT_TRUE_MESSAGE(screenAll().find("PROG") != std::string::npos, screenAll().c_str());
}

// --- Sound through the real ROM ---------------------------------------------

struct Tone { int samples; double hz; int low, high; };

// Enter on a typed line, then what leaves the ring until BASIC is back at OK. Hz by
// midpoint crossings, over the part with the tone in it, at the 15704.6 Hz the board
// plays samples at.
static Tone captureLine(const char* line, std::vector<uint8_t>* keep = nullptr)
{
    typeText(line);
    std::vector<uint8_t> out;
    uint8_t s;
    while (g_m.audio.pop(s)) {}
    g_m.keys.press(CocoKey::ENTER);
    for (int f = 0; f < 600; f++) {
        if (f == 6) g_m.keys.release(CocoKey::ENTER);
        g_m.runFrame();
        TEST_ASSERT_LESS_THAN_size_t(1024, g_m.audio.size());
        while (g_m.audio.pop(s)) out.push_back(s);
        if (f > 12 && lastRow() == "OK") break;
    }
    if (keep) *keep = out;
    Tone t{0, 0, 255, 0};
    int first = -1, last = -1, rises = 0;
    bool wasHigh = false;
    for (size_t i = 0; i < out.size(); i++) {
        const bool high = out[i] >= 0x80;
        if (high && !wasHigh) {
            if (first < 0) first = int(i);
            last = int(i);
            rises++;
        }
        wasHigh = high;
        if (first >= 0) {
            if (out[i] < t.low) t.low = out[i];
            if (out[i] > t.high) t.high = out[i];
        }
    }
    if (rises > 1) {
        t.samples = last - first;
        t.hz = (rises - 1) * (15704.6 / t.samples);
    }
    return t;
}

// BASIC's SOUND times its tone by counting CPU cycles and its duration by the 60 Hz
// interrupt ($A951 on), so on the fast clock the pitch doubles and the length does not.
// That is the machine's doing, the samples still leave at one a line.
void test_sound_rom_tone_and_fast_clock()
{
    const char* dir = getenv("COCO_ROMS");
    if (!dir) TEST_IGNORE_MESSAGE("COCO_ROMS not set");
    static uint8_t coco3[0x8000], disk[0x2000];
    TEST_ASSERT_TRUE(readRom(std::string(dir) + "/coco3.rom", coco3, sizeof coco3));
    TEST_ASSERT_TRUE(readRom(std::string(dir) + "/disk11.rom", disk, sizeof disk));
    g_m.loadRoms(coco3, disk);
    g_m.reset(true);
    for (int f = 0; f < 120; f++) g_m.runFrame();

    const Tone slow = captureLine("SOUND 100,10");
    TEST_ASSERT_TRUE(slow.hz > 0);
    runLine("POKE 65497,0");
    const Tone fast = captureLine("SOUND 100,10");
    char msg[160];
    snprintf(msg, sizeof msg, "slow %.1f Hz %d samples %d-%d, fast %.1f Hz %d samples %d-%d", slow.hz, slow.samples,
             slow.low, slow.high, fast.hz, fast.samples, fast.low, fast.high);
    TEST_MESSAGE(msg);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(float(slow.hz) * 0.03f, float(slow.hz) * 2, float(fast.hz), msg);
    TEST_ASSERT_INT_WITHIN_MESSAGE(slow.samples / 8, slow.samples, fast.samples, msg);
    // Well clear of silence: the DAC is getting through the mux.
    TEST_ASSERT_TRUE_MESSAGE(slow.high - slow.low > 0x80, msg);
}

// --- 512K or 2 MB -------------------------------------------------------------

static void bootTiny2M()
{
    g_m.setRamBlocks(256);
    bootTiny();
}

void test_ram_size_changes_only_at_a_hard_reset()
{
    TEST_ASSERT_EQUAL_UINT32(64, g_m.mem.blockCount());
    g_m.setRamBlocks(256);
    TEST_ASSERT_EQUAL_UINT32(64, g_m.mem.blockCount());
    g_m.reset(false);
    TEST_ASSERT_EQUAL_UINT32(64, g_m.mem.blockCount());
    g_m.reset(true);
    TEST_ASSERT_EQUAL_UINT32(256, g_m.mem.blockCount());
    g_m.setRamBlocks(64);
    g_m.reset(false);
    TEST_ASSERT_EQUAL_UINT32(256, g_m.mem.blockCount());
    g_m.reset(true);
    TEST_ASSERT_EQUAL_UINT32(64, g_m.mem.blockCount());
}

void test_hard_reset_clears_the_active_size()
{
    memset(g_blocks[0x00], 0x55, 0x2000);
    memset(g_blocks[0x40], 0x55, 0x2000);
    memset(g_blocks[0xFF], 0x55, 0x2000);
    g_m.reset(true);                            // 512K: blocks 0x40 up are not there
    TEST_ASSERT_EQUAL_HEX8(0x00, g_blocks[0x00][0x1FFF]);
    TEST_ASSERT_EQUAL_HEX8(0x55, g_blocks[0x40][0]);
    bootTiny2M();
    for (int b : {0x00, 0x40, 0xFF}) {
        TEST_ASSERT_EQUAL_HEX8(0x00, g_blocks[b][0]);
        TEST_ASSERT_EQUAL_HEX8(0x00, g_blocks[b][0x1FFF]);
    }
}

// --- the hard reset's clear, paced in real time (Task 27: one 2 MB memset starved VGA) ---

static size_t countByte(uint32_t blocks, uint8_t v)
{
    size_t n = 0;
    for (uint32_t b = 0; b < blocks; b++)
        for (int i = 0; i < 0x2000; i++) n += g_blocks[b][i] == v;
    return n;
}

static void spreadReset(uint32_t blocks)
{
    for (int b = 0; b < 256; b++) memset(g_blocks[b], 0xAA, 0x2000);
    put(0x0000, {0x7C, 0x04, 0x00, 0x20, 0xFE});        // INC $0400 ; BRA *
    g_m.loadRoms(g_rom, g_cart);
    g_m.setRamBlocks(blocks);
    g_m.reset(true, Coco3::ClearMode::Spread);
}

// Frames clear nothing themselves (held lines cost nothing, so a per-line bound would
// still be one burst a frame); the CPU stays held, with the time going on.
void test_spread_clear_holds_the_cpu_and_frames_clear_nothing()
{
    spreadReset(64);
    const size_t total = 64 * 0x2000;
    for (int f = 0; f < 3; f++) {
        g_m.runFrame();
        TEST_ASSERT_EQUAL_HEX16(0x8000, g_m.cpu.r.pc);
        TEST_ASSERT_INT_WITHIN(6, 14901, int(g_m.cpuCyclesLastFrame));
    }
    TEST_ASSERT_EQUAL_UINT32(total, g_m.clearRemaining());
    TEST_ASSERT_EQUAL(total, countByte(64, 0xAA));
    g_m.clearStep(1000);
    TEST_ASSERT_EQUAL(total - 1000, countByte(64, 0xAA));
    g_m.clearStep(0x2000 + 100);                        // across a block
    TEST_ASSERT_EQUAL(total - 1000 - 0x2000 - 100, countByte(64, 0xAA));
    TEST_ASSERT_EQUAL_UINT32(total - 1000 - 0x2000 - 100, g_m.clearRemaining());
}

static void clearCompletesBeforeTheFirstInstruction(uint32_t blocks)
{
    spreadReset(blocks);
    while (g_m.clearRemaining()) {
        g_m.clearStep(ClearPacer::kChunkBytes * 97);
        g_m.runFrame();
        if (g_m.clearRemaining()) {
            TEST_ASSERT_EQUAL_HEX16(0x8000, g_m.cpu.r.pc);
            TEST_ASSERT_NOT_EQUAL(0xAB, g_blocks[0x38][0x400]);  // no INC on an uncleared byte
        }
    }
    g_m.clearStep(ClearPacer::kChunkBytes);             // nothing left: does nothing
    // INC ran once, on a cleared byte, and nothing past the size was touched.
    TEST_ASSERT_EQUAL_HEX8(1, g_blocks[0x38][0x400]);
    g_blocks[0x38][0x400] = 0;
    TEST_ASSERT_EQUAL(size_t(blocks) * 0x2000, countByte(blocks, 0x00));
    if (blocks < 256) TEST_ASSERT_EQUAL_HEX8(0xAA, g_blocks[blocks][0]);
}

void test_spread_clear_completes_before_the_first_instruction_512k() { clearCompletesBeforeTheFirstInstruction(64); }
void test_spread_clear_completes_before_the_first_instruction_2m() { clearCompletesBeforeTheFirstInstruction(256); }

void test_soft_reset_keeps_the_clear_and_a_hard_one_restarts_it()
{
    spreadReset(64);
    g_m.clearStep(5000);
    const uint32_t left = g_m.clearRemaining();
    g_m.reset(false);
    TEST_ASSERT_EQUAL_UINT32(left, g_m.clearRemaining());
    g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX16(0x8000, g_m.cpu.r.pc);
    g_m.reset(true, Coco3::ClearMode::Spread);
    TEST_ASSERT_EQUAL_UINT32(64 * 0x2000, g_m.clearRemaining());
    g_m.reset(true);                                    // ClearMode::Now: all at once
    TEST_ASSERT_EQUAL_UINT32(0, g_m.clearRemaining());
    TEST_ASSERT_EQUAL(64 * 0x2000, countByte(64, 0x00));
}

// A clock for the pacer: 1 us a call, and a chunk costs what Task 27 measured, 68 ns a
// byte of saturated PSRAM. Each chunk is logged with when it started and ended.
struct PacerClock {
    int64_t t = 0, last = 0;
    uint32_t seen = 0;
    struct Chunk { int64_t start, end; uint32_t bytes; };
    std::vector<Chunk> chunks;
    int64_t operator()()
    {
        const uint32_t left = g_m.clearRemaining();
        if (left != seen) {
            const uint32_t n = seen - left;
            const int64_t start = t;
            t += (int64_t(n) * 68 + 999) / 1000;
            chunks.push_back({start, t, n});
            seen = left;
        }
        return ++t;
    }
};

void test_pacer_chunks_are_small_and_gapped_and_stop_at_the_deadline()
{
    spreadReset(64);
    ClearPacer pacer;
    PacerClock c;
    c.seen = g_m.clearRemaining();
    auto now = [&c] { return c(); };
    const int64_t deadline = 15000;
    const int64_t end = pacer.run(g_m, deadline, now);
    TEST_ASSERT_TRUE(end >= deadline);
    TEST_ASSERT_TRUE(end <= deadline + 30);             // no chunk started at the deadline
    TEST_ASSERT_TRUE(c.chunks.size() > 100);
    uint32_t total = 0;
    for (size_t i = 0; i < c.chunks.size(); i++) {
        TEST_ASSERT_TRUE(c.chunks[i].bytes <= ClearPacer::kChunkBytes);
        TEST_ASSERT_TRUE(c.chunks[i].start < deadline);
        if (i) TEST_ASSERT_TRUE(c.chunks[i].start - c.chunks[i - 1].end >= ClearPacer::kGapUs);
        total += c.chunks[i].bytes;
    }
    // Duty: busy at most a third of the time in any window of a millisecond.
    for (int64_t w = 0; w + 1000 <= deadline; w += 100) {
        int64_t busy = 0;
        for (const auto& k : c.chunks) {
            const int64_t a = std::max(k.start, w), b = std::min(k.end, w + 1000);
            if (b > a) busy += b - a;
        }
        TEST_ASSERT_TRUE(busy <= 1000 / 3);
    }
    TEST_ASSERT_EQUAL_UINT32(64 * 0x2000 - total, g_m.clearRemaining());
    TEST_ASSERT_EQUAL_HEX16(0x8000, g_m.cpu.r.pc);
}

void test_pacer_makes_progress_past_the_deadline_and_keeps_the_gap()
{
    spreadReset(64);
    ClearPacer pacer;
    PacerClock c;
    c.seen = g_m.clearRemaining();
    c.t = 1000;
    auto now = [&c] { return c(); };
    pacer.run(g_m, 0, now);                             // already late: one chunk
    TEST_ASSERT_EQUAL(1, c.chunks.size());
    pacer.run(g_m, 0, now);                             // and not again inside the gap
    TEST_ASSERT_EQUAL(1, c.chunks.size());
    c.t += ClearPacer::kGapUs;
    pacer.run(g_m, 0, now);
    TEST_ASSERT_EQUAL(2, c.chunks.size());
}

// Frame by frame as emuTask does it: runFrame (1.5 ms of a held frame), then the slack
// to the 16683 us deadline. Returns the frames the clear took.
static int pacedFrames(uint32_t blocks)
{
    spreadReset(blocks);
    ClearPacer pacer;
    PacerClock c;
    c.seen = g_m.clearRemaining();
    auto now = [&c] { return c(); };
    int frames = 0;
    for (int64_t next = kFramePeriodUs; g_m.clearRemaining() && frames < 1000; next += kFramePeriodUs) {
        g_m.runFrame();
        TEST_ASSERT_EQUAL_HEX16(0x8000, g_m.cpu.r.pc);
        c.t += 1500;
        c.t = std::max(c.t, pacer.run(g_m, next, now));
        c.t = std::max(c.t, next);
        frames++;
    }
    g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(1, g_blocks[0x38][0x400]);
    return frames;
}

// Expected: about 3.7 KB a millisecond of slack, so 512K in ~10 frames (0.17 s) and 2 MB
// in ~38 (0.63 s).
void test_pacer_clears_512k_in_about_a_sixth_of_a_second() { TEST_ASSERT_INT_WITHIN(2, 10, pacedFrames(64)); }
void test_pacer_clears_2m_in_about_two_thirds_of_a_second() { TEST_ASSERT_INT_WITHIN(4, 38, pacedFrames(256)); }

// The pause loop's clear (main.cpp, Task 45 I1): no frames, each tick the pacer gets 4 ms
// (kPauseClearUs) and then the task yields to the next 1 ms tick. Returns the wall time in us.
// The debug API's hard reset waits up to 2 s for it.
static int64_t pausedClearUs(uint32_t blocks)
{
    spreadReset(blocks);
    ClearPacer pacer;
    PacerClock c;
    c.seen = g_m.clearRemaining();
    auto now = [&c] { return c(); };
    int ticks = 0;
    while (g_m.clearRemaining() && ticks < 10000) {
        const int64_t t = pacer.run(g_m, c.t + 4000, now);
        c.t = std::max(c.t, t);
        c.t = (c.t / 1000 + 1) * 1000;                  // vTaskDelay(1): to the next tick
        ticks++;
    }
    TEST_ASSERT_EQUAL_UINT32(0, g_m.clearRemaining());
    TEST_ASSERT_EQUAL(size_t(blocks) * 0x2000, countByte(blocks, 0x00));
    // Each chunk still small and gapped, as when running.
    for (size_t i = 1; i < c.chunks.size(); i++) {
        TEST_ASSERT_TRUE(c.chunks[i].bytes <= ClearPacer::kChunkBytes);
        TEST_ASSERT_TRUE(c.chunks[i].start - c.chunks[i - 1].end >= ClearPacer::kGapUs);
    }
    g_m.runFrame();                                     // the resume: the CPU runs only now
    TEST_ASSERT_EQUAL_HEX8(1, g_blocks[0x38][0x400]);
    return c.t;
}

void test_paused_clear_of_2m_ends_well_inside_the_api_wait()
{
    const int64_t us = pausedClearUs(256);
    TEST_ASSERT_TRUE(us > 400000);                      // paced, not one burst
    TEST_ASSERT_TRUE(us < 1200000);                     // requestReset waits 2 s
}

void test_paused_clear_of_512k() { TEST_ASSERT_TRUE(pausedClearUs(64) < 300000); }

// The CPU through FF90/FFA1: 0x41 is 0x01 at 512K, its own block at 2 MB.
void test_cpu_high_mmu_bits_by_ram_size()
{
    memset(g_blocks[0x41], 0x00, 0x2000);
    g_m.write(0xFF90, 0x40);
    g_m.write(0xFFA1, 0x41);
    g_m.write(0x2000, 0x77);
    TEST_ASSERT_EQUAL_HEX8(0x77, g_blocks[0x01][0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_blocks[0x41][0]);

    bootTiny2M();
    g_m.write(0xFF90, 0x40);
    g_m.write(0xFFA1, 0x41);
    g_m.write(0x2000, 0x88);
    g_m.write(0xFFA1, 0x81);
    g_m.write(0x2000, 0x99);
    g_m.write(0xFFA1, 0x01);
    g_m.write(0x2000, 0xAA);
    TEST_ASSERT_EQUAL_HEX8(0x88, g_blocks[0x41][0]);
    TEST_ASSERT_EQUAL_HEX8(0x99, g_blocks[0x81][0]);
    TEST_ASSERT_EQUAL_HEX8(0xAA, g_blocks[0x01][0]);
    g_m.write(0xFFA1, 0x81);
    TEST_ASSERT_EQUAL_HEX8(0x99, g_m.read(0x2000));
    TEST_ASSERT_EQUAL_HEX8(0x01, g_m.read(0xFFA1) & 0x3F);  // reads back 6 bits
}

// MAME: $FE00-$FEFF with FF90 bit 3 is block 0x3F, whatever the MMU and RAM size say.
void test_2m_constant_page_is_block_0x3f()
{
    bootTiny2M();
    g_m.write(0xFFDF, 0);                       // all RAM: 0x7F would be ROM otherwise
    g_m.write(0xFF90, 0x48);
    g_m.write(0xFFA7, 0x7F);
    g_m.write(0xFE10, 0x99);
    TEST_ASSERT_EQUAL_HEX8(0x99, g_blocks[0x3F][0x1E10]);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_blocks[0x7F][0x1E10]);
    TEST_ASSERT_EQUAL_HEX8(0x99, g_m.read(0xFE10));
    g_m.write(0xFF90, 0x40);                    // constant page off: the MMU's block
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.read(0xFE10));
    g_m.write(0xFE10, 0x66);
    TEST_ASSERT_EQUAL_HEX8(0x66, g_blocks[0x7F][0x1E10]);
}

// The line state the machine records carries FF9B's bank to the renderer.
void test_2m_frame_records_the_ff9b_bank()
{
    bootTiny2M();
    g_m.write(0xFF9B, 0x01);
    g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(0x01, g_m.video.frontLines()[100].bank);
}

static void bootBasic()
{
    const char* dir = getenv("COCO_ROMS");
    if (!dir) TEST_IGNORE_MESSAGE("COCO_ROMS not set");
    static uint8_t coco3[0x8000], disk[0x2000];
    TEST_ASSERT_TRUE(readRom(std::string(dir) + "/coco3.rom", coco3, sizeof coco3));
    TEST_ASSERT_TRUE(readRom(std::string(dir) + "/disk11.rom", disk, sizeof disk));
    g_m.loadRoms(coco3, disk);
    g_m.reset(true);
    for (int f = 0; f < 120; f++) g_m.runFrame();
    TEST_ASSERT_EQUAL_STRING("OK", lastRow().c_str());
}

// The check for the board: block 0x40 in at $4000, which 512K folds onto block 0x00.
static const char* const kRamCheck =
    "POKE65442,0:POKE16384,0:POKE65442,64:POKE16384,1:POKE65442,0:A=PEEK(16384):POKE65442,58:PRINTA";

void test_basic_ram_check_says_512k()
{
    bootBasic();
    runLine(kRamCheck);
    assertNoBasicError();
    TEST_ASSERT_TRUE_MESSAGE(screenAll().find("\n 1\n") != std::string::npos, screenAll().c_str());
}

void test_basic_ram_check_says_2m()
{
    g_m.setRamBlocks(256);
    bootBasic();
    TEST_ASSERT_EQUAL_UINT32(256, g_m.mem.blockCount());
    runLine(kRamCheck);
    assertNoBasicError();
    TEST_ASSERT_TRUE_MESSAGE(screenAll().find("\n 0\n") != std::string::npos, screenAll().c_str());
    TEST_ASSERT_EQUAL_HEX8(0x01, g_blocks[0x40][0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_blocks[0x00][0]);
}

// --- MC6809 or HD6309 ----------------------------------------------------------

void test_cpu_model_changes_only_at_a_hard_reset()
{
    TEST_ASSERT_TRUE(g_m.cpu.model() == CpuModel::MC6809);
    g_m.setCpuModel(CpuModel::HD6309);
    TEST_ASSERT_TRUE(g_m.cpu.model() == CpuModel::MC6809);
    g_m.reset(false);
    TEST_ASSERT_TRUE(g_m.cpu.model() == CpuModel::MC6809);
    g_m.reset(true);
    TEST_ASSERT_TRUE(g_m.cpu.model() == CpuModel::HD6309);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.cpu.r.md);             // emulation mode
    g_m.cpu.r.md = 0x01;                                    // as LDMD #1 would leave it
    g_m.cpu.syncMode();
    g_m.setCpuModel(CpuModel::MC6809);
    g_m.reset(false);                                       // keeps the 6309, back to emulation mode
    TEST_ASSERT_TRUE(g_m.cpu.model() == CpuModel::HD6309);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.cpu.r.md);
    g_m.reset(true);
    TEST_ASSERT_TRUE(g_m.cpu.model() == CpuModel::MC6809);
}

void test_dir_on_blank_disk_on_the_6309()
{
    g_m.setCpuModel(CpuModel::HD6309);
    BlankDiskRig r;
    bootDiskBasic();
    TEST_ASSERT_TRUE(g_m.cpu.model() == CpuModel::HD6309);
    runLine("DSKINI0");
    assertNoBasicError();
    runLine("DIR");
    assertNoBasicError();
    runLine("PRINT FREE(0)");
    assertNoBasicError();
    TEST_ASSERT_TRUE_MESSAGE(screenAll().find(" 68") != std::string::npos, screenAll().c_str());
    TEST_ASSERT_EQUAL_HEX8(0x00, g_m.cpu.r.md);             // BASIC never leaves emulation mode
}

// The board's detect check, typed as the person will. LDD #0, then $10 $43: COMD on the
// 6309; on the 6809 the $10 is skipped and $43 is COMA (MAME m6809.lst DISPATCH10's
// default). B, stored at 483, is then $FF on a 6309 and 0 on a 6809. STB $01E3, RTS.
// In the cassette buffer (474 = $01DA), which nothing here uses.
static const char* const kDetect[] = {
    "10 DATA204,0,0,16,67,247,1,227,57\n",
    "20 FORI=474TO482:READA:POKEI,A:NEXT:EXEC474\n",
    "30 IFPEEK(483)THENPRINT\"6309\"ELSEPRINT\"6809\"\n",
};

static std::string runDetect()
{
    bootBasic();
    for (const char* line : kDetect) typeText(line);
    runLine("RUN");
    assertNoBasicError();
    return screenAll();
}

void test_detect_program_says_6809()
{
    const std::string all = runDetect();
    TEST_ASSERT_TRUE_MESSAGE(all.find("\n6809\nOK\n") != std::string::npos, all.c_str());
}

void test_detect_program_says_6309()
{
    g_m.setCpuModel(CpuModel::HD6309);
    const std::string all = runDetect();
    TEST_ASSERT_TRUE_MESSAGE(all.find("\n6309\nOK\n") != std::string::npos, all.c_str());
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_frame_cycle_count_normal);
    RUN_TEST(test_frame_cycle_count_fast);
    RUN_TEST(test_frame_count_increments);
    RUN_TEST(test_vsync_irq_through_pia0);
    RUN_TEST(test_constant_page);
    RUN_TEST(test_peek_reads_as_the_cpu_with_no_side_effects);
    RUN_TEST(test_dac_sample);
    RUN_TEST(test_sound_other_mux_channels_are_silent);
    RUN_TEST(test_sound_inhibit_holds_last_value);
    RUN_TEST(test_single_bit_sound_ignores_enable_and_mux);
    RUN_TEST(test_reset_is_at_the_idle_level);
    RUN_TEST(test_vectors_always_internal_rom);
    RUN_TEST(test_reset_reads_vector_from_rom);
    RUN_TEST(test_hard_reset_clears_ram_soft_keeps_it);
    RUN_TEST(test_gime_range_routed);
    RUN_TEST(test_unmapped_io_reads_floating_writes_ignored);
    RUN_TEST(test_pia_decode_matches_mame_map);
    RUN_TEST(test_pia_irq_line_drops_on_acknowledge_read);
    RUN_TEST(test_pia1_firq_line);
    RUN_TEST(test_gime_irq_acknowledge_drops_line);
    RUN_TEST(test_keyboard_scan_reaches_pia0);
    RUN_TEST(test_keyboard_edge_on_press_and_release);
    RUN_TEST(test_joystick_mux_and_comparator);
    RUN_TEST(test_vbord_on_expected_line);
    RUN_TEST(test_dac_write_does_not_scan_keyboard);
    RUN_TEST(test_mux_change_does_not_scan_keyboard);
    RUN_TEST(test_joystick_button_pulls_pa);
    RUN_TEST(test_ram_size_sense_follows_pia0_pb6);
    RUN_TEST(test_reset_syncs_mux_and_dac);
    RUN_TEST(test_audio_ring_drop_when_full);
    RUN_TEST(test_sound_edges_keep_their_place_inside_a_line);
    RUN_TEST(test_boot_to_ok);
    RUN_TEST(test_boot_type_print);
    RUN_TEST(test_scs_decode);
    RUN_TEST(test_becker_decode_on_and_off);
    RUN_TEST(test_becker_without_a_disk_controller);
    RUN_TEST(test_becker_reset_drops_a_half_done_exchange);
    RUN_TEST(test_becker_trace_stamp_is_frame_and_line);
    RUN_TEST(test_becker_from_a_6809_program);
    RUN_TEST(test_fdc_read_loop_last_byte_stored_nmi_ends_it);
    RUN_TEST(test_fdc_cpu_held_while_port_pending);
    RUN_TEST(test_fdc_nmi_edge_only_once);
    RUN_TEST(test_fdc_nmi_needs_latch_bit5);
    RUN_TEST(test_reset_releases_fdc_halt);
    RUN_TEST(test_dir_on_blank_disk);
    RUN_TEST(test_save_load_through_the_controller);
    RUN_TEST(test_sound_rom_tone_and_fast_clock);
    RUN_TEST(test_ram_size_changes_only_at_a_hard_reset);
    RUN_TEST(test_hard_reset_clears_the_active_size);
    RUN_TEST(test_spread_clear_holds_the_cpu_and_frames_clear_nothing);
    RUN_TEST(test_spread_clear_completes_before_the_first_instruction_512k);
    RUN_TEST(test_spread_clear_completes_before_the_first_instruction_2m);
    RUN_TEST(test_soft_reset_keeps_the_clear_and_a_hard_one_restarts_it);
    RUN_TEST(test_pacer_chunks_are_small_and_gapped_and_stop_at_the_deadline);
    RUN_TEST(test_pacer_makes_progress_past_the_deadline_and_keeps_the_gap);
    RUN_TEST(test_pacer_clears_512k_in_about_a_sixth_of_a_second);
    RUN_TEST(test_pacer_clears_2m_in_about_two_thirds_of_a_second);
    RUN_TEST(test_paused_clear_of_2m_ends_well_inside_the_api_wait);
    RUN_TEST(test_paused_clear_of_512k);
    RUN_TEST(test_cpu_high_mmu_bits_by_ram_size);
    RUN_TEST(test_2m_constant_page_is_block_0x3f);
    RUN_TEST(test_2m_frame_records_the_ff9b_bank);
    RUN_TEST(test_basic_ram_check_says_512k);
    RUN_TEST(test_basic_ram_check_says_2m);
    RUN_TEST(test_cpu_model_changes_only_at_a_hard_reset);
    RUN_TEST(test_dir_on_blank_disk_on_the_6309);
    RUN_TEST(test_detect_program_says_6809);
    RUN_TEST(test_detect_program_says_6309);
    RUN_TEST(test_banked_pak_bank_at_ff40_and_reset_to_bank_0);
    RUN_TEST(test_banked_pak_code_switches_bank_on_the_cpu);
    RUN_TEST(test_ff40_write_with_no_pak_does_nothing);
    RUN_TEST(test_pak_takes_the_slot_from_the_fdc);
    RUN_TEST(test_becker_port_beside_a_banked_pak);
    RUN_TEST(test_pak_cart_line_toggles_cb1_and_ei0);
    RUN_TEST(test_basic_autostarts_a_pak);
    return UNITY_END();
}
