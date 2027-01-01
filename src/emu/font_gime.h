// license:GPL-3.0-or-later
// copyright-holders:Ciaran Anscomb
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/font_gime.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  GIME character font, copied unchanged from XRoar.
// ============================================================================

// GIME character font, copied unchanged from XRoar, a Dragon and Tandy 8-bit
// computer emulator: src/tcc1014/font-gime.c, generated there by font2c.
// XRoar is Copyright 2003-2026 Ciaran Anscomb <xroar@6809.org.uk>.
//
// This file is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 3 of the License, or (at your option) any later
// version. See LICENSE. It is what makes the combined firmware GPL; the project's
// own files are BSD-3-Clause, see LICENSES/BSD-3-Clause.txt.
#pragma once

namespace emu {

// 128 characters x 12 rows, MSB is the left pixel, dots in bits 6-2. Rows 1-8
// hold the glyph, which is what the VDG-compatible modes want directly; see
// render.cpp for the row and character mapping of each mode.
extern const unsigned char font_gime[1536];

} // namespace emu
