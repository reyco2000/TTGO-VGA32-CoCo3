// license:BSD-3-Clause
// copyright-holders:Nathan Woods, reyco
// After MAME trs/gime.cpp render_scanline(), emit_gime_text_samples() and
// devices/video/mc6847.h character_map (MC6847T1 behaviour, as the GIME has).
#include "emu/render.h"
#include <cstring>
#include "emu/font_gime.h"

#define EMU_INLINE inline __attribute__((always_inline))

namespace emu {

namespace {

// font_gime in RAM: const data is in flash on the board, which the scanline
// callback can't count on.
uint8_t s_font[sizeof font_gime];

constexpr int kWidth = 640;
constexpr int kNarrowLeft = 64;   // 512-pixel modes sit between 64 border pixels

EMU_INLINE void fill(uint8_t* out, int from, int to, uint8_t v)
{
    for (int x = from; x < to; x++) out[x] = v;
}

// Doubled font pixels (32/40 columns, VDG).
EMU_INLINE void emit8x2(uint8_t* out, uint8_t bits, uint8_t fg, uint8_t bg)
{
    for (int j = 0; j < 8; j++) {
        const uint8_t c = (bits & (0x80 >> j)) ? fg : bg;
        out[j * 2] = c;
        out[j * 2 + 1] = c;
    }
}

// Single font pixels (64/80 columns).
EMU_INLINE void emit8x1(uint8_t* out, uint8_t bits, uint8_t fg, uint8_t bg)
{
    for (int j = 0; j < 8; j++) out[j] = (bits & (0x80 >> j)) ? fg : bg;
}

// CoCo-compatible text. MAME's low-res font is the ROM reordered so that VDG
// code 0 is '@' with rows shifted down by one; font_gime is in ASCII order and
// already has that row offset, so: code $00-$1F is index $40-$5F, $20-$3F stays.
// The row is used as it is. MC6847T1: GM0 selects lower case, inverted, for
// non-inverse codes; GM1 inverts all.
EMU_HOT void renderVdgText(const LineState& ls, const Memory& mem, uint8_t* out, const uint8_t* lut)
{
    const unsigned row = ls.rowInChar % 12;
    const uint8_t mode = ls.vdgMode;
    const bool css = mode & 0x08;
    const uint8_t textBg = lut[ls.palette[css ? 14 : 12] & 0x3F];
    const uint8_t textFg = lut[ls.palette[css ? 15 : 13] & 0x3F];
    const uint8_t sgBg = lut[ls.palette[8] & 0x3F];
    const uint8_t gm1Flip = (mode & 0x20) ? 0xFF : 0x00;
    const bool gm0 = mode & 0x10;

    out += kNarrowLeft;
    for (uint32_t i = 0; i < 32; i++, out += 16) {
        const uint8_t data = mem.readPhys(ls.addr + i);
        if (data & 0x80) {
            // Semigraphics 4: two bits per 6-line half, upper half first.
            const uint8_t cell = (row < 6) ? uint8_t(data >> 2) : data;
            const uint8_t bits = uint8_t(((cell & 2) ? 0xF0 : 0) | ((cell & 1) ? 0x0F : 0));
            emit8x2(out, bits, lut[ls.palette[(data >> 4) & 7] & 0x3F], sgBg);
        } else {
            const uint8_t code = data & 0x3F;
            const bool high = code < 0x20;
            uint8_t flip = (data & 0x40) ? 0xFF : 0x00;
            unsigned index = high ? code + 0x40u : code;
            if (gm0 && !(data & 0x40) && high) {
                index += 0x20;
                flip = 0xFF;
            }
            emit8x2(out, uint8_t(s_font[index * 12 + row] ^ flip ^ gm1Flip), textFg, textBg);
        }
    }
}

// GIME text. The hi-res font in MAME starts at row 0, one above font_gime's.
EMU_HOT void renderGimeText(const LineState& ls, const Memory& mem, uint8_t* out, const uint8_t* lut)
{
    const bool wide = ls.ff99 & 0x04;
    const bool hires = ls.ff99 & 0x10;
    const bool attributes = ls.ff99 & 0x01;
    const uint8_t row = ls.rowInChar;
    const int cols = hires ? (wide ? 80 : 64) : (wide ? 40 : 32);

    // Not a switch: its jump table would land in flash.
    const uint8_t lpr = ls.ff98 & 7;
    const int underlineRow = lpr == 3 ? 7 : (lpr == 4 || lpr == 5) ? 8 : lpr == 6 ? 9 : -1;

    uint32_t offset = uint32_t(ls.ff9f & 0x7F) * 2;
    uint8_t fg = lut[ls.palette[1] & 0x3F];
    uint8_t bg = lut[ls.palette[0] & 0x3F];
    if (!wide) out += kNarrowLeft;
    for (int i = 0; i < cols; i++) {
        const uint32_t a = ls.addr + (offset & 0xFF);   // wraps inside 256 bytes
        uint8_t c = mem.readPhys(a);
        bool underline = false;
        offset++;
        if (attributes) {
            uint8_t attr = mem.readPhys(a + 1);
            offset++;
            if ((attr & 0x80) && ls.blink) {
                c = 0x20;
                attr &= uint8_t(~0x40);
            }
            fg = lut[ls.palette[8 + ((attr >> 3) & 7)] & 0x3F];
            bg = lut[ls.palette[attr & 7] & 0x3F];
            underline = (attr & 0x40) && row == underlineRow;
        }
        uint8_t bits = 0;
        if (underline) bits = 0xFF;
        else if (row < 11) bits = s_font[(c & 0x7F) * 12u + row + 1];
        if (hires) {
            emit8x1(out, bits, fg, bg);
            out += 8;
        } else {
            emit8x2(out, bits, fg, bg);
            out += 16;
        }
    }
}

} // namespace

void renderInit() { memcpy(s_font, font_gime, sizeof s_font); }

EMU_HOT void renderLine(const LineState& ls, const Memory& mem, uint8_t* out, const uint8_t* lut)
{
    const uint8_t border = lut[ls.ff9a & 0x3F];
    const bool graphics = ls.cocoCompat ? (ls.vdgMode & 0x80) : (ls.ff98 & 0x80);
    if (ls.border || graphics) {        // graphics: Task 10
        fill(out, 0, kWidth, border);
        return;
    }
    // Only 40/80 columns fill the line (MAME's "wide"); FF99 bit2 is ignored in VDG.
    if (ls.cocoCompat || !(ls.ff99 & 0x04)) {
        fill(out, 0, kNarrowLeft, border);
        fill(out, kWidth - kNarrowLeft, kWidth, border);
    }
    if (ls.cocoCompat) renderVdgText(ls, mem, out, lut);
    else renderGimeText(ls, mem, out, lut);
}

} // namespace emu
