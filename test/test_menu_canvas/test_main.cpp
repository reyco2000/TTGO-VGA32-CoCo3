// license:BSD-3-Clause
// copyright-holders:reyco
// The F3 menu's canvas: where its pixels land in the overlay buffer, clipping, the
// shapes, text placement, the RGB565 -> menu palette mapping, and the VGA side's
// expansion of the 4-bit buffer into device pixels.
#include <unity.h>
#include <cstdio>
#include <cstring>
#include "platform/menu_canvas.h"

static constexpr int W = 640, H = 240, RB = W / 2;
// The buffer starts all 0xFF: every pixel index 15, a spare entry the canvas never draws.
static constexpr uint8_t kUntouched = 0xFF;
static constexpr uint8_t kSpare = 15;
static_assert(kSpare >= kMenuColours, "a spare entry");
alignas(4) static uint8_t g_fb[RB * H];

// Test fonts: 'A' is a 4x3 box outline, '#' all on, everything else all off.
static uint8_t g_font4x3[256 * 3];
static uint8_t g_font10x2[256 * 2 * 2];         // 10 wide: two bytes a row
static const MenuFont kFont4x3{4, 3, g_font4x3};
static const MenuFont kFont10x2{10, 2, g_font10x2};
static const MenuFont kFont6x5{6, 5, g_font4x3};    // only width and height matter for it

static MenuCanvas makeCanvas()
{
    MenuCanvas c(g_fb);
    c.setFonts(&kFont6x5, &kFont4x3, &kFont10x2);
    return c;
}

static uint8_t index(int x, int y) { return menuPixel(g_fb, W, x, y); }
// The RRGGBB colour of a pixel, or kUntouched.
static uint8_t at(int x, int y)
{
    const uint8_t i = index(x, y);
    return i == kSpare ? kUntouched : kMenuPalette[i];
}

static int countSet()
{
    int n = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) n += index(x, y) != kSpare;
    return n;
}

void setUp()
{
    memset(g_fb, kUntouched, sizeof g_fb);
    memset(g_font4x3, 0, sizeof g_font4x3);
    const uint8_t a[3] = {0xF0, 0x90, 0xF0};
    memcpy(&g_font4x3['A' * 3], a, 3);
    memset(&g_font4x3['#' * 3], 0xF0, 3);
    memset(g_font10x2, 0, sizeof g_font10x2);
    // '|': left column and right column (bit 9 = the second byte's 0x40).
    const uint8_t bar[4] = {0x80, 0x40, 0x80, 0x40};
    memcpy(&g_font10x2['|' * 4], bar, 4);
}
void tearDown() {}

static void test_rgb565_svw_colours()
{
    TEST_ASSERT_EQUAL_HEX8(0x0C, rgb565to222(0x07E0));  // SVW_GREEN
    TEST_ASSERT_EQUAL_HEX8(0x04, rgb565to222(0x02A0));  // SVW_DIM
    TEST_ASSERT_EQUAL_HEX8(0x00, rgb565to222(0x0000));  // SVW_BLACK
    TEST_ASSERT_EQUAL_HEX8(0x02, rgb565to222(0x0015));  // SVW_DKBLUE
    TEST_ASSERT_EQUAL_HEX8(0x3F, rgb565to222(0xFFFF));  // SVW_WHITE
    TEST_ASSERT_EQUAL_HEX8(0x2A, rgb565to222(0xAD55));  // SVW_GRAY
    TEST_ASSERT_EQUAL_HEX8(0x15, rgb565to222(0x52AA));  // SVW_DKGRAY
    TEST_ASSERT_EQUAL_HEX8(0x35, rgb565to222(0xFAAA));  // SVW_RED
    TEST_ASSERT_EQUAL_HEX8(0x38, rgb565to222(0xFD40));  // SVW_ORANGE
    TEST_ASSERT_EQUAL_HEX8(0x08, rgb565to222(0x0540));  // SVW_LEAF
    TEST_ASSERT_EQUAL_HEX8(0x09, rgb565to222(0x054A));  // SVW_TEAL
    TEST_ASSERT_EQUAL_HEX8(0x26, rgb565to222(0xAAB5));  // SVW_PURPLE
    static_assert(rgb565to222(0xF800) == 0x30 && rgb565to222(0x001F) == 0x03, "constexpr");
}

