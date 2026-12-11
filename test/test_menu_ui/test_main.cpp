// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_menu_ui/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The Midnight redesign's groundwork (docs/gui-redesign, REDESIGN_PLAN Phase 1): the
//  colours and the theme, the generated icons (menu_icons.h), and the ui_* helpers of
//  menu_draw.h: each paints only inside the footprint it returns, and only in its colours.
// ============================================================================
#include <unity.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>
#include "platform/menu_draw.h"

using namespace menudraw;

static constexpr int W = 640, H = 240;
static constexpr uint8_t kUntouched = 0xFF;     // a byte the identity map never gives
alignas(4) static uint8_t g_fb[W * H];
static uint8_t g_id[64];
// Every glyph all on, so text paints its whole cell: the worst case for a footprint.
static uint8_t g_glyphs[256 * 14];
static const MenuFont kFonts[3] = {{6, 8, g_glyphs}, {8, 8, g_glyphs}, {8, 14, g_glyphs}};

static MenuCanvas makeCanvas()
{
    MenuCanvas c(g_fb, g_id);
    c.setFonts(&kFonts[0], &kFonts[1], &kFonts[2]);
    return c;
}

static uint8_t at(int x, int y) { return menuPixel(g_fb, W, x, y); }

void setUp()
{
    memset(g_fb, kUntouched, sizeof g_fb);
    for (int i = 0; i < 64; i++) g_id[i] = uint8_t(i);
    for (int i = 0; i < 256 * 14; i++) g_glyphs[i] = 0xFF;
}
void tearDown() {}

// STYLE_GUIDE 3.1, as written there.
struct Base {
    const char* name;
    uint16_t c;
    int r, g, b;
};
static const Base kBase[] = {
    {"K", MC_K, 0, 0, 0},           {"D", MC_D, 85, 85, 85},           {"G", MC_G, 170, 170, 170},
    {"W", MC_W, 255, 255, 255},     {"NAVY", MC_NAVY, 0, 0, 85},       {"BLUE", MC_BLUE, 0, 0, 170},
    {"INK", MC_INK, 0, 85, 170},    {"BBLUE", MC_BBLUE, 0, 85, 255},   {"SKY", MC_SKY, 0, 170, 255},
    {"CYAN", MC_CYAN, 85, 255, 255}, {"DTEAL", MC_DTEAL, 0, 85, 85},   {"TEAL", MC_TEAL, 0, 170, 170},
    {"SLATE", MC_SLATE, 85, 85, 170}, {"LSLATE", MC_LSLATE, 170, 170, 255}, {"RED", MC_RED, 255, 85, 85},
    {"MRED", MC_MRED, 255, 0, 0},   {"DRED", MC_DRED, 170, 0, 0},      {"DBROWN", MC_DBROWN, 85, 0, 0},
    {"BROWN", MC_BROWN, 170, 85, 0}, {"ORANGE", MC_ORANGE, 255, 170, 0}, {"GOLD", MC_GOLD, 255, 255, 0},
    {"YELLOW", MC_YELLOW, 255, 255, 85}, {"CREAM", MC_CREAM, 255, 255, 170}, {"DGREEN", MC_DGREEN, 0, 85, 0},
    {"MGREEN", MC_MGREEN, 0, 170, 0}, {"GREEN", MC_GREEN, 85, 255, 85}, {"LIME", MC_LIME, 170, 255, 85},
    {"PURPLE", MC_PURPLE, 170, 85, 255},
};

static uint8_t rrggbb(int r, int g, int b) { return uint8_t(((r / 85) << 4) | ((g / 85) << 2) | (b / 85)); }

// Every base colour is drawn as the RGB of the table, and no two are the same.
static void test_base_colours_are_exact()
{
    TEST_ASSERT_EQUAL(28, int(sizeof kBase / sizeof kBase[0]));
    MenuCanvas c = makeCanvas();
    for (int i = 0; i < 28; i++) {
        const Base& b = kBase[i];
        // the RGB565 -> 888 FabGL does (bit replication), then the top 2 bits a channel
        const int r8 = ((b.c >> 11) << 3) | (b.c >> 13), g8 = (((b.c >> 5) & 63) << 2) | ((b.c >> 9) & 3);
        const int b8 = ((b.c & 31) << 3) | ((b.c & 31) >> 2);
        TEST_ASSERT_EQUAL_MESSAGE(b.r >> 6, r8 >> 6, b.name);
        TEST_ASSERT_EQUAL_MESSAGE(b.g >> 6, g8 >> 6, b.name);
        TEST_ASSERT_EQUAL_MESSAGE(b.b >> 6, b8 >> 6, b.name);
        c.drawPixel(i, 0, b.c);
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(rrggbb(b.r, b.g, b.b), at(i, 0), b.name);
        for (int j = 0; j < i; j++) TEST_ASSERT_NOT_EQUAL(rgb565to222(kBase[j].c), rgb565to222(b.c));
    }
    TEST_ASSERT_NOT_EQUAL(rgb565to222(0x07E0), rgb565to222(MC_GREEN));      // the old screens' pure green
}

static bool isBase(uint8_t v)
{
    for (const Base& b : kBase)
        if (rgb565to222(b.c) == v) return true;
    return false;
}

