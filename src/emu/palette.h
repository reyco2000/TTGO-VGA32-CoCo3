// license:BSD-3-Clause
// copyright-holders:Nathan Woods, reyco
// Colour tables, from MAME trs/gime.cpp update_rgb_palette() and get_rgb_color().
#pragma once
#include <cstdint>

namespace emu {

// Identity 0..63, for tests. The platform supplies its own lut64 to renderLine,
// and can build it from gimeColorRgb().
const uint8_t* rgbPaletteLut();

// A 6-bit GIME colour (R1 G1 B1 R0 G0 B0) on an RGB monitor, as 0xRRGGBB.
constexpr uint32_t gimeColorRgb(int color)
{
    return uint32_t(((color >> 4) & 2) | ((color >> 2) & 1)) * 0x550000u |
           uint32_t(((color >> 3) & 2) | ((color >> 1) & 1)) * 0x005500u |
           uint32_t(((color >> 2) & 2) | ((color >> 0) & 1)) * 0x000055u;
}

} // namespace emu
