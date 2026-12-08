// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_render/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: GIME text and border rendering.
// ============================================================================
#include <unity.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include "emu/coco3.h"
#include "emu/font_gime.h"
#include "emu/palette.h"
#include "emu/render.h"
#include "platform/debug_logic.h"

using namespace emu;

static uint8_t g_blocks[256][0x2000];   // 2 MB: every block the 2M mode has
alignas(4) static uint8_t g_out[640];
static RenderScratch g_scratch;
static Memory  g_mem;
static RomBuffers g_romBuf;
static Gime    g_gime(g_mem);

static const uint32_t kText = 0x10000;  // physical address of test text

static void poke(uint32_t a, std::initializer_list<uint8_t> bytes)
{
    for (uint8_t b : bytes) { g_blocks[a >> 13][a & 0x1FFF] = b; a++; }
}

static LineState baseLine()
{
    LineState ls{};
    ls.addr = kText;
    ls.ff9a = 0x2A;
    for (int i = 0; i < 16; i++) ls.palette[i] = uint8_t(0x10 + i);
    return ls;
}

static void render(const LineState& ls) { renderLine(ls, g_mem, g_out, rgbPaletteLut(), g_scratch); }

// `cell` output pixels per font pixel, starting at x.
static void assertGlyphByte(int x, uint8_t bits, uint8_t fg, uint8_t bg, int cell)
{
    for (int j = 0; j < 8; j++) {
        const uint8_t want = (bits & (0x80 >> j)) ? fg : bg;
        for (int k = 0; k < cell; k++) TEST_ASSERT_EQUAL_HEX8(want, g_out[x + j * cell + k]);
    }
}

static void assertRun(int from, int to, uint8_t v)
{
    for (int x = from; x < to; x++) TEST_ASSERT_EQUAL_HEX8(v, g_out[x]);
}

static uint8_t hiresRow(uint8_t c, int row) { return row < 11 ? font_gime[c * 12 + row + 1] : 0; }

void setUp()
{
    g_mem.attachRomBuffers(&g_romBuf);
    g_mem.setBlockCount(64);
    for (int i = 0; i < 256; i++) g_mem.attachBlock(i, g_blocks[i]);
    memset(g_blocks, 0x20, sizeof g_blocks);
    renderInit();
    g_gime.reset();
}
void tearDown() {}

// --- font ------------------------------------------------------------------

void test_font_table_is_xroar_gime_order()
{
    TEST_ASSERT_EQUAL_HEX8(0x10, font_gime[0x41 * 12 + 1]);     // 'A' apex
    TEST_ASSERT_EQUAL_HEX8(0x7C, font_gime[0x41 * 12 + 5]);     // 'A' bar
    TEST_ASSERT_EQUAL_HEX8(0x7C, font_gime[0x7F * 12 + 7]);     // last char
    TEST_ASSERT_EQUAL_HEX8(0x00, font_gime[0x20 * 12 + 4]);     // space
}

// --- border ----------------------------------------------------------------

void test_border_line_all_border_color()
{
    LineState ls = baseLine();
    ls.border = true;
    render(ls);
    assertRun(0, 640, 0x2A);
}

// --- GIME text -------------------------------------------------------------

void test_gime_text_40col_glyph()
{
    LineState ls = baseLine();
    ls.ff99 = 0x04;             // 40 columns, no attributes: palette 1 on palette 0
    ls.rowInChar = 2;
    poke(kText, {'A', 'B'});
    render(ls);
    assertGlyphByte(0, hiresRow('A', 2), ls.palette[1], ls.palette[0], 2);
    assertGlyphByte(16, hiresRow('B', 2), ls.palette[1], ls.palette[0], 2);
    TEST_ASSERT_NOT_EQUAL(0, hiresRow('A', 2));
}

void test_gime_text_40col_attribute_colors()
{
    LineState ls = baseLine();
    ls.ff99 = 0x05;             // MAME: fg = 8 + bits 5-3, bg = bits 2-0
    ls.rowInChar = 2;
    poke(kText, {'A', (1 << 3) | 2, 'B', (3 << 3) | 4});
    render(ls);
    assertGlyphByte(0, hiresRow('A', 2), ls.palette[9], ls.palette[2], 2);
    assertGlyphByte(16, hiresRow('B', 2), ls.palette[11], ls.palette[4], 2);
}

void test_gime_text_80col_underline()
{
    LineState ls = baseLine();
    ls.ff98 = 0x03;             // 8 lines per row: underline on line 7
    ls.ff99 = 0x15;
    poke(kText, {'A', 0x40 | (1 << 3), 'A', (1 << 3)});
    ls.rowInChar = 7;
    render(ls);
    assertGlyphByte(0, 0xFF, ls.palette[9], ls.palette[0], 1);
    assertGlyphByte(8, hiresRow('A', 7), ls.palette[9], ls.palette[0], 1);
    ls.rowInChar = 3;
    render(ls);
    assertGlyphByte(0, hiresRow('A', 3), ls.palette[9], ls.palette[0], 1);
    ls.ff98 = 0x05;             // 10 lines per row: line 8
    ls.rowInChar = 8;
    render(ls);
    assertGlyphByte(0, 0xFF, ls.palette[9], ls.palette[0], 1);
    ls.ff98 = 0x06;             // 11 lines per row: line 9
    ls.rowInChar = 9;
    render(ls);
    assertGlyphByte(0, 0xFF, ls.palette[9], ls.palette[0], 1);
    ls.ff98 = 0x02;             // under 8 lines: never
    ls.rowInChar = 1;
    render(ls);
    assertGlyphByte(0, hiresRow('A', 1), ls.palette[9], ls.palette[0], 1);
}

void test_gime_text_blink_clears_char_and_underline()
{
    LineState ls = baseLine();
    ls.ff98 = 0x03;
    ls.ff99 = 0x15;
    ls.rowInChar = 7;
    poke(kText, {'A', 0x80 | 0x40 | (1 << 3)});
    ls.blink = true;
    render(ls);
    assertGlyphByte(0, 0x00, ls.palette[9], ls.palette[0], 1);
    ls.blink = false;
    render(ls);
    assertGlyphByte(0, 0xFF, ls.palette[9], ls.palette[0], 1);
}

void test_gime_text_rows_past_font_are_blank()
{
    LineState ls = baseLine();
    ls.ff99 = 0x14;
    poke(kText, {0x00});        // the cedilla has a descender
    ls.rowInChar = 7;
    render(ls);
    assertGlyphByte(0, 0x10, ls.palette[1], ls.palette[0], 1);
    ls.rowInChar = 200;         // FF98 = 7: the row counter never wraps
    render(ls);
    assertGlyphByte(0, 0x00, ls.palette[1], ls.palette[0], 1);
}

void test_gime_text_32_and_64col_centered()
{
    LineState ls = baseLine();
    ls.rowInChar = 2;
    poke(kText, {'A'});
    ls.ff99 = 0x00;             // 32 columns, 2 pixels per dot
    render(ls);
    assertRun(0, 64, 0x2A);
    assertGlyphByte(64, hiresRow('A', 2), ls.palette[1], ls.palette[0], 2);
    assertRun(576, 640, 0x2A);
    ls.ff99 = 0x10;             // 64 columns, 1 pixel per dot
    render(ls);
    assertRun(0, 64, 0x2A);
    assertGlyphByte(64, hiresRow('A', 2), ls.palette[1], ls.palette[0], 1);
    assertRun(576, 640, 0x2A);
}

void test_gime_text_hscroll_wraps_at_256()
{
    LineState ls = baseLine();
    ls.ff99 = 0x14;             // 80 columns, no attributes
    ls.rowInChar = 2;
    ls.ff9f = 0x80 | 0x7F;      // offset 0xFE
    poke(kText + 0xFE, {'A', 'B'});
    poke(kText, {'C'});
    poke(kText + 0x100, {'Z'});
    render(ls);
    assertGlyphByte(0, hiresRow('A', 2), ls.palette[1], ls.palette[0], 1);
    assertGlyphByte(8, hiresRow('B', 2), ls.palette[1], ls.palette[0], 1);
    assertGlyphByte(16, hiresRow('C', 2), ls.palette[1], ls.palette[0], 1);
}

// --- VDG compatible --------------------------------------------------------

static LineState vdgLine()
{
    LineState ls = baseLine();
    ls.cocoCompat = true;
    ls.ff9a = 0x00;
    // What Super Extended BASIC programs for 32 columns.
    ls.palette[12] = 0x00; ls.palette[13] = 0x12;
    ls.palette[14] = 0x00; ls.palette[15] = 0x26;
    ls.palette[8]  = 0x01;
    ls.palette[3]  = 0x2B;
    return ls;
}