// STYLE_GUIDE 3.2: Midnight's 19 tokens and the fixed meanings.
static void test_midnight_tokens()
{
    const MenuTheme& t = theme();
    TEST_ASSERT_EQUAL_PTR(&kMidnight, &t);
    const uint16_t want[19] = {MC_NAVY, MC_K,    MC_SKY,   MC_SLATE, MC_LSLATE, MC_NAVY, MC_BBLUE,
                               MC_CYAN, MC_W,    MC_W,     MC_G,     MC_LSLATE, MC_CYAN, MC_ORANGE,
                               MC_DTEAL, MC_CYAN, MC_K,    MC_BLUE,  MC_NAVY};
    const uint16_t got[19] = {t.win,  t.head,  t.line,  t.card,  t.card_hi, t.card_lo, t.sel,
                              t.sel_ring, t.label_sel, t.text, t.dim, t.faint, t.accent, t.warn,
                              t.chip_bg, t.chip_fg, t.foot, t.panel, t.icon_shadow};
    for (int i = 0; i < 19; i++) TEST_ASSERT_EQUAL_HEX16(want[i], got[i]);
    TEST_ASSERT_EQUAL_HEX16(MC_GREEN, MC_LED_ACTIVE);
    TEST_ASSERT_EQUAL_HEX16(MC_GREEN, MC_LED_MOUNTED);
    TEST_ASSERT_EQUAL_HEX16(MC_D, MC_LED_EMPTY);
    TEST_ASSERT_EQUAL_HEX16(MC_GREEN, MC_BADGE_FLOPPY);
    TEST_ASSERT_EQUAL_HEX16(MC_ORANGE, MC_BADGE_HD);
    TEST_ASSERT_EQUAL_HEX16(MC_K, MC_BADGE_TEXT);
    TEST_ASSERT_EQUAL_HEX16(MC_MRED, MC_DESTRUCTIVE);
    TEST_ASSERT_EQUAL_HEX16(MC_RED, MC_DESTRUCTIVE_HI);
    TEST_ASSERT_EQUAL_HEX16(MC_YELLOW, MC_FOLDER);
    TEST_ASSERT_EQUAL_HEX16(MC_RED, MC_ERROR);
}

// --- the generated icons ---------------------------------------------------------------

static int nibble(const MenuIcon& ic, int i, int j)
{
    const int k = j * ic.w + i;
    return (ic.px[k >> 1] >> ((k & 1) ? 0 : 4)) & 15;
}

static void checkIcon(const MenuIcon& ic, const char* name, int w, int h, bool large)
{
    TEST_ASSERT_EQUAL_MESSAGE(w, ic.w, name);
    TEST_ASSERT_EQUAL_MESSAGE(h, ic.h, name);
    TEST_ASSERT_TRUE_MESSAGE(ic.ncolors >= 2 && ic.ncolors <= 16, name);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0, ic.pal565[0], name);
    bool used[16] = {};
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            const int v = nibble(ic, i, j);
            TEST_ASSERT_TRUE_MESSAGE(v < ic.ncolors, name);
            used[v] = true;
        }
    bool navy = false;
    for (int k = 1; k < ic.ncolors; k++) {
        const uint16_t c = ic.pal565[k];
        TEST_ASSERT_TRUE_MESSAGE(used[k], name);                 // no unused entry
        TEST_ASSERT_TRUE_MESSAGE(isBase(rgb565to222(c)), name);  // a STYLE_GUIDE 3.1 colour
        // exact RGB222: the 565 form of the levels its top bits give
        const uint8_t v = rgb565to222(c);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(mc565((v >> 4) * 85, ((v >> 2) & 3) * 85, (v & 3) * 85), c, name);
        for (int m = 1; m < k; m++) TEST_ASSERT_NOT_EQUAL_MESSAGE(ic.pal565[m], c, name);
        navy = navy || c == MC_NAVY;
    }
    // NAVY is the large icons' drop shadow only (STYLE_GUIDE 6.2); the warning glyph has none
    if (!large) TEST_ASSERT_FALSE_MESSAGE(navy, name);
    // something opaque on the first and last rows or columns is allowed; all transparent is not
    TEST_ASSERT_TRUE_MESSAGE(used[1], name);
}

static void test_generated_icons()
{
    TEST_ASSERT_EQUAL(10, kMenuIconsLargeCount);
    TEST_ASSERT_EQUAL(20, kMenuIconsSmallCount);
    TEST_ASSERT_EQUAL(kMenuIconsLargeCount, int(sizeof kMenuIconsLarge / sizeof kMenuIconsLarge[0]));
    TEST_ASSERT_EQUAL(kMenuIconsSmallCount, int(sizeof kMenuIconsSmall / sizeof kMenuIconsSmall[0]));
    for (int i = 0; i < kMenuIconsLargeCount; i++) checkIcon(*kMenuIconsLarge[i], kMenuIconLargeNames[i], 34, 28, true);
    for (int i = 0; i < kMenuIconsSmallCount; i++) checkIcon(*kMenuIconsSmall[i], kMenuIconSmallNames[i], 16, 12, false);
    // the ones the screens need by name, and their data sizes (4 bpp)
    for (const MenuIcon* ic : {&ICON_DISKS, &ICON_CART, &ICON_SETUP, &ICON_NETWORK, &ICON_MACHINE, &ICON_RESET, &ICON_DEBUG,
                               &ICON_ABOUT, &ICON_RESUME, &ICON_WARNING})
        TEST_ASSERT_EQUAL(34, ic->w);
    for (const MenuIcon* ic : {&RICON_MONITOR, &RICON_KEYBOARD, &RICON_JOYSTICK, &RICON_WIFI, &RICON_CHIP,
                               &RICON_PAGE, &RICON_SD, &RICON_CHECK, &RICON_FOLDER, &RICON_UP, &RICON_HARDDISK,
                               &RICON_HARDDISK_EMPTY, &RICON_CART, &RICON_FLOPPY, &RICON_FLOPPY_EMPTY,
                               &RICON_LANGUAGE, &RICON_KEYCAP, &RICON_STOP, &RICON_CROSS, &RICON_SPEEDO})
        TEST_ASSERT_EQUAL(16, ic->w);
    TEST_ASSERT_EQUAL(34 * 28 / 2, int(sizeof menu_icon_data::icon_disks_px));
    TEST_ASSERT_EQUAL(16 * 12 / 2, int(sizeof menu_icon_data::ricon_floppy_px));
    TEST_ASSERT_EQUAL(ICON_DISKS.ncolors, int(sizeof menu_icon_data::icon_disks_pal / 2));
    // a large icon with a shadow: NAVY is there for drawIcon to swap
    bool navy = false;
    for (int k = 1; k < ICON_DISKS.ncolors; k++) navy = navy || ICON_DISKS.pal565[k] == MC_NAVY;
    TEST_ASSERT_TRUE(navy);
}

// A real icon blits as its pixels: 2x1 each, the shadow swapped.
static void test_generated_icon_blit()
{
    MenuCanvas c = makeCanvas();
    c.drawIcon(&ICON_DISKS, 100, 100, MC_K);
    for (int j = 0; j < 28; j++)
        for (int i = 0; i < 34; i++) {
            const int v = nibble(ICON_DISKS, i, j);
            uint8_t want = kUntouched;
            if (v) want = rgb565to222(ICON_DISKS.pal565[v] == MC_NAVY ? MC_K : ICON_DISKS.pal565[v]);
            TEST_ASSERT_EQUAL_HEX8(want, at(100 + 2 * i, 100 + j));
            TEST_ASSERT_EQUAL_HEX8(want, at(101 + 2 * i, 100 + j));
        }
}