// Every colour menu_draw.h uses is a palette entry of its own.
static void test_palette_holds_the_svw_colours()
{
    const uint16_t svw[] = {0x0000, 0x07E0, 0x02A0, 0x0015, 0xFFFF, 0xAD55, 0x52AA, 0xFAAA, 0xFD40, 0x0540, 0x054A, 0xAAB5,
                          0xF800, 0xFFF5, 0x001F};   // the Key Mapper's BRK red, fixed cap, blue dot
    static_assert(sizeof svw / sizeof svw[0] == kMenuColours, "one entry each");
    bool used[kMenuPaletteSize] = {};
    for (uint16_t c : svw) {
        const uint8_t i = menuColourIndex(rgb565to222(c));
        TEST_ASSERT_TRUE(i < kMenuColours);
        TEST_ASSERT_EQUAL_HEX8(rgb565to222(c), kMenuPalette[i]);
        TEST_ASSERT_FALSE(used[i]);
        used[i] = true;
    }
    TEST_ASSERT_EQUAL_HEX8(0x00, kMenuPalette[0]);   // a zeroed buffer is black
    static_assert(menuColourIndex(0x0C) == 1, "constexpr");
}

// A colour not in the palette: its nearest entry, never a spare one.
static void test_unknown_colour_is_the_nearest_entry()
{
    TEST_ASSERT_EQUAL_HEX8(0x30, kMenuPalette[menuColourIndex(0x30)]);                 // red is an entry now
    TEST_ASSERT_EQUAL_HEX8(0x03, kMenuPalette[menuColourIndex(0x03)]);                 // and so is blue
    TEST_ASSERT_EQUAL_HEX8(0x35, kMenuPalette[menuColourIndex(0x34)]);                 // 0x34 -> SVW_RED (0x35)
    TEST_ASSERT_EQUAL_HEX8(0x3F, kMenuPalette[menuColourIndex(0x2F)]);                 // 0x2F -> white
    for (int rgb = 0; rgb < 64; rgb++) {
        const uint8_t i = menuColourIndex(uint8_t(rgb));
        TEST_ASSERT_TRUE(i < kMenuColours);
        const auto dist = [rgb](uint8_t q) {
            const int dr = ((q >> 4) & 3) - ((rgb >> 4) & 3), dg = ((q >> 2) & 3) - ((rgb >> 2) & 3), db = (q & 3) - (rgb & 3);
            return dr * dr + dg * dg + db * db;
        };
        for (int j = 0; j < kMenuColours; j++) TEST_ASSERT_TRUE(dist(kMenuPalette[i]) <= dist(kMenuPalette[j]));
    }
    MenuCanvas c = makeCanvas();
    c.drawPixel(3, 3, 0xFA00);      // 0x34: not an entry
    TEST_ASSERT_EQUAL_HEX8(0x35, at(3, 3));
}

static void test_nibble_and_byte_order()
{
    MenuCanvas c = makeCanvas();
    // Pixels 0..7 of line 7 in palette entries 1..8 (SVW green, dim, dkblue, white, gray,
    // dkgray, red, orange).
    const uint16_t col[8] = {0x07E0, 0x02A0, 0x0015, 0xFFFF, 0xAD55, 0x52AA, 0xFAAA, 0xFD40};
    for (int x = 0; x < 8; x++) c.drawPixel(x, 7, col[x]);
    // Pair k at byte k ^ 1, the even pixel in the low nibble.
    TEST_ASSERT_EQUAL_HEX8(0x43, g_fb[7 * RB + 0]);  // pixels 2, 3
    TEST_ASSERT_EQUAL_HEX8(0x21, g_fb[7 * RB + 1]);  // pixels 0, 1
    TEST_ASSERT_EQUAL_HEX8(0x87, g_fb[7 * RB + 2]);  // pixels 6, 7
    TEST_ASSERT_EQUAL_HEX8(0x65, g_fb[7 * RB + 3]);  // pixels 4, 5
    TEST_ASSERT_EQUAL_HEX8(kUntouched, g_fb[7 * RB + 4]);
    TEST_ASSERT_EQUAL_HEX8(kUntouched, g_fb[6 * RB + 1]);
    c.drawPixel(639, 239, 0xFFFF);                  // pair 319 at byte 318, high nibble
    TEST_ASSERT_EQUAL_HEX8(0x4F, g_fb[239 * RB + 318]);
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(639, 239));
}

