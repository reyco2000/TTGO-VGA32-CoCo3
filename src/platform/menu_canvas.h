// license:BSD-3-Clause
// copyright-holders:reyco
// The F3 menu's drawing surface: a port of the OSDCanvas API that the supervisor of
// TTGO-VGA32-COCO uses (hal/osd_canvas.{h,cpp}), drawing into the pixel overlay of
// vga_out.cpp instead of a FabGL framebuffer. Colours are RGB565 as there, so its
// constants port unchanged; each is reduced to 2 bits a channel the way FabGL's
// RGB888 -> RGB222 does, then to an index of the 16-entry menu palette.
//
// Layout of the buffer (see vgaSetPixelOverlay): 4 bits a pixel, a palette index, line
// y at fb + y * w / 2. A byte holds a pair of pixels, x even in the low nibble and x + 1
// in the high one; pair k = x / 2 of a line is at byte k ^ 1. That is the order the VGA
// side wants: a byte through menuPairLut gives the two device pixels as a half-word in
// output order, so a 32-bit word of 8 pixels becomes two output words (menuExpandLine).
// w must be a multiple of 8.
//
// No Arduino or ESP headers: the host tests build it.
#pragma once
#include <cstdint>

// Text datum, the values of osd_canvas.h.
constexpr uint8_t TL_DATUM = 0, TC_DATUM = 1, TR_DATUM = 2;
constexpr uint8_t ML_DATUM = 3, MC_DATUM = 4, MR_DATUM = 5;
constexpr uint8_t BL_DATUM = 6, BC_DATUM = 7, BR_DATUM = 8;

// RGB565 -> RRGGBB. The same as FabGL: 565 -> 888 with bit
// replication, then the top 2 bits of each channel, which are the top 2 of the 565 field.
constexpr uint8_t rgb565to222(uint16_t c)
{
    return uint8_t((((c >> 14) & 3) << 4) | (((c >> 9) & 3) << 2) | ((c >> 3) & 3));
}

// The menu palette, RRGGBB: every colour menu_draw.h uses (its SVW_* constants after
// rgb565to222), and the canvas's default text colours (white on black). Black is 0, so
// a zeroed buffer is black. Entry 15 is spare, black, and never
// drawn: a colour not in the palette is drawn as its nearest entry below kMenuColours.
constexpr int kMenuPaletteSize = 16, kMenuColours = 15;
constexpr uint8_t kMenuPalette[kMenuPaletteSize] = {
    0x00,   // 0  SVW_BLACK, OSD_BLACK
    0x0C,   // 1  SVW_GREEN
    0x04,   // 2  SVW_DIM
    0x02,   // 3  SVW_DKBLUE
    0x3F,   // 4  SVW_WHITE
    0x2A,   // 5  SVW_GRAY
    0x15,   // 6  SVW_DKGRAY
    0x35,   // 7  SVW_RED
    0x38,   // 8  SVW_ORANGE
    0x08,   // 9  SVW_LEAF
    0x09,   // 10 SVW_TEAL
    0x26,   // 11 SVW_PURPLE
    0x30,   // 12 KB_BREAK 0xF800, pure red: the Key Mapper's BRK key and its red dot
    0x3E,   // 13 KB_CAP_FIX 0xFFF5, cream: a key with nothing to remap
    0x03,   // 14 pure blue 0x001F: the blue dot of the CoCo badge
    0x00,
};

// RRGGBB -> palette index: the entry itself, or the nearest by the sum of the squared
// differences of the three 2-bit channels (the lower index on a tie).
constexpr uint8_t menuColourIndex(uint8_t rgb)
{
    int best = 0, bestD = 1 << 30;
    for (int i = 0; i < kMenuColours; i++) {
        const int p = kMenuPalette[i];
        const int dr = ((p >> 4) & 3) - ((rgb >> 4) & 3);
        const int dg = ((p >> 2) & 3) - ((rgb >> 2) & 3);
        const int db = (p & 3) - (rgb & 3);
        const int d = dr * dr + dg * dg + db * db;
        if (d < bestD) {
            best = i;
            bestD = d;
        }
    }
    return uint8_t(best);
}