void test_vdg_32col_inverse_char()
{
    LineState ls = vdgLine();
    ls.rowInChar = 3;
    const uint8_t glyph = font_gime[0x41 * 12 + 3];
    poke(kText, {0x01, 0x41});  // $01: green on black. $41: BASIC's black on green.
    render(ls);
    assertRun(0, 64, 0x00);
    assertGlyphByte(64, glyph, 0x12, 0x00, 2);
    assertGlyphByte(64 + 16, uint8_t(~glyph), 0x12, 0x00, 2);
    assertRun(576, 640, 0x00);
}

void test_vdg_text_uses_font_row_directly_and_css()
{
    LineState ls = vdgLine();
    ls.vdgMode = 0x08;          // CSS: palette 14/15
    ls.rowInChar = 1;
    poke(kText, {0x41});
    render(ls);
    assertGlyphByte(64, uint8_t(~font_gime[0x41 * 12 + 1]), 0x26, 0x00, 2);
}

void test_vdg_char_map()
{
    // MC6847 code -> table index, per MAME's source_order.
    const struct { uint8_t code, idx; } cases[] = {
        {0x00, 0x40}, {0x1F, 0x5F}, {0x20, 0x20}, {0x3F, 0x3F},
        {0x40, 0x40}, {0x5F, 0x5F}, {0x60, 0x20}, {0x7F, 0x3F},
    };
    for (const auto& c : cases) {
        LineState ls = vdgLine();
        ls.rowInChar = 4;
        poke(kText, {c.code});
        render(ls);
        uint8_t g = font_gime[c.idx * 12 + 4];
        if (c.code & 0x40) g = uint8_t(~g);
        assertGlyphByte(64, g, 0x12, 0x00, 2);
    }
}

void test_vdg_t1_gm0_lowercase_gm1_inverts()
{
    LineState ls = vdgLine();
    ls.rowInChar = 5;
    poke(kText, {0x01, 0x41});
    ls.vdgMode = 0x10;          // GM0: $00-$3F take lower case, inverted
    render(ls);
    assertGlyphByte(64, uint8_t(~font_gime[0x61 * 12 + 5]), 0x12, 0x00, 2);
    assertGlyphByte(64 + 16, uint8_t(~font_gime[0x41 * 12 + 5]), 0x12, 0x00, 2);
    ls.vdgMode = 0x20;          // GM1: inverts everything
    render(ls);
    assertGlyphByte(64, uint8_t(~font_gime[0x41 * 12 + 5]), 0x12, 0x00, 2);
    assertGlyphByte(64 + 16, font_gime[0x41 * 12 + 5], 0x12, 0x00, 2);
}

void test_vdg_semigraphics4()
{
    LineState ls = vdgLine();
    poke(kText, {uint8_t(0x80 | (3 << 4) | 0x9)});  // top: left. bottom: right.
    ls.rowInChar = 0;
    render(ls);
    assertGlyphByte(64, 0xF0, 0x2B, 0x01, 2);
    ls.rowInChar = 5;
    render(ls);
    assertGlyphByte(64, 0xF0, 0x2B, 0x01, 2);
    ls.rowInChar = 6;
    render(ls);
    assertGlyphByte(64, 0x0F, 0x2B, 0x01, 2);
    ls.rowInChar = 11;
    render(ls);
    assertGlyphByte(64, 0x0F, 0x2B, 0x01, 2);
}

// --- graphics --------------------------------------------------------------

// Whatever the bytes, the pixels must not depend on the fill pattern.
static uint8_t pattern(uint32_t i) { return uint8_t((i * 0x9D + 0x3B) ^ (i >> 3)); }

static void pokePattern()
{
    for (uint32_t i = 0; i < 256; i++) g_blocks[kText >> 13][i] = pattern(i);
}

// MAME's emit_graphics(): `bytes` data bytes, MSB first, `xscale` output pixels
// per colour, colours from palette[base + n].
static void assertPacked(const LineState& ls, int x0, int bytes, int xscale, int bpp, int base, uint32_t offset = 0)
{
    int x = x0;
    for (int i = 0; i < bytes; i++) {
        const uint8_t data = pattern((offset + i) & 0xFF);
        for (int j = 0; j < 8 / bpp; j++) {
            const int c = (data >> (8 - (j + 1) * bpp)) & ((1 << bpp) - 1);
            for (int k = 0; k < xscale; k++, x++) TEST_ASSERT_EQUAL_HEX8(ls.palette[base + c], g_out[x]);
        }
    }
}

void test_line_across_blocks()
{
    // Starts 16 bytes before a block ends: the rest comes from the next block.
    LineState ls = baseLine();
    ls.ff98 = 0x80;
    ls.ff99 = 0x1E;             // 160 bytes, 4 bits per pixel
    ls.addr = kText + 0x2000 - 16;
    poke(ls.addr + 15, {0x12});
    poke(ls.addr + 16, {0x34});
    render(ls);
    assertRun(15 * 4, 15 * 4 + 2, 0x11);
    assertRun(15 * 4 + 2, 16 * 4, 0x12);
    assertRun(16 * 4, 16 * 4 + 2, 0x13);
    assertRun(16 * 4 + 2, 17 * 4, 0x14);
}

// Two callers, each with its own scratch (the VGA interrupt and a screenshot task):
// one's render must not disturb what the other has cached, the cross-block copy or
// the artifact colours.
static LineState pmodeLine(uint8_t vdgMode);

void test_two_scratches_interleaved()
{
    static RenderScratch a, b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    alignas(4) static uint8_t ref[640], got[640];
    const uint8_t* lut = rgbPaletteLut();

    // Two different lines, each across a block end.
    for (uint32_t i = 0; i < 0x200; i++) {
        g_blocks[(kText >> 13)][0x2000 - 0x100 + i % 0x100] = pattern(i);
        g_blocks[(kText >> 13) + 1][i] = pattern(i + 77);
        g_blocks[(kText >> 13) + 2][0x2000 - 0x100 + i % 0x100] = pattern(i + 31);
        g_blocks[(kText >> 13) + 3][i] = pattern(i + 5);
    }
    LineState one = baseLine();
    one.ff98 = 0x80;
    one.ff99 = 0x1E;            // 160 bytes, 4 bits per pixel
    one.addr = kText + 0x2000 - 40;
    LineState two = one;
    two.addr = kText + 0x6000 - 100;
    renderLine(one, g_mem, ref, lut, a);
    uint8_t copyA[RenderScratch::kLineWindow];
    memcpy(copyA, a.lineCopy, sizeof copyA);
    renderLine(two, g_mem, got, lut, b);
    TEST_ASSERT_EQUAL_MEMORY(copyA, a.lineCopy, sizeof copyA);     // b's copy went to b
    renderLine(one, g_mem, got, lut, b);
    TEST_ASSERT_EQUAL_MEMORY(ref, got, sizeof ref);
    renderLine(one, g_mem, got, lut, a);
    TEST_ASSERT_EQUAL_MEMORY(ref, got, sizeof ref);

    // PMODE 4 artifacting with other colours on each scratch, interleaved.
    setArtifactMode(1);
    memset(&g_blocks[kText >> 13][0], 0xAA, 32);
    LineState p1 = pmodeLine(0xF0);
    p1.addr = kText;
    LineState p2 = p1;
    p2.palette[9] = 0x12;
    renderLine(p1, g_mem, ref, lut, a);
    uint8_t colorsA[16];
    memcpy(colorsA, a.artifactColors, sizeof colorsA);
    renderLine(p2, g_mem, got, lut, b);
    TEST_ASSERT_EQUAL_MEMORY(colorsA, a.artifactColors, sizeof colorsA);
    TEST_ASSERT(memcmp(ref, got, sizeof ref) != 0);
    renderLine(p1, g_mem, got, lut, a);
    TEST_ASSERT_EQUAL_MEMORY(ref, got, sizeof ref);
    renderLine(p1, g_mem, got, lut, b);
    TEST_ASSERT_EQUAL_MEMORY(ref, got, sizeof ref);
}

void test_line_ending_on_block_edge_stays_in_block()
{
    // All 160 bytes fit; the next block's first byte must not be involved.
    LineState ls = baseLine();
    ls.ff98 = 0x80;
    ls.ff99 = 0x1E;
    ls.addr = kText + 0x2000 - 160;
    poke(ls.addr + 159, {0x12});
    poke(ls.addr + 160, {0x34});
    render(ls);
    assertRun(159 * 4, 159 * 4 + 2, 0x11);
    assertRun(159 * 4 + 2, 160 * 4, 0x12);
}

