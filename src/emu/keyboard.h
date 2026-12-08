// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/keyboard.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  CoCo keyboard matrix scan, derived from MAME mame/trs/coco.cpp
//  (refresh_keyboard_matrix). row[] bits are active-high (MAME is active-low).
// ============================================================================
#pragma once
#include <cstdint>

namespace emu {

// value = row*8 + col
enum class CocoKey : uint8_t {
  AT = 0, A, B, C, D, E, F, G,
  H, I, J, K, L, M, N, O,
  P, Q, R, S, T, U, V, W,
  X, Y, Z, UP, DOWN, LEFT, RIGHT, SPACE,
  K0, K1, K2, K3, K4, K5, K6, K7,
  K8, K9, COLON, SEMI, COMMA, MINUS, PERIOD, SLASH,
  ENTER, CLEAR, BREAK, ALT, CTRL, F1, F2, SHIFT
};

// Written by core 0, read by core 1 (single bytes).
struct KeyMatrix {
  volatile uint8_t row[7] = {0, 0, 0, 0, 0, 0, 0};
  void press(CocoKey k)   { uint8_t v = static_cast<uint8_t>(k); row[v >> 3] = row[v >> 3] | (1u << (v & 7)); }
  void release(CocoKey k) { uint8_t v = static_cast<uint8_t>(k); row[v >> 3] = row[v >> 3] & ~(1u << (v & 7)); }
  void clear() { for (int i = 0; i < 7; i++) row[i] = 0; }
};

struct ScanResult { uint8_t paIn; uint8_t pbIn; bool anyPressed; };

// paOut/pbOut: levels driven by PIA0 (1 = high). buttons: JoystickState::buttons,
// bits 0-3 = fire buttons pressed (active high), which pull PA0-PA3 low. paIn bit7
// (comparator) is left 0; the caller fills it.
ScanResult scanMatrix(const KeyMatrix& km, uint8_t paOut, uint8_t pbOut, uint8_t buttons);

}  // namespace emu