// Bytes of one line of the buffer.
constexpr int menuRowBytes(int w) { return w / 2; }

// The palette index of pixel (x, y) of a buffer w wide.
inline uint8_t menuPixel(const uint8_t* fb, int w, int x, int y)
{
    const uint8_t b = fb[y * menuRowBytes(w) + ((x >> 1) ^ 1)];
    return (x & 1) ? uint8_t(b >> 4) : uint8_t(b & 0x0F);
}

// For the VGA side: from the device pixel of each RRGGBB colour (vga_out.cpp's s_raw), the
// half-word of each byte of the buffer, its even pixel in the low byte. Built once, in
// internal RAM: the VGA interrupt reads it.
inline void menuBuildPairLut(uint16_t lut[256], const uint8_t raw[64])
{
    for (int b = 0; b < 256; b++)
        lut[b] = uint16_t(raw[kMenuPalette[b & 15] & 0x3F] | (raw[kMenuPalette[b >> 4] & 0x3F] << 8));
}

// words 32-bit words of the buffer (8 pixels each) to 2 * words output words, each
// pixel x at byte x ^ 2 (the I2S FIFO's half-word order). Inlined into the VGA
// interrupt's drawLine (IRAM): no calls, no tables but lut.
__attribute__((always_inline)) inline void menuExpandLine(const uint32_t* src, uint32_t* dst, const uint16_t* lut,
                                                          int words)
{
    for (int i = 0; i < words; i++, dst += 2) {
        const uint32_t w = src[i];
        dst[0] = lut[w & 0xFF] | (uint32_t(lut[(w >> 8) & 0xFF]) << 16);
        dst[1] = lut[(w >> 16) & 0xFF] | (uint32_t(lut[w >> 24]) << 16);
    }
}

// A fixed-width font in FabGL's layout: 256 glyphs, each h rows of (w + 7) / 8 bytes,
// leftmost pixel in the top bit.
struct MenuFont {
    uint8_t w, h;
    const uint8_t* data;
};

// Board only (menu_fonts.cpp): fonts 0, 1, 2 = FabGL's FONT_6x8, FONT_8x8, FONT_8x14,
// as osd_canvas.cpp's current_font().
const MenuFont* menuBoardFonts();

class MenuCanvas {
public:
    MenuCanvas(uint8_t* fb, int w = 640, int h = 240) : m_fb(fb), m_w(w), m_h(h), m_row(menuRowBytes(w)) {}

    void setFonts(const MenuFont* f0, const MenuFont* f1, const MenuFont* f2)
    {
        m_fonts[0] = f0;
        m_fonts[1] = f1;
        m_fonts[2] = f2;
    }

    int width() const { return m_w; }
    int height() const { return m_h; }

    // Public colour state, as OSDCanvas has it.
    uint16_t textcolor = 0xFFFF;
    uint16_t textbgcolor = 0x0000;

    void fillScreen(uint16_t color)
    {
        const uint8_t pair = uint8_t(index(color) * 0x11);
        for (int i = 0, n = m_row * m_h; i < n; i++) m_fb[i] = pair;
    }

    void drawPixel(int32_t x, int32_t y, uint16_t color)
    {
        if (x >= 0 && x < m_w && y >= 0 && y < m_h) put(int(x), int(y), index(color));
    }

