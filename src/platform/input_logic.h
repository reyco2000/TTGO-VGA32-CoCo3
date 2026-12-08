// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/input_logic.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The part of PS/2 input that knows nothing of FabGL, so the native tests can run it:
//  which physical key is which, and the mouse as a joystick. All of it belongs to
//  inputTask, the single writer of the key matrix and the joystick state.
// ============================================================================
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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

// The keyboard joystick's setting (Setup > Key stick): off, or the CoCo's right or left stick.
// The code is what keyboard.cfg stores as kjoy=.
constexpr uint8_t kKeyJoyOff = 0, kKeyJoyRight = 1, kKeyJoyLeft = 2, kKeyJoyCount = 3;
inline const char* keyJoyCode(uint8_t mode)
{
    static const char* const kCode[] = {"off", "right", "left"};
    return mode < kKeyJoyCount ? kCode[mode] : kCode[0];
}
// Unknown or null gives off.
inline uint8_t keyJoyFromCode(const char* code)
{
    if (code)
        for (uint8_t i = 0; i < kKeyJoyCount; i++)
            if (strcmp(code, keyJoyCode(i)) == 0) return i;
    return kKeyJoyOff;
}

// The keyboard layouts the F3 menu offers, for the physical keyboard in front of the board
// (kbd_layouts.cpp has the FabGL layouts). The code is what keyboard.cfg stores.
enum class KbdLang : uint8_t { US, EsLatam, PtBr, Fr, It, Count };

inline const char* kbdLangName(KbdLang l)
{
    static const char* const kName[] = {"English (US)", "Spanish Latam", "Portuguese BR", "French", "Italian"};
    return unsigned(l) < unsigned(KbdLang::Count) ? kName[unsigned(l)] : kName[0];
}
inline const char* kbdLangCode(KbdLang l)
{
    static const char* const kCode[] = {"us", "es-la", "pt-br", "fr", "it"};
    return unsigned(l) < unsigned(KbdLang::Count) ? kCode[unsigned(l)] : kCode[0];
}
// Unknown or null gives US.
inline KbdLang kbdLangFromCode(const char* code)
{
    if (code)
        for (unsigned i = 0; i < unsigned(KbdLang::Count); i++)
            if (strcmp(code, kbdLangCode(KbdLang(i))) == 0) return KbdLang(i);
    return KbdLang::US;
}

// Which physical key drives which CoCo key (the 31 remap targets of keymap.h), by key
// identity as keyIdentity makes it. Id 0 means no key: keyIdentity can't return it for a
// key that arrived, since a real scancode's last byte is never 0 (set 2 uses 0x00 only as
// an error code, which FabGL drops) and an injected item has bit 15 set. The vk is kept
// only to name the key on screen; the binding goes by id.
class KeyRemap {
public:
    // True if the key may be bound. `reserved` is the platform's list of vkeys it keeps for
    // itself (the hotkeys, both Shifts, Esc, Delete): they are platform numbers, and
    // input_ps2.cpp owns the list, so this stays free of FabGL.
    static bool bindable(uint16_t vk, const uint16_t* reserved, int n)
    {
        if (vk == 0) return false;
        for (int i = 0; i < n; i++)
            if (reserved[i] == vk) return false;
        return true;
    }