// --- the helpers -----------------------------------------------------------------------

// The colours of a set of 565 values, and of icons (as drawn with a shadow, dimmed or not).
struct Allowed {
    bool ok[64] = {};
    Allowed(std::initializer_list<uint16_t> cs)
    {
        for (uint16_t c : cs) ok[rgb565to222(c)] = true;
    }
    Allowed& icon(const MenuIcon& ic, uint16_t shadow, bool dim = false)
    {
        static const uint8_t kDim[4] = {0, 0, 1, 1};
        for (int k = 1; k < ic.ncolors; k++) {
            uint8_t v = rgb565to222(ic.pal565[k] == MC_NAVY ? shadow : ic.pal565[k]);
            if (dim) v = uint8_t((kDim[v >> 4] << 4) | (kDim[(v >> 2) & 3] << 2) | kDim[v & 3]);
            ok[v] = true;
        }
        return *this;
    }
};

// Every pixel painted is inside fp, in an allowed colour; and something was painted.
static void checkPaint(const char* what, UiRect fp, const Allowed& allowed)
{
    int painted = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const uint8_t v = at(x, y);
            if (v == kUntouched) continue;
            painted++;
            char msg[96];
            if (x < fp.x || x >= fp.x + fp.w || y < fp.y || y >= fp.y + fp.h) {
                snprintf(msg, sizeof msg, "%s: pixel %d,%d outside %d,%d %dx%d", what, x, y, fp.x, fp.y, fp.w, fp.h);
                TEST_FAIL_MESSAGE(msg);
            }
            if (!allowed.ok[v]) {
                snprintf(msg, sizeof msg, "%s: colour %02X at %d,%d", what, v, x, y);
                TEST_FAIL_MESSAGE(msg);
            }
        }
    TEST_ASSERT_TRUE_MESSAGE(painted > 0, what);
}

static void test_ui_window()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    UiRect fp = ui_window(c, false);
    TEST_ASSERT_EQUAL(22, fp.x);
    TEST_ASSERT_EQUAL(4, fp.y);
    checkPaint("window", fp, Allowed{MC_K, t.line, t.win});
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.line), at(UI_WX + 6, UI_WY));         // rim, r3 inset 6
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(UI_WX + 5, UI_WY));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.line), at(UI_WX, UI_WY + 100));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.win), at(UI_WX + 1, UI_WY + 100));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_K), at(UI_WX + UI_WW + 1, UI_WY + 100));  // shadow
    memset(g_fb, kUntouched, sizeof g_fb);
    fp = ui_window(c);
    checkPaint("window, cleared", fp, Allowed{MC_K, t.line, t.win});
    TEST_ASSERT_EQUAL_HEX8(0x00, at(0, 0));
    TEST_ASSERT_EQUAL_HEX8(0x00, at(W - 1, H - 1));
}

static void test_ui_header()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    const char* chips[3] = {"CoCo 3", "6309", "512K"};
    Allowed ok{t.head, t.line, t.text, t.chip_bg, t.chip_fg, MC_MRED, MC_GOLD, MC_GREEN, MC_SKY};
    ok.icon(RICON_SD, t.head).icon(RICON_WIFI, t.head).icon(RICON_WIFI, t.head, true);
    const UiRect fp = ui_header(c, "MENU", chips, 3, true, false);
    checkPaint("header", fp, ok);
    TEST_ASSERT_EQUAL(UI_WY + 1, fp.y);
    TEST_ASSERT_EQUAL(20, fp.h);
    for (int x = UI_WX + 1; x < UI_WX + UI_WW - 1; x++) TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.line), at(x, 24));
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(UI_WX + 3, UI_WY + 1));               // the corner rows
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.head), at(UI_WX + 4, UI_WY + 1));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_MRED), at(UI_WX + 6, UI_WY + 4));      // wordmark
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_SKY), at(UI_WX + 6 + 27 + 8, UI_WY + 4));  // faux bold
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.text), at(UI_WX + 50, UI_WY + 4));      // title
    // the chips end 4 + 84 px before the window's edge
    const int chipsEnd = UI_WX + UI_WW - 84 - 4;
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.chip_bg), at(chipsEnd - 1, UI_WY + 6 + 5));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.head), at(chipsEnd, UI_WY + 6 + 5));
    // the WiFi glyph dim when off, bright when on; no SD glyph without a card
    memset(g_fb, kUntouched, sizeof g_fb);
    ui_header(c, "SETUP", nullptr, 0, false, true);
    Allowed ok2{t.head, t.line, t.text, MC_MRED, MC_GOLD, MC_GREEN, MC_SKY};
    ok2.icon(RICON_WIFI, t.head);
    checkPaint("header, wifi on", fp, ok2);
    for (int x = UI_WX + UI_WW - 76; x < UI_WX + UI_WW - 44; x++)
        for (int y = UI_WY + 5; y < UI_WY + 17; y++) TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.head), at(x, y));
}

static void test_ui_keybar()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    const UiKey keys[4] = {{"\x18\x19\x1b\x1a", "Move"}, {"ENTER", "Open"}, {"ESC", "Close"}, {"F3", "Resume"}};
    const UiRect fp = ui_keybar(c, keys, 4);
    checkPaint("keybar", fp, Allowed{t.win, t.dim, MC_D, MC_G, MC_W, MC_K});
    TEST_ASSERT_EQUAL(UI_KEYBAR_Y, fp.y);
    TEST_ASSERT_EQUAL(220, fp.y);
    // centred: the first cap's highlight starts at x0 + 2
    const int total = ui_keybar_width(keys, 4);
    TEST_ASSERT_EQUAL(4 * 8 + 8 + 4 + 32 + 14 + 48 + 4 + 32 + 14 + 32 + 4 + 40 + 14 + 24 + 4 + 48, total);
    const int x0 = UI_WX + (UI_WW - total) / 2;
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_W), at(x0 + 2, UI_KEYBAR_Y));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_D), at(x0 + 4, UI_KEYBAR_Y + 11));     // the side, 1 px lower
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.win), at(x0 - 1, UI_KEYBAR_Y + 5));
    // on the main menu's status bar
    memset(g_fb, kUntouched, sizeof g_fb);
    checkPaint("keybar on foot", ui_keybar(c, keys, 2, UI_KEYBAR_Y, t.foot), Allowed{t.foot, t.dim, MC_D, MC_G, MC_W, MC_K});
}