void test_hscroll_across_blocks()
{
    // Without the offset this line fits in its block, with it the shown bytes don't.
    LineState ls = baseLine();
    ls.ff98 = 0x80;
    ls.ff99 = 0x1E;
    ls.ff9f = 0x80 | 16;        // 32 bytes along; the offset is 7 bits, times 2
    ls.addr = kText + 0x2000 - 170;
    poke(ls.addr + 169, {0x12});    // last of the block, shown as byte 137
    // First of the next block, byte 138. That block elsewhere: running on past the
    // end of the first would then read the wrong byte.
    const int next = int((ls.addr + 170) >> 13);
    poke(uint32_t(next + 4) << 13, {0x34});
    g_mem.attachBlock(next, g_blocks[next + 4]);
    render(ls);
    g_mem.attachBlock(next, g_blocks[next]);
    assertRun(137 * 4 + 2, 138 * 4, 0x12);
    assertRun(138 * 4, 138 * 4 + 2, 0x13);
}

void test_gfx_320x16color()
{
    LineState ls = baseLine();
    ls.ff98 = 0x80;
    ls.ff99 = 0x1E;             // 160 bytes, 4 bits per pixel
    poke(kText, {0x12, 0xF0});
    render(ls);
    const uint8_t want[8] = {ls.palette[1], ls.palette[1], ls.palette[2], ls.palette[2],
                             ls.palette[15], ls.palette[15], ls.palette[0], ls.palette[0]};
    for (int x = 0; x < 8; x++) TEST_ASSERT_EQUAL_HEX8(want[x], g_out[x]);
}

void test_gfx_640x4color()
{
    LineState ls = baseLine();
    ls.ff98 = 0x80;
    ls.ff99 = 0x1D;             // 160 bytes, 2 bits per pixel
    poke(kText, {0x1B});
    render(ls);
    for (int x = 0; x < 4; x++) TEST_ASSERT_EQUAL_HEX8(ls.palette[x], g_out[x]);
    pokePattern();
    render(ls);
    assertPacked(ls, 0, 160, 1, 2, 0);
}

void test_gfx_256x2color_centered()
{
    LineState ls = baseLine();
    ls.ff98 = 0x80;
    ls.ff99 = 0x08;             // 32 bytes, 1 bit per pixel
    poke(kText, {0x80});
    render(ls);
    assertRun(0, 64, 0x2A);
    assertRun(64, 66, ls.palette[1]);
    assertRun(66, 80, ls.palette[0]);
    assertRun(576, 640, 0x2A);
}

// Copied from MAME update_screen(), including the odd ones: 0x18 and 0x1C have
// 2 bits per pixel, and x2 repeats x3.
void test_gfx_all_ff99_modes()
{
    static const struct { uint8_t ff99; int bytes, xscale, bpp; } modes[] = {
        {0x00,  16,  4, 1}, {0x01,  16,  8, 2}, {0x02,  16, 16, 4}, {0x03,  16, 16, 4},
        {0x04,  20,  4, 1}, {0x05,  20,  8, 2}, {0x06,  20, 16, 4}, {0x07,  20, 16, 4},
        {0x08,  32,  2, 1}, {0x09,  32,  4, 2}, {0x0A,  32,  8, 4}, {0x0B,  32,  8, 4},
        {0x0C,  40,  2, 1}, {0x0D,  40,  4, 2}, {0x0E,  40,  8, 4}, {0x0F,  40,  8, 4},
        {0x10,  64,  1, 1}, {0x11,  64,  2, 2}, {0x12,  64,  4, 4}, {0x13,  64,  4, 4},
        {0x14,  80,  1, 1}, {0x15,  80,  2, 2}, {0x16,  80,  4, 4}, {0x17,  80,  4, 4},
        {0x18, 128,  1, 2}, {0x19, 128,  1, 2}, {0x1A, 128,  2, 4}, {0x1B, 128,  2, 4},
        {0x1C, 160,  1, 2}, {0x1D, 160,  1, 2}, {0x1E, 160,  2, 4}, {0x1F, 160,  2, 4},
    };
    pokePattern();
    for (const auto& m : modes) {
        LineState ls = baseLine();
        ls.ff98 = 0x80;
        ls.ff99 = uint8_t(0x60 | m.ff99);   // geometry bits don't matter here
        memset(g_out, 0xEE, sizeof g_out);
        render(ls);
        const bool wide = m.ff99 & 0x04;
        assertPacked(ls, wide ? 0 : 64, m.bytes, m.xscale, m.bpp, 0);
        if (!wide) {
            assertRun(0, 64, 0x2A);
            assertRun(576, 640, 0x2A);
        }
    }
}

void test_hscroll_ff9f()
{
    pokePattern();
    LineState ls = baseLine();
    ls.ff98 = 0x80;
    ls.ff99 = 0x1E;
    ls.ff9f = 0x05;             // applies whatever bit 7 says: offset = 2 x 5
    render(ls);
    assertPacked(ls, 0, 160, 2, 4, 0, 10);
    ls.ff9f = 0x85;
    render(ls);
    assertPacked(ls, 0, 160, 2, 4, 0, 10);
}

void test_hscroll_wraps_at_256()
{
    LineState ls = baseLine();
    ls.ff98 = 0x80;
    ls.ff99 = 0x1E;
    ls.ff9f = 0xFF;             // offset 0xFE
    poke(kText + 0xFE, {0x12, 0x34});
    poke(kText, {0x56});
    poke(kText + 0x100, {0x77});
    render(ls);
    const int want[6] = {1, 2, 3, 4, 5, 6};
    for (int i = 0; i < 6; i++) {
        TEST_ASSERT_EQUAL_HEX8(ls.palette[want[i]], g_out[i * 2]);
        TEST_ASSERT_EQUAL_HEX8(ls.palette[want[i]], g_out[i * 2 + 1]);
    }
}

// The reference for the fast paths: emitGraphics' generic per-pixel loop as it was
// before Task 56d (c6af133), reading the window from g_blocks through the identity
// block map these tests attach (bank 0, 512K).
static void refEmitGraphics(uint32_t addr, uint8_t* out, uint32_t offset, int bytes, int bpp, int xscale,
                            const uint8_t* colors)
{
    const int perByte = 8 / bpp;
    const uint8_t mask = uint8_t((1 << bpp) - 1);
    uint32_t* p = reinterpret_cast<uint32_t*>(out);
    const uint32_t scale = xscale == 1 ? 0x01u : xscale == 2 ? 0x0101u : 0x01010101u;
    const int step = xscale >= 4 ? 32 : xscale * 8;
    const int wordsPerPixel = xscale >= 4 ? xscale / 4 : 1;
    uint32_t rep[16];
    for (int i = 0; i < (1 << bpp); i++) rep[i] = colors[i] * scale;
    uint32_t acc = 0;
    int shift = 0;
    for (int i = 0; i < bytes; i++) {
        const uint32_t a = addr + ((offset + i) & 0xFF);
        uint8_t data = g_blocks[(a >> 13) & 63][a & 0x1FFF];   // 512K: setUp's 64 blocks
        for (int j = 0; j < perByte; j++) {
            data = uint8_t((data << bpp) | (data >> (8 - bpp)));
            const uint32_t v = rep[data & mask];
            if (step == 32) {
                for (int k = 0; k < wordsPerPixel; k++) *p++ = v;
            } else {
                acc |= v << shift;
                shift += step;
                if (shift == 32) {
                    *p++ = acc;
                    acc = 0;
                    shift = 0;
                }
            }
        }
    }
}

static uint32_t g_rng = 0x12345678u;
static uint32_t rnd()
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

// Random line data around ls.addr, a random palette and a random 64-entry LUT.
static void randomise(LineState& ls, uint8_t* lut)
{
    for (int i = 0; i < 64; i++) lut[i] = uint8_t(rnd());
    for (int i = 0; i < 16; i++) ls.palette[i] = uint8_t(rnd());
    ls.ff9a = uint8_t(rnd());
    for (uint32_t i = 0; i < 0x200; i++) {
        const uint32_t a = ls.addr + i;
        g_blocks[(a >> 13) & 63][a & 0x1FFF] = uint8_t(rnd());
    }
}

static void expectGimeGraphics(const LineState& ls, const uint8_t* lut, const char* what)
{
    alignas(4) uint8_t want[640];
    memset(want, 0xEE, sizeof want);
    const bool wide = ls.ff99 & 0x04;
    const unsigned res = (ls.ff99 >> 3) & 3;
    const unsigned depth = ls.ff99 & 3;
    const int bytes = (wide ? 20 : 16) << res;
    const int bpp = depth >= 2 ? 4 : (depth == 1 || res == 3) ? 2 : 1;
    const int xscale = (32 >> res) / (8 / bpp);
    uint8_t colors[16];
    for (int i = 0; i < (1 << bpp); i++) colors[i] = lut[ls.palette[i] & 0x3F];
    if (!wide) {
        memset(want, lut[ls.ff9a & 0x3F], 64);
        memset(want + 576, lut[ls.ff9a & 0x3F], 64);
    }
    refEmitGraphics(ls.addr, wide ? want : want + 64, uint32_t(ls.ff9f & 0x7F) * 2, bytes, bpp, xscale, colors);
    memset(g_out, 0xEE, sizeof g_out);
    renderLine(ls, g_mem, g_out, lut, g_scratch);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(want, g_out, 640, what);
}