// A fill from an odd x to an even one leaves the other halves of its end bytes alone.
static void test_fill_odd_ends_keep_neighbours()
{
    MenuCanvas c = makeCanvas();
    c.fillRect(3, 5, 4, 2, 0xFFFF);                 // 3..6
    TEST_ASSERT_EQUAL(8, countSet());
    for (int y = 5; y < 7; y++) {
        TEST_ASSERT_EQUAL_HEX8(kUntouched, at(2, y));
        for (int x = 3; x <= 6; x++) TEST_ASSERT_EQUAL_HEX8(0x3F, at(x, y));
        TEST_ASSERT_EQUAL_HEX8(kUntouched, at(7, y));
    }
    c.fillRect(2, 5, 1, 1, 0x0015);                 // one even pixel
    c.fillRect(7, 5, 1, 1, 0x07E0);                 // one odd pixel
    TEST_ASSERT_EQUAL_HEX8(0x02, at(2, 5));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(3, 5));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(6, 5));
    TEST_ASSERT_EQUAL_HEX8(0x0C, at(7, 5));
    TEST_ASSERT_EQUAL(10, countSet());
}

// The VGA side: each byte to two device pixels, and a whole line to the layout the
// 8-bit buffer had (the device pixel of x at byte x ^ 2).
static void test_expand_line_matches_the_8bit_layout()
{
    uint8_t raw[64];
    for (int i = 0; i < 64; i++) raw[i] = uint8_t(0xC0 ^ (i * 7));     // distinct, not the identity
    uint16_t lut[256];
    menuBuildPairLut(lut, raw);
    TEST_ASSERT_EQUAL_HEX16(uint16_t(raw[0x0C] | (raw[0x3F] << 8)), lut[0x41]);  // green, then white

    MenuCanvas c = makeCanvas();
    c.fillScreen(0x0000);
    const uint16_t col[] = {0x07E0, 0x02A0, 0x0015, 0xFFFF, 0xAD55, 0x52AA, 0xFAAA, 0xFD40, 0x0540, 0x054A, 0xAAB5,
                          0xF800, 0xFFF5, 0x001F};   // the Key Mapper's BRK red, fixed cap, blue dot
    for (int i = 0; i < 40; i++) c.fillRect(i * 13 % W, i * 7 % H, 3 + i % 29, 2 + i % 11, col[i % 11]);
    for (int x = 0; x < W; x++) c.drawPixel(x, 100, col[x % 11]);
    c.setTextFont(1);
    c.setTextColor(0xFFFF, 0x0015);
    c.drawString("A#A#", 101, 50);
    c.drawLine(0, 0, 639, 239, 0xFAAA);

    alignas(4) uint8_t out[W];
    for (int y = 0; y < H; y++) {
        memset(out, 0xEE, sizeof out);
        menuExpandLine(reinterpret_cast<const uint32_t*>(g_fb + y * RB), reinterpret_cast<uint32_t*>(out), lut, W / 8);
        for (int x = 0; x < W; x++) {
            if (out[x ^ 2] != raw[at(x, y)]) {
                char msg[64];
                snprintf(msg, sizeof msg, "pixel (%d, %d)", x, y);
                TEST_FAIL_MESSAGE(msg);
            }
        }
    }
    // Known pixels, from their RGB565 colours as the 8-bit buffer held them.
    memset(out, 0, sizeof out);
    menuExpandLine(reinterpret_cast<const uint32_t*>(g_fb + 100 * RB), reinterpret_cast<uint32_t*>(out), lut, W / 8);
    for (int x = 0; x < 11; x++) TEST_ASSERT_EQUAL_HEX8(raw[rgb565to222(col[x])], out[x ^ 2]);
}

static void test_clip_pixels_and_lines()
{
    MenuCanvas c = makeCanvas();
    c.drawPixel(-1, 0, 0xFFFF);
    c.drawPixel(0, -1, 0xFFFF);
    c.drawPixel(W, 0, 0xFFFF);
    c.drawPixel(0, H, 0xFFFF);
    c.drawFastHLine(-10, -1, 700, 0xFFFF);
    c.drawFastVLine(W, -5, 300, 0xFFFF);
    c.drawLine(-50, -50, -1, 300, 0xFFFF);
    TEST_ASSERT_EQUAL(0, countSet());

    c.drawFastHLine(-10, 0, 700, 0xFFFF);           // clipped to the whole top row
    TEST_ASSERT_EQUAL(W, countSet());
    c.drawFastVLine(W - 1, -5, 300, 0xFFFF);        // the whole right column, one already set
    TEST_ASSERT_EQUAL(W + H - 1, countSet());
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(W - 1, H - 1));
}