static void test_ui_card()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    UiRect fp = ui_card(c, 36, 30, 136, 66, false);
    checkPaint("card", fp, Allowed{t.card, t.card_hi, t.card_lo});
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.card_hi), at(40, 30));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.card), at(36, 60));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.card_lo), at(36 + 136, 60));          // shadow (+1,+2)
    memset(g_fb, kUntouched, sizeof g_fb);
    fp = ui_card(c, 36, 30, 136, 66, true);
    checkPaint("card, selected", fp, Allowed{t.sel, t.sel_ring});
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.sel_ring), at(34, 60));               // ring 2 px out
    TEST_ASSERT_EQUAL_HEX8(kUntouched, at(35, 60));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.sel), at(36, 60));
}

static void test_ui_chip_and_pill()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    UiRect fp = ui_chip(c, 100, 10, "6309");
    TEST_ASSERT_EQUAL(4 * 8 + 10, fp.w);
    TEST_ASSERT_EQUAL(11, fp.h);
    checkPaint("chip", fp, Allowed{t.chip_bg, t.chip_fg});
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.chip_fg), at(105, 12));
    memset(g_fb, kUntouched, sizeof g_fb);
    fp = ui_pill(c, 600, 50, "English (US)");
    TEST_ASSERT_EQUAL(600, fp.x + fp.w);
    TEST_ASSERT_EQUAL((12 + 2) * 8 + 10, fp.w);
    TEST_ASSERT_EQUAL(52, fp.y);
    checkPaint("pill", fp, Allowed{t.chip_bg, t.chip_fg});
}

static void test_ui_toggle()
{
    MenuCanvas c = makeCanvas();
    UiRect fp = ui_toggle(c, 600, 50, true);
    TEST_ASSERT_EQUAL(574, fp.x);
    TEST_ASSERT_EQUAL(53, fp.y);
    checkPaint("toggle on", fp, Allowed{MC_MGREEN, MC_W});
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_W), at(574 + 14, 56));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_MGREEN), at(574 + 12, 56));
    memset(g_fb, kUntouched, sizeof g_fb);
    checkPaint("toggle off", ui_toggle(c, 600, 50, false), Allowed{MC_D, MC_W});
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_W), at(574 + 2, 56));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_D), at(574 + 14, 56));
}

static void test_ui_segmented()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    const char* opts[3] = {"Off", "A", "B"};
    UiRect fp = ui_segmented(c, 600, 50, opts, 3, 1, true);
    const int total = (3 * 8 + 12) + (8 + 12) * 2;
    TEST_ASSERT_EQUAL(600 - total - 1, fp.x);
    TEST_ASSERT_EQUAL(total + 2, fp.w);
    TEST_ASSERT_EQUAL(13, fp.h);
    checkPaint("segmented, focused", fp, Allowed{MC_K, MC_YELLOW, MC_G});
    memset(g_fb, kUntouched, sizeof g_fb);
    checkPaint("segmented", ui_segmented(c, 600, 50, opts, 3, 0, false), Allowed{MC_K, t.accent, MC_G});
}

static void test_ui_levelbar()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    for (int lv : {0, 6, 10, 99}) {
        memset(g_fb, kUntouched, sizeof g_fb);
        const UiRect fp = ui_levelbar(c, 600, 50, lv, t.card_lo);
        checkPaint("levelbar", fp, Allowed{t.accent, MC_D, t.dim, t.card_lo});
        const int shown = lv > 10 ? 10 : lv;
        for (int j = 0; j < 10; j++) {
            TEST_ASSERT_EQUAL_HEX8(rgb565to222(j < shown ? t.accent : MC_D), at(600 - 120 + j * 10, 50 + 11));
            TEST_ASSERT_EQUAL_HEX8(kUntouched, at(600 - 120 + j * 10, 50 + 8 - j / 2));
        }
    }
}

static void test_ui_badge()
{
    MenuCanvas c = makeCanvas();
    UiRect fp = ui_badge(c, 100, 10, UI_BADGE_COUNT, "2");
    TEST_ASSERT_EQUAL(20, fp.w);
    checkPaint("badge count", fp, Allowed{MC_GREEN, MC_K});
    memset(g_fb, kUntouched, sizeof g_fb);
    fp = ui_badge(c, 100, 10, UI_BADGE_ON, "ON");
    TEST_ASSERT_EQUAL(24, fp.w);
    checkPaint("badge on", fp, Allowed{MC_DGREEN, MC_GREEN});
    memset(g_fb, kUntouched, sizeof g_fb);
    fp = ui_badge(c, 100, 10, UI_BADGE_FLOPPY, "D0");
    TEST_ASSERT_EQUAL(20, fp.w);
    checkPaint("badge D0", fp, Allowed{MC_BADGE_FLOPPY, MC_BADGE_TEXT});
    memset(g_fb, kUntouched, sizeof g_fb);
    fp = ui_badge(c, 100, 10, UI_BADGE_HD, "HD1");
    TEST_ASSERT_EQUAL(28, fp.w);
    TEST_ASSERT_EQUAL(10, fp.h);
    checkPaint("badge HD1", fp, Allowed{MC_BADGE_HD, MC_BADGE_TEXT});
}

static void test_ui_status()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    UiRect fp = ui_status(c, 600, 50, UI_STATUS_CONNECTED, "Connected");
    TEST_ASSERT_EQUAL(600 - 104, fp.x);
    TEST_ASSERT_EQUAL(600, fp.x + fp.w);
    checkPaint("status", fp, Allowed{MC_GREEN, t.dim});
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_GREEN), at(600 - 104, 56));
    memset(g_fb, kUntouched, sizeof g_fb);
    checkPaint("status connecting", ui_status(c, 600, 50, UI_STATUS_CONNECTING, "Joining"), Allowed{MC_ORANGE, t.dim});
    memset(g_fb, kUntouched, sizeof g_fb);
    fp = ui_status(c, 600, 50, UI_STATUS_OFF, "192.168.100.200");      // longer: moves left
    TEST_ASSERT_EQUAL(600 - 14 - 15 * 8 - 10, fp.x);
    checkPaint("status long", fp, Allowed{MC_D, t.dim});
}

