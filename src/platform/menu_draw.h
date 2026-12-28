// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/menu_draw.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The F3 menu's look: the Midnight theme on every screen.
// ============================================================================

// The F3 menu's look: the Midnight redesign (docs/gui-redesign/STYLE_GUIDE.md) on every
// screen. Some parts are ports of the supervisor of TTGO-VGA32-COCO (same author): the WiFi
// glyphs (sv_wifi.cpp), the About screen's logo (supervisor.cpp) and the Key Mapper's keyboard
// layout (sv_keymap.cpp), now drawn in the theme's colours. Each function takes the canvas,
// any class with MenuCanvas's methods (menu_canvas.h), where the source used its global one.
//
// No Arduino or ESP headers: the host tests build it.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "platform/menu_canvas.h"
#include "platform/menu_icons.h"

namespace menudraw {

constexpr int DISPLAY_WIDTH = 640, DISPLAY_HEIGHT = 240;

constexpr int SVP_MSG_COLS = 40;      // a popup's message, before ui_wrap cuts it into lines

// The row icons (STYLE_GUIDE 6.3), as an index into kRowIcons: the call sites name the enum,
// the table gives the generated icon (menu_icons.h). The source's names, and ours after them.
enum RowIcon : uint8_t {
    ROW_ICON_MACHINE, ROW_ICON_KEYBOARD, ROW_ICON_JOYSTICK, ROW_ICON_WIFI, ROW_ICON_CHIP, ROW_ICON_PAGE,
    ROW_ICON_SD, ROW_ICON_CHECK, ROW_ICON_CROSS, ROW_ICON_FOLDER, ROW_ICON_HARDDISK, ROW_ICON_LANGUAGE,
    ROW_ICON_KEYCAP, ROW_ICON_STOP,
    ROW_ICON_SPEEDO,            // ours, not the source's: Perf overlay (Task 47)
    ROW_ICON_CART,              // the Cartridge screen (Task 55)
    ROW_ICON_FLOPPY,            // the Disks rows (Phase 3): a floppy drive with a disk in
    ROW_ICON_FLOPPY_EMPTY,      // and without
    ROW_ICON_HARDDISK_EMPTY,    // a hard disk with no image
    ROW_ICON_COUNT
};

inline constexpr const MenuIcon* kRowIcons[ROW_ICON_COUNT] = {
    &RICON_MONITOR, &RICON_KEYBOARD, &RICON_JOYSTICK, &RICON_WIFI,  &RICON_CHIP,     &RICON_PAGE,
    &RICON_SD,      &RICON_CHECK,    &RICON_CROSS,    &RICON_FOLDER, &RICON_HARDDISK, &RICON_LANGUAGE,
    &RICON_KEYCAP,  &RICON_STOP,     &RICON_SPEEDO,   &RICON_CART,   &RICON_FLOPPY,   &RICON_FLOPPY_EMPTY,
    &RICON_HARDDISK_EMPTY,
};

// The icon of a RowIcon, null for none (out of range).
inline const MenuIcon* row_icon(int icon) { return icon >= 0 && icon < ROW_ICON_COUNT ? kRowIcons[icon] : nullptr; }

// sv_wifi.cpp: the WiFi screen's glyphs --------------------------------------------
// (Its geometry is with the Midnight list screens, below.)

// 32x12 signal-strength bars: one to four filled, by RSSI.
template<class C>
void draw_signal(C& tft, int x, int y, int rssi, uint16_t fg)
{
    int bars = (rssi > -55) ? 4 : (rssi > -67) ? 3 : (rssi > -78) ? 2 : 1;
    for (int b = 0; b < 4; b++) {
        int h = 3 + b * 3;
        if (b < bars) tft.fillRect(x + 4 + b * 6, y + 12 - h, 4, h, fg);
        else tft.fillRect(x + 4 + b * 6, y + 11, 4, 1, fg);
    }
}

// A 12x12 padlock: shackle, body, keyhole in the row's colour. For a secured network
// (the source writes "secured" / "open" there).
template<class C>
void draw_lock(C& tft, int x, int y, uint16_t fg, uint16_t bg)
{
    tft.drawRect(x + 3, y, 6, 7, fg);
    tft.drawRect(x + 4, y + 1, 4, 5, fg);
    tft.fillRect(x + 1, y + 5, 10, 7, fg);
    tft.fillRect(x + 5, y + 7, 2, 3, bg);
}

// supervisor.cpp: the About screen's logo (ui_logo paints it) ------------------------------

// COCOBYTE LOGO: 91x12 pixels, horizontal bitmap (LSB first, 12 bytes a row).
constexpr unsigned char bitmap_cocobyte[] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xf0, 0x01, 0x1b, 0xf0, 0x01, 0x1b, 0xfe, 0xf9, 0x7c, 0xff, 0xfd, 0x03,
    0xf8, 0x83, 0x3b, 0xf8, 0x83, 0x3b, 0xfe, 0xfb, 0x7c, 0xff, 0xfd, 0x03,
    0xfc, 0xc7, 0x7b, 0xfc, 0xc7, 0x7b, 0xfe, 0xfb, 0x7c, 0xff, 0xfd, 0x03,
    0xfe, 0xef, 0xfb, 0xfe, 0xef, 0xfb, 0xf0, 0xfb, 0x7f, 0xff, 0x7d, 0x00,
    0xfe, 0xe1, 0xfb, 0xfe, 0xe1, 0xfb, 0xfe, 0xfb, 0x7f, 0x7c, 0xfc, 0x03,
    0x7e, 0xe0, 0xfb, 0x7e, 0xe0, 0xfb, 0xfe, 0xf1, 0x3f, 0x7c, 0xfc, 0x03,
    0xfe, 0xe1, 0xfb, 0xfe, 0xe1, 0xfb, 0xfe, 0xe3, 0x1f, 0x7c, 0xfc, 0x03,
    0xfe, 0xef, 0xfb, 0xfe, 0xef, 0xfb, 0xe0, 0xc3, 0x0f, 0x7c, 0x7c, 0x00,
    0xfc, 0xc7, 0x7b, 0xfc, 0xc7, 0x7b, 0xfe, 0xc3, 0x0f, 0x7c, 0xfc, 0x07,
    0xf8, 0x83, 0x3b, 0xf8, 0x83, 0x3b, 0xfe, 0xc3, 0x0f, 0x7c, 0xfc, 0x07,
    0xf0, 0x01, 0x1b, 0xf0, 0x01, 0x1b, 0xfe, 0xc1, 0x0f, 0x7c, 0xfc, 0x07,
};
constexpr int LOGO_W = 91;
constexpr int LOGO_H = 12;
constexpr int LOGO_ROW_BYTES = 12;  // ceil(91/8)

// ============================================================================================
// The Midnight redesign (docs/gui-redesign/STYLE_GUIDE.md, REDESIGN_PLAN.md Phase 1).
// Colours, the theme and the ui_* helpers: the main menu and the dialogs (Phase 2), the list
// screens (Phase 3), Disks and the file browser (Phase 4), About, the Key Mapper and Debug
// (Phase 5).
// Coordinates are physical buffer pixels in the 640x240 frame of STYLE_GUIDE section 2. Every helper returns (or, for ui_dialog, has a companion that
// returns) its footprint: the rectangle it may paint, so a caller can repaint just it.
// ============================================================================================

// STYLE_GUIDE 3.1: the base palette, every colour exact in RGB222. The RGB565 values are
// the table's; each is checked to be the 565 form of its RGB and to land on its RRGGBB.
constexpr uint16_t mc565(int r, int g, int b) { return uint16_t(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)); }
constexpr uint8_t mc222(int r, int g, int b) { return uint8_t(((r >> 6) << 4) | ((g >> 6) << 2) | (b >> 6)); }