    void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t color)
    {
        if (w <= 0 || h <= 0) return;
        fill(x, y, x + w - 1, y + h - 1, index(color));
    }

    // FabGL's drawRectangle: four lines, each starting one past the previous corner.
    void drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t color)
    {
        if (w <= 0 || h <= 0) return;
        const int32_t x1 = x, y1 = y, x2 = x + w - 1, y2 = y + h - 1;
        const uint8_t px = index(color);
        line(x1 + 1, y1, x2, y1, px);
        line(x2, y1 + 1, x2, y2, px);
        line(x2 - 1, y2, x1, y2, px);
        line(x1, y2 - 1, x1, y1, px);
    }

    void drawFastHLine(int32_t x, int32_t y, int32_t w, uint16_t color)
    {
        if (w <= 0) return;
        line(x, y, x + w - 1, y, index(color));
    }

    void drawFastVLine(int32_t x, int32_t y, int32_t h, uint16_t color)
    {
        if (h <= 0) return;
        line(x, y, x, y + h - 1, index(color));
    }

    void drawLine(int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint16_t color)
    {
        line(x1, y1, x2, y2, index(color));
    }

    // Filled ellipse centred on (cx, cy), w x h overall: FabGL's fillEllipse (McIlroy).
    void fillEllipse(int32_t cx, int32_t cy, int32_t w, int32_t h, uint16_t color)
    {
        if (w <= 0 || h <= 0) return;
        const uint8_t px = index(color);
        const int32_t halfWidth = w / 2, halfHeight = h / 2;
        const int32_t a2 = halfWidth * halfWidth, b2 = halfHeight * halfHeight;
        const int32_t crit1 = -(a2 / 4 + halfWidth % 2 + b2);
        const int32_t crit2 = -(b2 / 4 + halfHeight % 2 + a2);
        const int32_t crit3 = -(b2 / 4 + halfHeight % 2);
        const int32_t d2xt = 2 * b2, d2yt = 2 * a2;
        int32_t x = 0, y = halfHeight, width = 1;
        int32_t t = -a2 * y, dxt = 0, dyt = -2 * a2 * y;
        while (y >= 0 && x <= halfWidth) {
            if (t + b2 * x <= crit1 || t + a2 * y <= crit3) {
                x++;
                dxt += d2xt;
                t += dxt;
                width += 2;
            } else {
                const int32_t col1 = cx - x, col2 = cx - x + width - 1;
                fill(col1, cy - y, col2, cy - y, px);
                if (y != 0) fill(col1, cy + y, col2, cy + y, px);
                if (t - a2 * y <= crit2) {
                    x++;
                    dxt += d2xt;
                    t += dxt;
                    width += 2;
                }
                y--;
                dyt += d2yt;
                t += dyt;
            }
        }
        // FabGL's one-line case, its end included.
        if (halfHeight == 0) fill(cx - halfWidth, cy, cx + halfWidth + 1, cy, px);
    }

    void setTextFont(uint8_t font) { m_textFont = font; }
    void setTextColor(uint16_t fg, uint16_t bg)
    {
        textcolor = fg;
        textbgcolor = bg;
    }
    void setTextDatum(uint8_t datum) { m_textDatum = datum; }

    int16_t textWidth(const char* str) const
    {
        const MenuFont* f = font();
        if (!str || !f) return 0;
        return int16_t(length(str) * f->w);
    }

    int16_t fontHeight() const
    {
        const MenuFont* f = font();
        return f ? int16_t(f->h) : 0;
    }

    // As osd_canvas.cpp: placed by the datum, every glyph cell painted, background
    // included, clipped to the buffer.
    void drawString(const char* str, int32_t x, int32_t y)
    {
        const MenuFont* f = font();
        if (!str || !f || !f->data) return;
        const int32_t w = length(str) * f->w, fh = f->h;
        int32_t dx = x, dy = y;
        // ifs, not a switch: no jump table.
        const uint8_t d = m_textDatum;
        if (d == TC_DATUM || d == MC_DATUM || d == BC_DATUM) dx = x - w / 2;
        else if (d == TR_DATUM || d == MR_DATUM || d == BR_DATUM) dx = x - w;
        if (d == ML_DATUM || d == MC_DATUM || d == MR_DATUM) dy = y - fh / 2;
        else if (d == BL_DATUM || d == BC_DATUM || d == BR_DATUM) dy = y - fh;

        const uint8_t pen = index(textcolor), brush = index(textbgcolor);
        const int rowBytes = (f->w + 7) / 8;
        for (const char* s = str; *s; s++, dx += f->w) {
            if (dx >= m_w || dx + f->w <= 0) continue;
            const uint8_t* glyph = f->data + unsigned(uint8_t(*s)) * f->h * rowBytes;
            for (int r = 0; r < fh; r++) {
                const int32_t py = dy + r;
                if (py < 0 || py >= m_h) continue;
                const uint8_t* bits = glyph + r * rowBytes;
                for (int c = 0; c < f->w; c++) {
                    const int32_t px = dx + c;
                    if (px < 0 || px >= m_w) continue;
                    put(int(px), int(py), (bits[c >> 3] & (0x80 >> (c & 7))) ? pen : brush);
                }
            }
        }
    }