// Every GIME graphics mode, against the reference: wide/narrow, res 0-3, depth 0-3,
// offsets 0, mid and the 256-byte wrap, random data, palette and LUT, and lines that
// cross a block.
void test_gfx_fast_paths_match_reference()
{
    static const uint8_t offsets[] = {0x00, 0x01, 0x05, 0x40, 0x7F, 0x85, 0xFF};
    static const uint32_t addrs[] = {kText, kText + 0x2000 - 37, 0x7E000u + 0x1F80};
    uint8_t lut[64];
    char what[64];
    for (uint32_t addr : addrs) {
        for (int m = 0; m < 32; m++) {
            for (uint8_t off : offsets) {
                for (int trial = 0; trial < 3; trial++) {
                    LineState ls = baseLine();
                    ls.addr = addr;
                    ls.ff98 = 0x80;
                    ls.ff99 = uint8_t((rnd() & 0x60) | m);
                    ls.ff9f = off;
                    randomise(ls, lut);
                    snprintf(what, sizeof what, "ff99 %02X ff9f %02X addr %05X", ls.ff99, off, unsigned(addr));
                    expectGimeGraphics(ls, lut, what);
                }
            }
        }
    }
}

// gshell: FF99 0x35, 80 bytes a line, 2 bits per pixel, x2 (320x200x4).
void test_gfx_gshell_0x35_matches_reference()
{
    uint8_t lut[64];
    for (uint8_t off : {0x00, 0x10, 0x7F}) {
        for (int trial = 0; trial < 8; trial++) {
            LineState ls = baseLine();
            ls.ff98 = 0x80;
            ls.ff99 = 0x35;
            ls.ff9f = off;
            randomise(ls, lut);
            expectGimeGraphics(ls, lut, "gshell 0x35");
        }
    }
}

// The VDG graphics modes (no artifacting) go through the same emitter.
void test_vdg_gfx_fast_paths_match_reference()
{
    uint8_t lut[64];
    setArtifactMode(0);
    for (int gm = 0; gm < 8; gm++) {
        for (int v = 0; v < 4; v++) {
            const bool css = v & 1, v0 = v & 2;
            LineState ls = baseLine();
            ls.cocoCompat = true;
            ls.vdgMode = uint8_t(0x80 | (gm << 4) | (css ? 0x08 : 0) | (v0 ? 1 : 0));
            randomise(ls, lut);
            const bool sized = gm == 0 || ((gm & 1) && gm != 7);
            const int bytes = (sized && v0) ? 16 : 32;
            const int bpp = (gm & 1) ? 1 : 2;
            const int base = bpp == 1 ? (css ? 10 : 8) : (css ? 4 : 0);
            uint8_t colors[4];
            for (int i = 0; i < (1 << bpp); i++) colors[i] = lut[ls.palette[base + i] & 0x3F];
            alignas(4) uint8_t want[640];
            memset(want, lut[ls.ff9a & 0x3F], sizeof want);
            refEmitGraphics(ls.addr, want + 64, 0, bytes, bpp, (512 / bytes) / (8 / bpp), colors);
            renderLine(ls, g_mem, g_out, lut, g_scratch);
            TEST_ASSERT_EQUAL_HEX8_ARRAY(want, g_out, 640);
        }
    }
    setArtifactMode(1);
}

// --- VDG graphics ----------------------------------------------------------

static LineState pmodeLine(uint8_t vdgMode)
{
    LineState ls = baseLine();
    ls.cocoCompat = true;
    ls.vdgMode = vdgMode;
    ls.palette[8] = 0x00;   ls.palette[9] = 0x3F;
    ls.palette[10] = 0x00;  ls.palette[11] = 0x12;
    return ls;
}

void test_pmode1_4color_vdg()
{
    LineState ls = pmodeLine(0xC0);     // CG3: 32 bytes, 4 colours, 4 pixels each
    poke(kText, {0x1B});
    render(ls);
    assertRun(0, 64, 0x2A);
    for (int c = 0; c < 4; c++) assertRun(64 + c * 4, 64 + c * 4 + 4, ls.palette[c]);
    ls.vdgMode = 0xC8;                  // CSS: palette 4..7
    render(ls);
    for (int c = 0; c < 4; c++) assertRun(64 + c * 4, 64 + c * 4 + 4, ls.palette[4 + c]);
    assertRun(576, 640, 0x2A);
}

// MAME emit_mc6847_samples() and the V0 cases in update_screen().
void test_vdg_graphics_all_modes()
{
    static const struct { uint8_t gm; bool v0; int bytes, xscale, bpp; } modes[] = {
        {0, false, 32, 4, 2}, {0, true, 16, 8, 2},
        {1, false, 32, 2, 1}, {1, true, 16, 4, 1},
        {2, false, 32, 4, 2}, {2, true, 32, 4, 2},
        {3, false, 32, 2, 1}, {3, true, 16, 4, 1},
        {4, false, 32, 4, 2}, {4, true, 32, 4, 2},
        {5, false, 32, 2, 1}, {5, true, 16, 4, 1},
        {6, false, 32, 4, 2}, {6, true, 32, 4, 2},
        {7, false, 32, 2, 1}, {7, true, 32, 2, 1},
    };
    pokePattern();
    setArtifactMode(0);
    for (const auto& m : modes) {
        for (int css = 0; css < 2; css++) {
            LineState ls = pmodeLine(uint8_t(0x80 | (m.gm << 4) | (css ? 0x08 : 0) | (m.v0 ? 1 : 0)));
            ls.ff9f = 0x7F;     // ignored in legacy video
            ls.ff99 = 0x04;     // and so is "wide"
            render(ls);
            assertRun(0, 64, 0x2A);
            assertPacked(ls, 64, m.bytes, m.xscale, m.bpp, m.bpp == 1 ? (css ? 10 : 8) : (css ? 4 : 0));
            assertRun(576, 640, 0x2A);
        }
    }
}

// Artifact expectations are worked out by hand from MAME's artifact_colors and
// artifact_correction (mc6847.cpp), through the 2 bit per channel output. With
// black/white: colour 9 phase A = (1, .5, 0) = (3,2,0) = 0x34, colour 10 phase
// A = (0, .5, 1) = (0,2,3) = 0x19.
static const uint8_t kArtifactOrange = 0x34;
static const uint8_t kArtifactBlue = 0x19;

void test_pmode4_artifact_phase_a()
{
    LineState ls = pmodeLine(0xF0);
    setArtifactMode(1);
    memset(&g_blocks[kText >> 13][0], 0xAA, 32);
    render(ls);
    // Away from the ends. x even with a 1 at x: window 101010 = 42, entries 84/85 = 9,9.
    assertRun(64 + 8, 576 - 8, kArtifactOrange);
    memset(&g_blocks[kText >> 13][0], 0x55, 32);
    render(ls);
    assertRun(64 + 8, 576 - 8, kArtifactBlue);
}

void test_pmode4_artifact_phase_b_swaps_colors()
{
    LineState ls = pmodeLine(0xF0);
    setArtifactMode(2);
    memset(&g_blocks[kText >> 13][0], 0xAA, 32);
    render(ls);
    assertRun(64 + 8, 576 - 8, kArtifactBlue);
    memset(&g_blocks[kText >> 13][0], 0x55, 32);
    render(ls);
    assertRun(64 + 8, 576 - 8, kArtifactOrange);
}

void test_pmode4_solid_runs_stay_c0_c1()
{
    LineState ls = pmodeLine(0xF0);
    setArtifactMode(1);
    memset(&g_blocks[kText >> 13][0], 0xFF, 32);
    render(ls);
    assertRun(64 + 8, 576 - 8, 0x3F);
    memset(&g_blocks[kText >> 13][0], 0x00, 32);
    render(ls);
    assertRun(64 + 8, 576 - 8, 0x00);
}

void test_pmode4_artifact_off_is_plain()
{
    pokePattern();
    setArtifactMode(0);
    LineState ls = pmodeLine(0xF0);
    render(ls);
    assertPacked(ls, 64, 32, 2, 1, 8);
}

void test_artifact_defaults_to_phase_a()
{
    LineState ls = pmodeLine(0xF0);     // MAME's port default is "Standard"
    memset(&g_blocks[kText >> 13][0], 0xAA, 32);
    render(ls);
    assertRun(64 + 8, 576 - 8, kArtifactOrange);
}