#define MENU_MC_COLOUR(name, r, g, b, hex)                                                                     \
    constexpr uint16_t MC_##name = hex;                                                                        \
    static_assert(hex == mc565(r, g, b) && rgb565to222(hex) == mc222(r, g, b), "MC_" #name " is not exact")
MENU_MC_COLOUR(K, 0, 0, 0, 0x0000);
MENU_MC_COLOUR(D, 85, 85, 85, 0x52AA);
MENU_MC_COLOUR(G, 170, 170, 170, 0xAD55);
MENU_MC_COLOUR(W, 255, 255, 255, 0xFFFF);
MENU_MC_COLOUR(NAVY, 0, 0, 85, 0x000A);
MENU_MC_COLOUR(BLUE, 0, 0, 170, 0x0015);
MENU_MC_COLOUR(INK, 0, 85, 170, 0x02B5);
MENU_MC_COLOUR(BBLUE, 0, 85, 255, 0x02BF);
MENU_MC_COLOUR(SKY, 0, 170, 255, 0x055F);
MENU_MC_COLOUR(CYAN, 85, 255, 255, 0x57FF);
MENU_MC_COLOUR(DTEAL, 0, 85, 85, 0x02AA);
MENU_MC_COLOUR(TEAL, 0, 170, 170, 0x0555);
MENU_MC_COLOUR(SLATE, 85, 85, 170, 0x52B5);
MENU_MC_COLOUR(LSLATE, 170, 170, 255, 0xAD5F);
MENU_MC_COLOUR(RED, 255, 85, 85, 0xFAAA);
MENU_MC_COLOUR(MRED, 255, 0, 0, 0xF800);
MENU_MC_COLOUR(DRED, 170, 0, 0, 0xA800);
MENU_MC_COLOUR(DBROWN, 85, 0, 0, 0x5000);
MENU_MC_COLOUR(BROWN, 170, 85, 0, 0xAAA0);
MENU_MC_COLOUR(ORANGE, 255, 170, 0, 0xFD40);
MENU_MC_COLOUR(GOLD, 255, 255, 0, 0xFFE0);
MENU_MC_COLOUR(YELLOW, 255, 255, 85, 0xFFEA);
MENU_MC_COLOUR(CREAM, 255, 255, 170, 0xFFF5);
MENU_MC_COLOUR(DGREEN, 0, 85, 0, 0x02A0);
MENU_MC_COLOUR(MGREEN, 0, 170, 0, 0x0540);
MENU_MC_COLOUR(GREEN, 85, 255, 85, 0x57EA);
MENU_MC_COLOUR(LIME, 170, 255, 85, 0xAFEA);
MENU_MC_COLOUR(PURPLE, 170, 85, 255, 0xAABF);
#undef MENU_MC_COLOUR
static_assert(MC_NAVY == MenuCanvas::kIconShadow565, "the icons' shadow is NAVY");

// STYLE_GUIDE 3.2, fixed meanings: the same in every theme.
// No activity LED is drawn, so MC_LED_ACTIVE and MC_LED_MOUNTED are the same light green now
// (owner, Task 64b); both names stay.
constexpr uint16_t MC_LED_ACTIVE = MC_GREEN;
constexpr uint16_t MC_LED_MOUNTED = MC_GREEN;
constexpr uint16_t MC_LED_EMPTY = MC_D;
constexpr uint16_t MC_BADGE_FLOPPY = MC_GREEN;      // D0 / D1, with MC_BADGE_TEXT
constexpr uint16_t MC_BADGE_HD = MC_ORANGE;         // HD0 / HD1, with MC_BADGE_TEXT
constexpr uint16_t MC_BADGE_TEXT = MC_K;
constexpr uint16_t MC_DESTRUCTIVE = MC_MRED;        // destructive button
constexpr uint16_t MC_DESTRUCTIVE_HI = MC_RED;      // its highlight line
constexpr uint16_t MC_FOLDER = MC_YELLOW;           // folder names
constexpr uint16_t MC_ERROR = MC_RED;               // errors in the status line

// STYLE_GUIDE 3.2: the theme tokens, RGB565.
struct MenuTheme {
    uint16_t win, head, line, card, card_hi, card_lo, sel, sel_ring, label_sel, text, dim, faint, accent, warn,
        chip_bg, chip_fg, foot, panel, icon_shadow;
};
static_assert(sizeof(MenuTheme) == 19 * sizeof(uint16_t), "19 tokens");

inline constexpr MenuTheme kMidnight = {
    MC_NAVY,   // win
    MC_K,      // head
    MC_SKY,    // line
    MC_SLATE,  // card
    MC_LSLATE, // card_hi
    MC_NAVY,   // card_lo
    MC_BBLUE,  // sel
    MC_CYAN,   // sel_ring
    MC_W,      // label_sel
    MC_W,      // text
    MC_G,      // dim
    MC_LSLATE, // faint
    MC_CYAN,   // accent
    MC_ORANGE, // warn
    MC_DTEAL,  // chip_bg
    MC_CYAN,   // chip_fg
    MC_K,      // foot
    MC_BLUE,   // panel
    MC_NAVY,   // icon_shadow
};

// Midnight is the only theme (REDESIGN_PLAN: no setting, no saved key).
inline const MenuTheme& theme() { return kMidnight; }

// STYLE_GUIDE 2: the window and its parts.
constexpr int UI_WX = 22, UI_WY = 4, UI_WW = 596, UI_WH = 232;
constexpr int UI_BODY_X = UI_WX + 8, UI_BODY_Y = UI_WY + 26, UI_BODY_W = UI_WW - 16;
constexpr int UI_FOOT_SEP_Y = UI_WY + UI_WH - 22;           // 214, the separator over the key bar
constexpr int UI_FOOT_SEP_Y_MAIN = UI_WY + UI_WH - 36;      // 200 on the main menu (status bar)
constexpr int UI_KEYBAR_Y = UI_WY + UI_WH - 16;             // 220
constexpr int UI_ROW_PITCH = 17, UI_ROW_H = 15;             // list rows, STYLE_GUIDE 5.3
constexpr int UI_DLG_W = 340, UI_DLG_H = 112;               // dialog box, STYLE_GUIDE 5.6
constexpr int UI_DLG_OPT_PITCH = 16;                        // option rows in a popup

// A footprint: everything a helper paints is inside it.
struct UiRect {
    int x, y, w, h;
};

inline int ui_strlen(const char* s)
{
    int n = 0;
    while (s && s[n]) n++;
    return n;
}

// Text without its cell background in one of the canvas fonts (0 6x8, 1 8x8, 2 8x14), at
// most maxChars characters (-1: all). Returns the width drawn.
template<class C>
int ui_text(C& c, uint8_t font, const char* s, int x, int y, uint16_t fg, int maxChars = -1)
{
    if (!s) return 0;
    c.setTextFont(font);
    const int n = ui_strlen(s);
    if (maxChars < 0 || n <= maxChars) return int(c.drawText(s, x, y, fg));
    char buf[96];
    const int k = maxChars < int(sizeof buf) - 1 ? maxChars : int(sizeof buf) - 1;
    for (int i = 0; i < k; i++) buf[i] = s[i];
    buf[k] = 0;
    return int(c.drawText(buf, x, y, fg));
}

// Faux bold: the text drawn twice, at x and x + 1 (STYLE_GUIDE 4), at most maxChars
// characters (-1: all). pitch is the distance between letters: 0 (or the font's width) draws
// each string whole, with the font's own spacing; larger draws every character on its own at
// x + i * pitch, so the thickened strokes of neighbours do not touch. Footprint: the text one
// pixel wider.
template<class C>
UiRect ui_faux_bold(C& c, const char* s, int x, int y, uint16_t fg, uint8_t font = 2, int maxChars = -1, int pitch = 0)
{
    c.setTextFont(font);
    const int fw = font == 0 ? 6 : 8;
    if (pitch <= fw || !s) {
        ui_text(c, font, s, x, y, fg, maxChars);
        const int w = ui_text(c, font, s, x + 1, y, fg, maxChars);
        return {x, y, w + 1, int(c.fontHeight())};
    }
    int n = ui_strlen(s);
    if (maxChars >= 0 && n > maxChars) n = maxChars;
    char one[2] = {0, 0};
    for (int i = 0; i < n; i++) {
        one[0] = s[i];
        ui_text(c, font, one, x + i * pitch, y, fg);
        ui_text(c, font, one, x + i * pitch + 1, y, fg);
    }
    return {x, y, n > 0 ? (n - 1) * pitch + fw + 1 : 0, int(c.fontHeight())};
}

// --- each pixel written once (Task 63) -----------------------------------------------------
// Every byte written to the menu buffer while it shows can stall the VGA interrupt's copy of
// a line from PSRAM (docs/perf.md), so the Midnight helpers paint a part's layers row by row
// as spans, each pixel once, and leave holes for what the caller paints whole after them
// (text cells, icons, controls). The look is the layers drawn in turn, as before.

// Columns l..r (inclusive) of one row in one colour; l > r: none.
struct UiSpan {
    int l, r;
    uint16_t col;
};

// Row y of a round rect (x, y0, w, h, r) as a span: none outside it.
inline UiSpan ui_round_span(int x, int y0, int w, int h, int r, int y, uint16_t col)
{
    const int j = y - y0;
    if (j < 0 || j >= h) return {1, 0, col};
    const int k = MenuCanvas::roundInset(r, j, h);
    return {x + k, x + w - 1 - k, col};
}

// Row y of drawRoundRect's outline: one span (top and bottom rows) or two. Returns how many.
inline int ui_outline_spans(UiSpan* out, int x, int y0, int w, int h, int r, int y, uint16_t col)
{
    const int j = y - y0;
    if (j < 0 || j >= h) return 0;
    const int k = MenuCanvas::roundInset(r, j, h);
    if (j == 0 || j == h - 1) {
        out[0] = {x + k, x + w - 1 - k, col};
        return 1;
    }
    const int span = MenuCanvas::roundOutlineSpan(r, j, h);
    out[0] = {x + k, x + k + span - 1, col};
    out[1] = {x + w - k - span, x + w - k - 1, col};
    return 2;
}

// Row y of n layers in one pass: each pixel takes the colour of the last span that holds it
// and is written once; a pixel in one of the holes is not written (the caller paints the holes
// whole afterwards). Runs of one colour are one fill.
template<class C>
void ui_spans(C& c, int y, const UiSpan* s, int n, const UiRect* holes = nullptr, int nholes = 0)
{
    int lo = 1 << 30, hi = -(1 << 30);
    for (int i = 0; i < n; i++)
        if (s[i].l <= s[i].r) {
            lo = s[i].l < lo ? s[i].l : lo;
            hi = s[i].r > hi ? s[i].r : hi;
        }
    int x = lo, runX = 0;
    uint16_t runCol = 0;
    bool run = false;
    while (x <= hi) {
        int nx = hi + 1, top = -1;
        bool hole = false;
        for (int i = 0; i < n; i++) {
            const UiSpan& p = s[i];
            if (p.l > p.r) continue;
            if (p.l <= x && x <= p.r) top = i;
            if (p.l > x && p.l < nx) nx = p.l;
            if (p.r + 1 > x && p.r + 1 < nx) nx = p.r + 1;
        }
        for (int k = 0; k < nholes; k++) {
            const UiRect& h = holes[k];
            if (h.w <= 0 || y < h.y || y >= h.y + h.h) continue;
            const int hl = h.x, hr = h.x + h.w - 1;
            if (hl <= x && x <= hr) hole = true;
            if (hl > x && hl < nx) nx = hl;
            if (hr + 1 > x && hr + 1 < nx) nx = hr + 1;
        }
        const bool paint = top >= 0 && !hole;
        if (run && (!paint || s[top].col != runCol)) {
            c.fillRect(runX, y, x - runX, 1, runCol);
            run = false;
        }
        if (paint && !run) {
            run = true;
            runX = x;
            runCol = s[top].col;
        }
        x = nx;
    }
    if (run) c.fillRect(runX, y, x - runX, 1, runCol);
}

// A round rect painted with its corners in bg: the whole rect (x, y, w, h) written once, but
// for the holes.
template<class C>
void ui_round_on(C& c, int x, int y, int w, int h, int r, uint16_t col, uint16_t bg, const UiRect* holes = nullptr,
                 int nholes = 0)
{
    for (int yy = y; yy < y + h; yy++) {
        const UiSpan s[2] = {{x, x + w - 1, bg}, ui_round_span(x, y, w, h, r, yy, col)};
        ui_spans(c, yy, s, 2, holes, nholes);
    }
}

// ui_text with the cells: fg on bg, every pixel of the cells written once.
template<class C>
int ui_text_on(C& c, uint8_t font, const char* s, int x, int y, uint16_t fg, uint16_t bg, int maxChars = -1)
{
    if (!s) return 0;
    c.setTextFont(font);
    const int n = ui_strlen(s);
    if (maxChars < 0 || n <= maxChars) return int(c.drawTextOn(s, x, y, fg, bg));
    char buf[96];
    const int k = maxChars < int(sizeof buf) - 1 ? maxChars : int(sizeof buf) - 1;
    for (int i = 0; i < k; i++) buf[i] = s[i];
    buf[k] = 0;
    return int(c.drawTextOn(buf, x, y, fg, bg));
}

// The cells ui_text would paint: font 0 is 6x8, 1 8x8, 2 8x14.
inline UiRect ui_text_rect(uint8_t font, const char* s, int x, int y, int maxChars = -1)
{
    int n = ui_strlen(s);
    if (maxChars >= 0 && n > maxChars) n = maxChars < 95 ? maxChars : 95;     // ui_text's cut
    const int fw = font == 0 ? 6 : 8, fh = font == 2 ? 14 : 8;
    return {x, y, n * fw, fh};
}

// The background of a list row or a popup's option row: fp holds a 15-high face at (+1, +1)
// and the focus ring around it. As fp cleared to win, then a card_lo r1 zebra band (zebra) or,
// selected, a sel_ring r2 ring on fp and a sel r2 face; well: a card_lo r1 well for the row
// icon at (+5, +2), 36x13. Each pixel written once, but for the holes.
template<class C>
UiRect ui_band_bg(C& c, UiRect fp, bool zebra, bool selected, const UiRect* holes = nullptr, int nholes = 0,
                  bool well = false)
{
    const MenuTheme& t = theme();
    const int x = fp.x + 1, y = fp.y + 1, w = fp.w - 2;
    for (int yy = fp.y; yy < fp.y + fp.h; yy++) {
        UiSpan s[5];
        int n = 0;
        s[n++] = {fp.x, fp.x + fp.w - 1, t.win};
        if (selected) {
            n += ui_outline_spans(s + n, fp.x, fp.y, fp.w, fp.h, 2, yy, t.sel_ring);
            s[n++] = ui_round_span(x, y, w, 15, 2, yy, t.sel);
        } else if (zebra) {
            s[n++] = ui_round_span(x, y, w, 15, 1, yy, t.card_lo);
        }
        if (well) s[n++] = ui_round_span(x + 4, y + 1, 36, 13, 1, yy, t.card_lo);
        ui_spans(c, yy, s, n, holes, nholes);
    }
    return fp;
}

// The window (STYLE_GUIDE 2): black around it when clear (the whole screen is the footprint
// then), its K shadow at (+2,+2), the line rim and the win fill, all r3: the pixels of those
// round rects drawn in that order (after a clear, the shadow is black already), each written
// once. sepY >= 0: that row of the fill is card, the rows under it below (the footers). The
// holes are left for the caller, who paints each of them whole.
template<class C>
UiRect ui_window(C& c, bool clear = true, const UiRect* holes = nullptr, int nholes = 0, int sepY = -1,
                 uint16_t below = theme().win)
{
    const MenuTheme& t = theme();
    const int y0 = clear ? 0 : UI_WY, y1 = clear ? DISPLAY_HEIGHT : UI_WY + UI_WH + 2;
    for (int y = y0; y < y1; y++) {
        UiSpan s[3];
        int n = 0;
        if (clear) s[n++] = {0, DISPLAY_WIDTH - 1, MC_K};
        else s[n++] = ui_round_span(UI_WX + 2, UI_WY + 2, UI_WW, UI_WH, 3, y, MC_K);
        s[n++] = ui_round_span(UI_WX, UI_WY, UI_WW, UI_WH, 3, y, t.line);
        const uint16_t fill = y == sepY ? t.card : sepY >= 0 && y > sepY ? below : t.win;
        s[n++] = ui_round_span(UI_WX + 1, UI_WY + 1, UI_WW - 2, UI_WH - 2, 3, y, fill);
        ui_spans(c, y, s, n, holes, nholes);
    }
    if (clear) return {0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT};
    return {UI_WX, UI_WY, UI_WW + 2, UI_WH + 2};
}

// A chip (STYLE_GUIDE 2.1): 8x8 chip_fg text on a chip_bg r1 box 11 high, padding 5.
inline int ui_chip_width(const char* s) { return ui_strlen(s) * 8 + 10; }

// bg >= 0: the whole box written once, its corners bg.
template<class C>
UiRect ui_chip(C& c, int x, int y, const char* s, int bg = -1)
{
    const MenuTheme& t = theme();
    const int w = ui_chip_width(s);
    if (bg < 0) {
        c.fillRoundRect(x, y, w, 11, 1, t.chip_bg);
        ui_text(c, 1, s, x + 5, y + 2, t.chip_fg);
    } else {
        const UiRect cell = ui_text_rect(1, s, x + 5, y + 2);
        ui_round_on(c, x, y, w, 11, 1, t.chip_bg, uint16_t(bg), &cell, 1);
        ui_text_on(c, 1, s, x + 5, y + 2, t.chip_fg, t.chip_bg);
    }
    return {x, y, w, 11};
}

// The header's WiFi glyph alone (a change of state): its 32x12 slot, the glyph (dim when not
// wifi) on head, each pixel written once. Returns the slot.
static_assert(2 * RICON_WIFI.w == 32 && RICON_WIFI.h == 12, "the WiFi glyph fills its slot");
inline UiRect ui_header_wifi_rect() { return {UI_WX + UI_WW - 42, UI_WY + 5, 32, 12}; }
template<class C>
UiRect ui_header_wifi(C& c, bool wifi)
{
    const MenuTheme& t = theme();
    const UiRect r = ui_header_wifi_rect();
    c.drawIconOn(&RICON_WIFI, r.x, r.y, t.head, t.head, !wifi);
    return r;
}

// The x where the header's chips start: what the title may not reach.
inline int ui_header_chips_x(const char* const* chips, int nchips)
{
    int total = 0;
    for (int i = 0; i < nchips && chips; i++) total += ui_chip_width(chips[i]) + 4;
    return nchips > 0 && chips ? UI_WX + UI_WW - 84 - total : UI_WX + UI_WW - 76;
}
// The letter pitch of header and dialog titles: 8 glyph + 1 bold + 1 gap.
constexpr int UI_TITLE_PITCH = 10;
// The most characters of the title (8x14 faux bold at UI_WX+50) before the chips, or before
// the SD glyph when there are none, with 6 px to spare.
inline int ui_header_title_cols(const char* const* chips, int nchips)
{
    const int room = ui_header_chips_x(chips, nchips) - 6 - (UI_WX + 50) - 1;
    return room >= 9 ? (room - 9) / UI_TITLE_PITCH + 1 : 0;
}

// The header (STYLE_GUIDE 2.1): the head band with its line accent, the CoCo wordmark, the
// title (cut to ui_header_title_cols), nchips status chips right-aligned 84 px before the
// window's edge, the SD glyph (when sd) and the WiFi glyph (dim when not wifi). chips may be
// null when nchips is 0.
// What ui_header paints, all of it: the two holes a window leaves for it.
constexpr int UI_HEADER_HOLES = 2;
inline void ui_header_holes(UiRect* out)
{
    out[0] = {UI_WX + 4, UI_WY + 1, UI_WW - 8, 2};      // the r3 corner's rows
    out[1] = {UI_WX + 1, UI_WY + 3, UI_WW - 2, 18};     // the band and its line
}

// The head band and its line accent but for the holes, the CoCo wordmark and the title (at most
// cols characters): what every header has.
template<class C>
void ui_header_base(C& c, const char* title, int cols, const UiRect* holes, int nh)
{
    const MenuTheme& t = theme();
    for (int y = UI_WY + 1; y <= UI_WY + 20; y++) {
        UiSpan s = {UI_WX + 1, UI_WX + UI_WW - 2, y == UI_WY + 20 ? t.line : t.head};
        if (y < UI_WY + 3) s = {UI_WX + 4, UI_WX + UI_WW - 5, t.head};
        ui_spans(c, y, &s, 1, holes, nh);
    }
    static const uint16_t kWord[4] = {MC_MRED, MC_GOLD, MC_GREEN, MC_SKY};
    static const char* const kLetters[4] = {"C", "o", "C", "o"};
    for (int k = 0; k < 4; k++) ui_faux_bold(c, kLetters[k], UI_WX + 6 + k * 9, UI_WY + 4, kWord[k], 2);
    if (title) ui_faux_bold(c, title, UI_WX + 50, UI_WY + 4, t.text, 2, cols, UI_TITLE_PITCH);
}

template<class C>
UiRect ui_header(C& c, const char* title, const char* const* chips, int nchips, bool sd, bool wifi)
{
    const MenuTheme& t = theme();
    // The head band with holes for the chips and the glyphs, which then paint their boxes whole.
    constexpr int kMaxChips = 4;
    if (!chips) nchips = 0;
    if (nchips > kMaxChips) nchips = kMaxChips;
    UiRect holes[kMaxChips + 2];
    int nh = 0;
    const int chipsX = ui_header_chips_x(chips, nchips);
    for (int i = 0, x = chipsX; i < nchips; i++) {
        holes[nh++] = {x, UI_WY + 6, ui_chip_width(chips[i]), 11};
        x += ui_chip_width(chips[i]) + 4;
    }
    const UiRect sdBox = {UI_WX + UI_WW - 76, UI_WY + 5, 2 * RICON_SD.w, RICON_SD.h};
    if (sd) holes[nh++] = sdBox;
    holes[nh++] = ui_header_wifi_rect();
    ui_header_base(c, title, ui_header_title_cols(chips, nchips), holes, nh);
    for (int i = 0; i < nchips; i++) ui_chip(c, holes[i].x, UI_WY + 6, chips[i], t.head);
    if (sd) c.drawIconOn(&RICON_SD, sdBox.x, sdBox.y, t.head, t.head);
    ui_header_wifi(c, wifi);
    return {UI_WX + 1, UI_WY + 1, UI_WW - 2, 20};
}

// One key of the key bar: a cap and the action word after it.
struct UiKey {
    const char* cap;        // CP437: 0x18 0x19 up down, 0x1A 0x1B right left
    const char* action;
};

// A keycap (STYLE_GUIDE 5.5): G face r1 10 high with a W top highlight, D side 1 px lower,
// 8x8 K label. Footprint (x, y, the returned width, 12).
// bg >= 0: the whole box written once, what the cap does not cover bg.
template<class C>
int ui_keycap(C& c, int x, int y, const char* label, int bg = -1)
{
    const int w = ui_strlen(label) * 8 + 8;
    if (bg < 0) {
        c.fillRoundRect(x, y + 1, w, 11, 1, MC_D);
        c.fillRoundRect(x, y, w, 10, 1, MC_G);
        c.fillRect(x + 2, y, w - 4, 1, MC_W);
        ui_text(c, 1, label, x + 4, y + 1, MC_K);
        return w;
    }
    const UiRect cell = ui_text_rect(1, label, x + 4, y + 1);
    for (int yy = y; yy < y + 12; yy++) {
        const UiSpan s[4] = {{x, x + w - 1, uint16_t(bg)}, ui_round_span(x, y + 1, w, 11, 1, yy, MC_D),
                             ui_round_span(x, y, w, 10, 1, yy, MC_G),
                             yy == y ? UiSpan{x + 2, x + w - 3, MC_W} : UiSpan{1, 0, 0}};
        ui_spans(c, yy, s, 4, &cell, 1);
    }
    ui_text_on(c, 1, label, x + 4, y + 1, MC_K, MC_G);
    return w;
}

inline int ui_keybar_width(const UiKey* keys, int n)
{
    int total = 0;
    for (int i = 0; i < n; i++) total += ui_strlen(keys[i].cap) * 8 + 8 + 4 + ui_strlen(keys[i].action) * 8 + 14;
    return n > 0 ? total - 14 : 0;
}

// The key bar (STYLE_GUIDE 5.5): the band (UI_WX+4 .. the window's inner edge less 4, y ..
// y+11) cleared to bg, then the keys centred in the window, 14 px between pairs.
// Each pixel is written once: the band has holes for the caps and the words.
inline UiRect ui_keybar_rect(int y = UI_KEYBAR_Y) { return {UI_WX + 4, y, UI_WW - 8, 12}; }
template<class C>
UiRect ui_keybar(C& c, const UiKey* keys, int n, int y = UI_KEYBAR_Y, uint16_t bg = theme().win)
{
    const MenuTheme& t = theme();
    constexpr int kMax = 8;
    if (n > kMax) n = kMax;
    UiRect holes[2 * kMax];
    int x = UI_WX + (UI_WW - ui_keybar_width(keys, n)) / 2;
    for (int i = 0; i < n; i++) {
        const int cw = ui_strlen(keys[i].cap) * 8 + 8;
        holes[2 * i] = {x, y, cw, 12};
        x += cw + 4;
        holes[2 * i + 1] = ui_text_rect(1, keys[i].action, x, y + 1);
        x += holes[2 * i + 1].w + 14;
    }
    const UiRect band = ui_keybar_rect(y);
    for (int yy = y; yy < y + 12; yy++) {
        const UiSpan s = {band.x, band.x + band.w - 1, bg};
        ui_spans(c, yy, &s, 1, holes, 2 * n);
    }
    for (int i = 0; i < n; i++) {
        ui_keycap(c, holes[2 * i].x, y, keys[i].cap, bg);
        ui_text_on(c, 1, keys[i].action, holes[2 * i + 1].x, y + 1, t.dim, bg);
    }
    return band;
}

// A card (STYLE_GUIDE 5.2), w x h at (x, y). Normal: card_lo r2 shadow at (+1,+2), card r2
// face, card_hi line on row 0 inset 4. Selected: sel_ring r3 ring 2 px outside, sel r2
// face, no shadow. Footprint: the area of both states, (x-2, y-2, w+4, h+4); to repaint a
// change of state, clear it to the background first.
template<class C>
UiRect ui_card(C& c, int x, int y, int w, int h, bool selected)
{
    const MenuTheme& t = theme();
    if (selected) {
        c.drawRoundRect(x - 2, y - 2, w + 4, h + 4, 3, t.sel_ring);
        c.fillRoundRect(x, y, w, h, 2, t.sel);
    } else {
        c.fillRoundRect(x + 1, y + 2, w, h, 2, t.card_lo);
        c.fillRoundRect(x, y, w, h, 2, t.card);
        c.fillRect(x + 4, y, w - 8, 1, t.card_hi);
    }
    return {x - 2, y - 2, w + 4, h + 4};
}

// ui_card with its whole footprint written once, what the card does not cover bg, but for the
// holes (the caller paints them whole).
template<class C>
UiRect ui_card_on(C& c, int x, int y, int w, int h, bool selected, uint16_t bg, const UiRect* holes = nullptr,
                  int nholes = 0)
{
    const MenuTheme& t = theme();
    for (int yy = y - 2; yy < y + h + 2; yy++) {
        UiSpan s[5];
        int n = 0;
        s[n++] = {x - 2, x + w + 1, bg};
        if (selected) {
            n += ui_outline_spans(s + n, x - 2, y - 2, w + 4, h + 4, 3, yy, t.sel_ring);
            s[n++] = ui_round_span(x, y, w, h, 2, yy, t.sel);
        } else {
            s[n++] = ui_round_span(x + 1, y + 2, w, h, 2, yy, t.card_lo);
            s[n++] = ui_round_span(x, y, w, h, 2, yy, t.card);
            if (yy == y) s[n++] = {x + 4, x + w - 5, t.card_hi};
        }
        ui_spans(c, yy, s, n, holes, nholes);
    }
    return {x - 2, y - 2, w + 4, h + 4};
}

// The inline controls (STYLE_GUIDE 5.4) are placed on a list row: rx is the right edge
// (exclusive) they are aligned to, the row's x + width - 8; rowY is the row's top.

// Pill: "value ►", 8x8 chip_fg on a chip_bg r1 box 11 high, padding 5.
// The controls take bg >= 0 to paint their whole rect (ui_*_rect) once, what they do not cover
// bg (the row's face), for a row that leaves them a hole.
inline UiRect ui_pill_rect(int rx, int rowY, const char* value)
{
    const int w = (ui_strlen(value) + 2) * 8 + 10;
    return {rx - w, rowY + 2, w, 11};
}
template<class C>
UiRect ui_pill(C& c, int rx, int rowY, const char* value, int bg = -1)
{
    const MenuTheme& t = theme();
    const int n = ui_strlen(value);
    const UiRect r = ui_pill_rect(rx, rowY, value);
    const int x = r.x, y = r.y, w = r.w;
    if (bg < 0) {
        c.fillRoundRect(x, y, w, 11, 1, t.chip_bg);
        ui_text(c, 1, value, x + 5, y + 2, t.chip_fg);
        ui_text(c, 1, "\x10", x + 5 + (n + 1) * 8, y + 2, t.chip_fg);
        return r;
    }
    const UiRect cells[2] = {ui_text_rect(1, value, x + 5, y + 2), {x + 5 + (n + 1) * 8, y + 2, 8, 8}};
    ui_round_on(c, x, y, w, 11, 1, t.chip_bg, uint16_t(bg), cells, 2);
    ui_text_on(c, 1, value, x + 5, y + 2, t.chip_fg, t.chip_bg);
    ui_text_on(c, 1, "\x10", cells[1].x, y + 2, t.chip_fg, t.chip_bg);
    return r;
}

// Toggle: a 26x10 r1 track, MGREEN on or D off, and a 10x8 W r1 knob right (on) or left.
inline UiRect ui_toggle_rect(int rx, int rowY) { return {rx - 26, rowY + 3, 26, 10}; }
template<class C>
UiRect ui_toggle(C& c, int rx, int rowY, bool on, int bg = -1)
{
    const int x = rx - 26, y = rowY + 3;
    if (bg < 0) {
        c.fillRoundRect(x, y, 26, 10, 1, on ? MC_MGREEN : MC_D);
        c.fillRoundRect(x + (on ? 14 : 2), y + 1, 10, 8, 1, MC_W);
        return {x, y, 26, 10};
    }
    for (int yy = y; yy < y + 10; yy++) {
        const UiSpan s[3] = {{x, x + 25, uint16_t(bg)}, ui_round_span(x, y, 26, 10, 1, yy, on ? MC_MGREEN : MC_D),
                             ui_round_span(x + (on ? 14 : 2), y + 1, 10, 8, 1, yy, MC_W)};
        ui_spans(c, yy, s, 3);
    }
    return {x, y, 26, 10};
}

// Segmented: a K r1 tray 13 high, one segment of len*8+12 an option. The active one is
// filled YELLOW when the row has focus, else accent, with K text; the others G text.
inline UiRect ui_segmented_rect(int rx, int rowY, const char* const* opts, int n)
{
    int total = 0;
    for (int i = 0; i < n; i++) total += ui_strlen(opts[i]) * 8 + 12;
    return {rx - total - 1, rowY + 1, total + 2, 13};
}
template<class C>
UiRect ui_segmented(C& c, int rx, int rowY, const char* const* opts, int n, int cur, bool focused, int bg = -1)
{
    const MenuTheme& t = theme();
    const UiRect fp = ui_segmented_rect(rx, rowY, opts, n);
    int x = fp.x + 1;
    if (bg >= 0) {
        constexpr int kMax = 6;
        UiRect cells[kMax];
        int ax = 0, aw = 0;
        for (int i = 0, sx = x; i < n && i < kMax; i++) {
            const int w = ui_strlen(opts[i]) * 8 + 12;
            cells[i] = ui_text_rect(1, opts[i], sx + 6, rowY + 4);
            if (i == cur) {
                ax = sx;
                aw = w;
            }
            sx += w;
        }
        const uint16_t act = focused ? MC_YELLOW : t.accent;
        for (int yy = fp.y; yy < fp.y + fp.h; yy++) {
            const UiSpan s[3] = {{fp.x, fp.x + fp.w - 1, uint16_t(bg)}, ui_round_span(fp.x, fp.y, fp.w, fp.h, 1, yy, MC_K),
                                 aw ? ui_round_span(ax, rowY + 2, aw, 11, 1, yy, act) : UiSpan{1, 0, 0}};
            ui_spans(c, yy, s, 3, cells, n < kMax ? n : kMax);
        }
        for (int i = 0; i < n && i < kMax; i++)
            ui_text_on(c, 1, opts[i], cells[i].x, rowY + 4, i == cur ? MC_K : MC_G, i == cur ? act : MC_K);
        return fp;
    }
    c.fillRoundRect(fp.x, fp.y, fp.w, fp.h, 1, MC_K);
    for (int i = 0; i < n; i++) {
        const int w = ui_strlen(opts[i]) * 8 + 12;
        if (i == cur) {
            c.fillRoundRect(x, rowY + 2, w, 11, 1, focused ? MC_YELLOW : t.accent);
            ui_text(c, 1, opts[i], x + 6, rowY + 4, MC_K);
        } else {
            ui_text(c, 1, opts[i], x + 6, rowY + 4, MC_G);
        }
        x += w;
    }
    return fp;
}

// Level bar, 0..10: ten bars 8 wide at pitch 10, 3 + i/2 high, bottom-aligned, accent up to
// the level and D after; the value in 8x8 dim right-aligned 10 px left of the bars, on a
// 16x8 cell cleared to bg (the row's colour).
template<class C>
UiRect ui_levelbar(C& c, int rx, int rowY, int level, uint16_t bg)
{
    const MenuTheme& t = theme();
    level = level < 0 ? 0 : level > 10 ? 10 : level;
    for (int j = 0; j < 10; j++)
        c.fillRect(rx - 120 + j * 10, rowY + 9 - j / 2, 8, 3 + j / 2, j < level ? t.accent : MC_D);
    char num[4];
    snprintf(num, sizeof num, "%d", level);
    c.fillRect(rx - 146, rowY + 4, 16, 8, bg);
    ui_text(c, 1, num, rx - 130 - ui_strlen(num) * 8, rowY + 4, t.dim);
    return {rx - 146, rowY + 4, 124, 8};
}

// Badges (STYLE_GUIDE 5.4, 3.2): r1, 10 high, 8x8 text.
enum UiBadge : uint8_t {
    UI_BADGE_COUNT,     // a count: GREEN, K text (the Disks tile)
    UI_BADGE_ON,        // "ON": DGREEN, GREEN text
    UI_BADGE_FLOPPY,    // D0 / D1: GREEN, K text
    UI_BADGE_HD,        // HD0 / HD1: ORANGE, K text
};

inline int ui_badge_pad(UiBadge kind) { return kind == UI_BADGE_COUNT ? 6 : kind == UI_BADGE_ON ? 4 : 2; }
inline int ui_badge_width(UiBadge kind, const char* s) { return ui_strlen(s) * 8 + 2 * ui_badge_pad(kind); }

// on >= 0: the whole box written once, its corners on.
template<class C>
UiRect ui_badge(C& c, int x, int y, UiBadge kind, const char* s, int on = -1)
{
    const int w = ui_badge_width(kind, s);
    uint16_t bg = MC_BADGE_FLOPPY, fg = MC_BADGE_TEXT;
    if (kind == UI_BADGE_ON) {
        bg = MC_DGREEN;
        fg = MC_GREEN;
    } else if (kind == UI_BADGE_HD) {
        bg = MC_BADGE_HD;
    }
    if (on < 0) {
        c.fillRoundRect(x, y, w, 10, 1, bg);
        ui_text(c, 1, s, x + ui_badge_pad(kind), y + 1, fg);
    } else {
        const UiRect cell = ui_text_rect(1, s, x + ui_badge_pad(kind), y + 1);
        ui_round_on(c, x, y, w, 10, 1, bg, uint16_t(on), &cell, 1);
        ui_text_on(c, 1, s, cell.x, y + 1, fg, bg);
    }
    return {x, y, w, 10};
}

// Status: a 6x4 dot and the label in the state's colour (GREEN connected, ORANGE
// connecting, D off), then ► in dim at the right edge. The label starts 94 px from rx, or
// further left when it is longer than 10 characters. A shorter label after a longer one:
// clear the old footprint first.
enum UiStatus : uint8_t { UI_STATUS_OFF, UI_STATUS_CONNECTING, UI_STATUS_CONNECTED };

// What ui_status paints with a bg: the dot, the label's cells and the arrow's. Returns 3.
inline int ui_status_holes(UiRect* out, int rx, int rowY, const char* label)
{
    const int n = ui_strlen(label);
    int lx = rx - 94;
    if (lx + n * 8 > rx - 14) lx = rx - 14 - n * 8;
    out[0] = {lx - 10, rowY + 6, 6, 4};
    out[1] = {lx, rowY + 4, n * 8, 8};
    out[2] = {rx - 8, rowY + 4, 8, 8};
    return 3;
}
template<class C>
UiRect ui_status(C& c, int rx, int rowY, UiStatus state, const char* label, int bg = -1)
{
    const MenuTheme& t = theme();
    const uint16_t col = state == UI_STATUS_CONNECTED ? MC_GREEN : state == UI_STATUS_CONNECTING ? MC_ORANGE : MC_D;
    UiRect h[3];
    ui_status_holes(h, rx, rowY, label);
    const int lx = h[1].x;
    c.fillRect(h[0].x, h[0].y, h[0].w, h[0].h, col);
    if (bg < 0) {
        ui_text(c, 1, label, lx, rowY + 4, col);
        ui_text(c, 1, "\x10", rx - 8, rowY + 4, t.dim);
    } else {
        ui_text_on(c, 1, label, lx, rowY + 4, col, uint16_t(bg));
        ui_text_on(c, 1, "\x10", rx - 8, rowY + 4, t.dim, uint16_t(bg));
    }
    return {lx - 10, rowY + 4, rx - (lx - 10), 8};
}

// Help panel (STYLE_GUIDE 5.3): panel r2, 22 high, a faux-bold CYAN "i" in 8x14, then two
// 8x8 lines, text then dim, cut to the panel's width.
// bg >= 0: the whole rect written once, its corners bg (the lines' cells but once).
template<class C>
UiRect ui_help_panel(C& c, int x, int y, int w, const char* line1, const char* line2, int bg = -1)
{
    const MenuTheme& t = theme();
    const int cols = (w - 32) / 8;
    if (bg < 0) {
        c.fillRoundRect(x, y, w, 22, 2, t.panel);
        ui_faux_bold(c, "i", x + 8, y + 3, MC_CYAN, 2);
        ui_text(c, 1, line1, x + 24, y + 3, t.text, cols);
        ui_text(c, 1, line2, x + 24, y + 12, t.dim, cols);
        return {x, y, w, 22};
    }
    const UiRect cells[2] = {ui_text_rect(1, line1, x + 24, y + 3, cols), ui_text_rect(1, line2, x + 24, y + 12, cols)};
    ui_round_on(c, x, y, w, 22, 2, t.panel, uint16_t(bg), cells, 2);
    ui_faux_bold(c, "i", x + 8, y + 3, MC_CYAN, 2);
    ui_text_on(c, 1, line1, x + 24, y + 3, t.text, t.panel, cols);
    ui_text_on(c, 1, line2, x + 24, y + 12, t.dim, t.panel, cols);
    return {x, y, w, 22};
}

// The help panel's two lines alone (a move): each over the old one, and the old one's cells
// past the new one's end back to panel. Returns the lines' band.
template<class C>
UiRect ui_help_lines(C& c, int x, int y, int w, const char* line1, const char* line2, const char* old1, const char* old2)
{
    const MenuTheme& t = theme();
    const int cols = (w - 32) / 8;
    const char* const now[2] = {line1, line2};
    const char* const was[2] = {old1, old2};
    for (int i = 0; i < 2; i++) {
        const int ly = y + 3 + 9 * i;
        const int n = ui_text_rect(1, now[i], x + 24, ly, cols).w, o = ui_text_rect(1, was[i], x + 24, ly, cols).w;
        ui_text_on(c, 1, now[i], x + 24, ly, i == 0 ? t.text : t.dim, t.panel, cols);
        if (o > n) c.fillRect(x + 24 + n, ly, o - n, 8, t.panel);
    }
    return {x + 24, y + 3, cols * 8, 17};
}

// Modal dialog (STYLE_GUIDE 5.6). Buttons: [0] the secondary (Cancel), [1] the primary;
// either may be null. With options > 0 it is an option popup: no buttons, the box grows to
// hold that many rows at pitch 16, and ui_dialog returns where they start.
struct UiDialog {
    const char* title = nullptr;
    const char* lines[4] = {nullptr, nullptr, nullptr, nullptr};   // 8x8, up to 31 characters each
    const MenuIcon* glyph = nullptr;                      // &ICON_WARNING, &ICON_ABOUT (info), or none
    const char* buttons[2] = {nullptr, nullptr};
    int focus = 0;                                        // the button with the ring; -1 none
    bool destructive = false;                             // the primary in MRED
    int options = 0;
    const char* hint = nullptr;                           // null: the default for the kind
};

// Where the option rows start, from the box's top: under the message, and under the glyph.
inline int ui_dialog_options_offset(const UiDialog& d)
{
    int nlines = 0;
    for (const char* l : d.lines) nlines += l && l[0] ? 1 : 0;
    int off = 32 + nlines * 10 + (nlines ? 4 : 0);
    if (d.glyph && off < 44) off = 44;
    return off;
}

// The box (without its shadow, which is 3 px more right and down).
inline UiRect ui_dialog_box(const UiDialog& d)
{
    int h = UI_DLG_H;
    if (d.options > 0) {
        const int need = ui_dialog_options_offset(d) + d.options * UI_DLG_OPT_PITCH + 18;
        if (need > h) h = need;
    }
    return {(DISPLAY_WIDTH - UI_DLG_W) / 2, (DISPLAY_HEIGHT - h) / 2, UI_DLG_W, h};
}

// The footprint of ui_dialog: the box and its shadow.
inline UiRect ui_dialog_rect(const UiDialog& d)
{
    const UiRect b = ui_dialog_box(d);
    return {b.x, b.y, b.w + 3, b.h + 3};
}

// The button row alone, for a change of focus: its band cleared to win, then the buttons.
// Secondary: D r2 with a G r2 outline, 84 wide. Primary: 88 wide, MRED with a RED line when
// destructive, else sel. The focused one has a W r3 ring 2 px outside. Returns the band.
template<class C>
UiRect ui_dialog_buttons(C& c, const UiDialog& d)
{
    const MenuTheme& t = theme();
    const UiRect b = ui_dialog_box(d);
    const int by = b.y + b.h - 34;
    const UiRect band = {b.x + b.w - 200, by - 2, 192, 20};
    // The band and both buttons as layers, each pixel once; the secondary's label a hole.
    const int b0 = b.x + b.w - 196, b1 = b.x + b.w - 100;
    const UiRect cell = d.buttons[0] ? ui_text_rect(1, d.buttons[0], b0 + 42 - ui_strlen(d.buttons[0]) * 4, by + 4)
                                     : UiRect{0, 0, 0, 0};
    for (int y = band.y; y < band.y + band.h; y++) {
        UiSpan s[10];
        int n = 0;
        s[n++] = {band.x, band.x + band.w - 1, t.win};
        if (d.buttons[0]) {
            s[n++] = ui_round_span(b0, by, 84, 16, 2, y, MC_D);
            n += ui_outline_spans(s + n, b0, by, 84, 16, 2, y, MC_G);
            if (d.focus == 0) n += ui_outline_spans(s + n, b0 - 2, by - 2, 88, 20, 3, y, MC_W);
        }
        if (d.buttons[1]) {
            s[n++] = ui_round_span(b1, by, 88, 16, 2, y, d.destructive ? MC_DESTRUCTIVE : t.sel);
            if (d.destructive && y == by + 1) s[n++] = {b1 + 4, b1 + 83, MC_DESTRUCTIVE_HI};
            if (d.focus == 1) n += ui_outline_spans(s + n, b1 - 2, by - 2, 92, 20, 3, y, MC_W);
        }
        ui_spans(c, y, s, n, &cell, 1);
    }
    if (d.buttons[0]) ui_text_on(c, 1, d.buttons[0], cell.x, by + 4, MC_W, MC_D);
    if (d.buttons[1]) ui_faux_bold(c, d.buttons[1], b1 + 44 - ui_strlen(d.buttons[1]) * 4, by + 4, MC_W, 1);
    return band;
}

// The most characters of a dialog's title: 8x14 faux bold from +80 to 8 px short of the edge.
constexpr int UI_DLG_TITLE_COLS = (UI_DLG_W - 88 - 9) / UI_TITLE_PITCH + 1;
// The most characters of a message line.
constexpr int UI_DLG_MSG_COLS = 31;

// The whole dialog: K r3 shadow at (+3,+3), warn r3 rim, win fill, a 3-px warn band, the
// glyph at (+10,+12) (its shadow as icon_shadow), the title in 8x14 faux bold at (+80,+12),
// the message lines in 8x8 dim at +32/+42/+52, the buttons (or nothing, for the option
// rows the caller draws), and the 6x8 hint centred at the bottom. The footprint is
// ui_dialog_rect(d). Returns the y where the option rows start.
// Each pixel is written once but for the holes: the glyph, the message and hint cells and the
// button band, painted whole after the layers, and the caller's (holes, nholes: the option
// rows it paints whole next).
template<class C>
int ui_dialog(C& c, const UiDialog& d, const UiRect* extra = nullptr, int nextra = 0)
{
    const MenuTheme& t = theme();
    const UiRect b = ui_dialog_box(d);
    const char* hint = d.hint ? d.hint
                              : d.options > 0 ? "\x18\x19 choose  ENTER confirm  ESC cancel"
                                              : "\x1b\x1a choose  ENTER confirm  ESC cancel";
    const int hintX = b.x + b.w / 2 - ui_strlen(hint) * 3, hintY = b.y + b.h - 10, hintCols = (b.w - 8) / 6;
    constexpr int kMaxExtra = 4;
    UiRect holes[7 + kMaxExtra];
    int nh = 0;
    if (d.glyph) holes[nh++] = {b.x + 10, b.y + 12, 2 * d.glyph->w, d.glyph->h};
    for (int i = 0, ly = b.y + 32; i < 4; i++) {
        if (!d.lines[i] || !d.lines[i][0]) continue;
        holes[nh++] = ui_text_rect(1, d.lines[i], b.x + 80, ly, UI_DLG_MSG_COLS);
        ly += 10;
    }
    if (d.options <= 0) holes[nh++] = {b.x + b.w - 200, b.y + b.h - 36, 192, 20};
    holes[nh++] = ui_text_rect(0, hint, hintX, hintY, hintCols);
    for (int i = 0; i < nextra && i < kMaxExtra; i++) holes[nh++] = extra[i];
    for (int y = b.y; y < b.y + b.h + 3; y++) {
        const UiSpan s[4] = {ui_round_span(b.x + 3, b.y + 3, b.w, b.h, 3, y, MC_K), ui_round_span(b.x, b.y, b.w, b.h, 3, y, t.warn),
                             ui_round_span(b.x + 1, b.y + 1, b.w - 2, b.h - 2, 3, y, t.win),
                             y >= b.y + 1 && y <= b.y + 3 ? UiSpan{b.x + 4, b.x + b.w - 5, t.warn} : UiSpan{1, 0, 0}};
        ui_spans(c, y, s, 4, holes, nh);
    }
    if (d.glyph) c.drawIconOn(d.glyph, b.x + 10, b.y + 12, t.icon_shadow, t.win);
    if (d.title) ui_faux_bold(c, d.title, b.x + 80, b.y + 12, t.text, 2, UI_DLG_TITLE_COLS, UI_TITLE_PITCH);
    int ly = b.y + 32;
    for (const char* l : d.lines) {
        if (!l || !l[0]) continue;
        ui_text_on(c, 1, l, b.x + 80, ly, t.dim, t.win, UI_DLG_MSG_COLS);
        ly += 10;
    }
    if (d.options <= 0) ui_dialog_buttons(c, d);
    ui_text_on(c, 0, hint, hintX, hintY, MC_G, t.win, hintCols);
    return b.y + ui_dialog_options_offset(d);
}

// Message lines for a dialog: each of the nmsgs messages (null or "" skipped) from a new
// line, broken at spaces into lines of at most cols characters (a longer word is cut).
// Returns the lines written, at most maxLines; out holds maxLines lines of cols + 1.
inline int ui_wrap(const char* const* msgs, int nmsgs, char (*out)[UI_DLG_MSG_COLS + 1], int maxLines,
                   int cols = UI_DLG_MSG_COLS)
{
    if (cols > UI_DLG_MSG_COLS) cols = UI_DLG_MSG_COLS;
    int n = 0;
    for (int m = 0; m < nmsgs && n < maxLines; m++) {
        const char* p = msgs[m];
        if (!p) continue;
        while (*p == ' ') p++;
        while (*p && n < maxLines) {
            int len = ui_strlen(p);
            int take = len;
            if (len > cols) {
                take = cols;
                while (take > 0 && p[take] != ' ') take--;     // the last space that fits
                if (take == 0) take = cols;
            }
            int k = take;
            while (k > 0 && p[k - 1] == ' ') k--;
            for (int i = 0; i < k; i++) out[n][i] = p[i];
            out[n][k] = 0;
            n++;
            p += take;
            while (*p == ' ') p++;
        }
    }
    return n;
}

// An option row of a popup (STYLE_GUIDE 5.6 with 5.3's rows): row i at pitch 16 under the
// message, 8 px in from the box's sides, 15 high. Selected: sel r2 with a sel_ring r2 ring
// 1 px outside. The label in 8x14 (text, or label_sel), the value in 8x8 right-aligned (dim,
// or label_sel). The footprint, ring included, is cleared to win first. Footprints of
// neighbours share their gap row: paint the selected row last.
inline UiRect ui_dialog_option_rect(const UiDialog& d, int i)
{
    const UiRect b = ui_dialog_box(d);
    return {b.x + 7, b.y + ui_dialog_options_offset(d) + i * UI_DLG_OPT_PITCH - 1, b.w - 14, UI_DLG_OPT_PITCH + 1};
}

template<class C>
UiRect ui_dialog_option(C& c, const UiDialog& d, int i, const char* label, const char* value, bool selected)
{
    const MenuTheme& t = theme();
    const UiRect fp = ui_dialog_option_rect(d, i);
    const int x = fp.x + 1, y = fp.y + 1, w = fp.w - 2;
    const uint16_t bg = selected ? t.sel : t.win;
    // The row's layers once, with holes for the two text cells.
    UiRect cells[2];
    int nc = 0;
    if (value && value[0]) {
        const UiRect v = ui_text_rect(1, value, 0, y + 4);
        cells[nc++] = {x + w - 8 - v.w, y + 4, v.w, 8};
    }
    cells[nc++] = ui_text_rect(2, label ? label : "", x + 8, y + 1);
    ui_band_bg(c, fp, false, selected, cells, nc);
    c.setTextDatum(TL_DATUM);
    if (value && value[0]) {
        c.setTextFont(1);
        c.setTextColor(selected ? t.label_sel : t.dim, bg);
        c.setTextDatum(TR_DATUM);
        c.drawString(value, x + w - 8, y + 4);
        c.setTextDatum(TL_DATUM);
    }
    c.setTextFont(2);
    c.setTextColor(selected ? t.label_sel : t.text, bg);
    c.drawString(label ? label : "", x + 8, y + 1);
    return fp;
}

// The entry field of a text popup (STYLE_GUIDE 5.6): where the first option row would be, 4
// px in from the box's sides, a card_lo r1 box 16 high with a sel_ring r1 outline. shown is the text with its cursor as the
// last character: the text in 8x14 text, the cursor drawn again over it in accent. Returns
// the field.
constexpr int UI_FIELD_TEXT_W = UI_DLG_W - 20;      // the text's room: the field less 6 px a side

inline UiRect ui_dialog_field_rect(const UiDialog& d)
{
    const UiRect b = ui_dialog_box(d);
    return {b.x + 4, b.y + ui_dialog_options_offset(d), b.w - 8, 16};
}

template<class C>
UiRect ui_dialog_field(C& c, const UiDialog& d, const char* shown)
{
    const MenuTheme& t = theme();
    const UiRect f = ui_dialog_field_rect(d);
    c.fillRoundRect(f.x, f.y, f.w, f.h, 1, t.card_lo);
    c.drawRoundRect(f.x, f.y, f.w, f.h, 1, t.sel_ring);
    c.setTextFont(2);
    c.setTextDatum(TL_DATUM);
    c.setTextColor(t.text, t.card_lo);
    c.drawString(shown, f.x + 6, f.y + 1);
    const int n = ui_strlen(shown);
    if (n > 0) {
        char head[160];
        const int k = n - 1 < int(sizeof head) - 1 ? n - 1 : int(sizeof head) - 1;
        for (int i = 0; i < k; i++) head[i] = shown[i];
        head[k] = 0;
        c.drawText(shown + n - 1, f.x + 6 + c.textWidth(head), f.y + 1, t.accent);
    }
    return f;
}

// --- the main menu (STYLE_GUIDE 7.1) ---------------------------------------------------------
// 4x2 cards 136x66 from (36,30), gaps 8 and 6; the description line; the status bar with the
// drive strip and the key bar.
constexpr int TILE_COLS = 4;
constexpr int UI_TILE_X0 = 36, UI_TILE_Y0 = UI_BODY_Y, UI_TILE_W = 136, UI_TILE_H = 66;
constexpr int UI_TILE_GX = 8, UI_TILE_GY = 6;
constexpr int UI_DESC_Y = 178;                  // the description line, 8x8
constexpr int UI_DESC_COLS = 70;
constexpr int UI_STRIP_Y = 205;                 // the drive strip in the status bar
constexpr int UI_STRIP_COL_W = UI_BODY_W / 4;   // 145
static_assert(UI_TILE_X0 + TILE_COLS * UI_TILE_W + (TILE_COLS - 1) * UI_TILE_GX + 2 <= UI_WX + UI_WW - 1,
              "the grid and its rings fit the window");
static_assert(UI_TILE_Y0 + 2 * UI_TILE_H + UI_TILE_GY + 2 < UI_DESC_Y, "the grid is above the description");

inline int tileX(int idx) { return UI_TILE_X0 + (idx % TILE_COLS) * (UI_TILE_W + UI_TILE_GX); }
inline int tileY(int idx) { return UI_TILE_Y0 + (idx / TILE_COLS) * (UI_TILE_H + UI_TILE_GY); }
// What a tile may paint: the card's ui_card footprint (the ring, the shadow).
inline UiRect ui_tile_rect(int idx) { return {tileX(idx) - 2, tileY(idx) - 2, UI_TILE_W + 4, UI_TILE_H + 4}; }
// A tile's badge slot, top-right 6 px in from the side and 4 from the top: the widest badge.
inline UiRect ui_tile_badge_rect(int idx) { return {tileX(idx) + UI_TILE_W - 30, tileY(idx) + 4, 24, 10}; }

// The badge of tile idx alone (kind and text; text null or "" for none): its slot cleared to
// the card's face, then the badge right-aligned in it.
template<class C>
UiRect ui_tile_badge(C& c, int idx, bool selected, UiBadge kind, const char* text)
{
    const MenuTheme& t = theme();
    const UiRect r = ui_tile_badge_rect(idx);
    const uint16_t face = selected ? t.sel : t.card;
    // The slot written once: the face left of the badge, then the badge whole.
    const int bx = text && text[0] ? r.x + r.w - ui_badge_width(kind, text) : r.x + r.w;
    if (bx > r.x) c.fillRect(r.x, r.y, bx - r.x, r.h, face);
    if (text && text[0]) ui_badge(c, bx, r.y, kind, text, face);
    return r;
}

// Tile idx whole: its footprint cleared to win, the card, the large icon at (+34,+6) (its
// shadow K on the selected card), the label in 8x14 centred at +44 (faux bold label_sel when
// selected), and the badge; each pixel written once but for the bold label's second copy.
template<class C>
UiRect ui_tile(C& c, int idx, const char* label, const MenuIcon* icon, bool selected, UiBadge kind, const char* badge)
{
    const MenuTheme& t = theme();
    const UiRect fp = ui_tile_rect(idx);
    const int x = tileX(idx), y = tileY(idx);
    const uint16_t face = selected ? t.sel : t.card, fg = selected ? t.label_sel : t.text;
    // The footprint written once: the card with holes for the icon, the label's cells and the
    // badge slot, which are painted whole after it.
    const int lw = ui_strlen(label) * 8;
    UiRect holes[3];
    int nh = 0;
    if (icon) holes[nh++] = {x + (UI_TILE_W - 2 * icon->w) / 2, y + 6, 2 * icon->w, icon->h};
    holes[nh++] = {x + UI_TILE_W / 2 - lw / 2, y + 44, lw, 14};
    holes[nh++] = ui_tile_badge_rect(idx);
    ui_card_on(c, x, y, UI_TILE_W, UI_TILE_H, selected, t.win, holes, nh);
    if (icon) c.drawIconOn(icon, holes[0].x, y + 6, selected ? MC_K : t.icon_shadow, face);
    c.setTextFont(2);
    c.setTextColor(fg, face);
    c.setTextDatum(TC_DATUM);
    c.drawString(label, x + UI_TILE_W / 2, y + 44);
    c.setTextDatum(TL_DATUM);
    if (selected) c.drawText(label, x + UI_TILE_W / 2 - c.textWidth(label) / 2 + 1, y + 44, fg);
    ui_tile_badge(c, idx, selected, kind, badge);
    return fp;
}

// The description line: its band cleared to win, then "► text" in 8x8 dim, centred, cut to
// UI_DESC_COLS characters in all.
inline UiRect ui_desc_rect() { return {UI_WX + 4, UI_DESC_Y, UI_WW - 8, 8}; }

template<class C>
UiRect ui_desc(C& c, const char* text)
{
    const MenuTheme& t = theme();
    const UiRect r = ui_desc_rect();
    char line[UI_DESC_COLS + 1];
    snprintf(line, sizeof line, "\x10 %s", text ? text : "");
    const UiRect cell = ui_text_rect(1, line, UI_WX + (UI_WW - ui_strlen(line) * 8) / 2, UI_DESC_Y);
    for (int y = r.y; y < r.y + r.h; y++) {
        const UiSpan s = {r.x, r.x + r.w - 1, t.win};
        ui_spans(c, y, &s, 1, &cell, 1);
    }
    ui_text_on(c, 1, line, cell.x, UI_DESC_Y, t.dim, t.win);
    return r;
}

// Column k (0..3) of the drive strip: a 7x6 LED (GREEN mounted, D empty, a K border), the id
// in accent, then the name in text or "- empty -" in faint, cut to the column with a ~.
inline UiRect ui_strip_rect(int k) { return {UI_BODY_X + k * UI_STRIP_COL_W, UI_STRIP_Y, UI_STRIP_COL_W, 8}; }

template<class C>
UiRect ui_strip_drive(C& c, int k, const char* id, const char* name)
{
    const MenuTheme& t = theme();
    const UiRect r = ui_strip_rect(k);
    const bool mounted = name && name[0];
    const int nx = r.x + 10 + ui_strlen(id) * 8 + 4;
    const int cols = (r.x + r.w - 4 - nx) / 8;
    const char* s = mounted ? name : "- empty -";
    char buf[48];
    int n = ui_strlen(s);
    if (n > cols && cols > 0) {
        n = cols < int(sizeof buf) ? cols : int(sizeof buf) - 1;
        for (int i = 0; i < n - 1; i++) buf[i] = s[i];
        buf[n - 1] = '~';
        buf[n] = 0;
        s = buf;
    }
    // The column written once: foot, the LED and its K border, holes for the two texts.
    const UiRect cells[2] = {ui_text_rect(1, id, r.x + 10, r.y), cols > 0 ? ui_text_rect(1, s, nx, r.y) : UiRect{0, 0, 0, 0}};
    for (int y = r.y; y < r.y + r.h; y++) {
        const bool led = y >= r.y + 1 && y <= r.y + 6, in = y >= r.y + 2 && y <= r.y + 5;
        const UiSpan sp[3] = {{r.x, r.x + r.w - 1, t.foot}, led ? UiSpan{r.x, r.x + 6, MC_K} : UiSpan{1, 0, 0},
                              in ? UiSpan{r.x + 1, r.x + 5, mounted ? MC_LED_MOUNTED : MC_LED_EMPTY} : UiSpan{1, 0, 0}};
        ui_spans(c, y, sp, 3, cells, 2);
    }
    ui_text_on(c, 1, id, r.x + 10, r.y, t.accent, t.foot);
    if (cols > 0) ui_text_on(c, 1, s, nx, r.y, mounted ? t.text : t.faint, t.foot);
    return r;
}

// --- the list screens (STYLE_GUIDE 5.3, 7.3, 7.5; REDESIGN_PLAN Phase 3) -----------------------
// Setup, Machine, Keyboard, Network, Cartridge and Disks: rows at pitch 17 from y 30, a help
// panel under them, the status line over the footer. The WiFi and DriveWire screens: a status
// panel on a card, then their rows; WiFi's network list has the rows from y 30.
constexpr int UI_ROW_X = UI_BODY_X, UI_ROW_W = UI_BODY_W, UI_ROW_Y0 = UI_BODY_Y;
constexpr int UI_ROW_RX = UI_ROW_X + UI_ROW_W - 8;      // the controls' right edge (exclusive)
constexpr int UI_ROW_LABEL_DX = 44;                     // the label, 8x14 at (x+44, y+1)
constexpr int UI_LIST_ROWS_MAX = 6;                     // Disks, the longest list
constexpr int UI_HELP_H = 22;
constexpr int UI_STATUS_Y = UI_FOOT_SEP_Y - 12;         // 202: the status line, 8x8
constexpr int UI_STATUS_COLS = 72;
// The WiFi screen (sv_wifi.cpp): the status panel (a card), then four action rows. The panel is
// two lines taller than the source's (DriveWire, and "Not saved: ..."), at a 9-pixel pitch. The
// DriveWire screen has the same panel and rows. The network list: 7 rows (today's page).
constexpr int WIFI_PANEL_Y = UI_BODY_Y;
constexpr int WIFI_PANEL_H = 48;
constexpr int WIFI_PANEL_PITCH = 9;
constexpr int WIFI_LIST_Y = WIFI_PANEL_Y + WIFI_PANEL_H + 6;   // 84: the card's shadow, then 4 px
constexpr int UI_NET_ROWS = 7;                          // the page the old screen had

constexpr int ui_row_y(int i, int y0 = UI_ROW_Y0) { return y0 + i * UI_ROW_PITCH; }
// What a row may paint: the row and its focus ring, 1 px around it. Rows at the pitch share
// no pixel, so a row repaints alone.
constexpr UiRect ui_row_rect(int y) { return {UI_ROW_X - 1, y - 1, UI_ROW_W + 2, UI_ROW_PITCH}; }
// The help panel under a list of nrows: 6 px below the last row.
constexpr UiRect ui_help_rect(int nrows) { return {UI_ROW_X, ui_row_y(nrows - 1) + UI_ROW_H + 6, UI_ROW_W, UI_HELP_H}; }
constexpr UiRect ui_status_line_rect() { return {UI_WX + 4, UI_STATUS_Y - 1, UI_WW - 8, 10}; }
static_assert(ui_help_rect(UI_LIST_ROWS_MAX).y + UI_HELP_H < ui_status_line_rect().y, "the longest list and its help fit");
static_assert(ui_row_y(3, WIFI_LIST_Y) + UI_ROW_PITCH < ui_status_line_rect().y, "the WiFi rows fit");
static_assert(ui_row_y(UI_NET_ROWS) < ui_status_line_rect().y, "the network list fits");
static_assert(ui_status_line_rect().y + ui_status_line_rect().h <= UI_FOOT_SEP_Y, "the status is over the footer");

// A list screen's frame: the window (clear: black around it first; otherwise what is outside it
// must be black already), the header, the footer's separator and the key bar. holes: what the
// caller paints whole next (rows, panels, the status line), which the window leaves alone.
constexpr int UI_FRAME_HOLES_MAX = 6;
template<class C>
void ui_frame(C& c, bool clear, const char* title, const char* const* chips, int nchips, bool sd, bool wifi,
              const UiKey* keys, int nkeys, const UiRect* holes = nullptr, int nholes = 0)
{
    UiRect h[UI_HEADER_HOLES + 1 + UI_FRAME_HOLES_MAX];
    ui_header_holes(h);
    int n = UI_HEADER_HOLES;
    h[n++] = ui_keybar_rect();
    for (int i = 0; i < nholes && i < UI_FRAME_HOLES_MAX; i++) h[n++] = holes[i];
    ui_window(c, clear, h, n, UI_FOOT_SEP_Y);
    ui_header(c, title, chips, nchips, sd, wifi);
    ui_keybar(c, keys, nkeys);
}

// The footprints of a list's first n rows from y0, together (a frame's hole for them).
constexpr UiRect ui_rows_rect(int n, int y0 = UI_ROW_Y0)
{
    return {UI_ROW_X - 1, y0 - 1, UI_ROW_W + 2, n * UI_ROW_PITCH};
}

// A row's background (STYLE_GUIDE 5.3): its footprint as if cleared to win and then given a
// card_lo r1 zebra band (zebra), or, selected, a sel_ring r2 ring 1 px outside and a sel r2
// face (ui_band_bg); each pixel written once, but for the holes. well: the icon's well.
template<class C>
UiRect ui_row_bg(C& c, int y, bool zebra, bool selected, const UiRect* holes = nullptr, int nholes = 0, bool well = false)
{
    return ui_band_bg(c, ui_row_rect(y), zebra, selected, holes, nholes, well);
}

// The colour under a row's label and controls.
inline uint16_t ui_row_face(bool zebra, bool selected)
{
    return selected ? theme().sel : zebra ? theme().card_lo : theme().win;
}

// A list row: the background, the row icon at (x+6, y+2) (on the selected row its shadow K,
// on a card_lo r1 well, so light icons such as the WiFi arcs keep their contrast on sel), and
// the label in 8x14 at (x+44, y+1), text or label_sel. The caller adds the control, painted
// whole in its holes (up to 4, its ui_*_rect) with the row's face (ui_row_face) as its bg. Each
// pixel is written once, but for the text's glyphs over the controls'. Returns the footprint.
constexpr int UI_ROW_HOLES_MAX = 4;
template<class C>
UiRect ui_row(C& c, int y, const MenuIcon* icon, const char* label, bool zebra, bool selected,
              const UiRect* holes = nullptr, int nholes = 0)
{
    const MenuTheme& t = theme();
    const char* l = label ? label : "";
    UiRect h[2 + UI_ROW_HOLES_MAX];
    int n = 0;
    if (icon) h[n++] = {UI_ROW_X + 6, y + 2, 2 * icon->w, icon->h};
    h[n++] = ui_text_rect(2, l, UI_ROW_X + UI_ROW_LABEL_DX, y + 1);
    for (int i = 0; i < nholes && i < UI_ROW_HOLES_MAX; i++) h[n++] = holes[i];
    const UiRect fp = ui_row_bg(c, y, zebra, selected, h, n, icon && selected);
    if (icon) c.drawIconOn(icon, UI_ROW_X + 6, y + 2, selected ? MC_K : t.icon_shadow, selected ? t.card_lo : ui_row_face(zebra, false));
    c.setTextFont(2);
    c.setTextDatum(TL_DATUM);
    c.setTextColor(selected ? t.label_sel : t.text, ui_row_face(zebra, selected));
    c.drawString(l, UI_ROW_X + UI_ROW_LABEL_DX, y + 1);
    return fp;
}

// The columns a row's value may take: right of its label with 16 px between, to the controls'
// right edge.
inline int ui_row_value_cols(const char* label)
{
    const int cols = (UI_ROW_RX - (UI_ROW_X + UI_ROW_LABEL_DX + ui_strlen(label) * 8 + 16)) / 8;
    return cols > 0 ? cols : 0;
}

// A plain value on a row: 8x8 in fg, right-aligned to rx, at most cols characters (a longer
// one cut, its last shown character a ~). Returns what it painted.
// bg >= 0: with its cells, bg the row's face.
inline UiRect ui_row_value_rect(int rx, int y, const char* s, int cols = 64)
{
    if (cols > 71) cols = 71;
    int n = ui_strlen(s);
    if (cols < 1 || n == 0) return {rx, y + 4, 0, 8};
    if (n > cols) n = cols;
    return {rx - n * 8, y + 4, n * 8, 8};
}
template<class C>
UiRect ui_row_value(C& c, int rx, int y, const char* s, uint16_t fg, int cols = 64, int bg = -1)
{
    char buf[72];
    if (cols > int(sizeof buf) - 1) cols = int(sizeof buf) - 1;
    int n = ui_strlen(s);
    if (cols < 1 || n == 0) return {rx, y + 4, 0, 8};
    if (n > cols) {
        for (int i = 0; i < cols - 1; i++) buf[i] = s[i];
        buf[cols - 1] = '~';
        buf[cols] = 0;
        s = buf;
        n = cols;
    }
    if (bg < 0) ui_text(c, 1, s, rx - n * 8, y + 4, fg);
    else ui_text_on(c, 1, s, rx - n * 8, y + 4, fg, uint16_t(bg));
    return {rx - n * 8, y + 4, n * 8, 8};
}

// The status line over the footer: its band cleared to win, the text in 8x8 warn (or fg),
// centred.
template<class C>
UiRect ui_status_line(C& c, const char* text, int fg = -1)
{
    const MenuTheme& t = theme();
    const UiRect r = ui_status_line_rect();
    int n = ui_strlen(text);
    if (n > UI_STATUS_COLS) n = UI_STATUS_COLS;
    const UiRect cell = {UI_WX + (UI_WW - n * 8) / 2, UI_STATUS_Y, n * 8, 8};
    for (int y = r.y; y < r.y + r.h; y++) {
        const UiSpan s = {r.x, r.x + r.w - 1, t.win};
        ui_spans(c, y, &s, 1, &cell, 1);
    }
    if (n > 0) ui_text_on(c, 1, text, cell.x, UI_STATUS_Y, fg < 0 ? t.warn : uint16_t(fg), t.win, n);
    return r;
}

// --- Disks and the file browser (STYLE_GUIDE 2.1, 5.2, 7.2; REDESIGN_PLAN Phase 4) ------------
// Disks: the four drives as cards, then the Eject and New blank disk rows (5.3). The cards are 30
// high at a pitch of 34 (the guide's 32 and 36 would put New blank disk on the status line at y
// 202): each card's footprint, its ring 2 px out, is its own, so a card repaints alone.
constexpr int UI_DRIVE_CARDS = 4;
constexpr int UI_CARD_H = 30, UI_CARD_PITCH = 34;
constexpr int UI_CARD_TEXT_DX = 44;                     // the lines, under the rows' labels
constexpr int UI_DISKS_ROW_Y0 = UI_BODY_Y + UI_DRIVE_CARDS * UI_CARD_PITCH;     // 166
constexpr int ui_drive_card_y(int k) { return UI_BODY_Y + k * UI_CARD_PITCH; }
// What card k may paint: the card and its ring (or its shadow), 2 px around it.
constexpr UiRect ui_drive_card_rect(int k) { return {UI_BODY_X - 2, ui_drive_card_y(k) - 2, UI_BODY_W + 4, UI_CARD_H + 4}; }
// All four, together (a frame's hole for them).
constexpr UiRect ui_drive_cards_rect() { return {UI_BODY_X - 2, UI_BODY_Y - 2, UI_BODY_W + 4, UI_DRIVE_CARDS * UI_CARD_PITCH}; }
static_assert(ui_drive_card_rect(0).y + ui_drive_card_rect(0).h == ui_drive_card_rect(1).y, "the cards share no pixel");
static_assert(ui_drive_card_rect(UI_DRIVE_CARDS - 1).y + ui_drive_card_rect(0).h <= ui_row_rect(UI_DISKS_ROW_Y0).y,
              "the rows are under the cards");
static_assert(ui_row_rect(ui_row_y(1, UI_DISKS_ROW_Y0)).y + UI_ROW_PITCH <= ui_status_line_rect().y,
              "the two rows are over the status line");

// The LED of a drive card, at the end of its first line: 7x6, a K border round the state's
// colour (GREEN mounted, D empty), as the drive strip's.
inline UiRect ui_drive_led_rect(int y) { return {UI_BODY_X + UI_BODY_W - 15, y + 5, 7, 6}; }

// Drive card k (STYLE_GUIDE 5.2, 7.2): the floppy or hard-disk row icon (its _EMPTY one when
// empty) at (+6, +9); line 1 (8x8) the id in accent and the LED; line 2 the image name in text
// (label_sel selected), or "- empty -" in faint, cut with a ~ to the card. Selected: the sel face
// and its sel_ring ring. The footprint written once, what the card does not cover win.
template<class C>
UiRect ui_drive_card(C& c, int k, const char* id, const char* name, bool hd, bool selected)
{
    const MenuTheme& t = theme();
    const int x = UI_BODY_X, y = ui_drive_card_y(k), w = UI_BODY_W;
    const bool mounted = name && name[0];
    const MenuIcon* icon = hd ? (mounted ? &RICON_HARDDISK : &RICON_HARDDISK_EMPTY) : (mounted ? &RICON_FLOPPY : &RICON_FLOPPY_EMPTY);
    const uint16_t face = selected ? t.sel : t.card;
    const int tx = x + UI_CARD_TEXT_DX, cols = (x + w - 8 - tx) / 8;
    const char* s = mounted ? name : "- empty -";
    char buf[72];
    int n = ui_strlen(s);
    if (n > cols) {
        n = cols < int(sizeof buf) ? cols : int(sizeof buf) - 1;
        for (int i = 0; i < n - 1; i++) buf[i] = s[i];
        buf[n - 1] = '~';
        buf[n] = 0;
        s = buf;
    }
    const UiRect led = ui_drive_led_rect(y);
    const UiRect holes[4] = {{x + 6, y + 9, 2 * icon->w, icon->h}, ui_text_rect(1, id, tx, y + 4), led,
                             ui_text_rect(1, s, tx, y + 17)};
    const UiRect fp = ui_card_on(c, x, y, w, UI_CARD_H, selected, t.win, holes, 4);
    c.drawIconOn(icon, x + 6, y + 9, selected ? MC_K : t.icon_shadow, face);
    ui_text_on(c, 1, id, tx, y + 4, t.accent, face);
    for (int yy = led.y; yy < led.y + led.h; yy++) {
        const bool in = yy > led.y && yy < led.y + led.h - 1;
        const UiSpan sp[2] = {{led.x, led.x + led.w - 1, MC_K},
                              in ? UiSpan{led.x + 1, led.x + led.w - 2, mounted ? MC_LED_MOUNTED : MC_LED_EMPTY} : UiSpan{1, 0, 0}};
        ui_spans(c, yy, sp, 2);
    }
    ui_text_on(c, 1, s, tx, y + 17, mounted ? (selected ? t.label_sel : t.text) : t.faint, face);
    return fp;
}

// The Browser's header: the head band, the wordmark and the title as every header's, and in
// place of the chips and glyphs the path chip (STYLE_GUIDE 2.1): chip_bg r1, 14 high at WY+4,
// right-aligned to WX+WW-8, the SD row icon at +4 and the path in 8x8 chip_fg at +38, 6 px of
// padding after it. A path longer than the room after the title is cut from the left, its first
// character then a ~, so the end of it (the folder the user is in) shows.
constexpr int UI_PATH_CHIP_R = UI_WX + UI_WW - 8;      // 610, exclusive
inline int ui_path_chip_cols(const char* title)
{
    const int n = ui_strlen(title);
    const int end = n > 0 ? UI_WX + 50 + (n - 1) * UI_TITLE_PITCH + 9 : UI_WX + 44;
    const int room = UI_PATH_CHIP_R - (end + 6) - 44;
    return room > 0 ? (room / 8 < 95 ? room / 8 : 95) : 0;
}
// The path as the chip shows it (at most cols characters, out holds cols + 1). Returns its length.
inline int ui_path_chip_text(const char* path, int cols, char* out)
{
    const int n = ui_strlen(path);
    if (n <= cols) {
        for (int i = 0; i <= n; i++) out[i] = path ? path[i] : 0;
        return n;
    }
    if (cols <= 0) {
        out[0] = 0;
        return 0;
    }
    out[0] = '~';
    const char* tail = path + (n - cols + 1);
    for (int i = 1; (out[i] = *tail++) != 0; i++) {}
    return cols;
}
inline UiRect ui_path_chip_rect(int len)
{
    const int w = 38 + len * 8 + 6;
    return {UI_PATH_CHIP_R - w, UI_WY + 4, w, 14};
}
template<class C>
UiRect ui_header_path(C& c, const char* title, const char* path)
{
    const MenuTheme& t = theme();
    char shown[96];
    const int len = ui_path_chip_text(path, ui_path_chip_cols(title), shown);
    const UiRect chip = ui_path_chip_rect(len);
    ui_header_base(c, title, -1, &chip, 1);
    const UiRect inner[2] = {{chip.x + 4, UI_WY + 5, 2 * RICON_SD.w, RICON_SD.h}, ui_text_rect(1, shown, chip.x + 38, UI_WY + 7)};
    ui_round_on(c, chip.x, chip.y, chip.w, chip.h, 1, t.chip_bg, t.head, inner, 2);
    c.drawIconOn(&RICON_SD, inner[0].x, inner[0].y, t.icon_shadow, t.chip_bg);
    ui_text_on(c, 1, shown, inner[1].x, inner[1].y, t.chip_fg, t.chip_bg);
    return {UI_WX + 1, UI_WY + 1, UI_WW - 2, 20};
}

// The file list (STYLE_GUIDE 7.2): a card_lo panel with a card r2 outline across the body, the
// NAME header (8x8 faint) and a card hairline at +13, then 10 rows at pitch 14 from +16 (the page
// of PgUp/PgDn, as before), a 3-px scrollbar on the right. The header row's right end has the
// position (n/m) where the guide has SIZE: the list has no sizes.
constexpr int UI_FL_X = UI_BODY_X, UI_FL_Y = UI_BODY_Y, UI_FL_W = UI_BODY_W;
constexpr int UI_FL_ROWS = 10, UI_FL_PITCH = 14;
constexpr int UI_FL_ROW_Y0 = UI_FL_Y + 16;                                  // 46
constexpr int UI_FL_H = 16 + UI_FL_ROWS * UI_FL_PITCH + 4;                  // 160: to y 189
constexpr int UI_FL_NAME_DX = 40;                                           // names at x 70
constexpr int UI_FL_RIGHT = UI_FL_X + UI_FL_W - 14;                         // 596: <DIR>, the position
constexpr int UI_FL_POS_COLS = 8;
constexpr UiRect ui_fl_rect() { return {UI_FL_X, UI_FL_Y, UI_FL_W, UI_FL_H}; }
constexpr int ui_fl_row_y(int k) { return UI_FL_ROW_Y0 + k * UI_FL_PITCH; }
// What row k may paint: the sel bar (r1, 14 high from y-1, x+3 to the scrollbar's gap) and the
// panel's face either side of it. Rows share no pixel.
constexpr UiRect ui_fl_row_rect(int k) { return {UI_FL_X + 1, ui_fl_row_y(k) - 1, UI_FL_W - 9, UI_FL_PITCH}; }
constexpr UiRect ui_fl_rows_rect() { return {UI_FL_X + 1, UI_FL_ROW_Y0 - 1, UI_FL_W - 9, UI_FL_ROWS * UI_FL_PITCH}; }
constexpr UiRect ui_fl_scrollbar_rect() { return {UI_FL_X + UI_FL_W - 7, UI_FL_ROW_Y0, 3, UI_FL_ROWS * UI_FL_PITCH}; }
constexpr UiRect ui_fl_position_rect() { return {UI_FL_RIGHT - UI_FL_POS_COLS * 8, UI_FL_Y + 4, UI_FL_POS_COLS * 8, 8}; }
static_assert(ui_fl_rows_rect().x + ui_fl_rows_rect().w < ui_fl_scrollbar_rect().x, "the rows end before the scrollbar");
static_assert(ui_fl_rows_rect().y + ui_fl_rows_rect().h < UI_FL_Y + UI_FL_H - 1, "the rows are inside the panel");
static_assert(UI_FL_Y + UI_FL_H <= ui_status_line_rect().y, "the panel is over the status line");

// The panel: its rect (the window's win at the corners), face, outline, header row and hairline,
// leaving the rows, the scrollbar and the position to their own helpers. Each pixel written once.
template<class C>
UiRect ui_fl_panel(C& c)
{
    const MenuTheme& t = theme();
    const UiRect r = ui_fl_rect();
    const UiRect holes[4] = {ui_fl_rows_rect(), ui_fl_scrollbar_rect(), ui_fl_position_rect(),
                             ui_text_rect(1, "NAME", r.x + UI_FL_NAME_DX, r.y + 4)};
    for (int y = r.y; y < r.y + r.h; y++) {
        UiSpan s[5];
        int n = 0;
        s[n++] = {r.x, r.x + r.w - 1, t.win};             // the window's fill at the corners
        s[n++] = ui_round_span(r.x, r.y, r.w, r.h, 2, y, t.card_lo);
        n += ui_outline_spans(s + n, r.x, r.y, r.w, r.h, 2, y, t.card);
        if (y == r.y + 13) s[n++] = {r.x + 4, r.x + r.w - 5, t.card};
        ui_spans(c, y, s, n, holes, 4);
    }
    ui_text_on(c, 1, "NAME", holes[3].x, holes[3].y, t.faint, t.card_lo);
    return r;
}

// The position (at most UI_FL_POS_COLS characters, right-aligned to UI_FL_RIGHT, faint): its
// rect written once.
template<class C>
UiRect ui_fl_position(C& c, const char* text)
{
    const MenuTheme& t = theme();
    const UiRect r = ui_fl_position_rect();
    int n = ui_strlen(text);
    if (n > UI_FL_POS_COLS) n = UI_FL_POS_COLS;
    const UiRect cell = {UI_FL_RIGHT - n * 8, r.y, n * 8, 8};
    for (int y = r.y; y < r.y + r.h; y++) {
        const UiSpan s = {r.x, r.x + r.w - 1, t.card_lo};
        ui_spans(c, y, &s, 1, &cell, 1);
    }
    if (n > 0) ui_text_on(c, 1, text, cell.x, cell.y, t.faint, t.card_lo, n);
    return r;
}

// The scrollbar: a card track the rows' height and, when the list is longer than rows, an accent
// thumb (at least 8 high) where top is. Each pixel written once.
template<class C>
UiRect ui_fl_scrollbar(C& c, int count, int top, int rows = UI_FL_ROWS)
{
    const MenuTheme& t = theme();
    const UiRect r = ui_fl_scrollbar_rect();
    int pos = 0, len = 0;
    if (count > rows && rows > 0) {
        len = r.h * rows / count;
        if (len < 8) len = 8;
        pos = (r.h - len) * top / (count - rows);
        if (pos < 0) pos = 0;
        if (pos > r.h - len) pos = r.h - len;
    }
    c.fillRect(r.x, r.y, r.w, pos, t.card);
    c.fillRect(r.x, r.y + pos, r.w, len, t.accent);
    c.fillRect(r.x, r.y + pos + len, r.w, r.h - pos - len, t.card);
    return r;
}

// A mount badge after a name (STYLE_GUIDE 3.2, 5.4): D0 / D1 (UI_BADGE_FLOPPY), HD0 / HD1.
struct UiFileBadge {
    const char* text;
    UiBadge kind;
};
constexpr int UI_FL_BADGES_MAX = 4;

// Row k of the file list: the row icon at (+6, y), the name in 8x8 at (+40, y+2) in fg, its
// badges 6 px after it (4 px apart, at y+1), and right (<DIR>, or null) right-aligned to
// UI_FL_RIGHT in dim. The name is cut with a ~ so the badges and right still fit. Selected: the
// sel bar, the name and right in label_sel, the icon's shadow K. No icon and no name: an empty
// row. The footprint (ui_fl_row_rect) written once.
template<class C>
UiRect ui_fl_row(C& c, int k, const MenuIcon* icon, const char* name, uint16_t fg, const UiFileBadge* badges, int nb,
                 const char* right, bool selected)
{
    const MenuTheme& t = theme();
    const UiRect fp = ui_fl_row_rect(k);
    const int y = ui_fl_row_y(k), nx = UI_FL_X + UI_FL_NAME_DX;
    const uint16_t face = selected ? t.sel : t.card_lo;
    if (nb > UI_FL_BADGES_MAX) nb = UI_FL_BADGES_MAX;
    const int rn = ui_strlen(right);
    int room = (rn > 0 ? UI_FL_RIGHT - rn * 8 - 8 : UI_FL_RIGHT) - nx;
    for (int i = 0; i < nb; i++) room -= (i == 0 ? 6 : 4) + ui_badge_width(badges[i].kind, badges[i].text);
    const int cols = room > 0 ? room / 8 : 0;
    char buf[72];
    const char* s = name ? name : "";
    int n = ui_strlen(s);
    if (n > cols) {
        n = cols < int(sizeof buf) ? cols : int(sizeof buf) - 1;
        for (int i = 0; i < n - 1; i++) buf[i] = s[i];
        if (n > 0) buf[n - 1] = '~';
        buf[n > 0 ? n : 0] = 0;
        s = buf;
    }
    UiRect h[3 + UI_FL_BADGES_MAX];
    int nh = 0;
    if (icon) h[nh++] = {UI_FL_X + 6, y, 2 * icon->w, icon->h};
    h[nh++] = ui_text_rect(1, s, nx, y + 2);
    int bx = nx + n * 8 + 6;
    for (int i = 0; i < nb; i++) {
        h[nh++] = {bx, y + 1, ui_badge_width(badges[i].kind, badges[i].text), 10};
        bx += h[nh - 1].w + 4;
    }
    if (rn > 0) h[nh++] = ui_text_rect(1, right, UI_FL_RIGHT - rn * 8, y + 2);
    for (int yy = fp.y; yy < fp.y + fp.h; yy++) {
        const UiSpan sp[2] = {{fp.x, fp.x + fp.w - 1, t.card_lo},
                              selected ? ui_round_span(UI_FL_X + 3, y - 1, UI_FL_W - 12, UI_FL_PITCH, 1, yy, t.sel) : UiSpan{1, 0, 0}};
        ui_spans(c, yy, sp, 2, h, nh);
    }
    int i = 0;
    if (icon) c.drawIconOn(icon, h[i++].x, y, selected ? MC_K : t.icon_shadow, face);
    ui_text_on(c, 1, s, nx, y + 2, selected ? t.label_sel : fg, face);
    i++;
    for (int b = 0; b < nb; b++, i++) ui_badge(c, h[i].x, h[i].y, badges[b].kind, badges[b].text, face);
    if (rn > 0) ui_text_on(c, 1, right, h[i].x, y + 2, selected ? t.label_sel : t.dim, face);
    return fp;
}

// --- the restyle-only screens (STYLE_GUIDE 7.5; REDESIGN_PLAN Phase 5) ----------------------
// About, the Key Mapper (its keyboard, the capture and the test view) and Debug's pages: the
// Midnight window, header and key bar around what they showed before, in the theme's colours.
// Each paints its parts whole, each pixel once, as the other screens do.

// The window's body above the status line (y 30 to 200): a screen that lays out its own content
// leaves this hole in the window and paints it whole.
constexpr UiRect ui_body_rect() { return {UI_WX + 4, UI_BODY_Y, UI_WW - 8, UI_STATUS_Y - 1 - UI_BODY_Y}; }
static_assert(ui_body_rect().y + ui_body_rect().h == ui_status_line_rect().y, "the body ends on the status line");

// A rect in one colour but for the holes (the caller paints them whole), each pixel once.
template<class C>
UiRect ui_fill(C& c, UiRect r, uint16_t col, const UiRect* holes = nullptr, int nholes = 0)
{
    for (int y = r.y; y < r.y + r.h; y++) {
        const UiSpan s = {r.x, r.x + r.w - 1, col};
        ui_spans(c, y, &s, 1, holes, nholes);
    }
    return r;
}

// Text centred in a band as high as the font (cut to the band): the band in bg, the text fg on
// it, each pixel once. Returns the band.
template<class C>
UiRect ui_text_band(C& c, uint8_t font, const char* s, UiRect band, uint16_t fg, uint16_t bg)
{
    const int fw = font == 0 ? 6 : 8;
    int n = ui_strlen(s);
    if (n > band.w / fw) n = band.w / fw;
    const UiRect cell = ui_text_rect(font, s, band.x + (band.w - n * fw) / 2, band.y, n);
    ui_fill(c, band, bg, &cell, 1);
    if (n > 0) ui_text_on(c, font, s, cell.x, cell.y, fg, bg, n);
    return band;
}

// The CoCoByte logo at (x0, y0), scale times its size: the set bits fg, the rest bg, the
// whole box written once in runs. Returns the box.
inline bool ui_logo_bit(int row, int col) { return bitmap_cocobyte[row * LOGO_ROW_BYTES + (col >> 3)] & (1 << (col & 7)); }
template<class C>
UiRect ui_logo(C& c, int x0, int y0, int scale, uint16_t fg, uint16_t bg)
{
    for (int row = 0; row < LOGO_H; row++)
        for (int col = 0; col < LOGO_W;) {
            const bool on = ui_logo_bit(row, col);
            int end = col + 1;
            while (end < LOGO_W && ui_logo_bit(row, end) == on) end++;
            c.fillRect(x0 + col * scale, y0 + row * scale, (end - col) * scale, scale, on ? fg : bg);
            col = end;
        }
    return {x0, y0, LOGO_W * scale, LOGO_H * scale};
}

// About (supervisor.cpp's about_render, on the Midnight window): the About icon top-left of the
// body, the logo (2x, accent) centred under the header, the subtitle, a card separator, the
// credits, a separator, the version as a chip (chip_fg on chip_bg) and the Heap/PSRAM line.
// Text in text, the secondary lines dim. ver: "v<version>  Build <date>  <flavour>". Paints ui_body_rect()
// whole, each pixel once.
constexpr int UI_ABOUT_CX = UI_WX + UI_WW / 2;            // 320
constexpr int UI_ABOUT_LOGO_Y = 37, UI_ABOUT_SEP_HALF = 152, UI_ABOUT_VER_Y = 156, UI_ABOUT_VER_H = 13;
inline UiRect ui_about_icon_rect() { return {UI_BODY_X + 6, UI_BODY_Y + 6, 2 * ICON_ABOUT.w, ICON_ABOUT.h}; }
inline UiRect ui_about_version_rect(const char* ver)
{
    const int w = ui_strlen(ver) * 8 + 16;
    return {UI_ABOUT_CX - w / 2, UI_ABOUT_VER_Y, w, UI_ABOUT_VER_H};
}
template<class C>
UiRect ui_about(C& c, const char* ver, const char* stats)
{
    const MenuTheme& t = theme();
    struct Line {
        const char* s;
        int y;
        uint16_t fg;
    };
    const Line lines[7] = {{"Tandy Color Computer 3 Emulator", 71, t.text}, {"ESP32 TTGO VGA", 81, t.dim},
                           {"(C) 2027 Reinaldo Torres", 107, t.text},     {"Based on MAME", 119, t.dim},
                           {"Co-developed with Claude Code", 131, t.dim}, {stats, 177, t.dim},
                           {nullptr, 0, 0}};
    const UiRect logo = {UI_ABOUT_CX - LOGO_W, UI_ABOUT_LOGO_Y, 2 * LOGO_W, 2 * LOGO_H};
    const UiRect badge = ui_about_version_rect(ver);
    UiRect holes[12];
    int n = 0;
    holes[n++] = ui_about_icon_rect();
    holes[n++] = logo;
    for (const Line* l = lines; l->s; l++) holes[n++] = ui_text_rect(1, l->s, UI_ABOUT_CX - ui_strlen(l->s) * 4, l->y);
    holes[n++] = {UI_ABOUT_CX - UI_ABOUT_SEP_HALF, 97, 2 * UI_ABOUT_SEP_HALF, 1};
    holes[n++] = {UI_ABOUT_CX - UI_ABOUT_SEP_HALF, 147, 2 * UI_ABOUT_SEP_HALF, 1};
    holes[n++] = badge;
    ui_fill(c, ui_body_rect(), t.win, holes, n);
    c.drawIconOn(&ICON_ABOUT, holes[0].x, holes[0].y, t.icon_shadow, t.win);
    ui_logo(c, logo.x, logo.y, 2, t.accent, t.win);
    for (const Line* l = lines; l->s; l++) ui_text_on(c, 1, l->s, UI_ABOUT_CX - ui_strlen(l->s) * 4, l->y, l->fg, t.win);
    c.fillRect(holes[n - 3].x, holes[n - 3].y, holes[n - 3].w, 1, t.card);
    c.fillRect(holes[n - 2].x, holes[n - 2].y, holes[n - 2].w, 1, t.card);
    const UiRect cell = ui_text_rect(1, ver, badge.x + 8, badge.y + 3);
    ui_round_on(c, badge.x, badge.y, badge.w, badge.h, 1, t.chip_bg, t.win, &cell, 1);
    ui_text_on(c, 1, ver, cell.x, cell.y, t.chip_fg, t.chip_bg);
    return ui_body_rect();
}

// sv_keymap.cpp: the Key Mapper ------------------------------------------------
//
// The CoCo 3 keyboard picture only (the machine here is a CoCo 3). kb_build's layout is
// computed at compile time; kb_px with s_kb_scale 22 is applied to the source's units.
constexpr int KB_KEY_H = 17;
constexpr int KB_PITCH_Y = 19;
constexpr int KB_ROWS = 5;
constexpr int KB_Y = UI_BODY_Y + 12;                // 42: the case's top 8 px under the body's
constexpr int KB_INFO_Y = KB_Y + KB_ROWS * KB_PITCH_Y + 8;
constexpr int KB_INFO_COLS = 50;
constexpr int KB_MAX_KEYS = 60;
constexpr int KB_SCALE = 22;        // s_kb_scale: the CoCo 3 layout at 1.1x

enum : uint8_t { KB_GLYPH_NONE, KB_GLYPH_UP, KB_GLYPH_DOWN, KB_GLYPH_LEFT, KB_GLYPH_RIGHT };

// One key cap: legends, position inside the keyboard, and up to two entries of the remap
// table (remapLabel's indices, -1 = none), compacted into km[].
struct KbKey {
    char label[6];          // main legend
    char shift;             // shifted character drawn above it, 0 = none
    uint8_t glyph;          // arrow drawn instead of the label
    bool red;               // BREAK
    bool mainMap;           // the main legend is remappable
    bool shiftMap;          // the shifted character is remappable
    int16_t x;
    int16_t w;
    uint8_t row;
    int8_t km[2];
};

constexpr int kbPx(int v) { return v * KB_SCALE / 20; }

struct KbLayout {
    KbKey keys[KB_MAX_KEYS] = {};
    int count = 0;
    int width = 0;

    constexpr KbKey& add(const char* label, int x, int row, int w, int kmMain = -1, int kmShift = -1, char shift = 0)
    {
        KbKey& k = keys[count++];
        for (int i = 0; i < 5 && label[i]; i++) k.label[i] = label[i];
        k.shift = shift;
        k.glyph = KB_GLYPH_NONE;
        k.red = false;
        k.mainMap = kmMain >= 0;
        k.shiftMap = kmShift >= 0;
        k.x = int16_t(kbPx(x));
        k.row = uint8_t(row);
        k.w = int16_t(kbPx(x + w) - kbPx(x));
        k.km[0] = int8_t(kmMain >= 0 ? kmMain : kmShift);
        k.km[1] = int8_t(kmMain >= 0 ? kmShift : -1);
        if (k.x + k.w > width) width = k.x + k.w;
        return k;
    }

    constexpr void arrow(uint8_t glyph, int x, int row, int w)
    {
        constexpr const char* name[] = {"", "UP", "DOWN", "LEFT", "RIGHT"};
        constexpr int km[] = {-1, 22, 23, 24, 25};
        add(name[glyph], x, row, w, km[glyph]).glyph = glyph;
    }

    // A run of single-character keys (letters), none remappable.
    constexpr void run(const char* chars, int x, int row, int pitch, int w)
    {
        for (; *chars; chars++, x += pitch) {
            const char label[2] = {*chars, '\0'};
            add(label, x, row, w);
        }
    }

    // Number row: the digit is fixed, the shifted symbol is remappable; ":" / "*" and
    // "-" / "=" are remappable both ways.
    constexpr void numberRow(int x, int pitch, int w)
    {
        constexpr char mainCh[] = "1234567890:-";
        constexpr char shiftCh[] = "!\"#$%&'()\0*=";
        constexpr int kmMain[12] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 9, 11};
        constexpr int kmShift[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, -1, 10, 12};
        for (int i = 0; i < 12; i++, x += pitch) {
            const char label[2] = {mainCh[i], '\0'};
            add(label, x, 0, w, kmMain[i], kmShift[i], shiftCh[i]);
        }
    }
};

