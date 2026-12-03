// license:BSD-3-Clause
// copyright-holders:reyco
// The F3 menu's look: a port of the supervisor of TTGO-VGA32-COCO (same author), from
// src/supervisor/sv_render.{h,cpp} (wide green frame), sv_filebrowser.cpp (the file list),
// sv_keymap.cpp and supervisor.cpp (the About screen's logo), for the screens not yet
// restyled (Browser, About, Key Mapper, Debug). The main menu, the dialogs and the list
// screens (with WiFi and DriveWire) are the Midnight redesign's (the second half of this
// file, docs/gui-redesign/STYLE_GUIDE.md).
// Kept as close to the source as the canvas allows: the same constants, the same
// shapes in the same order. Each function takes the canvas, any class with
// MenuCanvas's methods (menu_canvas.h), where the source used its global one.
//
// The geometry is the source's with DISPLAY_WIDTH 640 and DISPLAY_HEIGHT 240, the
// pixel overlay's size, so the 560x192 box sits at (40, 24).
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

// sv_render.h ---------------------------------------------------------------
constexpr int SV_BORDER_H = 192;
constexpr int SV_BORDER_Y = (DISPLAY_HEIGHT - SV_BORDER_H) / 2;

constexpr uint16_t SVW_GREEN = 0x07E0;
constexpr uint16_t SVW_DIM = 0x02A0;     // dark green: dimmed text on the green box
constexpr uint16_t SVW_BLACK = 0x0000;
constexpr uint16_t SVW_DKBLUE = 0x0015;
constexpr uint16_t SVW_WHITE = 0xFFFF;
constexpr uint16_t SVW_GRAY = 0xAD55;
constexpr uint16_t SVW_DKGRAY = 0x52AA;
constexpr uint16_t SVW_RED = 0xFAAA;
constexpr uint16_t SVW_ORANGE = 0xFD40;
constexpr uint16_t SVW_LEAF = 0x0540;
constexpr uint16_t SVW_TEAL = 0x054A;
constexpr uint16_t SVW_PURPLE = 0xAAB5;
constexpr uint16_t OSD_BLACK = 0x0000;

constexpr int SVW_BOX_W = 560;
constexpr int SVW_BOX_H = SV_BORDER_H;
constexpr int SVW_BOX_X = (DISPLAY_WIDTH - SVW_BOX_W) / 2;
constexpr int SVW_BOX_Y = SV_BORDER_Y;
constexpr int SVW_STRIP_H = 6;
constexpr int SVW_TITLE_Y = SVW_BOX_Y + 14;
constexpr int SVW_HINT_Y = SVW_BOX_Y + SVW_BOX_H - 26;

constexpr int SVW_ROW_H = 16;
constexpr int SVW_LIST_X = SVW_BOX_X + 8;
constexpr int SVW_LIST_W = SVW_BOX_W - 16;
constexpr int SVW_LIST_Y = SVW_BOX_Y + 36;
constexpr int SVW_LIST_ROWS = (SVW_HINT_Y - 4 - SVW_LIST_Y) / SVW_ROW_H;

constexpr int SVP_MSG_COLS = 40;      // a popup's message, before ui_wrap cuts it into lines

// sv_render.cpp: the wide frame ----------------------------------------------

// Green box, accent strips top and bottom, black title and key hints.
template<class C>
void sv_render_wide_frame(C& tft, const char* title, const char* hint)
{
    int cx = SVW_BOX_X + SVW_BOX_W / 2;
    tft.fillRect(SVW_BOX_X, SVW_BOX_Y, SVW_BOX_W, SVW_BOX_H, SVW_GREEN);
    tft.drawRect(SVW_BOX_X, SVW_BOX_Y, SVW_BOX_W, SVW_BOX_H, SVW_DKBLUE);
    tft.fillRect(SVW_BOX_X + 4, SVW_BOX_Y + 4, SVW_BOX_W - 8, SVW_STRIP_H, SVW_DKBLUE);
    tft.fillRect(SVW_BOX_X + 4, SVW_BOX_Y + SVW_BOX_H - 4 - SVW_STRIP_H, SVW_BOX_W - 8, SVW_STRIP_H, SVW_DKBLUE);

    tft.setTextColor(SVW_BLACK, SVW_GREEN);
    tft.setTextDatum(TC_DATUM);
    tft.setTextFont(2);
    tft.drawString(title, cx, SVW_TITLE_Y);
    tft.setTextFont(0);
    tft.drawString(hint, cx, SVW_HINT_Y);
    tft.setTextDatum(TL_DATUM);
}

template<class C>
void sv_render_wide_clear(C& tft)
{
    tft.fillRect(SVW_BOX_X, SVW_BOX_Y, SVW_BOX_W, SVW_BOX_H, OSD_BLACK);
}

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

// sv_filebrowser.cpp: the list ------------------------------------------------
// Its dense 10-pixel rows in the 8x8 font and its thin scrollbar. No drive buttons
// above it here (the Disks screen has the drives), so the list starts higher, under a
// folder line, and has 10 rows.
constexpr int FB_LIST_X = SVW_BOX_X + 8;
constexpr int FB_FOLDER_Y = SVW_BOX_Y + 32;
constexpr int FB_LIST_Y = SVW_BOX_Y + 44;
constexpr int FB_LIST_W = SVW_BOX_W - 24;
constexpr int FB_ROW_H = 10;
constexpr int FB_ROWS = 10;
constexpr int FB_SB_X = SVW_BOX_X + SVW_BOX_W - 11;

