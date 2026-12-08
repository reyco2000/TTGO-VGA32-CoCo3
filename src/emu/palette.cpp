// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/palette.cpp
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Colour tables, from MAME trs/gime.cpp update_rgb_palette(), get_rgb_color()
//  and get_composite_color().
// ============================================================================
#include "emu/palette.h"
#include "emu/render.h"
#include <cmath>

namespace emu {

const uint8_t* rgbPaletteLut()
{
    static const uint8_t identity[64] = {
         0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15,
        16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
        32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
        48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63,
    };
    return identity;
}

uint32_t gimeColorComposite(int color)
{
    static const uint32_t composite[64] = {
        0x000000, 0x004c00, 0x004300, 0x0a3100, 0x2f1b00, 0x550100, 0x6c0000, 0x770006,
        0x71004b, 0x5c008b, 0x3b00b8, 0x1100ca, 0x001499, 0x002c62, 0x004011, 0x004b00,
        0x2d2d2d, 0x069800, 0x288f00, 0x537d00, 0x786700, 0xa04c00, 0xb63402, 0xc3224c,
        0xbd1693, 0xa814d5, 0x881cfe, 0x5e2cff, 0x105ee9, 0x0076b2, 0x008b60, 0x009618,
        0x747474, 0x41d714, 0x62cf00, 0x8ebd00, 0xb4a700, 0xdd8c01, 0xf5733a, 0xfe6085,
        0xfd53ce, 0xe950ff, 0xc958ff, 0x9e67ff, 0x4e9aff, 0x36b3f7, 0x26c9a3, 0x2bd558,
        0xfdfdfe, 0x88e85a, 0xa1e03f, 0xbed238, 0xd8c342, 0xf1b161, 0xfea08d, 0xfe95bf,
        0xfd8ef1, 0xef8eff, 0xd895ff, 0xb9a1ff, 0x86c4ff, 0x78d4f2, 0x71e2b6, 0xffffff,
    };
    return composite[color & 0x3F];
}

namespace {

// Rec.601 luma, in thousandths of a level.
int32_t luma1000(int r, int g, int b) { return 299 * r + 587 * g + 114 * b; }

int32_t cellLevel(int cell, int shift) { return ((cell >> shift) & 3) * 85; }

uint32_t distance2(uint32_t rgb, int cell)
{
    const int32_t dr = int32_t((rgb >> 16) & 0xFF) - cellLevel(cell, 4);
    const int32_t dg = int32_t((rgb >> 8) & 0xFF) - cellLevel(cell, 2);
    const int32_t db = int32_t(rgb & 0xFF) - cellLevel(cell, 0);
    return uint32_t(dr * dr + dg * dg + db * db);
}

} // namespace

void compositeCells(uint8_t* cells)
{
    // Two colours whose luma differs by this much never share a cell: 12% of 255.
    constexpr int32_t kLumaApart = 30600;
    // A free cell wins over a shared one that is up to this much nearer, in levels.
    constexpr double kFreeBonus = 25.0;

    int32_t luma[64];
    uint32_t nearest[64];
    for (int c = 0; c < 64; c++) {
        const uint32_t rgb = gimeColorComposite(c);
        luma[c] = luma1000(int(rgb >> 16) & 0xFF, int(rgb >> 8) & 0xFF, int(rgb) & 0xFF);
        nearest[c] = UINT32_MAX;
        for (int k = 0; k < 64; k++)
            if (distance2(rgb, k) < nearest[c]) nearest[c] = distance2(rgb, k);
    }

    int32_t lo[64], hi[64];         // luma range of the colours in each cell
    bool used[64] = {};
    // Puts colour c in cell k and widens the cell's luma range [lo, hi] to take it in. The
    // first colour in a cell (used[k] false) sets both ends, since lo/hi are uninitialised.
    auto place = [&](int c, int k) {
        cells[c] = uint8_t(k);
        lo[k] = used[k] && lo[k] < luma[c] ? lo[k] : luma[c];
        hi[k] = used[k] && hi[k] > luma[c] ? hi[k] : luma[c];
        used[k] = true;
    };

    // The grey ramp, by rank: 000000 2d2d2d 747474 fdfdfe.
    static const uint8_t kGreys[4][2] = {{0, 0x00}, {16, 0x15}, {32, 0x2A}, {48, 0x3F}};
    bool done[64] = {};
    for (const auto& g : kGreys) {
        place(g[0], g[1]);
        done[g[0]] = true;
    }

    // The rest, the colour nearest to its cell first (ties by index).
    uint8_t order[60];
    int n = 0;
    for (int c = 0; c < 64; c++)
        if (!done[c]) order[n++] = uint8_t(c);
    for (int i = 1; i < n; i++) {
        const uint8_t c = order[i];
        int j = i;
        for (; j > 0 && nearest[order[j - 1]] > nearest[c]; j--) order[j] = order[j - 1];
        order[j] = c;
    }

    for (int i = 0; i < n; i++) {
        const int c = order[i];
        const uint32_t rgb = gimeColorComposite(c);
        int best = -1;
        double bestCost = 0;
        for (int k = 0; k < 64; k++) {
            if (used[k] && (luma[c] - lo[k] >= kLumaApart || hi[k] - luma[c] >= kLumaApart)) continue;
            const double cost = std::sqrt(double(distance2(rgb, k))) + (used[k] ? kFreeBonus : 0.0);
            if (best < 0 || cost < bestCost) {
                best = k;
                bestCost = cost;
            }
        }
        place(c, best);         // best >= 0: 64 cells for 64 colours, so a free one is left
    }
}

void buildLut(MonitorType monitor, uint8_t* lut64, const uint8_t* (*rawColor)(uint8_t))
{
    uint32_t rgb[64];
    uint8_t raw[64];
    for (int i = 0; i < 64; i++) raw[i] = *rawColor(uint8_t(i));
    uint8_t cells[64];
    if (monitor == MonitorType::Composite) compositeCells(cells);
    for (int c = 0; c < 64; c++) {
        rgb[c] = monitor == MonitorType::Composite ? gimeColorComposite(c) : gimeColorRgb(c);
        lut64[c] = raw[monitor == MonitorType::Composite ? cells[c] : rgb222(rgb[c])];
    }
    setArtifactColorSpace(rgb, raw);
}

} // namespace emu