    // One physical key drives one CoCo key: id is taken from any other slot. id 0 clears.
    void set(int idx, uint16_t id, uint16_t vk)
    {
        if (idx < 0 || idx >= kRemapCount) return;
        if (id == 0) {
            clear(idx);
            return;
        }
        for (int i = 0; i < kRemapCount; i++)
            if (i != idx && slot_[i].id == id) slot_[i] = Slot{};
        slot_[idx] = Slot{id, vk};
    }
    void clear(int idx)
    {
        if (idx >= 0 && idx < kRemapCount) slot_[idx] = Slot{};
    }
    void clearAll()
    {
        for (Slot& s : slot_) s = Slot{};
    }
    int find(uint16_t id) const
    {
        if (id == 0) return -1;
        for (int i = 0; i < kRemapCount; i++)
            if (slot_[i].id == id) return i;
        return -1;
    }
    // Clears every binding whose vk the platform keeps for itself (ok says which may be bound).
    void dropUnbindable(bool (*ok)(uint16_t vk))
    {
        for (int i = 0; i < kRemapCount; i++)
            if (slot_[i].id != 0 && !ok(slot_[i].vk)) slot_[i] = Slot{};
    }
    int count() const
    {
        int n = 0;
        for (const Slot& s : slot_) n += s.id != 0;
        return n;
    }
    uint16_t id(int idx) const { return (idx >= 0 && idx < kRemapCount) ? slot_[idx].id : 0; }
    uint16_t vk(int idx) const { return (idx >= 0 && idx < kRemapCount) ? slot_[idx].vk : 0; }

    // "keyboard v1", "lang=<code>", "kjoy=off|right|left", then "map <idx> <id hex> <vk
    // decimal>" per binding. False if buf is too small (what was written is then not a whole
    // file). kjoy came after v1 and kept its header: a reader that doesn't know a line skips it.
    bool serialize(char* buf, size_t n, const char* langCode, uint8_t keyJoy = kKeyJoyOff) const
    {
        if (n == 0) return false;
        int w = snprintf(buf, n, "keyboard v1\nlang=%s\nkjoy=%s\n", langCode ? langCode : "", keyJoyCode(keyJoy));
        if (w < 0 || size_t(w) >= n) return false;
        size_t off = size_t(w);
        for (int i = 0; i < kRemapCount; i++) {
            if (slot_[i].id == 0) continue;
            w = snprintf(buf + off, n - off, "map %d %x %u\n", i, unsigned(slot_[i].id), unsigned(slot_[i].vk));
            if (w < 0 || size_t(w) >= n - off) return false;
            off += size_t(w);
        }
        return true;
    }

    // Starts from clearAll(). Unknown, bad and out-of-range lines are skipped; false only
    // when the "keyboard v1" header is missing. langOut gets the lang= value ("" if none),
    // keyJoyOut the kjoy= one (off if none or unknown).
    bool parse(const char* text, char* langOut, size_t langN, uint8_t* keyJoyOut = nullptr)
    {
        clearAll();
        if (langOut && langN) langOut[0] = 0;
        if (keyJoyOut) *keyJoyOut = kKeyJoyOff;
        if (!text) return false;
        bool header = false;
        while (*text) {
            const char* eol = strchr(text, '\n');
            size_t len = eol ? size_t(eol - text) : strlen(text);
            const char* next = eol ? eol + 1 : text + len;
            if (len > 0 && text[len - 1] == '\r') len--;
            char line[64];
            if (len < sizeof line) {
                memcpy(line, text, len);
                line[len] = 0;
                if (!header) {
                    if (strcmp(line, "keyboard v1") != 0) return false;   // first line is the header
                    header = true;
                } else {
                    parseLine(line, langOut, langN, keyJoyOut);
                }
            } else if (!header) {
                return false;
            }
            text = next;
        }
        return header;
    }

private:
    struct Slot { uint16_t id = 0; uint16_t vk = 0; };

    void parseLine(const char* line, char* langOut, size_t langN, uint8_t* keyJoyOut)
    {
        if (strncmp(line, "kjoy=", 5) == 0) {
            if (keyJoyOut) *keyJoyOut = keyJoyFromCode(line + 5);
            return;
        }
        if (strncmp(line, "lang=", 5) == 0) {
            if (langOut && langN) {
                strncpy(langOut, line + 5, langN - 1);
                langOut[langN - 1] = 0;
            }
            return;
        }
        if (strncmp(line, "map ", 4) != 0) return;
        char* end;
        const char* p = line + 4;
        long idx = strtol(p, &end, 10);
        if (end == p) return;
        p = end;
        unsigned long id = strtoul(p, &end, 16);
        if (end == p) return;
        p = end;
        unsigned long vk = strtoul(p, &end, 10);
        if (end == p || *end != 0) return;
        if (idx < 0 || idx >= kRemapCount || id == 0 || id > 0xFFFF || vk > 0xFFFF) return;
        set(int(idx), uint16_t(id), uint16_t(vk));
    }