// kb_build, CoCo 3: 57 keys, measured from a photo of the real keyboard. Staggered rows;
// ALT/CTRL left of Q/A; BREAK top right; the arrows in a diamond down the right edge
// (UP, LEFT+RIGHT, DOWN) with F1/F2 below them beside the space bar. 30 units per key
// step. Remap-table indices: symbols 0-21, UP 22, DOWN 23, LEFT 24, RIGHT 25, ALT 26,
// CTRL 27, CLEAR 28, F1 29, F2 30.
constexpr KbLayout kbBuild()
{
    KbLayout l;
    l.numberRow(8, 30, 28);
    l.add("BRK", 400, 0, 36).red = true;
    l.add("ALT", 0, 1, 28, 26);
    l.run("QWERTYUIOP", 30, 1, 30, 28);
    l.add("@", 330, 1, 28, 13);
    l.add("CLR", 362, 1, 28, 28);
    l.arrow(KB_GLYPH_UP, 393, 1, 28);
    l.add("CTRL", 8, 2, 28, 27);
    l.run("ASDFGHJKL", 38, 2, 30, 28);
    l.add(";", 308, 2, 28, 15, 14, '+');
    l.add("ENTER", 338, 2, 36);
    l.arrow(KB_GLYPH_LEFT, 378, 2, 28);
    l.arrow(KB_GLYPH_RIGHT, 408, 2, 28);
    l.add("SHIFT", 16, 3, 34);
    l.run("ZXCVBNM", 52, 3, 30, 28);
    l.add(",", 262, 3, 28, 18, 16, '<');
    l.add(".", 292, 3, 28, 19, 17, '>');
    l.add("/", 322, 3, 28, 21, 20, '?');
    l.add("SHIFT", 354, 3, 34);
    l.arrow(KB_GLYPH_DOWN, 393, 3, 28);
    l.add("SPACE", 80, 4, 238);
    l.add("F1", 374, 4, 28, 29);
    l.add("F2", 408, 4, 28, 30);
    return l;
}
constexpr KbLayout kKb = kbBuild();
static_assert(kKb.count == 57, "the CoCo 3 keyboard has 57 keys");