// 14x8 versions of the source's row-sized folder and of its 32x14 drive pictures
// (draw_small_disk, draw_small_hd), to fit a 10-pixel row.
template<class C>
void draw_tiny_folder(C& tft, int x, int y)
{
    tft.fillRect(x, y, 6, 2, SVW_ORANGE);
    tft.fillRect(x, y + 2, 14, 6, SVW_ORANGE);
    tft.fillRect(x, y + 3, 14, 1, SVW_BLACK);
}
template<class C>
void draw_tiny_disk(C& tft, int x, int y)
{
    tft.fillRect(x, y, 14, 8, SVW_RED);
    tft.fillRect(x + 3, y + 1, 8, 2, SVW_WHITE);
    tft.fillEllipse(x + 7, y + 5, 6, 3, SVW_BLACK);
}
template<class C>
void draw_tiny_hd(C& tft, int x, int y)
{
    tft.fillRect(x, y, 14, 8, SVW_DKGRAY);
    tft.fillRect(x + 2, y + 5, 7, 1, SVW_BLACK);
    tft.fillRect(x + 10, y + 4, 2, 2, SVW_RED);
}

// ROW_ICON_CART in 14x8, for the cartridge browser's rows.
template<class C>
void draw_tiny_cart(C& tft, int x, int y)
{
    tft.fillRect(x + 1, y, 12, 6, SVW_DKGRAY);
    tft.fillRect(x + 3, y + 1, 8, 3, SVW_WHITE);
    tft.fillRect(x + 3, y + 1, 8, 1, SVW_RED);
    tft.fillRect(x + 3, y + 6, 8, 2, SVW_ORANGE);
}

// Thin scrollbar on the right, only when the list is longer than the page.
template<class C>
void draw_list_scrollbar(C& tft, int count, int scroll)
{
    int h = FB_ROWS * FB_ROW_H;
    tft.fillRect(FB_SB_X, FB_LIST_Y, 4, h, SVW_GREEN);
    if (count <= FB_ROWS) return;
    int len = h * FB_ROWS / count;
    if (len < 8) len = 8;
    int pos = (h - len) * scroll / (count - FB_ROWS);
    tft.fillRect(FB_SB_X, FB_LIST_Y + pos, 4, len, SVW_DKBLUE);
}

// The status line of the old screens (the file list, Debug), between the list rows and the
// hint: the 8x8 font, centred. The restyled screens have ui_status_line.
constexpr int STATUS_Y = SVW_HINT_Y - 14;
template<class C>
void draw_status(C& tft, const char* text)
{
    tft.fillRect(SVW_LIST_X, STATUS_Y - 1, SVW_LIST_W, 10, SVW_GREEN);
    tft.setTextFont(1);
    tft.setTextColor(SVW_DKBLUE, SVW_GREEN);
    tft.setTextDatum(TC_DATUM);
    tft.drawString(text, SVW_BOX_X + SVW_BOX_W / 2, STATUS_Y);
    tft.setTextDatum(TL_DATUM);
}

// supervisor.cpp: the About screen --------------------------------------------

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

// Monochrome XBM bitmap, scaled (set bits = pixel on).
template<class C>
void draw_mono_bitmap_scaled(C& tft, int x0, int y0, const unsigned char* bmp, int w, int h, int scale,
                             uint16_t color)
{
    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            uint8_t b = bmp[row * LOGO_ROW_BYTES + (col >> 3)];
            if (b & (1 << (col & 7))) {  // XBM format: LSB first
                if (scale == 1) tft.drawPixel(x0 + col, y0 + row, color);
                else tft.fillRect(x0 + col * scale, y0 + row * scale, scale, scale, color);
            }
        }
    }
}

