// license:BSD-3-Clause
// copyright-holders:reyco
// The F3 menu's look: a port of the supervisor of TTGO-VGA32-COCO (same author), from
// src/supervisor/sv_render.{h,cpp} (wide green frame, list rows, popups), sv_menu.cpp
// (tiles and their icons, row icons) and supervisor.cpp (the About screen's logo).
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
constexpr int SVW_ICON_X = SVW_LIST_X + 12;

constexpr int SVP_W = 360;
constexpr int SVP_ROW_H = 16;
constexpr int SVP_MSG_COLS = 40;
constexpr int SVP_TITLE_H = 18;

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

// List rows inside the wide frame: 16-pixel rows, a 32x12 icon slot, label on the left,
// value right-aligned in the accent colour. The selected row is a full-width accent bar
// with white text. The caller draws the icon afterwards at (SVW_ICON_X, y + 2).
template<class C>
void sv_render_wide_row(C& tft, int y, const char* label, const char* value, bool highlighted)
{
    uint16_t bg = highlighted ? SVW_DKBLUE : SVW_GREEN;
    tft.fillRect(SVW_LIST_X, y, SVW_LIST_W, SVW_ROW_H, bg);
    tft.setTextFont(2);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(highlighted ? SVW_WHITE : SVW_BLACK, bg);
    tft.drawString(label, SVW_LIST_X + 56, y + 1);
    if (value) {
        tft.setTextColor(highlighted ? SVW_WHITE : SVW_DKBLUE, bg);
        tft.setTextDatum(TR_DATUM);
        tft.drawString(value, SVW_LIST_X + SVW_LIST_W - 12, y + 1);
        tft.setTextDatum(TL_DATUM);
    }
}

// sv_render.cpp: the popup window ----------------------------------------------

// A white window centred on the screen, double accent border, accent title bar, up to
// two message lines (null or "" to skip), then count option rows. Returns the y of the
// first option row; with draw_window false it only works that out.
template<class C>
int sv_render_popup_w(C& tft, int w, const char* title, const char* msg1, const char* msg2, int count,
                      bool draw_window)
{
    const char* msgs[2] = {msg1 ? msg1 : "", msg2 ? msg2 : ""};
    int nmsg = (msgs[0][0] ? 1 : 0) + (msgs[1][0] ? 1 : 0);
    int body = SVP_TITLE_H + 8 + nmsg * 10 + (nmsg ? 4 : 0);
    int h = body + count * SVP_ROW_H + 6;
    int x = (DISPLAY_WIDTH - w) / 2, y = (DISPLAY_HEIGHT - h) / 2;
    if (!draw_window) return y + body;

    tft.fillRect(x, y, w, h, SVW_WHITE);
    tft.drawRect(x, y, w, h, SVW_DKBLUE);
    tft.drawRect(x + 1, y + 1, w - 2, h - 2, SVW_DKBLUE);
    tft.fillRect(x + 2, y + 2, w - 4, SVP_TITLE_H, SVW_DKBLUE);
    tft.setTextDatum(TC_DATUM);
    tft.setTextFont(2);
    tft.setTextColor(SVW_WHITE, SVW_DKBLUE);
    tft.drawString(title, x + w / 2, y + 4);

    tft.setTextFont(1);
    tft.setTextColor(SVW_BLACK, SVW_WHITE);
    int my = y + SVP_TITLE_H + 8;
    for (int i = 0; i < 2; i++) {
        if (!msgs[i][0]) continue;
        tft.drawString(msgs[i], x + w / 2, my);
        my += 10;
    }
    tft.setTextDatum(TL_DATUM);
    return y + body;
}

template<class C>
int sv_render_popup(C& tft, const char* title, const char* msg1, const char* msg2, int count, bool draw_window)
{
    return sv_render_popup_w(tft, SVP_W, title, msg1, msg2, count, draw_window);
}

