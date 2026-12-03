// license:BSD-3-Clause
// copyright-holders:reyco
// The F3 menu's canvas: where its pixels land in the overlay buffer, clipping, the
// shapes, text placement, and the RGB565 -> raw byte mapping (through the raw map; the
// identity here, so a pixel reads as its RRGGBB).
#include <unity.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "platform/menu_canvas.h"

static constexpr int W = 640, H = 240;
// The buffer starts all 0xFF, a byte the identity map never gives.
static constexpr uint8_t kUntouched = 0xFF;
alignas(4) static uint8_t g_fb[W * H];
static uint8_t g_id[64];

// Test fonts: 'A' is a 4x3 box outline, '#' all on, everything else all off.
static uint8_t g_font4x3[256 * 3];
static uint8_t g_font10x2[256 * 2 * 2];         // 10 wide: two bytes a row
static const MenuFont kFont4x3{4, 3, g_font4x3};
static const MenuFont kFont10x2{10, 2, g_font10x2};
static const MenuFont kFont6x5{6, 5, g_font4x3};    // only width and height matter for it

static MenuCanvas makeCanvas(const uint8_t* raw = g_id)
{
    MenuCanvas c(g_fb, raw);
    c.setFonts(&kFont6x5, &kFont4x3, &kFont10x2);
    return c;
}

// The RRGGBB colour of a pixel, or kUntouched.
static uint8_t at(int x, int y) { return menuPixel(g_fb, W, x, y); }

static int countSet()
{
    int n = 0;
    for (int i = 0; i < W * H; i++) n += g_fb[i] != kUntouched;
    return n;
}