static void test_ui_help_panel()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    // longer than the panel: cut to (w - 32) / 8 columns
    const UiRect fp = ui_help_panel(c, UI_BODY_X, 150, UI_BODY_W,
                                    "Right joystick drives the arrow keys; fire = SPACE. And then some more text.",
                                    "Applies immediately.");
    TEST_ASSERT_EQUAL(22, fp.h);
    checkPaint("help panel", fp, Allowed{t.panel, MC_CYAN, t.text, t.dim});
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_CYAN), at(UI_BODY_X + 8 + 8, 153));    // faux-bold i
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.panel), at(UI_BODY_X + UI_BODY_W - 5, 155));
}

static void test_ui_faux_bold()
{
    MenuCanvas c = makeCanvas();
    const UiRect fp = ui_faux_bold(c, "Reset", 100, 20, MC_W, 2);
    TEST_ASSERT_EQUAL(41, fp.w);
    TEST_ASSERT_EQUAL(14, fp.h);
    checkPaint("faux bold", fp, Allowed{MC_W});
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_W), at(140, 33));
}

// A title at the title pitch: column 9 of each letter's cell (8 is the bold copy) is background, so letters never touch.
static void test_ui_header_title_letters_do_not_touch()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    ui_header(c, "MENU", nullptr, 0, false, false);
    const int x0 = UI_WX + 50, y0 = UI_WY + 4;
    const uint8_t text = rgb565to222(t.text);
    bool anyInk = false;
    for (int k = 0; k < 4; k++)
        for (int row = 0; row < 14; row++) {
            for (int col = 0; col < 9; col++) anyInk = anyInk || at(x0 + k * UI_TITLE_PITCH + col, y0 + row) == text;
            if (k < 3) TEST_ASSERT_NOT_EQUAL(text, at(x0 + k * UI_TITLE_PITCH + 9, y0 + row));
        }
    TEST_ASSERT_TRUE(anyInk);
    // Pitch 0 keeps the old one-string drawing: width as before.
    MenuCanvas d = makeCanvas();
    TEST_ASSERT_EQUAL(41, ui_faux_bold(d, "Reset", 100, 20, MC_W, 2).w);
    TEST_ASSERT_EQUAL(4 * 10 - 10 + 9, ui_faux_bold(d, "MENU", 100, 20, MC_W, 2, -1, UI_TITLE_PITCH).w);
}

static void test_ui_dialog_confirm()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    UiDialog d;
    d.title = "Reset the CoCo?";
    d.lines[0] = "Pending disk writes are flushed";
    d.lines[1] = "to the SD card first, then the";
    d.lines[2] = "machine cold-starts from ROM. And more past the 31 columns";
    d.glyph = &ICON_WARNING;
    d.buttons[0] = "Cancel";
    d.buttons[1] = "Reset";
    d.destructive = true;
    d.focus = 0;                                    // Cancel by default for destructive actions
    const UiRect box = ui_dialog_box(d);
    TEST_ASSERT_EQUAL(150, box.x);
    TEST_ASSERT_EQUAL(64, box.y);
    TEST_ASSERT_EQUAL(340, box.w);
    TEST_ASSERT_EQUAL(112, box.h);
    Allowed ok{MC_K, t.warn, t.win, t.text, t.dim, MC_D, MC_G, MC_W, MC_DESTRUCTIVE, MC_DESTRUCTIVE_HI, t.sel};
    ok.icon(ICON_WARNING, t.icon_shadow);
    ui_dialog(c, d);
    checkPaint("dialog", ui_dialog_rect(d), ok);
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.warn), at(150 + 6, 64));               // rim r3
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.warn), at(150 + 4, 66));               // the band
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_K), at(150 + 340 + 2, 64 + 50));      // shadow
    const int by = 64 + 112 - 34;
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_W), at(150 + 340 - 198, by + 8));     // Cancel's ring
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.win), at(150 + 340 - 102, by + 8));    // none on Reset
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_DESTRUCTIVE_HI), at(150 + 340 - 96, by + 1));
    // the message cut at 31 columns
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.dim), at(150 + 80 + 31 * 8 - 1, 64 + 52));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.win), at(150 + 80 + 31 * 8, 64 + 52));
    // a change of focus repaints the button band only
    memset(g_fb, kUntouched, sizeof g_fb);
    d.focus = 1;
    const UiRect band = ui_dialog_buttons(c, d);
    checkPaint("dialog buttons", band, ok);
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(MC_W), at(150 + 340 - 102, by + 8));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.win), at(150 + 340 - 198, by + 8));
}

static void test_ui_dialog_options()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    UiDialog d;
    d.title = "Memory";
    d.glyph = &ICON_ABOUT;
    d.options = 2;
    // no message: the rows start under the glyph
    TEST_ASSERT_EQUAL(44, ui_dialog_options_offset(d));
    UiRect box = ui_dialog_box(d);
    TEST_ASSERT_EQUAL(112, box.h);
    Allowed ok{MC_K, t.warn, t.win, t.text, t.dim, MC_G};
    ok.icon(ICON_ABOUT, t.icon_shadow);
    TEST_ASSERT_EQUAL(box.y + 44, ui_dialog(c, d));
    checkPaint("option popup", ui_dialog_rect(d), ok);
    // no buttons drawn: the button band is still the fill
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.win), at(box.x + box.w - 196, box.y + box.h - 34 + 8));
    // more rows and a message: taller, still centred, the rows after the message
    d.lines[0] = "Takes effect after a restart";
    d.options = 6;
    TEST_ASSERT_EQUAL(32 + 10 + 4, ui_dialog_options_offset(d));
    box = ui_dialog_box(d);
    TEST_ASSERT_EQUAL(46 + 6 * 16 + 18, box.h);
    TEST_ASSERT_EQUAL((240 - box.h) / 2, box.y);
    memset(g_fb, kUntouched, sizeof g_fb);
    TEST_ASSERT_EQUAL(box.y + 46, ui_dialog(c, d));
    checkPaint("option popup, 6 rows", ui_dialog_rect(d), ok);
    TEST_ASSERT_TRUE(box.y + box.h + 3 <= H);
}