static void test_clip_fill_rect_all_edges()
{
    MenuCanvas c = makeCanvas();
    c.fillRect(-5, -5, 10, 10, 0xFFFF);             // top left: 5 x 5 inside
    TEST_ASSERT_EQUAL(25, countSet());
    c.fillRect(W - 3, H - 2, 10, 10, 0xFFFF);       // bottom right: 3 x 2
    TEST_ASSERT_EQUAL(31, countSet());
    c.fillRect(-100, 100, 50, 10, 0xFFFF);          // all outside
    c.fillRect(W, 100, 50, 10, 0xFFFF);
    c.fillRect(100, H, 50, 10, 0xFFFF);
    c.fillRect(100, -10, 50, 10, 0xFFFF);
    c.fillRect(10, 10, 0, 5, 0xFFFF);               // empty
    c.fillRect(10, 10, 5, -1, 0xFFFF);
    TEST_ASSERT_EQUAL(31, countSet());
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(4, 4));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(5, 4));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(W - 3, H - 2));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(W - 4, H - 1));
}

static void test_fill_rect_and_hline()
{
    MenuCanvas c = makeCanvas();
    c.fillRect(10, 20, 7, 3, 0x07E0);
    TEST_ASSERT_EQUAL(21, countSet());
    for (int y = 20; y < 23; y++)
        for (int x = 10; x < 17; x++) TEST_ASSERT_EQUAL_HEX8(0x0C, at(x, y));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(9, 20));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(17, 20));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(10, 23));

    memset(g_fb, kUntouched, sizeof g_fb);
    c.drawFastHLine(100, 50, 5, 0xFFFF);            // 100..104
    TEST_ASSERT_EQUAL(5, countSet());
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(104, 50));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(105, 50));
    c.drawFastVLine(200, 60, 4, 0xFFFF);            // 60..63
    TEST_ASSERT_EQUAL(9, countSet());
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(200, 64));
}

static void test_fill_screen()
{
    MenuCanvas c = makeCanvas();
    c.fillScreen(0x0015);
    for (int i = 0; i < RB * H; i++) TEST_ASSERT_EQUAL_HEX8(0x33, g_fb[i]);     // dark blue, entry 3, both halves
    TEST_ASSERT_EQUAL_HEX8(0x02, at(W - 1, H - 1));
}

static void test_draw_rect_outline()
{
    MenuCanvas c = makeCanvas();
    c.drawRect(10, 10, 5, 4, 0xFFFF);               // 14 border pixels
    TEST_ASSERT_EQUAL(14, countSet());
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(10, 10));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(14, 13));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(11, 11));
}

static void test_line_bresenham()
{
    MenuCanvas c = makeCanvas();
    c.drawLine(0, 0, 9, 9, 0xFFFF);
    TEST_ASSERT_EQUAL(10, countSet());
    for (int i = 0; i < 10; i++) TEST_ASSERT_EQUAL_HEX8(0x3F, at(i, i));
    memset(g_fb, kUntouched, sizeof g_fb);
    c.drawLine(20, 5, 10, 0, 0xFFFF);               // x-major: one pixel per column, ends included
    TEST_ASSERT_EQUAL(11, countSet());
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(20, 5));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(10, 0));
}

static void test_ellipse_symmetry()
{
    MenuCanvas c = makeCanvas();
    const int cx = 100, cy = 100;
    c.fillEllipse(cx, cy, 21, 13, 0xFFFF);
    int n = 0;
    for (int y = cy - 12; y <= cy + 12; y++)
        for (int x = cx - 20; x <= cx + 20; x++) {
            const bool on = at(x, y) != kUntouched;
            n += on;
            TEST_ASSERT_EQUAL(on, at(2 * cx - x, y) != kUntouched);
            TEST_ASSERT_EQUAL(on, at(x, 2 * cy - y) != kUntouched);
        }
    TEST_ASSERT_EQUAL(n, countSet());               // nothing outside the box
    // Extremes: the centre row spans +-10, the centre column +-6, and no further.
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(cx - 10, cy));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(cx + 10, cy));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(cx + 11, cy));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(cx, cy - 6));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(cx, cy + 6));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(cx, cy + 7));
    // Roughly pi * 10 * 6 = 188 pixels.
    TEST_ASSERT_INT_WITHIN(30, 188, n);

    memset(g_fb, kUntouched, sizeof g_fb);
    c.fillEllipse(2, 2, 21, 13, 0xFFFF);            // clipped at the corner, no stray writes
    TEST_ASSERT_TRUE(countSet() > 0);
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(0, 0));
}

