// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/joystick.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Joystick state and comparator, from MAME mame/trs/coco.cpp
//  (coco_joy_handler::evaluate_comparator).
// ============================================================================
#pragma once
#include <cstdint>

namespace emu {

struct JoystickState {
  volatile uint8_t axis[4];   // RX, RY, LX, LY, 0..63
  volatile uint8_t buttons;   // MAME button_status: bit0 right fire 1, bit1 left fire 1, bit2 right fire 2, bit3 left fire 2
};

// 6-bit DAC vs axis value; MAME: joy_val >= dac.
inline bool joyComparator(uint8_t dac6, uint8_t axisValue) { return axisValue >= dac6; }

}  // namespace emu
