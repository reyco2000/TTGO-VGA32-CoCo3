// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/keyboard.cpp
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  CoCo keyboard matrix scan, derived from MAME mame/trs/coco.cpp
//  (refresh_keyboard_matrix).
// ============================================================================
#include "emu/keyboard.h"

namespace emu {

ScanResult scanMatrix(const KeyMatrix& km, uint8_t paOut, uint8_t pbOut, uint8_t buttons)
{
  uint8_t effectivePa = paOut & ~buttons;
  uint8_t pbIn = 0xFF;
  uint8_t paIn = 0x7F;
  uint8_t any = 0;
  for (unsigned i = 0; i < 7; i++) {
    uint8_t pressed = km.row[i];
    any |= pressed;
    if (!(effectivePa & (1u << i))) pbIn &= ~pressed;       // PA drives -> PB reads
    if (pressed & ~pbOut) paIn &= ~(1u << i);               // PB drives -> PA reads
  }
  paIn &= ~buttons;
  any |= buttons;
  return ScanResult{paIn, pbIn, any != 0};
}

}  // namespace emu