// The 6-bit window reaches into the border pixels on both sides: MAME compares
// them with c1 as it does any pixel.
void test_pmode4_artifact_window_sees_border()
{
    LineState ls = pmodeLine(0xF8);     // CSS: c0 = palette 10, c1 = palette 11
    ls.palette[10] = 0x00;
    ls.palette[11] = 0x3F;
    setArtifactMode(1);
    memset(&g_blocks[kText >> 13][0], 0x00, 32);
    g_blocks[kText >> 13][31] = 0x03;

    ls.ff9a = 0x3F;                     // border == c1
    render(ls);
    // x=0: 110000 = 48, entries 96/97 = 2,13. 2 = (.157,0,.157) = 0x00;
    // 13 phase A = (0,0,.236) = (0,0,1) = 0x01.
    assertRun(64, 66, 0x00);
    assertRun(66, 68, 0x01);
    // x=254: 001111 = 15, entries 30/31 = 12,15. 12 phase A = (1,.942,.785) =
    // (3,3,2) = 0x3E.
    assertRun(572, 574, 0x3E);
    assertRun(574, 576, 0x3F);

    ls.ff9a = 0x12;                     // border != c1
    render(ls);
    assertRun(64, 68, 0x00);            // x=0: window 0, entries 0,0
    // x=254: 001100 = 12, entries 24/25 = 4,4. 4 phase A = (1,.824,1) = (3,2,3) = 0x3D.
    assertRun(572, 576, 0x3D);
    assertRun(0, 64, 0x12);
    assertRun(576, 640, 0x12);
}

void test_pmode4_artifact_follows_palette_and_css()
{
    LineState ls = pmodeLine(0xF0);
    setArtifactMode(1);
    memset(&g_blocks[kText >> 13][0], 0xAA, 32);
    ls.palette[9] = 0x12;               // green: (0, .5 of 3, 0) = (0,2,0) = 0x10
    render(ls);
    assertRun(64 + 8, 576 - 8, 0x10);
    ls.palette[9] = 0x3F;               // the table has to follow
    render(ls);
    assertRun(64 + 8, 576 - 8, kArtifactOrange);
    ls.vdgMode = 0xF8;                  // CSS uses 10/11 instead
    ls.palette[10] = 0x3F;
    ls.palette[11] = 0x00;              // (1-1, 1-.5, 1-0) = (0,2,3)
    render(ls);
    assertRun(64 + 8, 576 - 8, kArtifactBlue);
}

void test_artifact_only_in_rg6()
{
    pokePattern();
    setArtifactMode(1);
    // MAME: only AG with GM2-0 all set, and only in legacy video.
    LineState ls = pmodeLine(0xE0);
    render(ls);
    assertPacked(ls, 64, 32, 4, 2, 0);
    ls = pmodeLine(0xD0);
    render(ls);
    assertPacked(ls, 64, 32, 2, 1, 8);
    ls = baseLine();
    ls.ff98 = 0x80;
    ls.ff99 = 0x08;                     // the GIME's own 256x2
    render(ls);
    assertPacked(ls, 64, 32, 2, 1, 0);
}

// --- monitor LUT -----------------------------------------------------------

// rawColor: takes RRGGBB as 2 bits each, gives the device pixel. This "device"
// scrambles it, to show that everything goes through rawColor.
static uint8_t g_device[64];
static const uint8_t* deviceColor(uint8_t rgb222) { return &g_device[rgb222 & 0x3F]; }
static uint8_t dev(int r, int g, int b) { return uint8_t(((r << 4) | (g << 2) | b) ^ 0xA5); }

static void initDevice()
{
    for (int i = 0; i < 64; i++) g_device[i] = uint8_t(i ^ 0xA5);
}

void test_build_lut_rgb()
{
    initDevice();
    uint8_t lut[64];
    buildLut(MonitorType::RGB, lut, deviceColor);
    TEST_ASSERT_EQUAL_HEX8(dev(0, 0, 0), lut[0x00]);
    TEST_ASSERT_EQUAL_HEX8(dev(3, 3, 3), lut[0x3F]);
    TEST_ASSERT_EQUAL_HEX8(dev(0, 3, 0), lut[0x12]);    // R1 G1 B1 R0 G0 B0
    TEST_ASSERT_EQUAL_HEX8(dev(3, 0, 0), lut[0x24]);
    TEST_ASSERT_EQUAL_HEX8(dev(2, 1, 0), lut[0x22]);
    TEST_ASSERT_EQUAL_HEX8(dev(0, 0, 1), lut[0x01]);
}

void test_build_lut_composite_uses_mame_table()
{
    initDevice();
    uint8_t lut[64];
    buildLut(MonitorType::Composite, lut, deviceColor);
    TEST_ASSERT_EQUAL_HEX8(dev(0, 0, 0), lut[0]);
    TEST_ASSERT_EQUAL_HEX8(dev(0, 1, 0), lut[1]);       // 0x004C00
    TEST_ASSERT_EQUAL_HEX8(dev(0, 2, 0), lut[0x12]);    // 0x288F00
    TEST_ASSERT_EQUAL_HEX8(dev(2, 2, 2), lut[32]);      // 0x747474: the ramp keeps 0x2d2d2d at (1,1,1)
    TEST_ASSERT_EQUAL_HEX8(dev(3, 3, 3), lut[63]);
    TEST_ASSERT_EQUAL_HEX32(0x288F00, gimeColorComposite(0x12));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, gimeColorComposite(63));
}

// Rec.601 luma in thousandths, of a 0xRRGGBB colour or an RRGGBB cell.
static int32_t lumaOf(uint32_t rgb) { return 299 * int32_t((rgb >> 16) & 0xFF) + 587 * int32_t((rgb >> 8) & 0xFF) + 114 * int32_t(rgb & 0xFF); }
static uint32_t cellRgb(uint8_t cell) { return uint32_t((cell >> 4) & 3) * 0x550000u + uint32_t((cell >> 2) & 3) * 0x5500u + uint32_t(cell & 3) * 0x55u; }
static uint32_t dist2(uint32_t a, uint32_t b)
{
    uint32_t d = 0;
    for (int s = 0; s <= 16; s += 8) {
        const int32_t x = int32_t((a >> s) & 0xFF) - int32_t((b >> s) & 0xFF);
        d += uint32_t(x * x);
    }
    return d;
}

// The cell each composite colour goes to, through buildLut and the scrambled device.
static void compositeLutCells(uint8_t* cells)
{
    initDevice();
    uint8_t lut[64];
    buildLut(MonitorType::Composite, lut, deviceColor);
    for (int c = 0; c < 64; c++) cells[c] = uint8_t(lut[c] ^ 0xA5);
}

void test_composite_cells_are_what_buildlut_uses()
{
    uint8_t viaLut[64], direct[64];
    compositeLutCells(viaLut);
    compositeCells(direct);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(direct, viaLut, 64);
}

void test_composite_grey_ramp_is_four_greys_in_luma_order()
{
    uint8_t cells[64];
    compositeLutCells(cells);
    TEST_ASSERT_EQUAL_HEX8(0x00, cells[0]);
    TEST_ASSERT_EQUAL_HEX8(0x15, cells[16]);    // 0x2d2d2d -> 0x555555
    TEST_ASSERT_EQUAL_HEX8(0x2A, cells[32]);    // 0x747474 -> 0xAAAAAA
    TEST_ASSERT_EQUAL_HEX8(0x3F, cells[48]);
    const int ramp[4] = {0, 16, 32, 48};
    for (int i = 1; i < 4; i++) {
        TEST_ASSERT_TRUE(lumaOf(gimeColorComposite(ramp[i - 1])) < lumaOf(gimeColorComposite(ramp[i])));
        TEST_ASSERT_TRUE(lumaOf(cellRgb(cells[ramp[i - 1]])) < lumaOf(cellRgb(cells[ramp[i]])));
    }
}

// 12% of 255 is the rule compositeCells keeps. Measured: the colours that do share
// a cell are at most 13 levels (5%) apart in luma.
void test_composite_colours_apart_in_luma_stay_apart()
{
    uint8_t cells[64];
    compositeLutCells(cells);
    int32_t widestShared = 0;
    for (int a = 0; a < 64; a++)
        for (int b = a + 1; b < 64; b++) {
            int32_t d = lumaOf(gimeColorComposite(a)) - lumaOf(gimeColorComposite(b));
            if (d < 0) d = -d;
            if (d >= 30600) {
                char msg[32];
                snprintf(msg, sizeof msg, "colours %d and %d", a, b);
                TEST_ASSERT_NOT_EQUAL_MESSAGE(cells[a], cells[b], msg);
            }
            if (cells[a] == cells[b] && d > widestShared) widestShared = d;
        }
    TEST_ASSERT_TRUE(widestShared <= 13000);
}