    Slot slot_[kRemapCount];
};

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
// Keys the Key Mapper took raw (Capture, Test): the first press decides where a key's
// repeats go, and they go nowhere. Without this a repeat of the key just captured would
// reach the popup it opened (a held Down moves No -> Yes).
class RawHold {
public:
    void press(uint16_t id)
    {
        if (holds(id)) return;
        for (uint16_t& h : id_)
            if (h == 0) {
                h = id;
                return;
            }
        id_[0] = id;
    }
    bool holds(uint16_t id) const
    {
        for (uint16_t h : id_)
            if (h == id && id != 0) return true;
        return false;
    }
    void release(uint16_t id)
    {
        for (uint16_t& h : id_)
            if (h == id) h = 0;
    }
    void clear() { for (uint16_t& h : id_) h = 0; }

private:
    uint16_t id_[4] = {};
};

// Where a key press goes while the menu is open (input_ps2.cpp handleKey). In order:
//   Drop  a repeat of a key the Key Mapper took raw (RawHold), or any other repeat on its
//         raw screens: those take a key once a press;
//   Text  the WiFi screen's name and password entry: every press and repeat, so a held
//         character types again as on any keyboard, but F3 (menuOwn and f3) still closes;
//   Raw   the Key Mapper's Capture and Test screens, the first press only, but for the
//         menu's own keys (Esc, Delete, F3: menuOwn);
//   Menu  the rest, as a MenuKey.
// The text route never marks RawHold: the Key Mapper's rule is only for its own keys.
enum class MenuRoute : uint8_t { Drop, Menu, Raw, Text };
inline MenuRoute menuRoute(bool first, bool rawHeld, bool wantsText, bool wantsRaw, bool menuOwn, bool f3)
{
    if (!first && rawHeld) return MenuRoute::Drop;
    if (wantsText) return f3 ? MenuRoute::Menu : MenuRoute::Text;
    if (wantsRaw && !menuOwn) return first ? MenuRoute::Raw : MenuRoute::Drop;
    return MenuRoute::Menu;
}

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

// The fire buttons both devices press: each keeps its own bits and the port sees either, so
// a mouse report doesn't release a fire key still held. Bits per joystick.h.
struct JoyButtons {
    uint8_t mouse = 0, key = 0;
    void publish(JoystickState& js) const { js.buttons = uint8_t(mouse | key); }
};

// The mouse as one of the two sticks. x and y run 0..63*4 so slow movement isn't lost
// to the axis's coarser steps. Bits per MAME button_status, see joystick.h.
class MouseJoystick {
public:
    MouseJoystick(JoystickState& js, JoyButtons& b) : js_(js), b_(b) {}

    // Both sticks centred and nothing pressed, which is also what a missing mouse leaves.
    void begin()
    {
        for (int i = 0; i < 4; i++) js_.axis[i] = kCentre;
        b_ = JoyButtons{};
        b_.publish(js_);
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
        b_.mouse = uint8_t((left ? fire1 : 0) | (right ? fire2 : 0));
        b_.publish(js_);
    }

    // The stick given up goes back to centre with the mouse's buttons released.
    void select(bool left)
    {
        if (left == left_) return;
        const int from = left_ ? 2 : 0;
        js_.axis[from] = kCentre;
        js_.axis[from + 1] = kCentre;
        b_.mouse = 0;
        b_.publish(js_);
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
    JoyButtons& b_;
    int x_ = kCentre * 4, y_ = kCentre * 4;
    bool left_ = false;
};

// The platform's key codes for the keyboard stick, so this stays free of FabGL.
struct KeyStickKeys {
    uint16_t left, right, up, down, fire1, fire2;
};

// Keys as one of the two sticks (Setup > Key stick). The behaviour follows XRoar's keyboard
// joystick. A direction key sends its axis to the end, 0 or 63. Its release sends the axis
// to the opposite end if that key is still held, otherwise to centre if the axis is still on
// its side: whatever moved it since (the other key, the mouse on the same stick) is left as
// it is. A fire key holds its button. Off, nothing is taken and the keys go to the CoCo.
class KeyJoystick {
public:
    KeyJoystick(JoystickState& js, JoyButtons& b, const KeyStickKeys& keys) : js_(js), b_(b), keys_(keys) {}