template<class C>
void sv_render_popup_row_w(C& tft, int w, int y, const char* label, const char* value, bool highlighted)
{
    int x = (DISPLAY_WIDTH - w) / 2;
    uint16_t bg = highlighted ? SVW_DKBLUE : SVW_WHITE;

    tft.fillRect(x + 4, y, w - 8, SVP_ROW_H, bg);
    tft.setTextFont(2);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(highlighted ? SVW_WHITE : SVW_BLACK, bg);
    tft.drawString(label, x + 12, y + 1);
    if (value && value[0]) {
        tft.setTextColor(highlighted ? SVW_WHITE : SVW_DKBLUE, bg);
        tft.setTextDatum(TR_DATUM);
        tft.drawString(value, x + w - 12, y + 1);
        tft.setTextDatum(TL_DATUM);
    }
}

template<class C>
void sv_render_popup_row(C& tft, int y, const char* label, const char* value, bool highlighted)
{
    sv_render_popup_row_w(tft, SVP_W, y, label, value, highlighted);
}

// sv_menu.cpp: the main menu's tiles -----------------------------------------
//
// 4x2 as the source (Task 54; 3x2 before), the grid centred in the box as there.
constexpr int TILE_W = 128;
constexpr int TILE_H = 58;
constexpr int TILE_PITCH_X = 136;
constexpr int TILE_PITCH_Y = 66;
constexpr int TILE_COLS = 4;
constexpr int TILE_X0 = SVW_BOX_X + (SVW_BOX_W - ((TILE_COLS - 1) * TILE_PITCH_X + TILE_W)) / 2;
constexpr int TILE_Y0 = SVW_BOX_Y + 36;
constexpr int ICON_W = 64;     // 32 units, each 2 pixels wide
constexpr int ICON_H = 28;

// The source's SV_MenuAction values for the tiles this menu has, plus one for the
// Machine tile, which the source does not have. In tile order (MenuTile).
enum TileIcon : uint8_t { ICON_DISKS, ICON_CART, ICON_SETUP, ICON_MACHINE, ICON_RESET, ICON_DEBUG, ICON_ABOUT, ICON_RESUME };
static_assert((TILE_COLS - 1) * TILE_PITCH_X + TILE_W <= SVW_BOX_W, "the grid fits the box");

// One icon rectangle in 32x28 unit coordinates (inclusive corners).
template<class C>
inline void icon_box(C& tft, int x, int y, int ux1, int uy1, int ux2, int uy2, uint16_t color)
{
    tft.fillRect(x + ux1 * 2, y + uy1, (ux2 - ux1 + 1) * 2, uy2 - uy1 + 1, color);
}

// ROW_ICON_CHIP (below) at twice its size: a row unit (2x1 pixels) is 2x2 tile units.
// 16x12 row units make 32x24 tile units, put 2 down to centre them in the 28.
template<class C>
inline void chip_box(C& tft, int x, int y, int ux1, int uy1, int ux2, int uy2, uint16_t color)
{
    icon_box(tft, x, y, ux1 * 2, uy1 * 2 + 2, ux2 * 2 + 1, uy2 * 2 + 3, color);
}