// ver_str: "v<version>  Build <date>". stats: the Heap/PSRAM line.
template<class C>
void about_render(C& tft, const char* ver_str, const char* stats)
{
    // No title: the logo sits in the title row.
    sv_render_wide_frame(tft, "", "ESC Back   F3 Exit");

    const int cx = SVW_BOX_X + SVW_BOX_W / 2;  // horizontal center
    const int x1 = cx - 152;                    // separator left
    const int x2 = cx + 152;                    // and right

    // Row 1: logo (scaled 2x = 182x24) centered
    const int logo_scale = 2;
    const int logo_sw = LOGO_W * logo_scale;
    const int logo_sh = LOGO_H * logo_scale;
    const int logo_y = SVW_BOX_Y + 13;      // just under the top strip
    draw_mono_bitmap_scaled(tft, cx - logo_sw / 2, logo_y, bitmap_cocobyte, LOGO_W, LOGO_H, logo_scale, SVW_DKBLUE);

    // Row 2: project subtitle (two lines)
    int y = logo_y + logo_sh + 10;
    tft.setTextFont(1);
    tft.setTextColor(SVW_BLACK, SVW_GREEN);
    tft.setTextDatum(TC_DATUM);
    tft.drawString("Tandy Color Computer 3 Emulator", cx, y);
    y += 10;
    tft.drawString("ESP32 TTGO VGA", cx, y);

    // Separator
    y += 16;
    tft.drawFastHLine(x1, y, x2 - x1, SVW_DKBLUE);

    // Rows 3-5: copyright and credits
    y += 10;
    tft.drawString("(C) 2026 Reinaldo Torres", cx, y);
    y += 12;
    tft.setTextColor(SVW_DKBLUE, SVW_GREEN);
    tft.drawString("Based on MAME", cx, y);
    y += 12;
    tft.drawString("Co-developed with Claude Code", cx, y);

    // Separator
    y += 16;
    tft.drawFastHLine(x1, y, x2 - x1, SVW_DKBLUE);

    // Row 6: version badge
    y += 9;
    int ver_w = tft.textWidth(ver_str) + 16;
    int ver_x = cx - ver_w / 2;
    tft.fillRect(ver_x, y, ver_w, 13, SVW_WHITE);
    tft.drawRect(ver_x, y, ver_w, 13, SVW_DKBLUE);
    tft.setTextColor(SVW_BLACK, SVW_WHITE);
    tft.drawString(ver_str, cx, y + 3);

    // Row 7: system stats
    y += 21;
    tft.setTextColor(SVW_DKBLUE, SVW_GREEN);
    tft.drawString(stats, cx, y);

    tft.setTextDatum(TL_DATUM);
}

// sv_keymap.cpp: the Key Mapper ------------------------------------------------
//
// The CoCo 3 keyboard picture only (the machine here is a CoCo 3). kb_build's layout is
// computed at compile time; kb_px with s_kb_scale 22 is applied to the source's units.
constexpr int KB_KEY_H = 17;
constexpr int KB_PITCH_Y = 19;
constexpr int KB_ROWS = 5;
constexpr int KB_Y = SVW_BOX_Y + 34;
constexpr int KB_INFO_Y = KB_Y + KB_ROWS * KB_PITCH_Y + 8;
constexpr int KB_MAX_KEYS = 60;
constexpr int KB_SCALE = 22;        // s_kb_scale: the CoCo 3 layout at 1.1x

constexpr uint16_t KB_CASE = SVW_GRAY;      // silver-gray case body
constexpr uint16_t KB_CAP = SVW_WHITE;      // remappable key cap
constexpr uint16_t KB_CAP_FIX = 0xFFF5;     // cream: key with nothing to remap
constexpr uint16_t KB_BREAK = 0xF800;       // red BREAK key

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

constexpr int kbOriginX() { return SVW_BOX_X + (SVW_BOX_W - kKb.width) / 2; }

// Triangle arrow glyph centred on (cx, cy), built from stacked rectangles.
template<class C>
void kb_draw_arrow(C& tft, uint8_t glyph, int cx, int cy, uint16_t color)
{
    if (glyph == KB_GLYPH_UP || glyph == KB_GLYPH_DOWN) {
        for (int r = 0; r < 6; r++) {       // 6 rows, 2..22 pixels wide
            int half = (glyph == KB_GLYPH_UP) ? 1 + r * 2 : 11 - r * 2;
            tft.fillRect(cx - half, cy - 3 + r, half * 2, 1, color);
        }
    } else {
        for (int r = -4; r <= 4; r++) {     // 9 rows, tip pointing sideways
            int len = (4 - abs(r)) * 4 + 2;
            int x = (glyph == KB_GLYPH_LEFT) ? cx + 8 - len : cx - 8;
            tft.fillRect(x, cy + r, len, 1, color);
        }
    }
}

// Key caps: white = remappable, cream = fixed, orange = has a custom binding, red = BREAK,
// accent with white legends = selected. A legend is black when that character can be
// remapped and grey when it cannot. custom: a character of this key is bound.
template<class C>
void kb_draw_key(C& tft, int idx, bool selected, bool custom)
{
    const KbKey* k = &kKb.keys[idx];
    bool remappable = (k->km[0] >= 0);
    uint16_t bg = selected ? SVW_DKBLUE
                : k->red ? KB_BREAK
                : custom ? SVW_ORANGE
                : remappable ? KB_CAP : KB_CAP_FIX;
    bool light = selected || k->red;        // white legends on a dark cap
    uint16_t fg_main = light ? SVW_WHITE : (k->mainMap ? SVW_BLACK : SVW_DKGRAY);
    uint16_t fg_shift = light ? SVW_WHITE : (k->shiftMap ? SVW_BLACK : SVW_DKGRAY);
    int x = kbOriginX() + k->x;
    int y = KB_Y + k->row * KB_PITCH_Y;
    int cx = x + k->w / 2;

    tft.fillRect(x, y, k->w, KB_KEY_H, bg);
    // shadow edge along the bottom and right, as on the reference keyboard
    tft.drawFastHLine(x, y + KB_KEY_H - 1, k->w, SVW_DKGRAY);
    tft.drawFastVLine(x + k->w - 1, y, KB_KEY_H, SVW_DKGRAY);

    if (k->glyph != KB_GLYPH_NONE) {
        kb_draw_arrow(tft, k->glyph, cx, y + 8, fg_main);
        return;
    }
    tft.setTextFont(0);
    tft.setTextDatum(TC_DATUM);
    if (k->shift) {
        // shifted character on top, main character below
        char sh[2] = {k->shift, '\0'};
        tft.setTextColor(fg_shift, bg);
        tft.drawString(sh, cx, y);
        tft.setTextColor(fg_main, bg);
        tft.drawString(k->label, cx, y + 8);
    } else {
        tft.setTextColor(fg_main, bg);
        tft.drawString(k->label, cx, y + 4);
    }
    tft.setTextDatum(TL_DATUM);
}

