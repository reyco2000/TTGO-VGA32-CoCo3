// license:BSD-3-Clause
// copyright-holders:reyco
// The F3 menu's drawing surface: a port of the OSDCanvas API that the supervisor of
// TTGO-VGA32-COCO uses (hal/osd_canvas.{h,cpp}), drawing into the pixel overlay of
// vga_out.cpp instead of a FabGL framebuffer. Colours are RGB565 as there, so its
// constants port unchanged; each is reduced to 2 bits a channel the way FabGL's
// RGB888 -> RGB222 does, then through the 64-entry raw map given at construction
// (vgaRawMap() on the board, the identity in the host tests) to the byte stored.
//
// Layout of the buffer (see vgaSetPixelOverlay): one byte a pixel, raw[rrggbb], line y
// at fb + y * w, pixel x at byte x ^ 2. That is the I2S FIFO's half-word order, so the
// VGA side copies a line as it is. w must be a multiple of 4 and fb 4-byte aligned.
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

// The raw byte of pixel (x, y) of a buffer w wide (RRGGBB with an identity map).
inline uint8_t menuPixel(const uint8_t* fb, int w, int x, int y) { return fb[y * w + (x ^ 2)]; }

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
    MenuCanvas(uint8_t* fb, const uint8_t* raw, int w = 640, int h = 240) : m_fb(fb), m_raw(raw), m_w(w), m_h(h) {}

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
        const uint32_t word = index(color) * 0x01010101u;
        uint32_t* p = reinterpret_cast<uint32_t*>(m_fb);
        for (int i = 0, n = m_w * m_h / 4; i < n; i++) p[i] = word;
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
    const uint8_t* m_raw;
    int m_w, m_h;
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

    // The byte stored for an RGB565 colour.
    uint8_t index(uint16_t c) const { return m_raw[rgb565to222(c)]; }

    // px: a raw byte.
    void put(int x, int y, uint8_t px) { m_fb[y * m_w + (x ^ 2)] = px; }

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
        // Whole aligned words in the middle of a run: 4 equal bytes, so the x ^ 2 order
        // does not matter there. Single bytes at the ends.
        const uint32_t word = px * 0x01010101u;
        for (int32_t y = y1; y <= y2; y++) {
            int32_t x = x1;
            for (; x <= x2 && (x & 3); x++) put(int(x), int(y), px);
            uint32_t* row = reinterpret_cast<uint32_t*>(m_fb + y * m_w);
            for (; x + 3 <= x2; x += 4) row[x >> 2] = word;
            for (; x <= x2; x++) put(int(x), int(y), px);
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
