// license:BSD-3-Clause
// copyright-holders:Nathan Woods, reyco
// LineState + RAM -> 640 output pixels, after MAME trs/gime.cpp render_scanline()
// and devices/video/mc6847.h emit_mc6847_samples().
#pragma once
#include <cstdint>
#include "emu/config.h"
#include "emu/memory.h"
#include "emu/video_state.h"

namespace emu {

// Copies the font to internal RAM. Call once, before the first renderLine.
void renderInit();

// Runs in the VGA scanline callback: no allocation, no flash access once
// renderInit has run. lut64 and out640 must be in internal RAM there. Reads
// video RAM directly, unsynchronised with the emulation core.
EMU_HOT void renderLine(const LineState& ls, const Memory& mem, uint8_t* out640, const uint8_t* lut64);

} // namespace emu
