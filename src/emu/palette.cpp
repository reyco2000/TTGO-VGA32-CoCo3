// license:BSD-3-Clause
// copyright-holders:Nathan Woods, reyco
#include "emu/palette.h"
#include "emu/render.h"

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

void buildLut(MonitorType monitor, uint8_t* lut64, const uint8_t* (*rawColor)(uint8_t))
{
    uint32_t rgb[64];
    uint8_t raw[64];
    for (int i = 0; i < 64; i++) raw[i] = *rawColor(uint8_t(i));
    for (int c = 0; c < 64; c++) {
        rgb[c] = monitor == MonitorType::Composite ? gimeColorComposite(c) : gimeColorRgb(c);
        lut64[c] = raw[rgb222(rgb[c])];
    }
    setArtifactColorSpace(rgb, raw);
}

} // namespace emu