// Every helper draws only base colours (STYLE_GUIDE 3.1), whatever it is given.
static void test_helpers_use_only_base_colours()
{
    MenuCanvas c = makeCanvas();
    const char* chips[2] = {"CoCo 3", "2048K"};
    const UiKey keys[2] = {{"ESC", "Back"}, {"ENTER", "Open"}};
    const char* opts[2] = {"RGB", "Composite"};
    ui_window(c);
    ui_header(c, "MACHINE", chips, 2, true, true);
    ui_card(c, 36, 30, 136, 66, true);
    ui_card(c, 180, 30, 136, 66, false);
    ui_pill(c, 600, 110, "Symbol");
    ui_toggle(c, 600, 127, true);
    ui_segmented(c, 600, 144, opts, 2, 1, false);
    ui_status(c, 400, 161, UI_STATUS_CONNECTING, "Joining");
    ui_levelbar(c, 600, 161, 4, theme().win);
    ui_badge(c, 40, 180, UI_BADGE_HD, "HD0");
    ui_help_panel(c, UI_BODY_X, 190, UI_BODY_W, "Help", "More help");
    ui_keybar(c, keys, 2);
    UiDialog d;
    d.title = "Restart?";
    d.glyph = &ICON_WARNING;
    d.buttons[0] = "Cancel";
    d.buttons[1] = "Restart";
    ui_dialog(c, d);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            TEST_ASSERT_NOT_EQUAL(kUntouched, at(x, y));
            TEST_ASSERT_TRUE(isBase(at(x, y)));
        }
}

// --- Phase 3: the window and the list rows, each pixel written once ---------------------------

alignas(4) static uint8_t g_ref[W * H];

// Counts the area every fill writes, so a test can tell a pixel written twice.
struct CountCanvas {
    MenuCanvas& c;
    long area = 0;
    void fillScreen(uint16_t col)
    {
        area += long(W) * H;
        c.fillScreen(col);
    }
    void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t col)
    {
        if (w > 0 && h > 0) area += long(w) * h;
        c.fillRect(x, y, w, h, col);
    }
};
static long paintedCount()
{
    long n = 0;
    for (int i = 0; i < W * H; i++) n += g_fb[i] != kUntouched;
    return n;
}

// ui_window: the pixels of its three round rects drawn in turn (STYLE_GUIDE 2), each written once.
static void test_ui_window_is_the_layered_window_written_once()
{
    for (bool clear : {false, true}) {
        memset(g_fb, kUntouched, sizeof g_fb);
        memset(g_ref, kUntouched, sizeof g_ref);
        MenuCanvas c = makeCanvas();
        CountCanvas cc{c};
        ui_window(cc, clear);
        MenuCanvas r(g_ref, g_id);
        if (clear) r.fillScreen(MC_K);
        r.fillRoundRect(UI_WX + 2, UI_WY + 2, UI_WW, UI_WH, 3, MC_K);
        r.fillRoundRect(UI_WX, UI_WY, UI_WW, UI_WH, 3, theme().line);
        r.fillRoundRect(UI_WX + 1, UI_WY + 1, UI_WW - 2, UI_WH - 2, 3, theme().win);
        TEST_ASSERT_EQUAL_MEMORY(g_ref, g_fb, sizeof g_fb);
        // Every pixel painted written once; cleared, that is the whole screen (Task 63).
        TEST_ASSERT_EQUAL_INT32(clear ? long(W) * H : paintedCount(), cc.area);
    }
}

// ui_row_bg: as clearing the footprint to win, then the zebra band, or the ring and the face;
// each pixel written once, nothing outside the footprint.
static void test_ui_row_bg_is_the_layered_row_written_once()
{
    const MenuTheme& t = theme();
    const int y = ui_row_y(2);
    for (int k = 0; k < 3; k++) {
        const bool zebra = k == 1, selected = k == 2;
        memset(g_fb, kUntouched, sizeof g_fb);
        memset(g_ref, kUntouched, sizeof g_ref);
        MenuCanvas c = makeCanvas();
        CountCanvas cc{c};
        const UiRect fp = ui_row_bg(cc, y, zebra, selected);
        TEST_ASSERT_EQUAL(UI_ROW_X - 1, fp.x);
        TEST_ASSERT_EQUAL(y - 1, fp.y);
        TEST_ASSERT_EQUAL(UI_ROW_W + 2, fp.w);
        TEST_ASSERT_EQUAL(UI_ROW_PITCH, fp.h);
        MenuCanvas r(g_ref, g_id);
        r.fillRect(fp.x, fp.y, fp.w, fp.h, t.win);
        if (zebra) r.fillRoundRect(UI_ROW_X, y, UI_ROW_W, UI_ROW_H, 1, t.card_lo);
        if (selected) {
            r.drawRoundRect(fp.x, fp.y, fp.w, fp.h, 2, t.sel_ring);
            r.fillRoundRect(UI_ROW_X, y, UI_ROW_W, UI_ROW_H, 2, t.sel);
        }
        TEST_ASSERT_EQUAL_MEMORY(g_ref, g_fb, sizeof g_fb);
        TEST_ASSERT_EQUAL_INT32(long(fp.w) * fp.h, cc.area);
        TEST_ASSERT_EQUAL_INT32(long(fp.w) * fp.h, paintedCount());
    }
    // Two rows at the pitch share no pixel.
    TEST_ASSERT_EQUAL(ui_row_rect(ui_row_y(3)).y, ui_row_rect(ui_row_y(2)).y + ui_row_rect(ui_row_y(2)).h);
}

