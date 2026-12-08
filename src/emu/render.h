// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/render.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  LineState + RAM -> 640 output pixels, after MAME trs/gime.cpp render_scanline()
//  and devices/video/mc6847.h emit_mc6847_samples() and artifacter.
// ============================================================================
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

// What renderLine writes as it goes, one per caller: two callers that can interrupt
// each other (the VGA interrupt and a task taking a screenshot on the same core) each
// pass their own. Zero-initialised is the starting state.
struct RenderScratch {
    // A line that crosses an 8 KB block, copied whole. A horizontal offset makes a line
    // wrap inside 256 bytes, plus one for an attribute byte.
    static constexpr uint32_t kLineWindow = 257;
    uint8_t lineCopy[kLineWindow];
    // PMODE 4 artifact colours, device pixels: 0 is c0, 15 is c1. Valid while
    // artifactKey (mode, colour-space generation, c0, c1) matches; 0 never does, as its
    // mode is non-zero when in use.
    uint8_t artifactColors[16];
    uint32_t artifactKey;
};

// Runs in the VGA scanline callback: no allocation, no flash access once
// renderInit has run. lut64, out640 and scratch must be in internal RAM there.
// out640 must be 4-byte aligned. Reads video RAM directly, unsynchronised with the
// emulation core.
EMU_HOT void renderLine(const LineState& ls, const Memory& mem, uint8_t* out640, const uint8_t* lut64,
                        RenderScratch& scratch);

// PMODE 4 (legacy video only) NTSC artifact colours: 0 off, 1 phase A (MAME's
// "Standard"), 2 phase B ("Reverse"). Safe to call while lines are rendering.
void setArtifactMode(uint8_t mode);
uint8_t artifactMode();     // the last setArtifactMode (renderInit: 1)

// For buildLut: what the artifact mixer starts from. rgb64 is the 0xRRGGBB of
// each GIME colour, raw64 the device pixel of each RRGGBB colour.
void setArtifactColorSpace(const uint32_t* rgb64, const uint8_t* raw64);

} // namespace emu
