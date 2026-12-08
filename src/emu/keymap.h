// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/keymap.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  PC key -> CoCo key(s) mapping (design spec 8.3). Platform-neutral: the
//  platform layer converts its own key codes (fabgl::VirtualKey) to PcKey.
// ============================================================================
#pragma once
#include <cstddef>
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
  // User-bound keys: Remap<i> types remap target i (see remapLabel). Contiguous.
  Remap0, Remap1, Remap2, Remap3, Remap4, Remap5, Remap6, Remap7, Remap8, Remap9,
  Remap10, Remap11, Remap12, Remap13, Remap14, Remap15, Remap16, Remap17, Remap18, Remap19,
  Remap20, Remap21, Remap22, Remap23, Remap24, Remap25, Remap26, Remap27, Remap28, Remap29,
  Remap30,
  Count
};

enum class KeyMapMode : uint8_t { Symbol, Positional };

// The CoCo keys a PC key can be bound to, in TTGO-VGA32-COCO's KM_CHARS order: 0-21 the
// symbols, 22-25 the arrows, 26 ALT, 27 CTRL, 28 CLEAR, 29 F1, 30 F2. A target that needs
// SHIFT forces it, one that must be unshifted suppresses it, the rest pass the real state.
constexpr int kRemapCount = 31;
const char* remapLabel(int i);  // "" if out of range

// What the key types on the CoCo in this mode, for the key test screen: "#" for a key that
// types it, "SHIFT+3" for a combo no remap target covers, "<label> (custom)" for a Remap
// key, "(nothing)" when it types nothing.
void describeKey(PcKey k, KeyMapMode mode, char* buf, size_t n);

struct RowWrite { uint8_t row; uint8_t value; };
// Ordered row writes taking the matrix from cur to next (out holds up to 21).
int planKeyWrites(const uint8_t cur[7], const uint8_t next[7], RowWrite out[21]);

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