// Silver case behind the keys, with the RGB dots and machine name of the reference
// keyboard's badge. The CoCo 3 has F1/F2 right of the space bar, so its badge is on the left.
template<class C>
void kb_draw_case(C& tft)
{
    int x = kbOriginX();
    tft.fillRect(x - 8, KB_Y - 4, kKb.width + 16, KB_ROWS * KB_PITCH_Y + 6, KB_CASE);
    tft.drawRect(x - 8, KB_Y - 4, kKb.width + 16, KB_ROWS * KB_PITCH_Y + 6, SVW_DKGRAY);

    int by = KB_Y + 4 * KB_PITCH_Y + 5;
    int bx = x + 6;
    tft.fillRect(bx, by + 1, 8, 5, 0xF800);
    tft.fillRect(bx + 10, by + 1, 8, 5, 0x07E0);
    tft.fillRect(bx + 20, by + 1, 8, 5, 0x001F);
    tft.setTextFont(0);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(SVW_BLACK, KB_CASE);
    tft.drawString("CoCo 3", bx + 34, by);
}

// Two lines under the keyboard: what the selected key can be remapped to (line[1] may be
// empty). dim: the key cannot be remapped.
template<class C>
void kb_draw_info(C& tft, const char* const line[2], bool dim)
{
    tft.setTextFont(1);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(dim ? SVW_DIM : SVW_BLACK, SVW_GREEN);
    for (int i = 0; i < 2; i++) {
        char padded[52];
        snprintf(padded, sizeof(padded), "%-50s", line[i]);
        tft.drawString(padded, kbOriginX(), KB_INFO_Y + i * 11);
    }
}

// The Key Mapper's frame, and the Test screen's.
constexpr const char* kKeymapHint = "Arrows Select key   ENTER Remap   T Test   C Clear all   ESC Back";

// The test screen's two result lines: the previous one dimmed, the newest in black; each
// is cleared first since the centred text changes width.
template<class C>
void km_draw_test(C& tft, bool frame, const char* const line[2])
{
    if (frame) sv_render_wide_frame(tft, "Key Mapper Test", "Press keys   ESC Back");
    int cx = SVW_BOX_X + SVW_BOX_W / 2;
    tft.setTextFont(2);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(SVW_DKBLUE, SVW_GREEN);
    tft.drawString("Press any key to test", cx, SVW_BOX_Y + 56);
    for (int i = 0; i < 2; i++) {
        int y = SVW_BOX_Y + 88 + i * 20;
        tft.fillRect(SVW_BOX_X + 8, y, SVW_BOX_W - 16, 14, SVW_GREEN);
        tft.setTextColor(i == 0 ? SVW_DIM : SVW_BLACK, SVW_GREEN);
        if (line[i][0]) tft.drawString(line[i], cx, y);
    }
    tft.setTextDatum(TL_DATUM);
}

// ============================================================================================
// The Midnight redesign (docs/gui-redesign/STYLE_GUIDE.md, REDESIGN_PLAN.md Phase 1).
// Colours, the theme and the ui_* helpers: the main menu and the dialogs (Phase 2), the list
// screens (Phase 3); the other screens follow in Phases 4 and 5. Coordinates are physical
// buffer pixels in the 640x240 frame of
// STYLE_GUIDE section 2. Every helper returns (or, for ui_dialog, has a companion that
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
constexpr uint16_t MC_LED_ACTIVE = MC_GREEN;
constexpr uint16_t MC_LED_MOUNTED = MC_DGREEN;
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

// The window (STYLE_GUIDE 2): black around it when clear (the whole screen is the
// footprint then), its K shadow at (+2,+2), the line rim and the win fill, all r3. The same
// pixels as those three round rects drawn in that order, but each written once (every byte
// written while the menu shows costs the VGA interrupt): the shadow only where the window
// does not cover it (none of it after a clear, which made it black already), the rim only
// around the fill.
template<class C>
UiRect ui_window(C& c, bool clear = true)
{
    const MenuTheme& t = theme();
    if (clear) c.fillScreen(MC_K);
    for (int j = 0; j < UI_WH + 2; j++) {
        const int y = UI_WY + j;
        int wl = 0, wr = -1;                    // the window's span on this row, if any
        if (j < UI_WH) {
            const int k = MenuCanvas::roundInset(3, j, UI_WH);
            wl = UI_WX + k;
            wr = UI_WX + UI_WW - 1 - k;
            if (j == 0 || j == UI_WH - 1) {
                c.fillRect(wl, y, wr - wl + 1, 1, t.line);
            } else {
                const int ki = MenuCanvas::roundInset(3, j - 1, UI_WH - 2);
                const int il = UI_WX + 1 + ki, ir = UI_WX + UI_WW - 2 - ki;
                c.fillRect(wl, y, il - wl, 1, t.line);
                c.fillRect(il, y, ir - il + 1, 1, t.win);
                c.fillRect(ir + 1, y, wr - ir, 1, t.line);
            }
        }
        if (clear || j < 2) continue;
        const int ks = MenuCanvas::roundInset(3, j - 2, UI_WH);
        const int sl = UI_WX + 2 + ks, sr = UI_WX + 2 + UI_WW - 1 - ks;
        if (wr < wl) {
            c.fillRect(sl, y, sr - sl + 1, 1, MC_K);
            continue;
        }
        if (sl < wl) c.fillRect(sl, y, wl - sl, 1, MC_K);
        if (sr > wr) c.fillRect(wr + 1 > sl ? wr + 1 : sl, y, sr - (wr + 1 > sl ? wr + 1 : sl) + 1, 1, MC_K);
    }
    if (clear) return {0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT};
    return {UI_WX, UI_WY, UI_WW + 2, UI_WH + 2};
}