private:
    uint8_t* m_fb;
    int m_w, m_h, m_row;
    const MenuFont* m_fonts[3] = {nullptr, nullptr, nullptr};
    uint8_t m_textDatum = TL_DATUM;
    uint8_t m_textFont = 2;

    // osd_canvas.cpp's current_font(): 0, 1, anything else 2.
    const MenuFont* font() const { return m_fonts[m_textFont < 2 ? m_textFont : 2]; }

    static int32_t length(const char* s)
    {
        int32_t n = 0;
        while (s[n]) n++;
        return n;
    }

    static uint8_t index(uint16_t c) { return menuColourIndex(rgb565to222(c)); }

    // i: a palette index.
    void put(int x, int y, uint8_t i)
    {
        uint8_t& b = m_fb[y * m_row + ((x >> 1) ^ 1)];
        b = (x & 1) ? uint8_t((b & 0x0F) | (i << 4)) : uint8_t((b & 0xF0) | i);
    }

    static int32_t clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

    // Inclusive corners, either order, clipped.
    void fill(int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint8_t px)
    {
        if (x1 > x2) { const int32_t t = x1; x1 = x2; x2 = t; }
        if (y1 > y2) { const int32_t t = y1; y1 = y2; y2 = t; }
        if (x1 >= m_w || x2 < 0 || y1 >= m_h || y2 < 0) return;
        x1 = clamp(x1, 0, m_w - 1);
        x2 = clamp(x2, 0, m_w - 1);
        y1 = clamp(y1, 0, m_h - 1);
        y2 = clamp(y2, 0, m_h - 1);
        const uint8_t pair = uint8_t(px * 0x11);
        for (int32_t y = y1; y <= y2; y++) {
            int32_t x = x1;
            if (x & 1) put(int(x++), int(y), px);
            uint8_t* row = m_fb + y * m_row;
            for (; x + 1 <= x2; x += 2) row[(x >> 1) ^ 1] = pair;     // a whole pair at once
            if (x == x2) put(int(x), int(y), px);
        }
    }

    // FabGL's genericAbsDrawLine with a pen of 1: both ends drawn, Bresenham otherwise.
    void line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint8_t px)
    {
        if (y1 == y2 || x1 == x2) {
            fill(x1, y1, x2, y2, px);
            return;
        }
        const int32_t dx = x2 > x1 ? x2 - x1 : x1 - x2;
        const int32_t dy = y2 > y1 ? y2 - y1 : y1 - y2;
        const int32_t sx = x1 < x2 ? 1 : -1, sy = y1 < y2 ? 1 : -1;
        int32_t err = (dx > dy ? dx : -dy) / 2;
        while (true) {
            if (x1 >= 0 && x1 < m_w && y1 >= 0 && y1 < m_h) put(int(x1), int(y1), px);
            if (x1 == x2 && y1 == y2) break;
            const int32_t e2 = err;
            if (e2 > -dx) {
                err -= dy;
                x1 += sx;
            }
            if (e2 < dy) {
                err += dx;
                y1 += sy;
            }
        }
    }
};