// 64x28 icons drawn from rectangles, ellipses and lines; bg/fg are the tile's own
// colours so each icon reads on both the white and the selected tile.
template<class C>
void draw_icon(C& tft, int action, int x, int y, uint16_t bg, uint16_t fg)
{
    switch (action) {
    case ICON_DISKS:      // 5.25" diskette: jacket, label, hub, head slot
        icon_box(tft, x, y, 4, 1, 27, 26, SVW_DKGRAY);
        icon_box(tft, x, y, 7, 3, 20, 7, SVW_WHITE);
        icon_box(tft, x, y, 7, 3, 20, 4, SVW_RED);
        icon_box(tft, x, y, 26, 6, 27, 8, bg);
        tft.fillEllipse(x + 32, y + 14, 22, 10, SVW_GRAY);
        tft.fillEllipse(x + 32, y + 14, 10, 4, SVW_BLACK);
        icon_box(tft, x, y, 15, 20, 16, 24, SVW_BLACK);
        break;

    case ICON_CART:       // game cartridge: shell, grip ridges, label, edge connector
        icon_box(tft, x, y, 5, 1, 26, 21, SVW_DKGRAY);
        icon_box(tft, x, y, 8, 3, 23, 3, SVW_GRAY);
        icon_box(tft, x, y, 8, 5, 23, 5, SVW_GRAY);
        icon_box(tft, x, y, 8, 8, 23, 18, SVW_WHITE);
        icon_box(tft, x, y, 8, 8, 23, 10, SVW_RED);
        icon_box(tft, x, y, 10, 13, 21, 13, SVW_DKGRAY);
        icon_box(tft, x, y, 10, 15, 17, 15, SVW_DKGRAY);
        icon_box(tft, x, y, 9, 22, 22, 26, SVW_ORANGE);
        for (int c = 0; c < 4; c++) icon_box(tft, x, y, 11 + c * 3, 23, 11 + c * 3, 26, SVW_BLACK);
        break;

    case ICON_DEBUG: {    // ladybug: legs, antennae, head, red shell with spots
        static const int8_t legs[3][4] = {{14, 11, 4, 6}, {11, 17, 1, 17}, {14, 23, 4, 27}};
        for (int l = 0; l < 3; l++) {
            for (int t = 0; t < 2; t++) {       // two pixels thick
                tft.drawLine(x + legs[l][0] + t, y + legs[l][1], x + legs[l][2] + t, y + legs[l][3], fg);
                tft.drawLine(x + 63 - legs[l][0] - t, y + legs[l][1], x + 63 - legs[l][2] - t, y + legs[l][3], fg);
            }
        }
        for (int t = 0; t < 2; t++) {
            tft.drawLine(x + 27 + t, y + 4, x + 21 + t, y, fg);
            tft.drawLine(x + 36 - t, y + 4, x + 42 - t, y, fg);
        }
        tft.fillEllipse(x + 32, y + 6, 20, 9, fg);
        tft.fillRect(x + 27, y + 4, 2, 2, bg);
        tft.fillRect(x + 35, y + 4, 2, 2, bg);
        tft.fillEllipse(x + 32, y + 17, 44, 20, 0xF800);    // pure red, as the source (the palette has it)
        tft.fillRect(x + 31, y + 8, 2, 19, SVW_BLACK);
        static const int8_t spots[6][2] = {{21, 13}, {43, 13}, {17, 19}, {47, 19}, {25, 23}, {39, 23}};
        for (int i = 0; i < 6; i++) tft.fillEllipse(x + spots[i][0], y + spots[i][1], 8, 4, SVW_BLACK);
        break;
    }

    case ICON_MACHINE:    // ROW_ICON_CHIP scaled: chip with pins top and bottom
        for (int p = 0; p < 4; p++) chip_box(tft, x, y, 4 + p * 2, 0, 4 + p * 2, 11, fg);
        chip_box(tft, x, y, 2, 2, 13, 9, SVW_DKGRAY);
        chip_box(tft, x, y, 3, 4, 3, 7, SVW_WHITE);
        break;

    case ICON_SETUP: {    // three sliders
        static const uint8_t knob[3] = {7, 19, 12};
        for (int r = 0; r < 3; r++) {
            int uy = 5 + r * 8;
            icon_box(tft, x, y, 3, uy, 28, uy + 1, fg);
            icon_box(tft, x, y, knob[r], uy - 3, knob[r] + 5, uy + 4, SVW_LEAF);
        }
        break;
    }

    case ICON_RESET:      // power symbol: ring open at the top, bar through the gap
        tft.fillEllipse(x + 32, y + 15, 52, 23, SVW_ORANGE);
        tft.fillEllipse(x + 32, y + 15, 36, 15, bg);
        icon_box(tft, x, y, 11, 1, 20, 11, bg);
        icon_box(tft, x, y, 14, 1, 17, 14, SVW_ORANGE);
        break;

    case ICON_ABOUT:      // "i" in a disc
        tft.fillEllipse(x + 32, y + 14, 58, 27, SVW_TEAL);
        icon_box(tft, x, y, 15, 5, 16, 7, SVW_WHITE);
        icon_box(tft, x, y, 15, 10, 16, 22, SVW_WHITE);
        break;

    case ICON_RESUME:     // play triangle
        for (int r = -12; r <= 12; r++) {
            int len = (12 - std::abs(r)) * 20 / 12;
            icon_box(tft, x, y, 7, 14 + r, 7 + len, 14 + r, SVW_PURPLE);
        }
        break;

    default:
        break;
    }
}