// A chip (STYLE_GUIDE 2.1): 8x8 chip_fg text on a chip_bg r1 box 11 high, padding 5.
inline int ui_chip_width(const char* s) { return ui_strlen(s) * 8 + 10; }

template<class C>
UiRect ui_chip(C& c, int x, int y, const char* s)
{
    const MenuTheme& t = theme();
    const int w = ui_chip_width(s);
    c.fillRoundRect(x, y, w, 11, 1, t.chip_bg);
    ui_text(c, 1, s, x + 5, y + 2, t.chip_fg);
    return {x, y, w, 11};
}

// The header's WiFi glyph alone (a change of state): its 32x12 slot cleared to head, then
// the glyph, dim when not wifi. Returns the slot.
template<class C>
UiRect ui_header_wifi(C& c, bool wifi)
{
    const MenuTheme& t = theme();
    const UiRect r = {UI_WX + UI_WW - 42, UI_WY + 5, 32, 12};
    c.fillRect(r.x, r.y, r.w, r.h, t.head);
    c.drawIcon(&RICON_WIFI, r.x, r.y, t.head, !wifi);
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
template<class C>
UiRect ui_header(C& c, const char* title, const char* const* chips, int nchips, bool sd, bool wifi)
{
    const MenuTheme& t = theme();
    c.fillRect(UI_WX + 4, UI_WY + 1, UI_WW - 8, 2, t.head);         // the r3 corner's rows
    c.fillRect(UI_WX + 1, UI_WY + 3, UI_WW - 2, 17, t.head);
    c.fillRect(UI_WX + 1, UI_WY + 20, UI_WW - 2, 1, t.line);
    static const uint16_t kWord[4] = {MC_MRED, MC_GOLD, MC_GREEN, MC_SKY};
    static const char* const kLetters[4] = {"C", "o", "C", "o"};
    for (int k = 0; k < 4; k++) ui_faux_bold(c, kLetters[k], UI_WX + 6 + k * 9, UI_WY + 4, kWord[k], 2);
    if (title) ui_faux_bold(c, title, UI_WX + 50, UI_WY + 4, t.text, 2, ui_header_title_cols(chips, nchips), UI_TITLE_PITCH);
    if (nchips > 0 && chips) {
        int x = ui_header_chips_x(chips, nchips);
        for (int i = 0; i < nchips; i++) x += ui_chip(c, x, UI_WY + 6, chips[i]).w + 4;
    }
    if (sd) c.drawIcon(&RICON_SD, UI_WX + UI_WW - 76, UI_WY + 5, t.head);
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
template<class C>
int ui_keycap(C& c, int x, int y, const char* label)
{
    const int w = ui_strlen(label) * 8 + 8;
    c.fillRoundRect(x, y + 1, w, 11, 1, MC_D);
    c.fillRoundRect(x, y, w, 10, 1, MC_G);
    c.fillRect(x + 2, y, w - 4, 1, MC_W);
    ui_text(c, 1, label, x + 4, y + 1, MC_K);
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
template<class C>
UiRect ui_keybar(C& c, const UiKey* keys, int n, int y = UI_KEYBAR_Y, uint16_t bg = theme().win)
{
    const MenuTheme& t = theme();
    c.fillRect(UI_WX + 4, y, UI_WW - 8, 12, bg);
    int x = UI_WX + (UI_WW - ui_keybar_width(keys, n)) / 2;
    for (int i = 0; i < n; i++) {
        x += ui_keycap(c, x, y, keys[i].cap) + 4;
        x += ui_text(c, 1, keys[i].action, x, y + 1, t.dim) + 14;
    }
    return {UI_WX + 4, y, UI_WW - 8, 12};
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

// The inline controls (STYLE_GUIDE 5.4) are placed on a list row: rx is the right edge
// (exclusive) they are aligned to, the row's x + width - 8; rowY is the row's top.

// Pill: "value ►", 8x8 chip_fg on a chip_bg r1 box 11 high, padding 5.
template<class C>
UiRect ui_pill(C& c, int rx, int rowY, const char* value)
{
    const MenuTheme& t = theme();
    const int n = ui_strlen(value);
    const int w = (n + 2) * 8 + 10, x = rx - w, y = rowY + 2;
    c.fillRoundRect(x, y, w, 11, 1, t.chip_bg);
    ui_text(c, 1, value, x + 5, y + 2, t.chip_fg);
    ui_text(c, 1, "\x10", x + 5 + (n + 1) * 8, y + 2, t.chip_fg);
    return {x, y, w, 11};
}

// Toggle: a 26x10 r1 track, MGREEN on or D off, and a 10x8 W r1 knob right (on) or left.
template<class C>
UiRect ui_toggle(C& c, int rx, int rowY, bool on)
{
    const int x = rx - 26, y = rowY + 3;
    c.fillRoundRect(x, y, 26, 10, 1, on ? MC_MGREEN : MC_D);
    c.fillRoundRect(x + (on ? 14 : 2), y + 1, 10, 8, 1, MC_W);
    return {x, y, 26, 10};
}

// Segmented: a K r1 tray 13 high, one segment of len*8+12 an option. The active one is
// filled YELLOW when the row has focus, else accent, with K text; the others G text.
template<class C>
UiRect ui_segmented(C& c, int rx, int rowY, const char* const* opts, int n, int cur, bool focused)
{
    const MenuTheme& t = theme();
    int total = 0;
    for (int i = 0; i < n; i++) total += ui_strlen(opts[i]) * 8 + 12;
    int x = rx - total;
    const UiRect fp = {x - 1, rowY + 1, total + 2, 13};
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

template<class C>
UiRect ui_badge(C& c, int x, int y, UiBadge kind, const char* s)
{
    const int w = ui_badge_width(kind, s);
    uint16_t bg = MC_BADGE_FLOPPY, fg = MC_BADGE_TEXT;
    if (kind == UI_BADGE_ON) {
        bg = MC_DGREEN;
        fg = MC_GREEN;
    } else if (kind == UI_BADGE_HD) {
        bg = MC_BADGE_HD;
    }
    c.fillRoundRect(x, y, w, 10, 1, bg);
    ui_text(c, 1, s, x + ui_badge_pad(kind), y + 1, fg);
    return {x, y, w, 10};
}

// Status: a 6x4 dot and the label in the state's colour (GREEN connected, ORANGE
// connecting, D off), then ► in dim at the right edge. The label starts 94 px from rx, or
// further left when it is longer than 10 characters. A shorter label after a longer one:
// clear the old footprint first.
enum UiStatus : uint8_t { UI_STATUS_OFF, UI_STATUS_CONNECTING, UI_STATUS_CONNECTED };

template<class C>
UiRect ui_status(C& c, int rx, int rowY, UiStatus state, const char* label)
{
    const MenuTheme& t = theme();
    const uint16_t col = state == UI_STATUS_CONNECTED ? MC_GREEN : state == UI_STATUS_CONNECTING ? MC_ORANGE : MC_D;
    const int n = ui_strlen(label);
    int lx = rx - 94;
    if (lx + n * 8 > rx - 14) lx = rx - 14 - n * 8;
    c.fillRect(lx - 10, rowY + 6, 6, 4, col);
    ui_text(c, 1, label, lx, rowY + 4, col);
    ui_text(c, 1, "\x10", rx - 8, rowY + 4, t.dim);
    return {lx - 10, rowY + 4, rx - (lx - 10), 8};
}

// Help panel (STYLE_GUIDE 5.3): panel r2, 22 high, a faux-bold CYAN "i" in 8x14, then two
// 8x8 lines, text then dim, cut to the panel's width.
template<class C>
UiRect ui_help_panel(C& c, int x, int y, int w, const char* line1, const char* line2)
{
    const MenuTheme& t = theme();
    c.fillRoundRect(x, y, w, 22, 2, t.panel);
    ui_faux_bold(c, "i", x + 8, y + 3, MC_CYAN, 2);
    const int cols = (w - 32) / 8;
    ui_text(c, 1, line1, x + 24, y + 3, t.text, cols);
    ui_text(c, 1, line2, x + 24, y + 12, t.dim, cols);
    return {x, y, w, 22};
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
    c.fillRect(band.x, band.y, band.w, band.h, t.win);
    if (d.buttons[0]) {
        const int bx = b.x + b.w - 196;
        c.fillRoundRect(bx, by, 84, 16, 2, MC_D);
        c.drawRoundRect(bx, by, 84, 16, 2, MC_G);
        ui_text(c, 1, d.buttons[0], bx + 42 - ui_strlen(d.buttons[0]) * 4, by + 4, MC_W);
        if (d.focus == 0) c.drawRoundRect(bx - 2, by - 2, 88, 20, 3, MC_W);
    }
    if (d.buttons[1]) {
        const int bx = b.x + b.w - 100;
        c.fillRoundRect(bx, by, 88, 16, 2, d.destructive ? MC_DESTRUCTIVE : t.sel);
        if (d.destructive) c.fillRect(bx + 4, by + 1, 80, 1, MC_DESTRUCTIVE_HI);
        ui_faux_bold(c, d.buttons[1], bx + 44 - ui_strlen(d.buttons[1]) * 4, by + 4, MC_W, 1);
        if (d.focus == 1) c.drawRoundRect(bx - 2, by - 2, 92, 20, 3, MC_W);
    }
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
template<class C>
int ui_dialog(C& c, const UiDialog& d)
{
    const MenuTheme& t = theme();
    const UiRect b = ui_dialog_box(d);
    c.fillRoundRect(b.x + 3, b.y + 3, b.w, b.h, 3, MC_K);
    c.fillRoundRect(b.x, b.y, b.w, b.h, 3, t.warn);
    c.fillRoundRect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, 3, t.win);
    c.fillRect(b.x + 4, b.y + 1, b.w - 8, 3, t.warn);
    if (d.glyph) c.drawIcon(d.glyph, b.x + 10, b.y + 12, t.icon_shadow);
    if (d.title) ui_faux_bold(c, d.title, b.x + 80, b.y + 12, t.text, 2, UI_DLG_TITLE_COLS, UI_TITLE_PITCH);
    int ly = b.y + 32;
    for (const char* l : d.lines) {
        if (!l || !l[0]) continue;
        ui_text(c, 1, l, b.x + 80, ly, t.dim, UI_DLG_MSG_COLS);
        ly += 10;
    }
    if (d.options <= 0) ui_dialog_buttons(c, d);
    const char* hint = d.hint ? d.hint
                              : d.options > 0 ? "\x18\x19 choose  ENTER confirm  ESC cancel"
                                              : "\x1b\x1a choose  ENTER confirm  ESC cancel";
    ui_text(c, 0, hint, b.x + b.w / 2 - ui_strlen(hint) * 3, b.y + b.h - 10, MC_G, (b.w - 8) / 6);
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
    c.fillRect(fp.x, fp.y, fp.w, fp.h, t.win);
    const uint16_t bg = selected ? t.sel : t.win;
    if (selected) {
        c.fillRoundRect(x, y, w, 15, 2, t.sel);
        c.drawRoundRect(fp.x, fp.y, fp.w, fp.h, 2, t.sel_ring);
    }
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
    c.fillRect(r.x, r.y, r.w, r.h, selected ? t.sel : t.card);
    if (text && text[0]) ui_badge(c, r.x + r.w - ui_badge_width(kind, text), r.y, kind, text);
    return r;
}

// Tile idx whole: its footprint cleared to win, the card, the large icon at (+34,+6) (its
// shadow K on the selected card), the label in 8x14 centred at +44 (faux bold label_sel when
// selected), and the badge.
template<class C>
UiRect ui_tile(C& c, int idx, const char* label, const MenuIcon* icon, bool selected, UiBadge kind, const char* badge)
{
    const MenuTheme& t = theme();
    const UiRect fp = ui_tile_rect(idx);
    const int x = tileX(idx), y = tileY(idx);
    c.fillRect(fp.x, fp.y, fp.w, fp.h, t.win);
    ui_card(c, x, y, UI_TILE_W, UI_TILE_H, selected);
    if (icon) c.drawIcon(icon, x + (UI_TILE_W - 2 * icon->w) / 2, y + 6, selected ? MC_K : t.icon_shadow);
    const uint16_t face = selected ? t.sel : t.card, fg = selected ? t.label_sel : t.text;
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
    c.fillRect(r.x, r.y, r.w, r.h, t.win);
    char line[UI_DESC_COLS + 1];
    snprintf(line, sizeof line, "\x10 %s", text ? text : "");
    ui_text(c, 1, line, UI_WX + (UI_WW - ui_strlen(line) * 8) / 2, UI_DESC_Y, t.dim);
    return r;
}

// The status bar's frame: a 1-px card separator at y 200, then foot down to the window's
// last inner row (234), following the r3 corner of the window's fill.
template<class C>
UiRect ui_status_bar(C& c)
{
    const MenuTheme& t = theme();
    c.fillRect(UI_WX + 1, UI_FOOT_SEP_Y_MAIN, UI_WW - 2, 1, t.card);
    const int y0 = UI_FOOT_SEP_Y_MAIN + 1, last = UI_WY + UI_WH - 2;    // 201 .. 234
    static const uint8_t kInset[3] = {6, 2, 1};                          // r3, from the bottom row
    for (int y = y0; y <= last; y++) {
        const int k = last - y, in = 1 + (k < 3 ? kInset[k] : 0);
        c.fillRect(UI_WX + in, y, UI_WW - 2 * in, 1, t.foot);
    }
    return {UI_WX + 1, UI_FOOT_SEP_Y_MAIN, UI_WW - 2, last - UI_FOOT_SEP_Y_MAIN + 1};
}

// Column k (0..3) of the drive strip: a 7x6 LED (DGREEN mounted, D empty, a K border), the id
// in accent, then the name in text or "- empty -" in faint, cut to the column with a ~.
inline UiRect ui_strip_rect(int k) { return {UI_BODY_X + k * UI_STRIP_COL_W, UI_STRIP_Y, UI_STRIP_COL_W, 8}; }

template<class C>
UiRect ui_strip_drive(C& c, int k, const char* id, const char* name)
{
    const MenuTheme& t = theme();
    const UiRect r = ui_strip_rect(k);
    c.fillRect(r.x, r.y, r.w, r.h, t.foot);
    const bool mounted = name && name[0];
    c.fillRect(r.x, r.y + 1, 7, 6, MC_K);
    c.fillRect(r.x + 1, r.y + 2, 5, 4, mounted ? MC_LED_MOUNTED : MC_LED_EMPTY);
    const int nx = r.x + 10 + ui_text(c, 1, id, r.x + 10, r.y, t.accent) + 4;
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
    if (cols > 0) ui_text(c, 1, s, nx, r.y, mounted ? t.text : t.faint);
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
constexpr int UI_NET_ROWS = 7;
static_assert(UI_NET_ROWS == SVW_LIST_ROWS, "the network list keeps the page it had");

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
// must be black already), the header, the footer's separator and the key bar.
template<class C>
void ui_frame(C& c, bool clear, const char* title, const char* const* chips, int nchips, bool sd, bool wifi,
              const UiKey* keys, int nkeys)
{
    ui_window(c, clear);
    ui_header(c, title, chips, nchips, sd, wifi);
    c.fillRect(UI_WX + 1, UI_FOOT_SEP_Y, UI_WW - 2, 1, theme().card);
    ui_keybar(c, keys, nkeys);
}

// A row's background (STYLE_GUIDE 5.3): its footprint as if cleared to win and then given a
// card_lo r1 zebra band (zebra), or, selected, a sel_ring r2 ring 1 px outside and a sel r2
// face; but each pixel written once. Only the 8 pixels at each end differ from the middle.
template<class C>
UiRect ui_row_bg(C& c, int y, bool zebra, bool selected)
{
    const MenuTheme& t = theme();
    const UiRect fp = ui_row_rect(y);
    const int h = fp.h;
    // The colour at offset o from either end of footprint row j.
    auto at = [&](int j, int o) -> uint16_t {
        const bool inner = j >= 1 && j <= h - 2;
        if (selected) {
            if (inner && o - 1 >= MenuCanvas::roundInset(2, j - 1, h - 2)) return t.sel;
            const int k = MenuCanvas::roundInset(2, j, h);
            if (j == 0 || j == h - 1) return o >= k ? t.sel_ring : t.win;
            const int kp = MenuCanvas::roundInset(2, j - 1, h), kn = MenuCanvas::roundInset(2, j + 1, h);
            int span = 1;
            if (kp != k || kn != k) {
                const int d = (kp > kn ? kp : kn) - k;
                span = d > 1 ? d : 1;
            }
            return o >= k && o < k + span ? t.sel_ring : t.win;
        }
        if (zebra && inner && o - 1 >= MenuCanvas::roundInset(1, j - 1, h - 2)) return t.card_lo;
        return t.win;
    };
    constexpr int E = 8;
    for (int j = 0; j < h; j++) {
        const int yy = fp.y + j;
        const uint16_t mid = at(j, E);
        int o = 0;
        while (o < E) {
            const uint16_t col = at(j, o);
            int e = o + 1;
            while (e < E && at(j, e) == col) e++;
            if (e == E && col == mid) break;            // joins the middle
            c.fillRect(fp.x + o, yy, e - o, 1, col);
            c.fillRect(fp.x + fp.w - e, yy, e - o, 1, col);
            o = e;
        }
        c.fillRect(fp.x + o, yy, fp.w - 2 * o, 1, mid);
    }
    return fp;
}

// A list row: the background, the row icon at (x+6, y+2) (on the selected row its shadow K,
// on a card_lo r1 well, so light icons such as the WiFi arcs keep their contrast on sel), and
// the label in 8x14 at (x+44, y+1), text or label_sel. The caller adds the control. Returns
// the footprint.
template<class C>
UiRect ui_row(C& c, int y, const MenuIcon* icon, const char* label, bool zebra, bool selected)
{
    const MenuTheme& t = theme();
    const UiRect fp = ui_row_bg(c, y, zebra, selected);
    if (icon && selected) c.fillRoundRect(UI_ROW_X + 4, y + 1, 36, 13, 1, t.card_lo);
    if (icon) c.drawIcon(icon, UI_ROW_X + 6, y + 2, selected ? MC_K : t.icon_shadow);
    c.setTextFont(2);
    c.setTextDatum(TL_DATUM);
    c.setTextColor(selected ? t.label_sel : t.text, selected ? t.sel : zebra ? t.card_lo : t.win);
    c.drawString(label ? label : "", UI_ROW_X + UI_ROW_LABEL_DX, y + 1);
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
template<class C>
UiRect ui_row_value(C& c, int rx, int y, const char* s, uint16_t fg, int cols = 64)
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
    ui_text(c, 1, s, rx - n * 8, y + 4, fg);
    return {rx - n * 8, y + 4, n * 8, 8};
}

// The status line over the footer: its band cleared to win, the text in 8x8 warn, centred.
template<class C>
UiRect ui_status_line(C& c, const char* text)
{
    const MenuTheme& t = theme();
    const UiRect r = ui_status_line_rect();
    c.fillRect(r.x, r.y, r.w, r.h, t.win);
    int n = ui_strlen(text);
    if (n > UI_STATUS_COLS) n = UI_STATUS_COLS;
    if (n > 0) ui_text(c, 1, text, UI_WX + (UI_WW - n * 8) / 2, UI_STATUS_Y, t.warn, n);
    return r;
}

} // namespace menudraw