static void test_text_width_and_height()
{
    MenuCanvas c = makeCanvas();
    TEST_ASSERT_EQUAL(0, c.textWidth(nullptr));
    c.setTextFont(1);
    TEST_ASSERT_EQUAL(12, c.textWidth("AAA"));
    TEST_ASSERT_EQUAL(3, c.fontHeight());
    c.setTextFont(0);
    TEST_ASSERT_EQUAL(18, c.textWidth("abc"));
    TEST_ASSERT_EQUAL(5, c.fontHeight());
    c.setTextFont(2);
    TEST_ASSERT_EQUAL(20, c.textWidth("ab"));
    c.setTextFont(7);                               // anything past 1 is font 2
    TEST_ASSERT_EQUAL(2, c.fontHeight());
}

static void test_text_glyph_and_background()
{
    MenuCanvas c = makeCanvas();
    c.setTextFont(1);
    c.setTextColor(0xFFFF, 0x0015);                 // white on dark blue
    c.drawString("A", 50, 60);
    TEST_ASSERT_EQUAL(12, countSet());              // the whole cell, background included
    const char* rows[3] = {"XXXX", "X..X", "XXXX"};
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 4; x++)
            TEST_ASSERT_EQUAL_HEX8(rows[y][x] == 'X' ? 0x3F : 0x02, at(50 + x, 60 + y));

    memset(g_fb, kUntouched, sizeof g_fb);
    c.setTextFont(2);                               // 10 wide, two bytes a row
    c.drawString("|", 0, 0);
    TEST_ASSERT_EQUAL(20, countSet());
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(0, 0));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(9, 1));
    TEST_ASSERT_EQUAL_HEX8(0x02, at(1, 0));
    TEST_ASSERT_EQUAL_HEX8(0x02, at(8, 1));
}

static void test_text_datum()
{
    MenuCanvas c = makeCanvas();
    c.setTextFont(1);
    c.setTextColor(0xFFFF, 0xFFFF);
    c.setTextDatum(TC_DATUM);
    c.drawString("##", 320, 10);                    // 8 wide, centred: 316..323
    TEST_ASSERT_EQUAL(24, countSet());
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(316, 10));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(323, 12));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(315, 10));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(324, 10));

    memset(g_fb, kUntouched, sizeof g_fb);
    c.setTextDatum(TR_DATUM);
    c.drawString("###", 100, 20);                   // right edge at 99
    TEST_ASSERT_EQUAL(36, countSet());
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(88, 20));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(99, 22));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(100, 20));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(87, 20));

    memset(g_fb, kUntouched, sizeof g_fb);
    c.setTextDatum(BR_DATUM);
    c.drawString("#", 100, 50);                     // 96..99, 47..49
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(96, 47));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(99, 49));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(99, 50));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(99, 46));

    memset(g_fb, kUntouched, sizeof g_fb);
    c.setTextDatum(MC_DATUM);
    c.drawString("#", 100, 50);                     // 98..101, 49..51 (50 - 3 / 2)
    TEST_ASSERT_EQUAL(12, countSet());
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(98, 49));
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(101, 51));
}

static void test_text_clipped()
{
    MenuCanvas c = makeCanvas();
    c.setTextFont(1);
    c.setTextColor(0xFFFF, 0xFFFF);
    c.drawString("###", -6, -1);                    // 6 columns and 2 rows of 12 x 3 inside
    TEST_ASSERT_EQUAL(12, countSet());
    c.drawString("###", W - 2, H - 1);              // 2 columns, 1 row
    TEST_ASSERT_EQUAL(14, countSet());
    c.drawString("###", W, 0);
    c.drawString("###", 0, H);
    c.drawString("###", -12, 0);
    TEST_ASSERT_EQUAL(14, countSet());
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_rgb565_svw_colours);
    RUN_TEST(test_palette_holds_the_svw_colours);
    RUN_TEST(test_unknown_colour_is_the_nearest_entry);
    RUN_TEST(test_nibble_and_byte_order);
    RUN_TEST(test_fill_odd_ends_keep_neighbours);
    RUN_TEST(test_expand_line_matches_the_8bit_layout);
    RUN_TEST(test_clip_pixels_and_lines);
    RUN_TEST(test_clip_fill_rect_all_edges);
    RUN_TEST(test_fill_rect_and_hline);
    RUN_TEST(test_fill_screen);
    RUN_TEST(test_draw_rect_outline);
    RUN_TEST(test_line_bresenham);
    RUN_TEST(test_ellipse_symmetry);
    RUN_TEST(test_text_width_and_height);
    RUN_TEST(test_text_glyph_and_background);
    RUN_TEST(test_text_datum);
    RUN_TEST(test_text_clipped);
    return UNITY_END();
}