// The grey 0x747474 goes furthest, to 0xAAAAAA: 54 per channel, 94 in all. No
// other colour is more than 75 from its cell.
void test_composite_colours_stay_near()
{
    uint8_t cells[64];
    compositeLutCells(cells);
    for (int c = 0; c < 64; c++) {
        const uint32_t d = dist2(gimeColorComposite(c), cellRgb(cells[c]));
        TEST_ASSERT_TRUE_MESSAGE(d <= (c == 32 ? 94u * 94u : 75u * 75u), "too far from its composite colour");
    }
}

// The exact count is pinned on purpose. When kFreeBonus or the mapping in palette.cpp changes,
// update the number here to the new result (and docs/gime.md); do not remove the test.
void test_composite_distinct_count()
{
    uint8_t cells[64];
    compositeLutCells(cells);
    bool oldSeen[64] = {}, newSeen[64] = {};
    int before = 0, after = 0;
    for (int c = 0; c < 64; c++) {
        const uint8_t o = rgb222(gimeColorComposite(c));
        if (!oldSeen[o]) { oldSeen[o] = true; before++; }
        if (!newSeen[cells[c]]) { newSeen[cells[c]] = true; after++; }
    }
    TEST_ASSERT_EQUAL_INT(37, before);      // plain nearest colour
    TEST_ASSERT_EQUAL_INT(46, after);
}

// dbgLineFetchBytes is how many bytes VGA_STATS experiment 1 copies to internal RAM before
// renderLine. If renderLine read past it, the copy would be too small and exp 1 would show a
// wrong picture. Poison every byte beyond the claimed count, two different ways, and the
// line must come out the same. Every legacy VDG mode and every GIME FF98/FF99/FF9F mix.
static void guardLine(const LineState& ls, const char* what)
{
    const uint32_t n = dbgLineFetchBytes(ls);
    uint8_t want[640];
    for (int pass = 0; pass < 2; pass++) {
        for (uint32_t i = 0; i < 600; i++)
            poke(kText + i, {uint8_t(i < n ? (i * 37 + 11) : (pass ? 0xA5 : 0x5A))});
        render(ls);
        if (pass == 0) memcpy(want, g_out, 640);
        else TEST_ASSERT_EQUAL_MEMORY_MESSAGE(want, g_out, 640, what);
    }
}

void test_line_fetch_bytes_cover_what_renderline_reads()
{
    initDevice();
    char what[48];
    for (int v = 0; v < 256; v++) {
        LineState ls = baseLine();
        ls.cocoCompat = true;
        ls.vdgMode = uint8_t(v);
        snprintf(what, sizeof what, "vdgMode %02X", v);
        guardLine(ls, what);
    }
    for (int m : {0x03, 0x80, 0x00, 0x83}) {
        for (int f9 = 0; f9 < 128; f9++) {
            for (int off : {0x00, 0x81}) {
                LineState ls = baseLine();
                ls.ff98 = uint8_t(m);
                ls.ff99 = uint8_t(f9);
                ls.ff9f = uint8_t(off);
                snprintf(what, sizeof what, "ff98 %02X ff99 %02X ff9f %02X", m, f9, off);
                guardLine(ls, what);
            }
        }
    }
}

void test_build_lut_rgb_is_the_old_lut()
{
    initDevice();
    uint8_t lut[64];
    buildLut(MonitorType::RGB, lut, deviceColor);
    for (int c = 0; c < 64; c++) {
        TEST_ASSERT_EQUAL_HEX8(*deviceColor(rgb222(gimeColorRgb(c))), lut[c]);
        const int r = ((c >> 4) & 2) | ((c >> 2) & 1), g = ((c >> 3) & 2) | ((c >> 1) & 1), b = ((c >> 2) & 2) | (c & 1);
        TEST_ASSERT_EQUAL_HEX8(dev(r, g, b), lut[c]);   // R1 G1 B1 R0 G0 B0, one to one
    }
}

void test_artifact_mixes_in_the_monitors_colors()
{
    initDevice();
    uint8_t lut[64];
    memset(&g_blocks[kText >> 13][0], 0xAA, 32);
    LineState ls = pmodeLine(0xF0);
    ls.palette[9] = 0x12;
    setArtifactMode(1);

    buildLut(MonitorType::RGB, lut, deviceColor);
    renderLine(ls, g_mem, g_out, lut, g_scratch);
    assertRun(64 + 8, 576 - 8, dev(0, 2, 0));           // half of 0x00FF00

    buildLut(MonitorType::Composite, lut, deviceColor);
    renderLine(ls, g_mem, g_out, lut, g_scratch);
    assertRun(64 + 8, 576 - 8, dev(0, 1, 0));           // colour 9 takes all of R, half of G: (0x28, 0x48, 0)
}

// --- line state ------------------------------------------------------------

static void walkFrame(LineState (&lines)[kVisibleLines], uint8_t vdg)
{
    g_gime.newFrame();
    for (int l = 0; l < kVisibleLines; l++) {
        g_gime.recordLine(l, lines[l], vdg);
        g_gime.advanceVideoLine(vdg);
    }
}

void test_legacy_address_rows_and_borders()
{
    static LineState l[kVisibleLines];
    g_gime.write(0xFF90, 0x80);     // COCO bit set: VDG compatible (MAME m_legacy_video)
    g_gime.write(0xFF9C, 0x0F);     // 12 lines per row
    g_gime.write(0xFF9D, 0xE0);
    g_gime.write(0xFFC9, 0);        // SAM F1: offset 0x400
    walkFrame(l, 0x00);
    TEST_ASSERT_TRUE(l[24].border);
    TEST_ASSERT_TRUE(l[24].cocoCompat);
    TEST_ASSERT_FALSE(l[25].border);
    TEST_ASSERT_EQUAL_HEX32(0x70400, l[25].addr);
    TEST_ASSERT_EQUAL_UINT8(0, l[25].rowInChar);
    TEST_ASSERT_EQUAL_HEX32(0x70400, l[36].addr);
    TEST_ASSERT_EQUAL_UINT8(11, l[36].rowInChar);
    TEST_ASSERT_EQUAL_HEX32(0x70420, l[37].addr);
    TEST_ASSERT_EQUAL_UINT8(0, l[37].rowInChar);
    TEST_ASSERT_FALSE(l[216].border);
    TEST_ASSERT_TRUE(l[217].border);
}

void test_legacy_border_colors()
{
    static LineState l[kVisibleLines];
    g_gime.write(0xFF90, 0x80);
    g_gime.write(0xFF9A, 0x3F);     // ignored in legacy
    walkFrame(l, 0x00);
    TEST_ASSERT_EQUAL_HEX8(0x00, l[0].ff9a);    // text: black
    walkFrame(l, 0x40);
    TEST_ASSERT_EQUAL_HEX8(0x12, l[0].ff9a);    // GM2: green
    walkFrame(l, 0x48);
    TEST_ASSERT_EQUAL_HEX8(0x26, l[0].ff9a);    // GM2, CSS: orange
    walkFrame(l, 0x80);
    TEST_ASSERT_EQUAL_HEX8(0x12, l[0].ff9a);    // graphics: green
    walkFrame(l, 0x88);
    TEST_ASSERT_EQUAL_HEX8(0x3F, l[0].ff9a);    // graphics, CSS: white
}

void test_legacy_mode_bits_recorded()
{
    static LineState l[kVisibleLines];
    g_gime.write(0xFF90, 0x80);
    g_gime.write(0xFFC1, 0);        // V0
    walkFrame(l, 0x8F);
    TEST_ASSERT_EQUAL_HEX8(0x89, l[30].vdgMode);    // PB7-3 | V2-0
}

void test_legacy_graphics_pitch()
{
    static LineState l[kVisibleLines];
    g_gime.write(0xFF90, 0x80);
    g_gime.write(0xFFC1, 0);        // V0: table entry 1, 3 lines per row, 16 bytes
    walkFrame(l, 0x80);
    TEST_ASSERT_EQUAL_HEX32(0, l[27].addr);
    TEST_ASSERT_EQUAL_HEX32(16, l[28].addr);
    walkFrame(l, 0xF0);             // GM2|GM1|GM0: always 32 bytes
    TEST_ASSERT_EQUAL_HEX32(32, l[28].addr);
}