constexpr int kbOriginX() { return UI_WX + (UI_WW - kKb.width) / 2; }
// Key i's cap, and the case round the keys (with its badge).
constexpr UiRect kb_key_rect(int i) { return {kbOriginX() + kKb.keys[i].x, KB_Y + kKb.keys[i].row * KB_PITCH_Y, kKb.keys[i].w, KB_KEY_H}; }
constexpr UiRect kb_case_rect() { return {kbOriginX() - 8, KB_Y - 4, kKb.width + 16, KB_ROWS * KB_PITCH_Y + 6}; }
// Info line i (0, 1) under the keyboard.
constexpr UiRect kb_info_rect(int i) { return {kbOriginX(), KB_INFO_Y + i * 11, KB_INFO_COLS * 8, 8}; }
static_assert(kb_case_rect().x > UI_BODY_X && kb_case_rect().x + kb_case_rect().w < UI_BODY_X + UI_BODY_W, "the case fits the body");
static_assert(kb_info_rect(1).y + 8 < ui_status_line_rect().y, "the info lines are over the status line");

// The keyboard in the theme's colours (STYLE_GUIDE 7.5, the art kept): the case a panel r2 card
// with a card outline. A key with something to remap is card_hi with K legends; a key with nothing
// to remap card with text legends; a key with a custom binding warn, BREAK MRED, both with K
// legends; the selected key the focus colour of the segmented control (STYLE_GUIDE 5.4), YELLOW
// with K legends. Every legend is at least 5:1 on its face (WCAG: K on LSLATE 9.9, W on SLATE
// 6.4, K on ORANGE 11.0, K on MRED 5.3, K on YELLOW 19.7). Each cap has a K edge along its
// bottom and right, as the reference keyboard's shadow.
constexpr uint16_t KB_BREAK = MC_MRED;
constexpr uint16_t KB_EDGE = MC_K;
constexpr uint16_t KB_FOCUS = MC_YELLOW;