void setUp()
{
    memset(g_fb, kUntouched, sizeof g_fb);
    for (int i = 0; i < 64; i++) g_id[i] = uint8_t(i);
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

// Every RGB565 colour lands as its RRGGBB: 64 colours now, no palette to fall back on.
static void test_every_rgb565_colour_lands_as_its_rrggbb()
{
    MenuCanvas c = makeCanvas();
    for (uint32_t col = 0; col < 0x10000; col++) {
        const int x = int(col % W), y = int(col / W);
        c.drawPixel(x, y, uint16_t(col));
        if (at(x, y) != rgb565to222(uint16_t(col))) {
            char msg[48];
            snprintf(msg, sizeof msg, "colour %04X", unsigned(col));
            TEST_FAIL_MESSAGE(msg);
        }
    }
}

// The raw map is applied by every drawing call: a pixel holds raw[rrggbb].
static void test_a_raw_map_is_applied()
{
    uint8_t raw[64];
    for (int i = 0; i < 64; i++) raw[i] = uint8_t(i | 0xC0);    // the sync bits of a device pixel
    MenuCanvas c = makeCanvas(raw);
    c.fillScreen(0x0015);
    for (int i = 0; i < W * H; i++) TEST_ASSERT_EQUAL_HEX8(0xC2, g_fb[i]);
    c.drawPixel(5, 5, 0xFFFF);
    TEST_ASSERT_EQUAL_HEX8(0xFF, at(5, 5));
    c.fillRect(10, 10, 9, 2, 0x07E0);
    for (int x = 10; x < 19; x++) TEST_ASSERT_EQUAL_HEX8(0xCC, at(x, 11));
    TEST_ASSERT_EQUAL_HEX8(0xC2, at(19, 11));
    c.drawLine(0, 20, 9, 29, 0xFAAA);
    TEST_ASSERT_EQUAL_HEX8(0xF5, at(4, 24));
    c.setTextFont(1);
    c.setTextColor(0xF800, 0x001F);
    c.drawString("A", 50, 60);
    TEST_ASSERT_EQUAL_HEX8(0xF0, at(50, 60));       // pen
    TEST_ASSERT_EQUAL_HEX8(0xC3, at(51, 61));       // brush
}

// Pixel x of line y at byte y * W + (x ^ 2): the I2S FIFO's half-word order.
static void test_pixel_order()
{
    MenuCanvas c = makeCanvas();
    const uint16_t col[8] = {0x07E0, 0x02A0, 0x0015, 0xFFFF, 0xAD55, 0x52AA, 0xFAAA, 0xFD40};
    for (int x = 0; x < 8; x++) c.drawPixel(x, 7, col[x]);
    const uint8_t want[8] = {0x02, 0x3F, 0x0C, 0x04, 0x35, 0x38, 0x2A, 0x15};   // pixels 2 3 0 1 6 7 4 5
    for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_HEX8(want[i], g_fb[7 * W + i]);
    TEST_ASSERT_EQUAL_HEX8(kUntouched, g_fb[7 * W + 8]);
    TEST_ASSERT_EQUAL_HEX8(kUntouched, g_fb[6 * W + 1]);
    c.drawPixel(639, 239, 0xFFFF);                  // at byte 637 of the last line
    TEST_ASSERT_EQUAL_HEX8(0x3F, g_fb[239 * W + 637]);
    TEST_ASSERT_EQUAL_HEX8(0x3F, at(639, 239));
    TEST_ASSERT_EQUAL(9, countSet());
}

// A fill from an odd x to an even one leaves its neighbours alone.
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

// Runs from every start 0..7 and widths 1..9, on lines 0 and 5 and at the right edge:
// the same pixels as one put each, and nothing else.
static void test_run_fill_matches_a_pixel_reference()
{
    MenuCanvas c = makeCanvas();
    alignas(4) static uint8_t ref[W * H];
    for (int base : {0, 96, W - 16})
        for (int x0 = 0; x0 < 8; x0++)
            for (int w = 1; w <= 9; w++)
                for (int y : {0, 5}) {
                    memset(g_fb, kUntouched, sizeof g_fb);
                    memset(ref, kUntouched, sizeof ref);
                    const int x1 = base + x0;
                    c.fillRect(x1, y, w, 1, 0xFD40);
                    for (int x = x1; x < x1 + w && x < W; x++) ref[y * W + (x ^ 2)] = 0x38;
                    if (memcmp(ref, g_fb, sizeof ref) != 0) {
                        char msg[64];
                        snprintf(msg, sizeof msg, "x %d w %d y %d", x1, w, y);
                        TEST_FAIL_MESSAGE(msg);
                    }
                }
}

// The VGA side copies a line as it is: a 640-byte copy, read in the FIFO's order
// (out[x ^ 2]), gives pixel x.
static void test_a_line_copy_is_in_device_order()
{
    MenuCanvas c = makeCanvas();
    c.fillScreen(0x0000);
    const uint16_t col[] = {0x07E0, 0x02A0, 0x0015, 0xFFFF, 0xAD55, 0x52AA, 0xFAAA, 0xFD40, 0x0540, 0x054A, 0xAAB5,
                          0xF800, 0xFFF5, 0x001F};
    for (int x = 0; x < W; x++) c.drawPixel(x, 100, col[x % 14]);
    alignas(4) uint8_t out[W];
    memcpy(out, g_fb + 100 * W, W);
    for (int x = 0; x < W; x++) TEST_ASSERT_EQUAL_HEX8(rgb565to222(col[x % 14]), out[x ^ 2]);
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
    for (int i = 0; i < W * H; i++) TEST_ASSERT_EQUAL_HEX8(0x02, g_fb[i]);     // dark blue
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
    RUN_TEST(test_every_rgb565_colour_lands_as_its_rrggbb);
    RUN_TEST(test_a_raw_map_is_applied);
    RUN_TEST(test_pixel_order);
    RUN_TEST(test_fill_odd_ends_keep_neighbours);
    RUN_TEST(test_run_fill_matches_a_pixel_reference);
    RUN_TEST(test_a_line_copy_is_in_device_order);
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