void test_gime_mode_base_scroll_and_pitch()
{
    static LineState l[kVisibleLines];
    g_gime.write(0xFF90, 0x00);
    g_gime.write(0xFF98, 0x03);     // 8 lines per row
    g_gime.write(0xFF99, 0x15);     // 80 columns + attributes: 160 bytes
    g_gime.write(0xFF9A, 0x15);
    g_gime.write(0xFF9C, 0x02);     // starts two lines into the first row
    g_gime.write(0xFF9D, 0x12);
    g_gime.write(0xFF9E, 0x34);
    g_gime.write(0xFF9F, 0x05);
    walkFrame(l, 0x00);
    const uint32_t base = (0x12u << 11) | (0x34u << 3);
    TEST_ASSERT_FALSE(l[25].cocoCompat);
    TEST_ASSERT_EQUAL_HEX8(0x15, l[0].ff9a);
    TEST_ASSERT_EQUAL_HEX32(base, l[25].addr);
    TEST_ASSERT_EQUAL_UINT8(2, l[25].rowInChar);
    TEST_ASSERT_EQUAL_UINT8(7, l[30].rowInChar);
    TEST_ASSERT_EQUAL_HEX32(base + 160, l[31].addr);
    TEST_ASSERT_EQUAL_UINT8(0, l[31].rowInChar);
    TEST_ASSERT_EQUAL_HEX8(0x05, l[31].ff9f);
    TEST_ASSERT_EQUAL_HEX8(0x15, l[31].ff99);
    g_gime.write(0xFF9F, 0x85);     // virtual screen: 256 byte pitch
    walkFrame(l, 0x00);
    TEST_ASSERT_EQUAL_HEX32(base + 256, l[31].addr);
}

void test_gime_graphics_pitch_table()
{
    static LineState l[kVisibleLines];
    g_gime.write(0xFF98, 0x80);     // graphics, one line per row
    const struct { uint8_t ff99; uint32_t pitch; } cases[] = {
        {0x00, 16}, {0x04, 20}, {0x08, 32}, {0x0C, 40},
        {0x10, 64}, {0x14, 80}, {0x18, 128}, {0x1C, 160},
    };
    for (const auto& c : cases) {
        g_gime.write(0xFF99, c.ff99);
        walkFrame(l, 0x00);
        TEST_ASSERT_EQUAL_HEX32(c.pitch, l[26].addr - l[25].addr);
    }
}

void test_geometry_225_and_zero()
{
    static LineState l[kVisibleLines];
    g_gime.write(0xFF99, 0x60);
    walkFrame(l, 0x00);
    TEST_ASSERT_TRUE(l[7].border);
    TEST_ASSERT_FALSE(l[8].border);
    TEST_ASSERT_FALSE(l[232].border);
    TEST_ASSERT_TRUE(l[233].border);
    g_gime.write(0xFF99, 0x40);     // zero/infinite: stays in the top border
    walkFrame(l, 0x00);
    for (int i = 0; i < kVisibleLines; i++) TEST_ASSERT_TRUE(l[i].border);
}

void test_blink_recorded()
{
    static LineState l[kVisibleLines];
    walkFrame(l, 0x00);
    TEST_ASSERT_FALSE(l[30].blink);
    g_gime.write(0xFF91, 0x20);
    g_gime.write(0xFF94, 0x00);
    g_gime.write(0xFF95, 0x01);
    g_gime.write(0xFF94, 0x00);     // short count: expires on the next tick
    bool was = g_gime.blink();
    g_gime.lineTick(false, false);
    TEST_ASSERT_NOT_EQUAL(int(was), int(g_gime.blink()));
    LineState one;
    g_gime.recordLine(30, one, 0x00);
    TEST_ASSERT_EQUAL(int(g_gime.blink()), int(one.blink));
}

void test_publish_swaps_front_and_back()
{
    static FrameVideo v;
    TEST_ASSERT_EQUAL_UINT8(0, v.front.load());
    LineState* back = v.backLines();
    TEST_ASSERT_TRUE(back == v.lines[1]);
    TEST_ASSERT_TRUE(v.frontLines() == v.lines[0]);
    v.publish();
    TEST_ASSERT_EQUAL_UINT8(1, v.front.load());
    TEST_ASSERT_TRUE(v.frontLines() == back);
    TEST_ASSERT_TRUE(v.backLines() == v.lines[0]);
    v.publish();
    TEST_ASSERT_TRUE(v.frontLines() == v.lines[0]);
}

// --- machine ---------------------------------------------------------------

static uint8_t g_rom[0x8000];
static uint8_t g_cart[0x2000];
static Coco3   g_m;
static RomBuffers g_romBuf2;

void test_line_state_recorded_per_line()
{
    for (int i = 0; i < 64; i++) g_m.attachRam(i, g_blocks[i]);
    memset(g_rom, 0x12, sizeof g_rom);
    memset(g_cart, 0x12, sizeof g_cart);
    // Counts FF93 HBORD flags, then writes the palette once the 101st arrives:
    // inside the CPU slice of line 101.
    const uint8_t prog[] = {
        0x86, 0x10,             // LDA #$10
        0xB7, 0xFF, 0x93,       // STA $FF93
        0x8E, 0x00, 0x00,       // LDX #0
        0xB6, 0xFF, 0x93,       // loop: LDA $FF93
        0x27, 0xFB,             // BEQ loop
        0x30, 0x01,             // LEAX 1,X
        0x8C, 0x00, 101,        // CMPX #101
        0x26, 0xF4,             // BNE loop
        0x86, 0x2D,             // LDA #$2D
        0xB7, 0xFF, 0xB3,       // STA $FFB3
        0x20, 0xFE,             // BRA *
    };
    memcpy(g_rom, prog, sizeof prog);
    g_rom[0x7FFE] = 0x80; g_rom[0x7FFF] = 0x00;
    g_m.attachRomBuffers(&g_romBuf2);
    g_m.loadRoms(g_rom, g_cart);
    g_m.reset(true);
    const uint8_t before = g_m.video.front.load();
    g_m.runFrame();
    TEST_ASSERT_NOT_EQUAL(int(before), int(g_m.video.front.load()));
    const LineState* f = g_m.video.frontLines();
    TEST_ASSERT_EQUAL_HEX8(0x00, f[100].palette[3]);
    TEST_ASSERT_EQUAL_HEX8(0x2D, f[101].palette[3]);
    TEST_ASSERT_EQUAL_HEX8(0x2D, f[102].palette[3]);
}

static bool readRom(const std::string& path, uint8_t* out, size_t len)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    const size_t n = fread(out, 1, len, f);
    fclose(f);
    return n == len;
}

// Real ROMs: the published front buffer, rendered, has to show BASIC's text.
void test_boot_renders_text()
{
    const char* dir = getenv("COCO_ROMS");
    if (!dir) TEST_IGNORE_MESSAGE("COCO_ROMS not set");
    static uint8_t coco3[0x8000], disk[0x2000];
    TEST_ASSERT_TRUE(readRom(std::string(dir) + "/coco3.rom", coco3, sizeof coco3));
    TEST_ASSERT_TRUE(readRom(std::string(dir) + "/disk11.rom", disk, sizeof disk));
    for (int i = 0; i < 64; i++) g_m.attachRam(i, g_blocks[i]);
    g_m.attachRomBuffers(&g_romBuf2);
    g_m.loadRoms(coco3, disk);
    g_m.reset(true);
    for (int f = 0; f < 120; f++) g_m.runFrame();

    int okRow = -1;
    for (int r = 0; r < 16 && okRow < 0; r++)
        for (int x = 0; x < 31; x++)
            if (g_m.mem.readPhys(0x70400 + r * 32 + x) == 0x4F &&
                g_m.mem.readPhys(0x70400 + r * 32 + x + 1) == 0x4B) { okRow = r; break; }
    TEST_ASSERT_TRUE_MESSAGE(okRow >= 0, "no OK on screen");

    const LineState* f = g_m.video.frontLines();
    const LineState& text = f[25 + okRow * 12 + 3];
    TEST_ASSERT_TRUE(text.cocoCompat);
    TEST_ASSERT_FALSE(text.border);
    TEST_ASSERT_EQUAL_HEX32(0x70400 + okRow * 32, text.addr);
    TEST_ASSERT_EQUAL_UINT8(3, text.rowInChar);
    renderLine(text, g_m.mem, g_out, rgbPaletteLut(), g_scratch);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_out[0]);         // border
    bool black = false, green = false;
    for (int x = 64; x < 576; x++) {
        black |= g_out[x] == 0x00;
        green |= g_out[x] == 0x12;
        TEST_ASSERT_TRUE(g_out[x] == 0x00 || g_out[x] == 0x12);
    }
    TEST_ASSERT_TRUE_MESSAGE(black && green, "text line shows only one colour");

    // Bottom row: spaces only, solid green.
    const LineState& blank = f[25 + 15 * 12 + 3];
    renderLine(blank, g_m.mem, g_out, rgbPaletteLut(), g_scratch);
    for (int x = 64; x < 576; x++) TEST_ASSERT_EQUAL_HEX8(0x12, g_out[x]);
}

// --- 512K or 2 MB: MAME record_scanline_res(), the address | FF9B's bank, mod RAM size