// Row yy of a triangle arrow glyph centred on (cx, cy), built from stacked lines: a span, or none.
inline UiSpan kb_arrow_span(uint8_t glyph, int cx, int cy, int yy, uint16_t col)
{
    if (glyph == KB_GLYPH_UP || glyph == KB_GLYPH_DOWN) {
        const int r = yy - (cy - 3);        // 6 rows, 2..22 pixels wide
        if (r < 0 || r >= 6) return {1, 0, col};
        const int half = glyph == KB_GLYPH_UP ? 1 + r * 2 : 11 - r * 2;
        return {cx - half, cx + half - 1, col};
    }
    if (glyph != KB_GLYPH_LEFT && glyph != KB_GLYPH_RIGHT) return {1, 0, col};
    const int r = yy - cy;                  // 9 rows, tip pointing sideways
    if (r < -4 || r > 4) return {1, 0, col};
    const int len = (4 - abs(r)) * 4 + 2;
    const int x = glyph == KB_GLYPH_LEFT ? cx + 8 - len : cx - 8;
    return {x, x + len - 1, col};
}

// Key cap idx whole: the face and its edge, the arrow or the legends (6x8, centred; a shifted
// character above the main one). custom: a character of this key is bound. Each pixel written
// once. Returns kb_key_rect(idx).
template<class C>
UiRect kb_draw_key(C& c, int idx, bool selected, bool custom)
{
    const MenuTheme& t = theme();
    const KbKey& k = kKb.keys[idx];
    const UiRect r = kb_key_rect(idx);
    const bool remappable = k.km[0] >= 0;
    const uint16_t face = selected ? KB_FOCUS : k.red ? KB_BREAK : custom ? t.warn : remappable ? t.card_hi : t.card;
    const uint16_t fg = face == t.card ? t.text : MC_K;
    const int cx = r.x + r.w / 2, bottom = r.y + r.h - 1, right = r.x + r.w - 1;
    const char sh[2] = {k.shift, 0};
    UiRect cells[2];
    int nc = 0;
    if (k.glyph == KB_GLYPH_NONE) {
        if (k.shift) cells[nc++] = ui_text_rect(0, sh, cx - 3, r.y);
        cells[nc++] = ui_text_rect(0, k.label, cx - ui_strlen(k.label) * 3, r.y + (k.shift ? 8 : 4));
    }
    for (int yy = r.y; yy <= bottom; yy++) {
        const UiSpan s[3] = {{r.x, right, face},
                             yy == bottom ? UiSpan{r.x, right, KB_EDGE} : UiSpan{right, right, KB_EDGE},
                             kb_arrow_span(k.glyph, cx, r.y + 8, yy, fg)};
        ui_spans(c, yy, s, 3, cells, nc);
    }
    if (k.glyph == KB_GLYPH_NONE) {
        if (k.shift) ui_text_on(c, 0, sh, cells[0].x, cells[0].y, fg, face);
        ui_text_on(c, 0, k.label, cells[nc - 1].x, cells[nc - 1].y, fg, face);
    }
    return r;
}

