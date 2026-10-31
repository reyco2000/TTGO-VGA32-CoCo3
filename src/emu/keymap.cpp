// license:BSD-3-Clause
// copyright-holders:reyco
// Mapped by CoCo keycap legends (CoCo 3 keyboard): shift+1..9 = ! " # $ % & ' ( ),
// shift+: = *, shift+- = =, shift+; = +, shift+, . / = < > ?.
#include "emu/keymap.h"

namespace emu {

namespace {
enum class S : uint8_t { Real, Force, Suppress };
struct Map { bool valid; CocoKey coco; S sh; };

Map none() { return {false, CocoKey::AT, S::Real}; }

Map symbolMap(PcKey k)
{
  int v = static_cast<int>(k);
  int a = static_cast<int>(PcKey::A), z = static_cast<int>(PcKey::Z);
  int d0 = static_cast<int>(PcKey::D0), d9 = static_cast<int>(PcKey::D9);
  if (v >= a && v <= z)
    return {true, static_cast<CocoKey>(static_cast<int>(CocoKey::A) + v - a), S::Real};
  if (v >= d0 && v <= d9)
    return {true, static_cast<CocoKey>(static_cast<int>(CocoKey::K0) + v - d0), S::Real};
  switch (k) {
    case PcKey::EXCLAIM:    return {true, CocoKey::K1, S::Force};
    case PcKey::QUOTEDBL:   return {true, CocoKey::K2, S::Force};
    case PcKey::HASH:       return {true, CocoKey::K3, S::Force};
    case PcKey::DOLLAR:     return {true, CocoKey::K4, S::Force};
    case PcKey::PERCENT:    return {true, CocoKey::K5, S::Force};
    case PcKey::AMPERSAND:  return {true, CocoKey::K6, S::Force};
    case PcKey::QUOTE:      return {true, CocoKey::K7, S::Force};
    case PcKey::LEFTPAREN:  return {true, CocoKey::K8, S::Force};
    case PcKey::RIGHTPAREN: return {true, CocoKey::K9, S::Force};
    case PcKey::ASTERISK:   return {true, CocoKey::COLON, S::Force};
    case PcKey::PLUS:       return {true, CocoKey::SEMI, S::Force};
    case PcKey::EQUALS:     return {true, CocoKey::MINUS, S::Force};
    case PcKey::LESS:       return {true, CocoKey::COMMA, S::Force};
    case PcKey::GREATER:    return {true, CocoKey::PERIOD, S::Force};
    case PcKey::QUESTION:   return {true, CocoKey::SLASH, S::Force};
    case PcKey::COLON:      return {true, CocoKey::COLON, S::Suppress};
    case PcKey::SEMICOLON:  return {true, CocoKey::SEMI, S::Suppress};
    case PcKey::AT:         return {true, CocoKey::AT, S::Suppress};
    case PcKey::COMMA:      return {true, CocoKey::COMMA, S::Suppress};
    case PcKey::PERIOD:     return {true, CocoKey::PERIOD, S::Suppress};
    case PcKey::SLASH:      return {true, CocoKey::SLASH, S::Suppress};
    case PcKey::MINUS:      return {true, CocoKey::MINUS, S::Suppress};
    case PcKey::ESC:        return {true, CocoKey::BREAK, S::Real};
    case PcKey::HOME:       return {true, CocoKey::CLEAR, S::Real};
    case PcKey::LALT:       return {true, CocoKey::ALT, S::Real};
    case PcKey::LCTRL:      return {true, CocoKey::CTRL, S::Real};
    case PcKey::F1:         return {true, CocoKey::F1, S::Real};
    case PcKey::F2:         return {true, CocoKey::F2, S::Real};
    case PcKey::BACKSPACE:  return {true, CocoKey::LEFT, S::Real};
    case PcKey::UP:         return {true, CocoKey::UP, S::Real};
    case PcKey::DOWN:       return {true, CocoKey::DOWN, S::Real};
    case PcKey::LEFT:       return {true, CocoKey::LEFT, S::Real};
    case PcKey::RIGHT:      return {true, CocoKey::RIGHT, S::Real};
    case PcKey::ENTER:      return {true, CocoKey::ENTER, S::Real};
    case PcKey::SPACE:      return {true, CocoKey::SPACE, S::Real};
    default:                return none();
  }
}

// Positional: the PC key at a position acts as the CoCo key there, with the
// real shift state. Keys not listed fall back to the symbol mapping. As MAME
// coco12.cpp lays it out: the CoCo's number row ends 0 : -, so PC - is : (and shift
// is *), PC = is - (and shift is =), and @ is on PC [.
Map positionalMap(PcKey k)
{
  switch (k) {
    case PcKey::QUOTE:     return {true, CocoKey::K7, S::Real};
    case PcKey::SEMICOLON: return {true, CocoKey::SEMI, S::Real};
    case PcKey::COMMA:     return {true, CocoKey::COMMA, S::Real};
    case PcKey::PERIOD:    return {true, CocoKey::PERIOD, S::Real};
    case PcKey::SLASH:     return {true, CocoKey::SLASH, S::Real};
    case PcKey::MINUS:     return {true, CocoKey::COLON, S::Real};
    case PcKey::EQUALS:    return {true, CocoKey::MINUS, S::Real};
    case PcKey::LEFTBRACKET: return {true, CocoKey::AT, S::Real};
    default:               return symbolMap(k);
  }
}
}  // namespace

KeyMapper::KeyMapper(KeyMatrix& m) : m_(m)
{
  for (auto& h : held_) h = Held{false, CocoKey::AT, Sh::Real, 0};
}

void KeyMapper::setMode(KeyMapMode mode) { mode_ = mode; }

void KeyMapper::keyDown(PcKey k, bool pcShift)
{
  if (k == PcKey::LSHIFT || k == PcKey::RSHIFT) {
    (k == PcKey::LSHIFT ? lshift_ : rshift_) = true;
    rebuild();
    return;
  }
  flagShift_ = pcShift;
  int i = static_cast<int>(k);
  if (i <= 0 || i >= static_cast<int>(PcKey::Count)) return;
  if (!held_[i].down) {  // auto-repeat keeps the original mapping
    Map mp = mode_ == KeyMapMode::Positional ? positionalMap(k) : symbolMap(k);
    if (mp.valid)
      held_[i] = Held{true, mp.coco, static_cast<Sh>(mp.sh), ++seq_};
  }
  rebuild();
}

void KeyMapper::keyUp(PcKey k)
{
  if (k == PcKey::LSHIFT || k == PcKey::RSHIFT) {
    (k == PcKey::LSHIFT ? lshift_ : rshift_) = false;
    rebuild();
    return;
  }
  int i = static_cast<int>(k);
  if (i <= 0 || i >= static_cast<int>(PcKey::Count)) return;
  held_[i].down = false;
  bool any = false;
  for (const Held& h : held_) any = any || h.down;
  if (!any) flagShift_ = false;  // flag-derived shift lasts only while a key is held
  rebuild();
}

void KeyMapper::releaseAll()
{
  for (auto& h : held_) h.down = false;
  lshift_ = rshift_ = flagShift_ = false;
  m_.clear();
}

// Writes that move the matrix from cur to next so that no intermediate state
// shows a new key with the old shift or an old key with the new shift:
// (a) clear released key bits, (b) set the new SHIFT bit, (c) set new key bits.
int planKeyWrites(const uint8_t cur[7], const uint8_t next[7], RowWrite out[21])
{
  const uint8_t sv = static_cast<uint8_t>(CocoKey::SHIFT);
  const int srow = sv >> 3;
  const uint8_t sbit = static_cast<uint8_t>(1u << (sv & 7));
  uint8_t state[7];
  for (int i = 0; i < 7; i++) state[i] = cur[i];
  int n = 0;
  auto write = [&](int r, uint8_t v) {
    if (state[r] == v) return;
    state[r] = v;
    out[n++] = RowWrite{static_cast<uint8_t>(r), v};
  };
  for (int r = 0; r < 7; r++) {
    uint8_t keep = (r == srow) ? static_cast<uint8_t>(~sbit) : 0xFF;
    uint8_t v = static_cast<uint8_t>((cur[r] & next[r] & keep) | (cur[r] & ~keep));
    write(r, v);
  }
  write(srow, static_cast<uint8_t>((state[srow] & ~sbit) | (next[srow] & sbit)));
  for (int r = 0; r < 7; r++) write(r, next[r]);
  return n;
}

// Recompute the whole matrix from the held set, so no state can go stale.
void KeyMapper::rebuild()
{
  uint8_t rows[7] = {0, 0, 0, 0, 0, 0, 0};
  bool shift = lshift_ || rshift_ || flagShift_;
  uint32_t best = 0;
  for (const Held& h : held_) {
    if (!h.down) continue;
    uint8_t v = static_cast<uint8_t>(h.coco);
    rows[v >> 3] |= static_cast<uint8_t>(1u << (v & 7));
    if (h.sh != Sh::Real && h.seq > best) {  // newest forcing key decides
      best = h.seq;
      shift = (h.sh == Sh::Force);
    }
  }
  if (shift) {
    uint8_t v = static_cast<uint8_t>(CocoKey::SHIFT);
    rows[v >> 3] |= static_cast<uint8_t>(1u << (v & 7));
  }
  uint8_t cur[7];
  for (int i = 0; i < 7; i++) cur[i] = m_.row[i];
  RowWrite w[21];
  int n = planKeyWrites(cur, rows, w);
  for (int i = 0; i < n; i++) m_.row[w[i].row] = w[i].value;
}

}  // namespace emu