// Where tile idx is, for draw_tile and for repainting only what a move touches.
inline int tileX(int idx) { return TILE_X0 + (idx % TILE_COLS) * TILE_PITCH_X; }
inline int tileY(int idx) { return TILE_Y0 + (idx / TILE_COLS) * TILE_PITCH_Y; }

template<class C>
void draw_tile(C& tft, int idx, const char* label, int icon, bool selected)
{
    int x = tileX(idx);
    int y = tileY(idx);
    uint16_t bg = selected ? SVW_DKBLUE : SVW_WHITE;
    uint16_t fg = selected ? SVW_WHITE : SVW_BLACK;
    uint16_t edge = selected ? SVW_BLACK : SVW_DKBLUE;

    tft.fillRect(x, y, TILE_W, TILE_H, bg);
    tft.drawRect(x, y, TILE_W, TILE_H, edge);
    if (selected) tft.drawRect(x + 1, y + 1, TILE_W - 2, TILE_H - 2, edge);

    draw_icon(tft, icon, x + (TILE_W - ICON_W) / 2, y + 6, bg, fg);

    tft.setTextFont(2);
    tft.setTextColor(fg, bg);
    tft.setTextDatum(TC_DATUM);
    tft.drawString(label, x + TILE_W / 2, y + 39);
    tft.setTextDatum(TL_DATUM);
}

// sv_menu.cpp: row icons -------------------------------------------------------
// Only those this menu uses, with the source's names.
enum RowIcon : uint8_t {
    ROW_ICON_MACHINE, ROW_ICON_KEYBOARD, ROW_ICON_JOYSTICK, ROW_ICON_WIFI, ROW_ICON_CHIP, ROW_ICON_PAGE,
    ROW_ICON_SD, ROW_ICON_CHECK, ROW_ICON_CROSS, ROW_ICON_FOLDER, ROW_ICON_HARDDISK, ROW_ICON_LANGUAGE,
    ROW_ICON_KEYCAP, ROW_ICON_STOP,
    ROW_ICON_SPEEDO,    // ours, not the source's: Perf overlay (Task 47)
    ROW_ICON_CART,      // the Cartridge screen (Task 55)
};

// 32x12 row icons on a 16x12 unit grid (inclusive corners, 2-pixel units).
template<class C>
inline void row_icon_box(C& tft, int x, int y, int ux1, int uy1, int ux2, int uy2, uint16_t color)
{
    tft.fillRect(x + ux1 * 2, y + uy1, (ux2 - ux1 + 1) * 2, uy2 - uy1 + 1, color);
}