static void test_ui_row_and_its_value()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    const int y = ui_row_y(1);
    for (bool sel : {false, true}) {
        memset(g_fb, kUntouched, sizeof g_fb);
        Allowed ok{t.win, t.card_lo, t.sel, t.sel_ring, t.text, t.label_sel, t.dim};
        ok.icon(RICON_FLOPPY, sel ? MC_K : t.icon_shadow);
        const UiRect fp = ui_row(c, y, &RICON_FLOPPY, "Drive 0", false, sel);
        const UiRect v = ui_row_value(c, UI_ROW_RX, y, "A-LONG-NAME.DSK", t.dim, 8);
        TEST_ASSERT_EQUAL(UI_ROW_RX - 64, v.x);         // cut to 8 columns
        TEST_ASSERT_EQUAL(64, v.w);
        TEST_ASSERT_EQUAL(y + 4, v.y);
        checkPaint(sel ? "row, selected" : "row", fp, ok);
        TEST_ASSERT_EQUAL_HEX8(rgb565to222(sel ? t.sel : t.win), at(UI_ROW_X + 300, y + 7));
    }
}

static void test_ui_status_line_and_frame()
{
    const MenuTheme& t = theme();
    MenuCanvas c = makeCanvas();
    const UiRect r = ui_status_line(c, std::string(100, 'x').c_str());
    TEST_ASSERT_EQUAL(UI_STATUS_Y - 1, r.y);
    TEST_ASSERT_TRUE(r.y + r.h <= UI_FOOT_SEP_Y);
    checkPaint("status line", r, Allowed{t.win, t.warn});
    // The frame: window, header, separator, key bar; every pixel, base colours only.
    memset(g_fb, kUntouched, sizeof g_fb);
    const char* chips[3] = {"CoCo 3", "6809", "512K"};
    const UiKey keys[2] = {{"ESC", "Back"}, {"F3", "Exit"}};
    ui_frame(c, true, "Settings", chips, 3, true, false, keys, 2);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) TEST_ASSERT_TRUE(isBase(at(x, y)));
    TEST_ASSERT_EQUAL_HEX8(rgb565to222(t.card), at(UI_WX + 100, UI_FOOT_SEP_Y));
    // The help panel under the longest list, the status line under it.
    TEST_ASSERT_TRUE(ui_help_rect(UI_LIST_ROWS_MAX).y + UI_HELP_H < ui_status_line_rect().y);
}

// Task 63: each helper's opaque form (bg >= 0) paints its rect whole, each pixel once (the help
// panel's bold "i" aside), and
// looks as its rect cleared to bg and then the helper's transparent form.
static uint8_t g_seen[W * H];
template<class Old, class New>
static void checkOpaque(const char* what, UiRect r, uint16_t bg, Old paintOld, New paintNew, long maxOver = 0)
{
    memset(g_ref, kUntouched, sizeof g_ref);
    MenuCanvas ref(g_ref, g_id);
    ref.setFonts(&kFonts[0], &kFonts[1], &kFonts[2]);
    ref.fillRect(r.x, r.y, r.w, r.h, bg);
    paintOld(ref);
    memset(g_fb, kUntouched, sizeof g_fb);
    MenuCanvas c = makeCanvas();
    c.countWrites(g_seen);
    paintNew(c);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g_ref, g_fb, sizeof g_fb, what);
    TEST_ASSERT_EQUAL_INT32_MESSAGE(long(r.w) * r.h, paintedCount(), what);
    TEST_ASSERT_TRUE_MESSAGE(c.overdrawn() <= maxOver, what);
}
static void test_opaque_helpers_are_the_layered_look_written_once()
{
    for (int i = 0; i < 256 * 14; i++) g_glyphs[i] = uint8_t(0x5A ^ (i * 37));     // text with its cells showing
    const MenuTheme& t = theme();
    const uint16_t bg = t.sel;
    const int rx = UI_ROW_RX, y = ui_row_y(1);
    const char* const opts[3] = {"Off", "Right", "Left"};
    using MC = MenuCanvas;
    checkOpaque("pill", ui_pill_rect(rx, y, "English"), bg, [&](MC& c) { ui_pill(c, rx, y, "English"); },
                [&](MC& c) { ui_pill(c, rx, y, "English", bg); });
    for (bool on : {false, true})
        checkOpaque("toggle", ui_toggle_rect(rx, y), bg, [&](MC& c) { ui_toggle(c, rx, y, on); },
                    [&](MC& c) { ui_toggle(c, rx, y, on, bg); });
    for (bool focused : {false, true})
        checkOpaque("segmented", ui_segmented_rect(rx, y, opts, 3), bg,
                    [&](MC& c) { ui_segmented(c, rx, y, opts, 3, 1, focused); },
                    [&](MC& c) { ui_segmented(c, rx, y, opts, 3, 1, focused, bg); });
    checkOpaque("value", ui_row_value_rect(rx, y, "A-LONG-NAME.DSK", 8), bg,
                [&](MC& c) { ui_row_value(c, rx, y, "A-LONG-NAME.DSK", t.dim, 8); },
                [&](MC& c) { ui_row_value(c, rx, y, "A-LONG-NAME.DSK", t.dim, 8, bg); });
    checkOpaque("chip", {100, 10, ui_chip_width("6309"), 11}, t.head, [&](MC& c) { ui_chip(c, 100, 10, "6309"); },
                [&](MC& c) { ui_chip(c, 100, 10, "6309", t.head); });
    checkOpaque("badge", {100, 10, ui_badge_width(UI_BADGE_HD, "HD0"), 10}, t.card,
                [&](MC& c) { ui_badge(c, 100, 10, UI_BADGE_HD, "HD0"); },
                [&](MC& c) { ui_badge(c, 100, 10, UI_BADGE_HD, "HD0", t.card); });
    checkOpaque("keycap", {100, 220, 6 * 8, 12}, t.win, [&](MC& c) { ui_keycap(c, 100, 220, "ENTER"); },
                [&](MC& c) { ui_keycap(c, 100, 220, "ENTER", t.win); });
    checkOpaque("help", {UI_BODY_X, 150, UI_BODY_W, 22}, t.win,
                [&](MC& c) { ui_help_panel(c, UI_BODY_X, 150, UI_BODY_W, "Line one", "Line two"); },
                [&](MC& c) { ui_help_panel(c, UI_BODY_X, 150, UI_BODY_W, "Line one", "Line two", t.win); },
                2 * 9 * 14);        // but the faux-bold "i", drawn twice over the panel
    for (bool sel : {false, true})
        checkOpaque("card", {34, 28, 140, 70}, t.win, [&](MC& c) { ui_card(c, 36, 30, 136, 66, sel); },
                    [&](MC& c) { ui_card_on(c, 36, 30, 136, 66, sel, t.win); });
}