    // True if vk is a key of the stick while it is on. down() presses it, which the caller
    // does once a press (not on its repeats).
    bool owns(uint16_t vk) const { return mode_ != kKeyJoyOff && index(vk) >= 0; }
    bool down(uint16_t vk)
    {
        const int k = mode_ != kKeyJoyOff ? index(vk) : -1;
        if (k < 0) return false;
        held_ = uint8_t(held_ | (1u << k));
        if (k < kFire1) js_.axis[axisOf(k)] = (k & 1) ? kMax : 0;
        else publishButtons();
        return true;
    }
    bool up(uint16_t vk)
    {
        const int k = mode_ != kKeyJoyOff ? index(vk) : -1;
        if (k < 0) return false;
        if (!(held_ & (1u << k))) return true;     // pressed before the stick took the key
        held_ = uint8_t(held_ & ~(1u << k));
        if (k >= kFire1) {
            publishButtons();
            return true;
        }
        volatile uint8_t& a = js_.axis[axisOf(k)];
        const int other = k ^ 1;
        if (held_ & (1u << other)) a = (other & 1) ? kMax : 0;
        else if ((k & 1) ? a > kCentre : a < kCentre) a = kCentre;
        return true;
    }

    // kKeyJoyOff, kKeyJoyRight or kKeyJoyLeft (anything else is off). The stick it leaves
    // goes back to centre with the key buttons released; the mouse's are kept.
    void select(uint8_t mode)
    {
        if (mode >= kKeyJoyCount) mode = kKeyJoyOff;
        if (mode == mode_) return;
        if (mode_ != kKeyJoyOff) {
            js_.axis[base()] = kCentre;
            js_.axis[base() + 1] = kCentre;
        }
        held_ = 0;
        publishButtons();
        mode_ = mode;
    }
    uint8_t mode() const { return mode_; }

    // For the menu: every key held lets go, its axis to centre and its button released.
    // An axis no key holds stays where it is (the mouse may have it).
    void releaseAll()
    {
        if (mode_ != kKeyJoyOff)
            for (int k = 0; k < kFire1; k += 2)
                if (held_ & (3u << k)) js_.axis[axisOf(k)] = kCentre;
        held_ = 0;
        publishButtons();
    }

private:
    static constexpr uint8_t kCentre = 31, kMax = 63;
    static constexpr int kFire1 = 4, kFire2 = 5;     // after left, right, up, down
    int index(uint16_t vk) const
    {
        if (vk == 0) return -1;
        const uint16_t k[] = {keys_.left, keys_.right, keys_.up, keys_.down, keys_.fire1, keys_.fire2};
        for (int i = 0; i < 6; i++)
            if (k[i] == vk) return i;
        return -1;
    }
    int base() const { return mode_ == kKeyJoyLeft ? 2 : 0; }
    int axisOf(int k) const { return base() + (k >> 1); }
    void publishButtons()
    {
        const bool left = mode_ == kKeyJoyLeft;
        uint8_t v = 0;
        if (held_ & (1u << kFire1)) v |= left ? 0x02 : 0x01;
        if (held_ & (1u << kFire2)) v |= left ? 0x08 : 0x04;
        b_.key = v;
        b_.publish(js_);
    }

    JoystickState& js_;
    JoyButtons& b_;
    KeyStickKeys keys_;
    uint8_t mode_ = kKeyJoyOff;
    uint8_t held_ = 0;      // bit per key, in KeyStickKeys order
};

}  // namespace emu
