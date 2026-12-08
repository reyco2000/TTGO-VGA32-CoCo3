// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/palette.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Colour tables, from MAME trs/gime.cpp update_rgb_palette(), get_rgb_color()
//  and get_composite_color().
// ============================================================================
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

// Nearest RRGGBB (2 bits each, what the VGA output has) of a 0xRRGGBB colour.
constexpr uint8_t rgb222(uint32_t rgb)
{
    return uint8_t(((((rgb >> 16) & 0xFF) * 3 + 127) / 255) << 4 |
                   ((((rgb >> 8) & 0xFF) * 3 + 127) / 255) << 2 |
                   ((rgb & 0xFF) * 3 + 127) / 255);
}

enum class MonitorType : uint8_t { RGB, Composite };

// A 6-bit GIME colour on a composite monitor, as 0xRRGGBB. FF98's phase invert
// and monochrome bits are not modelled.
uint32_t gimeColorComposite(int color);

// The RRGGBB cell (2 bits each) that shows each composite colour, for buildLut.
// Not plain rgb222(): that merges 0x2d2d2d and 0x747474, and 27 of the 64 in all.
// - The grey ramp 0/16/32/48 takes the four greys by rank: 00, 55, AA, FF.
// - The others, nearest to their cell first, each take the nearest cell that holds
//   no colour 12% of 255 or more away in Rec.601 luma. A free cell wins if it is at
//   most 25 levels further than a shared one.
// Deterministic. 46 distinct cells; the furthest colour is 0x747474 at 94 levels,
// the furthest other one 75.
void compositeCells(uint8_t* cells64);

// Fills lut64 for renderLine and gives the renderer the monitor's colours, for
// artifact mixing. rawColor(rgb222) points to the device pixel of that colour.
// Pass renderLine the lut64 of the last buildLut. Not for the scanline callback;
// while it runs the picture may tear, nothing worse.
void buildLut(MonitorType monitor, uint8_t* lut64, const uint8_t* (*rawColor)(uint8_t));

} // namespace emu
