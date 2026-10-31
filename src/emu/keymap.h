// license:BSD-3-Clause
// copyright-holders:reyco
// PC key -> CoCo key(s) mapping (design spec 8.3). Platform-neutral: the
// platform layer converts its own key codes (fabgl::VirtualKey) to PcKey.
#pragma once
#include <cstdint>
#include "emu/keyboard.h"

namespace emu {

enum class PcKey : uint8_t {
  None = 0,
  A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
  D0, D1, D2, D3, D4, D5, D6, D7, D8, D9,
  // Punctuation by symbol (the character the PC key produced).
  EXCLAIM, QUOTEDBL, HASH, DOLLAR, PERCENT, AMPERSAND, QUOTE /* ' */,
  LEFTPAREN, RIGHTPAREN, ASTERISK, PLUS, EQUALS, COLON, SEMICOLON,
  COMMA, MINUS, PERIOD, SLASH, LESS, GREATER, QUESTION, AT,
  ESC, HOME, LALT, LCTRL, F1, F2, F3, F12,
  BACKSPACE, UP, DOWN, LEFT, RIGHT, ENTER, SPACE, LSHIFT, RSHIFT,
  // Nothing in symbol mode: the CoCo has no such keycaps. Positional mode needs them, as
  // the keys they sit on.
  CARET, UNDERSCORE, LEFTBRACKET, LEFTBRACE,
  Count
};

struct RowWrite { uint8_t row; uint8_t value; };
// Ordered row writes taking the matrix from cur to next (out holds up to 21).
int planKeyWrites(const uint8_t cur[7], const uint8_t next[7], RowWrite out[21]);

enum class KeyMapMode : uint8_t { Symbol, Positional };

// Written from core 0 only. Tracks what each held PC key pressed, so the CoCo
// key that went down is the one that comes up regardless of shift changes.
//
// Platform contract: send LSHIFT/RSHIFT keyDown/keyUp events as well as the
// pcShift flag. Shift from the flag only lasts while a non-shift key is held;
// shift from LSHIFT/RSHIFT lasts until their keyUp.
// SHIFT in the matrix: the newest held key that forces or suppresses shift
// decides; if none does, the real PC shift state (pcShift of the latest
// keyDown while keys are held, or LSHIFT/RSHIFT held) is passed through.
class KeyMapper {
 public:
  explicit KeyMapper(KeyMatrix& m);
  void setMode(KeyMapMode mode);
  void keyDown(PcKey k, bool pcShift);
  void keyUp(PcKey k);
  void releaseAll();  // clears matrix + internal state

 private:
  enum class Sh : uint8_t { Real, Force, Suppress };
  struct Held { bool down; CocoKey coco; Sh sh; uint32_t seq; };
  void rebuild();

  KeyMatrix& m_;
  KeyMapMode mode_ = KeyMapMode::Symbol;
  Held held_[static_cast<int>(PcKey::Count)];
  bool lshift_ = false, rshift_ = false, flagShift_ = false;
  uint32_t seq_ = 0;
};

}  // namespace emu
