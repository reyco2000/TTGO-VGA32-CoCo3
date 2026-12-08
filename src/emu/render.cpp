// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/render.cpp
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  After MAME trs/gime.cpp render_scanline(), emit_gime_text_samples(),
//  emit_gime_graphics_samples() and devices/video/mc6847.h character_map (MC6847T1
//  behaviour, as the GIME has), emit_mc6847_samples() and artifacter.
// ============================================================================
#include "emu/render.h"
#include <atomic>
#include <cstring>
#include "emu/font_gime.h"
#include "emu/palette.h"

#define EMU_INLINE inline __attribute__((always_inline))

namespace emu {

namespace {

// font_gime in RAM: const data is in flash on the board, which the scanline
// callback can't count on.
uint8_t s_font[sizeof font_gime];

// MAME artifacter::update_colors(), as 1/1000: how much of c1 each of the 14
// mixed colours takes, per channel R, G, B.
const uint16_t kArtifactFactors[14 * 3] = {
     157,    0,  157,
       0,  157,    0,
    1000,  824, 1000,
     824, 1000,  824,
     706,  236,  118,
       0,  197,  471,
    1000,  550,  393,
     275,  785, 1000,
       0,  500, 1000,
    1000,  500,    0,
    1000,  942,  785,
     393,  942, 1000,
     236,    0,    0,
       0,    0,  236,
};

// MAME artifact_correction: index = pixels x-2..x+3 as 6 bits, twice, plus which
// of the output pixels x and x+1. Value = index into the 16 artifact colours.
const uint8_t kArtifactCorrection[128] = {
     0,  0,   0,  0,   0,  6,   0,  2,
     5,  7,   5,  7,   1,  3,   1, 11,
     8,  6,   8, 14,   8,  9,   8,  9,
     4,  4,   4, 15,  12, 12,  12, 15,

     5, 13,   5, 13,  13,  0,  13,  2,
    10, 10,  10, 10,  10, 15,  10, 11,
     3,  1,   3,  1,  15,  9,  15,  9,
    11, 11,  11, 11,  15, 15,  15, 15,

    14,  0,  14,  0,  14,  6,  14,  2,
     0,  7,   0,  7,   1,  3,   1, 11,
     9,  6,   9, 14,   9,  9,   9,  9,
    15,  4,  15, 15,  12, 12,  12, 15,

     2, 13,   2, 13,   2,  0,   2,  2,
    10, 10,  10, 10,  10, 15,  10, 11,
    12,  1,  12,  1,  12,  9,  12,  9,
    15, 11,  15, 11,  15, 15,  15, 15,
};

// The same, in RAM.
uint16_t s_artifactFactors[14 * 3];
uint8_t  s_artifactCorrection[128];

uint8_t  s_monitorRgb[64][3];       // 8-bit R, G, B of each GIME colour
uint8_t  s_rawRgb222[64];           // device pixel of each RRGGBB colour
std::atomic<uint8_t> s_colorSpaceGen{0};
std::atomic<uint8_t> s_artifactMode{1};


constexpr int kWidth = 640;
constexpr int kNarrowLeft = 64;   // 512-pixel modes sit between 64 border pixels

// A line is written a word at a time: on the board, byte by byte is what takes a
// callback past its deadline. out640 is 4-byte aligned, and every pixel run here
// starts and ends on a word.
typedef uint32_t __attribute__((may_alias)) Word;

// Built in renderInit, little endian, leftmost pixel in the low byte. The bits are
// a font row's, highest first. Which bytes of a word get fg.
uint32_t s_mask1[16];   // from 4 bits, each a pixel
uint32_t s_mask2[4];    // from 2 bits, each two pixels

EMU_INLINE uint32_t solid(uint8_t c) { return c * 0x01010101u; }

EMU_INLINE void fill(uint8_t* out, int from, int to, uint8_t v)
{
    const uint32_t w = solid(v);
    Word* p = reinterpret_cast<Word*>(out + from);
    for (int i = 0; i < (to - from) / 4; i++) p[i] = w;
}

// need bytes of a line from addr. Most lines lie inside a block and this just points
// there, saving the block lookup per byte; a line across blocks gets copied into the
// caller's scratch. A horizontal offset makes a line wrap inside 256 bytes, plus one for
// an attribute byte: kLineWindow. Without one, only what the mode shows: asking for the
// window then would copy lines that don't cross, and with a 160 byte pitch two in a row,
// which was the worst callback of HSCREEN 2.
constexpr uint32_t kLineWindow = RenderScratch::kLineWindow;

// MAME record_scanline_res() reads (address | bank_512k) mod the RAM size, the bank
// being FF9B bits 3-0 times 512K. That bank is block-aligned, so ORing it into the block
// number of each byte is the same thing; blockPtr's mask is the modulo, which drops the
// bank at 512K and its bits 3-2 at 2 MB. No branch on the RAM size.
EMU_INLINE uint32_t bankBlocks(const LineState& ls) { return uint32_t(ls.bank) << 6; }

EMU_INLINE const uint8_t* lineBytes(const Memory& mem, const LineState& ls, uint32_t need, RenderScratch& sc)
{
    const uint32_t addr = ls.addr;
    const uint32_t bank = bankBlocks(ls);
    const uint32_t inBlock = addr & 0x1FFF;
    const uint8_t* first = mem.blockPtr((addr >> 13) | bank);
    if (inBlock + need <= 0x2000) return first + inBlock;
    // memcpy is in IRAM on the board (0x4009xxxx), and has no barrier per byte stored.
    const uint32_t head = 0x2000 - inBlock;
    memcpy(sc.lineCopy, first + inBlock, head);
    memcpy(sc.lineCopy + head, mem.blockPtr(((addr >> 13) + 1) | bank), need - head);
    return sc.lineCopy;
}

// Doubled font pixels (32/40 columns, VDG). fg and bg are solid().
EMU_INLINE void emit8x2(uint8_t* out, uint8_t bits, uint32_t fg, uint32_t bg)
{
    Word* p = reinterpret_cast<Word*>(out);
    const uint32_t diff = fg ^ bg;
    p[0] = bg ^ (diff & s_mask2[bits >> 6]);
    p[1] = bg ^ (diff & s_mask2[(bits >> 4) & 3]);
    p[2] = bg ^ (diff & s_mask2[(bits >> 2) & 3]);
    p[3] = bg ^ (diff & s_mask2[bits & 3]);
}

// Single font pixels (64/80 columns). fg and bg are solid().
EMU_INLINE void emit8x1(uint8_t* out, uint8_t bits, uint32_t fg, uint32_t bg)
{
    Word* p = reinterpret_cast<Word*>(out);
    const uint32_t diff = fg ^ bg;
    p[0] = bg ^ (diff & s_mask1[bits >> 4]);
    p[1] = bg ^ (diff & s_mask1[bits & 15]);
}

// CoCo-compatible text. MAME's low-res font is the ROM reordered so that VDG
// code 0 is '@' with rows shifted down by one; font_gime is in ASCII order and
// already has that row offset, so: code $00-$1F is index $40-$5F, $20-$3F stays.
// The row is used as it is. MC6847T1: GM0 selects lower case, inverted, for
// non-inverse codes; GM1 inverts all.
EMU_HOT void renderVdgText(const LineState& ls, const Memory& mem, uint8_t* out, const uint8_t* lut, RenderScratch& sc)
{
    const unsigned row = ls.rowInChar % 12;
    const uint8_t mode = ls.vdgMode;
    const bool css = mode & 0x08;
    const uint32_t textBg = solid(lut[ls.palette[css ? 14 : 12] & 0x3F]);
    const uint32_t textFg = solid(lut[ls.palette[css ? 15 : 13] & 0x3F]);
    const uint32_t sgBg = solid(lut[ls.palette[8] & 0x3F]);
    const uint8_t gm1Flip = (mode & 0x20) ? 0xFF : 0x00;
    const bool gm0 = mode & 0x10;

    const uint8_t* bytes = lineBytes(mem, ls, 32, sc);
    out += kNarrowLeft;
    for (uint32_t i = 0; i < 32; i++, out += 16) {
        const uint8_t data = bytes[i];
        if (data & 0x80) {
            // Semigraphics 4: two bits per 6-line half, upper half first.
            const uint8_t cell = (row < 6) ? uint8_t(data >> 2) : data;
            const uint8_t bits = uint8_t(((cell & 2) ? 0xF0 : 0) | ((cell & 1) ? 0x0F : 0));
            emit8x2(out, bits, solid(lut[ls.palette[(data >> 4) & 7] & 0x3F]), sgBg);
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
EMU_HOT void renderGimeText(const LineState& ls, const Memory& mem, uint8_t* out, const uint8_t* lut, RenderScratch& sc)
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
    uint32_t fg = solid(lut[ls.palette[1] & 0x3F]);
    uint32_t bg = solid(lut[ls.palette[0] & 0x3F]);
    const uint8_t* bytes = lineBytes(mem, ls, offset ? kLineWindow : uint32_t(cols) * (attributes ? 2 : 1), sc);
    if (!wide) out += kNarrowLeft;
    for (int i = 0; i < cols; i++) {
        const uint32_t a = offset & 0xFF;   // wraps inside 256 bytes
        uint8_t c = bytes[a];
        bool underline = false;
        offset++;
        if (attributes) {
            uint8_t attr = bytes[a + 1];
            offset++;
            if ((attr & 0x80) && ls.blink) {
                c = 0x20;
                attr &= uint8_t(~0x40);
            }
            fg = solid(lut[ls.palette[8 + ((attr >> 3) & 7)] & 0x3F]);
            bg = solid(lut[ls.palette[attr & 7] & 0x3F]);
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

// Bits bits of each byte, highest first, pick a whole word of t, stored Reps times. No
// branch but the one per byte.
template <int Bits, int Reps>
EMU_INLINE void emitWords(Word* p, const uint8_t* line, uint32_t offset, int bytes, const uint32_t* t)
{
    constexpr int kChunks = 8 / Bits;
    constexpr uint32_t kMask = (1u << Bits) - 1;
    for (int i = 0; i < bytes; i++, p += kChunks * Reps) {
        const uint32_t data = line[(offset + i) & 0xFF];
#pragma GCC unroll 8
        for (int j = 0; j < kChunks; j++) {
            const uint32_t v = t[(data >> (8 - Bits * (j + 1))) & kMask];
#pragma GCC unroll 4
            for (int k = 0; k < Reps; k++) p[j * Reps + k] = v;
        }
    }
}

// MAME emit_graphics(), from the 256-byte window that record_scanline_res() reads.
// The (bpp, xscale) pairs there are, from renderGimeGraphics and renderVdgGraphics:
//   bpp 1: x1 x2 x4        bpp 2: x1 x2 x4 x8        bpp 4: x2 x4 x8 x16
// Each has a loop with no branch per pixel. Not inlined: two callers, one copy in IRAM.
EMU_HOT __attribute__((noinline)) void emitGraphics(const LineState& ls, const Memory& mem, uint8_t* out,
                                                    uint32_t offset, int bytes, int bpp, int xscale,
                                                    const uint8_t* colors, RenderScratch& sc)
{
    Word* p = reinterpret_cast<Word*>(out);

    // One pixel as it goes into a word, or as a whole word.
    const uint32_t scale = xscale == 1 ? 0x01u : xscale == 2 ? 0x0101u : 0x01010101u;
    uint32_t rep[16];
    for (int i = 0; i < (1 << bpp); i++) rep[i] = colors[i] * scale;

    const uint8_t* line = lineBytes(mem, ls, offset ? kLineWindow : uint32_t(bytes), sc);

    // A byte is a word (160 bytes a line): from rep directly, as a 256-entry table
    // would cost more to build than the line.
    if (bpp == 4 && xscale == 2) {
        for (int i = 0; i < bytes; i++) {
            const uint8_t data = line[(offset + i) & 0xFF];
            p[i] = rep[data >> 4] | (rep[data & 15] << 16);
        }
        return;
    }
    if (bpp == 2 && xscale == 1) {
        for (int i = 0; i < bytes; i++) {
            const uint8_t data = line[(offset + i) & 0xFF];
            p[i] = rep[data >> 6] | (rep[(data >> 4) & 3] << 8) | (rep[(data >> 2) & 3] << 16) | (rep[data & 3] << 24);
        }
        return;
    }

    // The rest: a table of whole words, one per 1, 2 or 4 bits of a byte. Below x4 a
    // pixel is less than a word, so two entries go side by side until one fills a word:
    // bpp 1 x1 twice (2 -> 4 -> 16 entries), bpp 1 x2 and bpp 2 x2 (gshell) once (to 4 and
    // 16). Only the entries the mode uses are built. From x8 a pixel is 2 or 4 words.
    uint32_t pair[16];
    const uint32_t* t = rep;
    int bits = bpp;
    for (int width = xscale * 8; width < 32; width *= 2) {
        uint32_t* const u = t == rep ? pair : rep;
        const uint32_t n = 1u << bits;
        for (uint32_t hi = 0; hi < n; hi++) {
            const uint32_t left = t[hi];
            for (uint32_t lo = 0; lo < n; lo++) u[hi << bits | lo] = left | t[lo] << width;
        }
        t = u;
        bits *= 2;
    }
    const int reps = xscale >= 8 ? xscale / 4 : 1;
    if (bits == 4) {
        if (reps == 1) emitWords<4, 1>(p, line, offset, bytes, t);
        else if (reps == 2) emitWords<4, 2>(p, line, offset, bytes, t);
        else emitWords<4, 4>(p, line, offset, bytes, t);
    } else if (bits == 2) {
        if (reps == 1) emitWords<2, 1>(p, line, offset, bytes, t);
        else emitWords<2, 2>(p, line, offset, bytes, t);
    } else {
        emitWords<1, 1>(p, line, offset, bytes, t);
    }
}

// The switch in MAME update_screen(), as arithmetic: FF99 bits 4-3 double the
// bytes per line. Bits 1-0 are bits per pixel, 1 2 4 4, or 2 2 4 4 at 128 and
// 160 bytes. xscale then fills the line.
EMU_HOT void renderGimeGraphics(const LineState& ls, const Memory& mem, uint8_t* out, const uint8_t* lut, RenderScratch& sc)
{
    const bool wide = ls.ff99 & 0x04;
    const unsigned res = (ls.ff99 >> 3) & 3;
    const unsigned depth = ls.ff99 & 3;
    const int bytes = (wide ? 20 : 16) << res;
    const int bpp = depth >= 2 ? 4 : (depth == 1 || res == 3) ? 2 : 1;
    const int xscale = (32 >> res) / (8 / bpp);

    uint8_t colors[16];
    for (int i = 0; i < (1 << bpp); i++) colors[i] = lut[ls.palette[i] & 0x3F];
    emitGraphics(ls, mem, wide ? out : out + kNarrowLeft, uint32_t(ls.ff9f & 0x7F) * 2, bytes, bpp, xscale, colors, sc);
}

// The 14 mixed colours of MAME artifacter::update_colors(), for the 2 bits per
// channel the output has. Integer: libgcc's soft float is in flash.
EMU_HOT void mixArtifactColors(uint8_t mode, uint8_t c0, uint8_t c1, uint8_t* colors)
{
    const uint8_t* a = s_monitorRgb[c0];
    const uint8_t* b = s_monitorRgb[c1];
    for (unsigned i = 1; i <= 14; i++) {
        const uint16_t* f = &s_artifactFactors[((i - 1) ^ (mode & 1)) * 3];
        unsigned rgb = 0;
        for (int ch = 0; ch < 3; ch++) {
            const uint32_t v = (a[ch] * (1000u - f[ch]) + b[ch] * uint32_t(f[ch]) + 500) / 1000;
            rgb = (rgb << 2) | ((v * 3 + 127) / 255);
        }
        colors[i] = s_rawRgb222[rgb];
    }
}

// PMODE 4. MAME artifacter::process_artifacts() rewrites the finished line; this
// goes straight from the bytes. Its window of pixels x-2..x+3 reaches into the
// border on both sides, and a border pixel counts as set if it equals c1.
EMU_HOT void renderArtifacted(const LineState& ls, const Memory& mem, uint8_t* out, const uint8_t* lut, uint8_t mode,
                              RenderScratch& sc)
{
    const bool css = ls.vdgMode & 0x08;
    const uint8_t c0 = ls.palette[css ? 10 : 8] & 0x3F;
    const uint8_t c1 = ls.palette[css ? 11 : 9] & 0x3F;
    const uint32_t key = uint32_t(mode) << 24 | uint32_t(s_colorSpaceGen.load(std::memory_order_acquire)) << 16 |
                         uint32_t(c0) << 8 | c1;
    // Per scratch: the key carries the colour-space generation, so a new monitor or
    // setArtifactColorSpace remixes each caller's table at its next use.
    uint8_t* const colors = sc.artifactColors;
    if (key != sc.artifactKey) {
        mixArtifactColors(mode, c0, c1, colors);
        sc.artifactKey = key;
    }
    colors[0] = lut[c0];
    colors[15] = lut[c1];

    const uint8_t borderBits = (ls.ff9a & 0x3F) == c1 ? 0xFF : 0x00;
    uint32_t prev = borderBits & 3;
    const uint32_t bank = bankBlocks(ls) << 13;     // as lineBytes: ORed, then mod the RAM size
    uint32_t cur = mem.readPhys(ls.addr | bank);
    for (int i = 0; i < 32; i++) {
        const uint32_t next = i < 31 ? mem.readPhys((ls.addr + i + 1) | bank) : uint32_t(borderBits);
        const uint32_t window = (prev << 16) | (cur << 8) | next;
        for (int shift = 12; shift >= 6; shift -= 2) {
            const unsigned v = ((window >> shift) & 0x3F) * 2;
            const uint8_t p0 = colors[s_artifactCorrection[v]];
            const uint8_t p1 = colors[s_artifactCorrection[v + 1]];
            *reinterpret_cast<Word*>(out) = p0 * 0x0101u | uint32_t(p1) * 0x01010000u;
            out += 4;
        }
        prev = cur & 3;
        cur = next;
    }
}

// MAME emit_mc6847_samples() and its callers: GM0 set means 1 bit per pixel.
// The sized modes take 16 bytes per line with SAM V0 set, others always 32.
EMU_HOT void renderVdgGraphics(const LineState& ls, const Memory& mem, uint8_t* out, const uint8_t* lut, RenderScratch& sc)
{
    const uint8_t gm = (ls.vdgMode >> 4) & 7;
    const bool css = ls.vdgMode & 0x08;
    out += kNarrowLeft;
    const uint8_t mode = s_artifactMode.load(std::memory_order_relaxed);
    if (gm == 7 && mode) {
        renderArtifacted(ls, mem, out, lut, mode, sc);
        return;
    }
    const bool sized = gm == 0 || ((gm & 1) && gm != 7);
    const int bytes = (sized && (ls.vdgMode & 1)) ? 16 : 32;
    const int bpp = (gm & 1) ? 1 : 2;
    const int base = bpp == 1 ? (css ? 10 : 8) : (css ? 4 : 0);
    uint8_t colors[4];
    for (int i = 0; i < (1 << bpp); i++) colors[i] = lut[ls.palette[base + i] & 0x3F];
    emitGraphics(ls, mem, out, 0, bytes, bpp, (512 / bytes) / (8 / bpp), colors, sc);
}

} // namespace

void setArtifactMode(uint8_t mode) { s_artifactMode.store(mode, std::memory_order_relaxed); }
uint8_t artifactMode() { return s_artifactMode.load(std::memory_order_relaxed); }

void setArtifactColorSpace(const uint32_t* rgb64, const uint8_t* raw64)
{
    for (int c = 0; c < 64; c++) {
        s_monitorRgb[c][0] = uint8_t(rgb64[c] >> 16);
        s_monitorRgb[c][1] = uint8_t(rgb64[c] >> 8);
        s_monitorRgb[c][2] = uint8_t(rgb64[c]);
    }
    memcpy(s_rawRgb222, raw64, 64);
    s_colorSpaceGen.fetch_add(1, std::memory_order_release);
}

void renderInit()
{
    memcpy(s_font, font_gime, sizeof s_font);
    memcpy(s_artifactFactors, kArtifactFactors, sizeof s_artifactFactors);
    memcpy(s_artifactCorrection, kArtifactCorrection, sizeof s_artifactCorrection);
    for (unsigned v = 0; v < 16; v++) {
        s_mask1[v] = ((v & 8) ? 0x000000FFu : 0) | ((v & 4) ? 0x0000FF00u : 0) |
                     ((v & 2) ? 0x00FF0000u : 0) | ((v & 1) ? 0xFF000000u : 0);
    }
    for (unsigned v = 0; v < 4; v++) s_mask2[v] = ((v & 2) ? 0x0000FFFFu : 0) | ((v & 1) ? 0xFFFF0000u : 0);

    // rgbPaletteLut's world, where a device pixel is the GIME colour itself.
    uint32_t rgb[64];
    uint8_t raw[64];
    for (int c = 0; c < 64; c++) {
        rgb[c] = gimeColorRgb(c);
        raw[rgb222(rgb[c])] = uint8_t(c);
    }
    setArtifactColorSpace(rgb, raw);
    setArtifactMode(1);
}

EMU_HOT void renderLine(const LineState& ls, const Memory& mem, uint8_t* out, const uint8_t* lut, RenderScratch& sc)
{
    const uint8_t border = lut[ls.ff9a & 0x3F];
    if (ls.border) {
        fill(out, 0, kWidth, border);
        return;
    }
    // Only 40/80 columns fill the line (MAME's "wide"); FF99 bit2 is ignored in VDG.
    if (ls.cocoCompat || !(ls.ff99 & 0x04)) {
        fill(out, 0, kNarrowLeft, border);
        fill(out, kWidth - kNarrowLeft, kWidth, border);
    }
    if (ls.cocoCompat) {
        if (ls.vdgMode & 0x80) renderVdgGraphics(ls, mem, out, lut, sc);
        else renderVdgText(ls, mem, out, lut, sc);
    } else if (ls.ff98 & 0x80) {
        renderGimeGraphics(ls, mem, out, lut, sc);
    } else {
        renderGimeText(ls, mem, out, lut, sc);
    }
}

} // namespace emu
