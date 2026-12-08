// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/kbd_layouts.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The FabGL keyboard layouts behind the F3 menu's Keyboard Language row. KbdLang, its names
//  and its codes are in input_logic.h, which the host tests build.
// ============================================================================
#pragma once
#include "platform/input_logic.h"

namespace fabgl { struct KeyboardLayout; }

// Never null: an out-of-range language gives the US layout.
const fabgl::KeyboardLayout* kbdLayout(emu::KbdLang lang);
