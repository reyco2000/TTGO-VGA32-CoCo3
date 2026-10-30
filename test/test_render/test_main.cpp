// license:BSD-3-Clause
// copyright-holders:reyco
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

using namespace emu;

static uint8_t g_blocks[64][0x2000];
static uint8_t g_out[640];
static Memory  g_mem;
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

static void render(const LineState& ls) { renderLine(ls, g_mem, g_out, rgbPaletteLut()); }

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
    for (int i = 0; i < 64; i++) g_mem.attachBlock(i, g_blocks[i]);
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

void test_gime_graphics_is_border_until_task_10()
{
    LineState ls = baseLine();
    ls.ff98 = 0x80;
    render(ls);
    assertRun(0, 640, 0x2A);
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

void test_vdg_graphics_is_border_until_task_10()
{
    LineState ls = vdgLine();
    ls.ff9a = 0x12;
    ls.vdgMode = 0x80;
    render(ls);
    assertRun(0, 640, 0x12);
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
    renderLine(text, g_m.mem, g_out, rgbPaletteLut());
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
    renderLine(blank, g_m.mem, g_out, rgbPaletteLut());
    for (int x = 64; x < 576; x++) TEST_ASSERT_EQUAL_HEX8(0x12, g_out[x]);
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
    RUN_TEST(test_gime_graphics_is_border_until_task_10);
    RUN_TEST(test_vdg_32col_inverse_char);
    RUN_TEST(test_vdg_text_uses_font_row_directly_and_css);
    RUN_TEST(test_vdg_char_map);
    RUN_TEST(test_vdg_t1_gm0_lowercase_gm1_inverts);
    RUN_TEST(test_vdg_semigraphics4);
    RUN_TEST(test_vdg_graphics_is_border_until_task_10);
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
    return UNITY_END();
}
