// license:BSD-3-Clause
// copyright-holders:reyco
// The part of PS/2 input that knows nothing of FabGL, so the native tests can run it:
// which physical key is which, and the mouse as a joystick. All of it belongs to
// inputTask, the single writer of the key matrix and the joystick state.
#pragma once
#include <cstdint>
#include "emu/joystick.h"
#include "emu/keymap.h"

namespace emu {

// One physical key, the same at press and at release. FabGL's virtual key isn't: it
// depends on shift at that moment, so Shift+' released shift first can end as a
// different vkey from the one it began as. The scancode doesn't change.
// scancode: down xx or E0 xx, up F0 xx or E0 F0 xx. An injected item has none, and is
// told apart by its vkey.
inline uint16_t keyIdentity(const uint8_t scancode[8], uint16_t vk)
{
    if (scancode[0] == 0) return uint16_t(0x8000u | vk);
    int i = 0;
    uint16_t id = 0;
    if (scancode[i] == 0xE0) {
        id = 0x100;
        i++;
    }
    if (scancode[i] == 0xF0) i++;
    return uint16_t(id | scancode[i]);
}

// The key a US layout's shifted symbol sits on. KeyMapper's positional mode remaps by
// the unshifted key and FabGL names the shifted symbol.
inline PcKey unshiftedIdentity(PcKey k)
{
    switch (k) {
    case PcKey::QUOTEDBL:   return PcKey::QUOTE;
    case PcKey::LESS:       return PcKey::COMMA;
    case PcKey::GREATER:    return PcKey::PERIOD;
    case PcKey::QUESTION:   return PcKey::SLASH;
    case PcKey::COLON:      return PcKey::SEMICOLON;
    case PcKey::PLUS:       return PcKey::EQUALS;
    case PcKey::EXCLAIM:    return PcKey::D1;
    case PcKey::AT:         return PcKey::D2;
    case PcKey::HASH:       return PcKey::D3;
    case PcKey::DOLLAR:     return PcKey::D4;
    case PcKey::PERCENT:    return PcKey::D5;
    case PcKey::CARET:      return PcKey::D6;
    case PcKey::AMPERSAND:  return PcKey::D7;
    case PcKey::ASTERISK:   return PcKey::D8;
    case PcKey::LEFTPAREN:  return PcKey::D9;
    case PcKey::RIGHTPAREN: return PcKey::D0;
    case PcKey::UNDERSCORE: return PcKey::MINUS;
    case PcKey::LEFTBRACE:  return PcKey::LEFTBRACKET;
    default:                return k;
    }
}

// Holds what each physical key pressed, so its release and its typematic repeats are
// the key that first went down.
class KeyFeed {
public:
    explicit KeyFeed(KeyMapper& mapper) : mapper_(mapper) {}

    void setMode(KeyMapMode mode)
    {
        mode_ = mode;
        mapper_.setMode(mode);
    }

    // key None: tracked but sent nowhere, for keys with an action of their own.
    // Returns true on the first press, false on a repeat. With every slot taken the key
    // is dropped, up included, and reads as a repeat.
    bool down(uint16_t id, PcKey key, bool shift)
    {
        int free = -1;
        for (int i = 0; i < kSlots; i++) {
            if (slot_[i].used && slot_[i].id == id) {
                if (slot_[i].key != PcKey::None) mapper_.keyDown(slot_[i].key, shift);
                return false;
            }
            if (!slot_[i].used && free < 0) free = i;
        }
        if (free < 0) return false;
        if (mode_ == KeyMapMode::Positional) key = unshiftedIdentity(key);
        slot_[free] = Slot{id, key, true};
        if (key != PcKey::None) mapper_.keyDown(key, shift);
        return true;
    }

    void up(uint16_t id)
    {
        for (Slot& s : slot_) {
            if (s.used && s.id == id) {
                s.used = false;
                if (s.key != PcKey::None) mapper_.keyUp(s.key);
                return;
            }
        }
    }

    // For the menu: the matrix goes clear, and each key still held now does nothing more
    // until it is released and pressed again, repeats included. So a key held across the
    // menu can't come back stuck, the key that closed it isn't typed into the machine, and
    // its release still finds its slot.
    void releaseHeld()
    {
        for (Slot& s : slot_) s.key = PcKey::None;
        mapper_.releaseAll();
    }

private:
    static constexpr int kSlots = 16;
    struct Slot { uint16_t id; PcKey key; bool used; };
    KeyMapper& mapper_;
    KeyMapMode mode_ = KeyMapMode::Symbol;
    Slot slot_[kSlots] = {};
};

// The mouse as one of the two sticks. x and y run 0..63*4 so slow movement isn't lost
// to the axis's coarser steps. Bits per MAME button_status, see joystick.h.
class MouseJoystick {
public:
    explicit MouseJoystick(JoystickState& js) : js_(js) {}

    // Both sticks centred and nothing pressed, which is also what a missing mouse leaves.
    void begin()
    {
        for (int i = 0; i < 4; i++) js_.axis[i] = kCentre;
        js_.buttons = 0;
    }

    // dx right, dy up, as PS/2 reports them. An overflowed axis holds no usable count.
    void move(int dx, int dy, bool overflowX, bool overflowY)
    {
        if (!overflowX) x_ = clamp(x_ + dx);
        if (!overflowY) y_ = clamp(y_ - dy);
        writeAxes();
    }

    void buttons(bool left, bool right)
    {
        const uint8_t fire1 = left_ ? 0x02 : 0x01, fire2 = left_ ? 0x08 : 0x04;
        js_.buttons = uint8_t((left ? fire1 : 0) | (right ? fire2 : 0));
    }

    // The stick given up goes back to centre with its buttons released.
    void select(bool left)
    {
        if (left == left_) return;
        const int from = left_ ? 2 : 0;
        js_.axis[from] = kCentre;
        js_.axis[from + 1] = kCentre;
        js_.buttons = 0;
        left_ = left;
        writeAxes();
    }

private:
    static constexpr uint8_t kCentre = 31;
    static constexpr int kMax = 63 * 4;
    static int clamp(int v) { return v < 0 ? 0 : v > kMax ? kMax : v; }
    void writeAxes()
    {
        const int to = left_ ? 2 : 0;
        js_.axis[to] = uint8_t(x_ / 4);
        js_.axis[to + 1] = uint8_t(y_ / 4);
    }

    JoystickState& js_;
    int x_ = kCentre * 4, y_ = kCentre * 4;
    bool left_ = false;
};

}  // namespace emu