// The case behind the keys, with the RGB dots (MRED, GREEN, SKY) and the machine's name (dim)
// of the reference keyboard's badge, which the CoCo 3 has on the left (F1/F2 are right of the
// space bar): kb_case_rect() whole but for the keys, each pixel once (the corners win).
template<class C>
UiRect kb_draw_case(C& c)
{
    const MenuTheme& t = theme();
    const UiRect r = kb_case_rect();
    const int by = KB_Y + 4 * KB_PITCH_Y + 5, bx = kbOriginX() + 6;
    const UiRect label = ui_text_rect(0, "CoCo 3", bx + 34, by);
    constexpr int kRowKeys = 16;
    for (int yy = r.y; yy < r.y + r.h; yy++) {
        // This row's keys and the label are holes: the keys paint themselves whole.
        UiRect holes[kRowKeys + 1];
        int nh = 0;
        holes[nh++] = label;
        const int dy = yy - KB_Y;
        if (dy >= 0 && dy < KB_ROWS * KB_PITCH_Y && dy % KB_PITCH_Y < KB_KEY_H)
            for (int i = 0; i < kKb.count && nh <= kRowKeys; i++)
                if (kKb.keys[i].row == dy / KB_PITCH_Y) holes[nh++] = {kbOriginX() + kKb.keys[i].x, yy, kKb.keys[i].w, 1};
        UiSpan s[7];
        int n = 0;
        s[n++] = {r.x, r.x + r.w - 1, t.win};
        s[n++] = ui_round_span(r.x, r.y, r.w, r.h, 2, yy, t.panel);
        n += ui_outline_spans(s + n, r.x, r.y, r.w, r.h, 2, yy, t.card);
        if (yy > by && yy <= by + 5) {
            s[n++] = {bx, bx + 7, MC_MRED};
            s[n++] = {bx + 10, bx + 17, MC_GREEN};
            s[n++] = {bx + 20, bx + 27, MC_SKY};
        }
        ui_spans(c, yy, s, n, holes, nh);
    }
    ui_text_on(c, 0, "CoCo 3", label.x, label.y, t.dim, t.panel);
    return r;
}