// bg/fg are the row's own colours so each icon reads on both the green box and the
// accent-colour selection bar.
template<class C>
void draw_row_icon(C& tft, int icon, int x, int y, uint16_t bg, uint16_t fg)
{
    switch (icon) {
    case ROW_ICON_CHECK:        // tick mark
        for (int t = 0; t < 3; t++) {
            tft.drawLine(x + 7 + t, y + 6, x + 12 + t, y + 10, fg);
            tft.drawLine(x + 12 + t, y + 10, x + 23 + t, y + 1, fg);
        }
        break;

    case ROW_ICON_STOP:         // stop square
        row_icon_box(tft, x, y, 5, 1, 10, 10, SVW_RED);
        break;

    case ROW_ICON_CROSS:        // X
        for (int t = 0; t < 3; t++) {
            tft.drawLine(x + 9 + t, y + 1, x + 20 + t, y + 10, SVW_RED);
            tft.drawLine(x + 20 + t, y + 1, x + 9 + t, y + 10, SVW_RED);
        }
        break;

    case ROW_ICON_MACHINE:      // computer: case, keyboard area, red badge
        row_icon_box(tft, x, y, 1, 2, 14, 10, SVW_GRAY);
        row_icon_box(tft, x, y, 3, 5, 12, 8, SVW_DKGRAY);
        row_icon_box(tft, x, y, 3, 3, 5, 3, SVW_RED);
        break;

    case ROW_ICON_KEYBOARD:     // keyboard: case, two rows of keys, space bar
        row_icon_box(tft, x, y, 0, 1, 15, 10, SVW_DKGRAY);
        for (int r = 0; r < 2; r++)
            for (int k = 0; k < 6; k++) row_icon_box(tft, x, y, 2 + k * 2, 3 + r * 2, 2 + k * 2, 3 + r * 2, SVW_WHITE);
        row_icon_box(tft, x, y, 4, 8, 11, 8, SVW_WHITE);
        break;

    case ROW_ICON_JOYSTICK:     // joystick: base, stick, red ball, fire button
        row_icon_box(tft, x, y, 2, 8, 13, 11, SVW_DKGRAY);
        row_icon_box(tft, x, y, 7, 3, 8, 8, fg);
        tft.fillEllipse(x + 16, y + 2, 10, 5, SVW_RED);
        row_icon_box(tft, x, y, 11, 7, 12, 7, SVW_RED);
        break;

    case ROW_ICON_WIFI:         // signal bars, rising left to right
        for (int b = 0; b < 4; b++) row_icon_box(tft, x, y, 2 + b * 3, 9 - b * 3, 3 + b * 3, 11, fg);
        break;

    case ROW_ICON_LANGUAGE:     // flag on a pole
        row_icon_box(tft, x, y, 3, 0, 3, 11, fg);
        row_icon_box(tft, x, y, 4, 1, 13, 7, SVW_WHITE);
        row_icon_box(tft, x, y, 4, 3, 13, 5, SVW_RED);
        break;

    case ROW_ICON_KEYCAP:       // single key: skirt and top
        row_icon_box(tft, x, y, 3, 0, 12, 11, SVW_DKGRAY);
        row_icon_box(tft, x, y, 5, 1, 10, 7, SVW_WHITE);
        break;

    case ROW_ICON_CHIP:         // chip with pins top and bottom
        for (int p = 0; p < 4; p++) row_icon_box(tft, x, y, 4 + p * 2, 0, 4 + p * 2, 11, fg);
        row_icon_box(tft, x, y, 2, 2, 13, 9, SVW_DKGRAY);
        row_icon_box(tft, x, y, 3, 4, 3, 7, SVW_WHITE);
        break;

    case ROW_ICON_PAGE:         // page with lines of text
        row_icon_box(tft, x, y, 2, 0, 13, 11, SVW_WHITE);
        for (int l = 0; l < 4; l++) row_icon_box(tft, x, y, 4, 2 + l * 2, (l == 3) ? 8 : 11, 2 + l * 2, SVW_DKGRAY);
        break;

    case ROW_ICON_SD:           // SD card: body with a cut corner and contacts
        row_icon_box(tft, x, y, 3, 0, 12, 11, SVW_ORANGE);
        row_icon_box(tft, x, y, 11, 0, 12, 1, bg);
        for (int c = 0; c < 3; c++) row_icon_box(tft, x, y, 4 + c * 2, 1, 4 + c * 2, 4, SVW_WHITE);
        break;

    case ROW_ICON_CART:         // cartridge: shell, label, edge connector
        row_icon_box(tft, x, y, 2, 0, 13, 8, SVW_DKGRAY);
        row_icon_box(tft, x, y, 4, 2, 11, 6, SVW_WHITE);
        row_icon_box(tft, x, y, 4, 2, 11, 3, SVW_RED);
        row_icon_box(tft, x, y, 4, 9, 11, 11, SVW_ORANGE);
        break;

    case ROW_ICON_HARDDISK:     // hard disk: case, platter with spindle, head arm, LED
        row_icon_box(tft, x, y, 0, 0, 15, 11, SVW_DKGRAY);
        row_icon_box(tft, x, y, 2, 2, 9, 9, SVW_GRAY);
        row_icon_box(tft, x, y, 1, 4, 10, 7, SVW_GRAY);
        row_icon_box(tft, x, y, 5, 5, 6, 6, SVW_BLACK);
        row_icon_box(tft, x, y, 12, 1, 13, 2, SVW_WHITE);
        row_icon_box(tft, x, y, 10, 2, 12, 3, SVW_WHITE);
        row_icon_box(tft, x, y, 8, 3, 10, 4, SVW_WHITE);
        row_icon_box(tft, x, y, 13, 9, 14, 10, SVW_GREEN);
        break;

    case ROW_ICON_SPEEDO: {     // speedometer: grey rim, white dial, ticks, red needle, hub
        // Half-widths of the rim and of the dial, per pixel row from the top: a half circle on
        // the screen's 2:1 pixels, with its centre on row 10 and a base on row 11.
        static const uint8_t kRim[11] = {5, 8, 10, 11, 12, 13, 14, 14, 15, 15, 15};
        static const uint8_t kDial[11] = {0, 4, 7, 9, 10, 11, 12, 12, 13, 13, 13};
        const int cx = x + 16;
        for (int r = 0; r < 11; r++) {
            tft.fillRect(cx - kRim[r], y + r, 2 * kRim[r], 1, SVW_DKGRAY);
            if (kDial[r]) tft.fillRect(cx - kDial[r], y + r, 2 * kDial[r], 1, SVW_WHITE);
        }
        tft.fillRect(cx - 15, y + 11, 30, 1, SVW_DKGRAY);
        // Ticks at the left, upper left, top, upper right and right.
        tft.fillRect(cx - 12, y + 9, 2, 1, SVW_DKGRAY);
        tft.fillRect(cx - 9, y + 4, 2, 1, SVW_DKGRAY);
        tft.fillRect(cx - 1, y + 2, 2, 1, SVW_DKGRAY);
        tft.fillRect(cx + 7, y + 4, 2, 1, SVW_DKGRAY);
        tft.fillRect(cx + 10, y + 9, 2, 1, SVW_DKGRAY);
        // The needle, two pixels thick, towards the fast end; the hub over its root.
        for (int t = 0; t < 2; t++) tft.drawLine(cx - 1 + t, y + 10, cx + 7 + t, y + 3, SVW_RED);
        tft.fillRect(cx - 2, y + 9, 4, 2, SVW_DKGRAY);
        break;
    }

    case ROW_ICON_FOLDER:       // folder: tab and body
        row_icon_box(tft, x, y, 1, 1, 6, 2, SVW_ORANGE);
        row_icon_box(tft, x, y, 1, 3, 14, 10, SVW_ORANGE);
        row_icon_box(tft, x, y, 1, 4, 14, 4, SVW_BLACK);
        break;

    default:
        break;
    }
}

// sv_wifi.cpp: the WiFi screen --------------------------------------------------
// A white status panel under the title, then the action rows. The panel is two lines taller
// than the source's (DriveWire, and "Not saved: ..."), at a 9-pixel pitch, and there are four
// actions, not six.
constexpr int WIFI_PANEL_Y = SVW_BOX_Y + 31;
constexpr int WIFI_PANEL_H = 48;
constexpr int WIFI_PANEL_PITCH = 9;
constexpr int WIFI_LIST_Y = WIFI_PANEL_Y + WIFI_PANEL_H + 3;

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

// The status line, between the list rows and the hint: the 8x8 font, centred.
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

} // namespace menudraw
