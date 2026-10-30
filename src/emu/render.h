// license:BSD-3-Clause
// copyright-holders:Nathan Woods, reyco
// LineState + RAM -> 640 output pixels, after MAME trs/gime.cpp render_scanline()
// and devices/video/mc6847.h emit_mc6847_samples() and artifacter.
#pragma once
#include <cstdint>
#include "emu/config.h"
#include "emu/memory.h"
#include "emu/video_state.h"

namespace emu {

// Copies the font and artifact tables to internal RAM, and resets to an RGB
// monitor with artifacting in phase A (MAME's default). Call once, before the
// first renderLine and before buildLut or setArtifactMode.
void renderInit();

// Runs in the VGA scanline callback: no allocation, no flash access once
// renderInit has run. lut64 and out640 must be in internal RAM there. out640 must
// be 4-byte aligned. Reads video RAM directly, unsynchronised with the emulation
// core.
EMU_HOT void renderLine(const LineState& ls, const Memory& mem, uint8_t* out640, const uint8_t* lut64);

// PMODE 4 (legacy video only) NTSC artifact colours: 0 off, 1 phase A (MAME's
// "Standard"), 2 phase B ("Reverse"). Safe to call while lines are rendering.
void setArtifactMode(uint8_t mode);

// For buildLut: what the artifact mixer starts from. rgb64 is the 0xRRGGBB of
// each GIME colour, raw64 the device pixel of each RRGGBB colour.
void setArtifactColorSpace(const uint32_t* rgb64, const uint8_t* raw64);

} // namespace emu