// Task 64: the drive card, a file row and the file list's panel (with its empty rows, track and
// position) are their layered look, each pixel of their rect written once.
static void test_disks_and_browser_helpers_are_the_layered_look_written_once()
{
    for (int i = 0; i < 256 * 14; i++) g_glyphs[i] = uint8_t(0x5A ^ (i * 37));
    const MenuTheme& t = theme();
    using MC = MenuCanvas;
    for (int k = 0; k < 4; k++) {
        const bool sel = k == 1, hd = k >= 2, mounted = k % 2 == 0;
        const char* id = hd ? "HARD DISK 0" : "DRIVE 0";
        const char* name = mounted ? "GAME.DSK" : nullptr;
        const int y = ui_drive_card_y(k), x = UI_BODY_X;
        checkOpaque("drive card", ui_drive_card_rect(k), t.win,
                    [&](MC& c) {
                        ui_card(c, x, y, UI_BODY_W, UI_CARD_H, sel);
                        const MenuIcon* ic = hd ? (mounted ? &RICON_HARDDISK : &RICON_HARDDISK_EMPTY)
                                                : (mounted ? &RICON_FLOPPY : &RICON_FLOPPY_EMPTY);
                        c.drawIcon(ic, x + 6, y + 9, sel ? MC_K : t.icon_shadow);
                        ui_text(c, 1, id, x + UI_CARD_TEXT_DX, y + 4, t.accent);
                        const UiRect led = ui_drive_led_rect(y);
                        c.fillRect(led.x, led.y, led.w, led.h, MC_K);
                        c.fillRect(led.x + 1, led.y + 1, led.w - 2, led.h - 2, mounted ? MC_LED_MOUNTED : MC_LED_EMPTY);
                        ui_text(c, 1, mounted ? name : "- empty -", x + UI_CARD_TEXT_DX, y + 17,
                                mounted ? (sel ? t.label_sel : t.text) : t.faint);
                    },
                    [&](MC& c) { ui_drive_card(c, k, id, name, hd, sel); });
    }
    const UiFileBadge badges[2] = {{"D0", UI_BADGE_FLOPPY}, {"HD1", UI_BADGE_HD}};
    for (bool sel : {false, true}) {
        const int k = 3, y = ui_fl_row_y(k);
        checkOpaque("file row", ui_fl_row_rect(k), t.card_lo,
                    [&](MC& c) {
                        if (sel) c.fillRoundRect(UI_FL_X + 3, y - 1, UI_FL_W - 12, UI_FL_PITCH, 1, t.sel);
                        c.drawIcon(&RICON_FOLDER, UI_FL_X + 6, y, sel ? MC_K : t.icon_shadow);
                        const int nx = UI_FL_X + UI_FL_NAME_DX;
                        ui_text(c, 1, "GAMES", nx, y + 2, sel ? t.label_sel : MC_FOLDER);
                        ui_badge(c, nx + 5 * 8 + 6, y + 1, UI_BADGE_FLOPPY, "D0");
                        ui_badge(c, nx + 5 * 8 + 6 + ui_badge_width(UI_BADGE_FLOPPY, "D0") + 4, y + 1, UI_BADGE_HD, "HD1");
                        ui_text(c, 1, "<DIR>", UI_FL_RIGHT - 40, y + 2, sel ? t.label_sel : t.dim);
                    },
                    [&](MC& c) { ui_fl_row(c, k, &RICON_FOLDER, "GAMES", MC_FOLDER, badges, 2, "<DIR>", sel); });
    }
    const UiRect r = ui_fl_rect();
    checkOpaque("file list panel", r, t.win,
                [&](MC& c) {
                    c.fillRoundRect(r.x, r.y, r.w, r.h, 2, t.card_lo);
                    c.drawRoundRect(r.x, r.y, r.w, r.h, 2, t.card);
                    c.fillRect(r.x + 4, r.y + 13, r.w - 8, 1, t.card);
                    ui_text(c, 1, "NAME", r.x + UI_FL_NAME_DX, r.y + 4, t.faint);
                    const UiRect sb = ui_fl_scrollbar_rect();
                    c.fillRect(sb.x, sb.y, sb.w, sb.h, t.card);
                    ui_text(c, 1, "3/30", UI_FL_RIGHT - 32, r.y + 4, t.faint);
                },
                [&](MC& c) {
                    ui_fl_panel(c);
                    for (int k = 0; k < UI_FL_ROWS; k++) ui_fl_row(c, k, nullptr, nullptr, t.text, nullptr, 0, nullptr, false);
                    ui_fl_scrollbar(c, 5, 0);
                    ui_fl_position(c, "3/30");
                });
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_base_colours_are_exact);
    RUN_TEST(test_midnight_tokens);
    RUN_TEST(test_generated_icons);
    RUN_TEST(test_generated_icon_blit);
    RUN_TEST(test_ui_window);
    RUN_TEST(test_ui_header);
    RUN_TEST(test_ui_keybar);
    RUN_TEST(test_ui_card);
    RUN_TEST(test_ui_chip_and_pill);
    RUN_TEST(test_ui_toggle);
    RUN_TEST(test_ui_segmented);
    RUN_TEST(test_ui_levelbar);
    RUN_TEST(test_ui_badge);
    RUN_TEST(test_ui_status);
    RUN_TEST(test_ui_help_panel);
    RUN_TEST(test_ui_faux_bold);
    RUN_TEST(test_ui_header_title_letters_do_not_touch);
    RUN_TEST(test_ui_dialog_confirm);
    RUN_TEST(test_ui_dialog_options);
    RUN_TEST(test_helpers_use_only_base_colours);
    RUN_TEST(test_ui_window_is_the_layered_window_written_once);
    RUN_TEST(test_ui_row_bg_is_the_layered_row_written_once);
    RUN_TEST(test_opaque_helpers_are_the_layered_look_written_once);
    RUN_TEST(test_disks_and_browser_helpers_are_the_layered_look_written_once);
    RUN_TEST(test_ui_row_and_its_value);
    RUN_TEST(test_ui_status_line_and_frame);
    return UNITY_END();
}