// The two lines under the keyboard: what the selected key can be remapped to (line[1] may be
// empty), in text, or dim when the key cannot be remapped; each padded to KB_INFO_COLS so it
// covers the longer line it replaces (its cells written once).
template<class C>
void kb_draw_info(C& c, const char* const line[2], bool dim)
{
    const MenuTheme& t = theme();
    for (int i = 0; i < 2; i++) {
        char padded[KB_INFO_COLS + 2];
        snprintf(padded, sizeof(padded), "%-*s", KB_INFO_COLS, line[i]);
        const UiRect r = kb_info_rect(i);
        ui_text_on(c, 1, padded, r.x, r.y, dim ? t.dim : t.text, t.win, KB_INFO_COLS);
    }
}

// The test view: "Press any key to test" (8x14, faint) and the last two keys' lines under it
// (8x14, the older dim, the newest text), each centred in its band.
constexpr int KM_TEST_Y = 80, KM_TEST_LINE_Y = 112, KM_TEST_LINE_PITCH = 20, KM_TEST_LINE_COLS = 36;
constexpr UiRect km_test_title_rect() { return {UI_BODY_X, KM_TEST_Y, UI_BODY_W, 14}; }
constexpr UiRect km_test_line_rect(int i)
{
    return {UI_ABOUT_CX - KM_TEST_LINE_COLS * 4, KM_TEST_LINE_Y + i * KM_TEST_LINE_PITCH, KM_TEST_LINE_COLS * 8, 14};
}
template<class C>
void km_draw_test_line(C& c, int i, const char* line)
{
    ui_text_band(c, 2, line, km_test_line_rect(i), i == 0 ? theme().dim : theme().text, theme().win);
}

} // namespace menudraw