static LineState gfx160Line(uint32_t addr, uint8_t bank)
{
    LineState ls = baseLine();
    ls.ff98 = 0x80;
    ls.ff99 = 0x1E;             // 160 bytes, 4 bits per pixel
    ls.addr = addr;
    ls.bank = bank;
    return ls;
}

// Byte i of a 160-byte line shows palette[hi], palette[lo] for 2 pixels each.
static void assertByteAt(int i, uint8_t v)
{
    assertRun(i * 4, i * 4 + 2, uint8_t(0x10 + (v >> 4)));
    assertRun(i * 4 + 2, i * 4 + 4, uint8_t(0x10 + (v & 15)));
}

void test_512k_video_ignores_the_ff9b_bank()
{
    poke(kText, {0x12});
    poke(kText + 0x80000, {0x34});
    for (uint8_t bank : {0, 1, 3, 15}) {
        render(gfx160Line(kText, bank));
        assertByteAt(0, 0x12);
    }
}

void test_2m_video_bank_from_ff9b_bits_1_0()
{
    g_mem.setBlockCount(256);
    for (uint8_t bank = 0; bank < 4; bank++) poke(kText + bank * 0x80000u, {uint8_t(0x12 + bank * 0x11)});
    for (uint8_t bank = 0; bank < 4; bank++) {
        render(gfx160Line(kText, bank));
        assertByteAt(0, uint8_t(0x12 + bank * 0x11));
    }
}

// Bits 3-2 select 512K banks past 2 MB, which the modulo wraps back.
void test_2m_video_bank_bits_3_2_wrap_away()
{
    g_mem.setBlockCount(256);
    poke(kText + 2 * 0x80000u, {0x56});
    render(gfx160Line(kText, 0x0E));
    assertByteAt(0, 0x56);
    render(gfx160Line(kText, 0x06));
    assertByteAt(0, 0x56);
}

void test_2m_line_across_blocks_in_a_high_bank()
{
    g_mem.setBlockCount(256);
    const uint32_t addr = kText + 0x2000 - 16;
    poke(addr + 3 * 0x80000u + 15, {0x12});
    poke(addr + 3 * 0x80000u + 16, {0x34});
    render(gfx160Line(addr, 3));
    assertByteAt(15, 0x12);
    assertByteAt(16, 0x34);
}

void test_2m_hscroll_across_blocks_in_a_high_bank()
{
    g_mem.setBlockCount(256);
    LineState ls = gfx160Line(kText + 0x2000 - 170, 1);
    ls.ff9f = 0x80 | 16;        // 32 bytes along, as test_hscroll_across_blocks
    poke(ls.addr + 0x80000u + 169, {0x12});     // shown as byte 137
    poke(ls.addr + 0x80000u + 170, {0x34});     // byte 138, first of the next block
    render(ls);
    assertByteAt(137, 0x12);
    assertByteAt(138, 0x34);
}

// MAME ORs the bank in: at 2 MB a row running past the first 512K goes on into the
// second, where 512K wraps to the start.
void test_video_past_the_first_512k()
{
    const uint32_t addr = 0x80000 - 16;
    poke(addr + 16, {0x34});    // block 0x40
    poke(0, {0x56});            // block 0x00
    render(gfx160Line(addr, 0));
    assertByteAt(16, 0x56);
    g_mem.setBlockCount(256);
    render(gfx160Line(addr, 0));
    assertByteAt(16, 0x34);
}

void test_2m_artifact_reads_the_high_bank()
{
    g_mem.setBlockCount(256);
    LineState ls = pmodeLine(0xF0);
    ls.bank = 1;
    setArtifactMode(1);
    memset(&g_blocks[kText >> 13][0], 0x00, 32);
    memset(&g_blocks[(kText + 0x80000) >> 13][0], 0xAA, 32);
    render(ls);
    assertRun(64 + 8, 576 - 8, kArtifactOrange);
}

void test_2m_vdg_text_reads_the_high_bank()
{
    g_mem.setBlockCount(256);
    LineState ls = baseLine();
    ls.cocoCompat = true;
    ls.vdgMode = 0x00;
    ls.bank = 2;
    poke(kText, {0x80});                        // semigraphics, all off
    poke(kText + 2 * 0x80000u, {0x8F});         // all on, colour 0
    render(ls);
    assertRun(64, 64 + 16, ls.palette[0]);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_font_table_is_xroar_gime_order);
    RUN_TEST(test_border_line_all_border_color);
    RUN_TEST(test_gime_text_40col_glyph);
    RUN_TEST(test_gime_text_40col_attribute_colors);
    RUN_TEST(test_gime_text_80col_underline);
    RUN_TEST(test_gime_text_blink_clears_char_and_underline);
    RUN_TEST(test_gime_text_rows_past_font_are_blank);
    RUN_TEST(test_gime_text_32_and_64col_centered);
    RUN_TEST(test_gime_text_hscroll_wraps_at_256);
    RUN_TEST(test_vdg_32col_inverse_char);
    RUN_TEST(test_vdg_text_uses_font_row_directly_and_css);
    RUN_TEST(test_vdg_char_map);
    RUN_TEST(test_vdg_t1_gm0_lowercase_gm1_inverts);
    RUN_TEST(test_vdg_semigraphics4);
    RUN_TEST(test_line_across_blocks);
    RUN_TEST(test_two_scratches_interleaved);
    RUN_TEST(test_line_ending_on_block_edge_stays_in_block);
    RUN_TEST(test_hscroll_across_blocks);
    RUN_TEST(test_gfx_320x16color);
    RUN_TEST(test_gfx_640x4color);
    RUN_TEST(test_gfx_256x2color_centered);
    RUN_TEST(test_gfx_all_ff99_modes);
    RUN_TEST(test_hscroll_ff9f);
    RUN_TEST(test_hscroll_wraps_at_256);
    RUN_TEST(test_gfx_fast_paths_match_reference);
    RUN_TEST(test_gfx_gshell_0x35_matches_reference);
    RUN_TEST(test_vdg_gfx_fast_paths_match_reference);
    RUN_TEST(test_pmode1_4color_vdg);
    RUN_TEST(test_vdg_graphics_all_modes);
    RUN_TEST(test_pmode4_artifact_phase_a);
    RUN_TEST(test_pmode4_artifact_phase_b_swaps_colors);
    RUN_TEST(test_pmode4_solid_runs_stay_c0_c1);
    RUN_TEST(test_pmode4_artifact_off_is_plain);
    RUN_TEST(test_artifact_defaults_to_phase_a);
    RUN_TEST(test_pmode4_artifact_window_sees_border);
    RUN_TEST(test_pmode4_artifact_follows_palette_and_css);
    RUN_TEST(test_artifact_only_in_rg6);
    RUN_TEST(test_build_lut_rgb);
    RUN_TEST(test_build_lut_composite_uses_mame_table);
    RUN_TEST(test_composite_cells_are_what_buildlut_uses);
    RUN_TEST(test_composite_grey_ramp_is_four_greys_in_luma_order);
    RUN_TEST(test_composite_colours_apart_in_luma_stay_apart);
    RUN_TEST(test_composite_colours_stay_near);
    RUN_TEST(test_composite_distinct_count);
    RUN_TEST(test_line_fetch_bytes_cover_what_renderline_reads);
    RUN_TEST(test_build_lut_rgb_is_the_old_lut);
    RUN_TEST(test_artifact_mixes_in_the_monitors_colors);
    RUN_TEST(test_legacy_address_rows_and_borders);
    RUN_TEST(test_legacy_border_colors);
    RUN_TEST(test_legacy_mode_bits_recorded);
    RUN_TEST(test_legacy_graphics_pitch);
    RUN_TEST(test_gime_mode_base_scroll_and_pitch);
    RUN_TEST(test_gime_graphics_pitch_table);
    RUN_TEST(test_geometry_225_and_zero);
    RUN_TEST(test_blink_recorded);
    RUN_TEST(test_publish_swaps_front_and_back);
    RUN_TEST(test_line_state_recorded_per_line);
    RUN_TEST(test_boot_renders_text);
    RUN_TEST(test_512k_video_ignores_the_ff9b_bank);
    RUN_TEST(test_2m_video_bank_from_ff9b_bits_1_0);
    RUN_TEST(test_2m_video_bank_bits_3_2_wrap_away);
    RUN_TEST(test_2m_line_across_blocks_in_a_high_bank);
    RUN_TEST(test_2m_hscroll_across_blocks_in_a_high_bank);
    RUN_TEST(test_video_past_the_first_512k);
    RUN_TEST(test_2m_artifact_reads_the_high_bank);
    RUN_TEST(test_2m_vdg_text_reads_the_high_bank);
    return UNITY_END();
}
