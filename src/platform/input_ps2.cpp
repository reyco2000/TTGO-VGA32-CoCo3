// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/input_ps2.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  PS/2 keyboard and mouse input, on core 0.
// ============================================================================

// PS/2 keyboard and mouse. inputTask, on core 0, is the only writer of the key matrix
// and the joystick state, which are the fields core 1 allows another core to write.
//
// FabGL's two tasks are on core 0 too, see task_pin.cpp. Its RTC interrupt is forced to
// core 1 (ps2controller.cpp:1175), a narrow exception to core 1 being emulation only:
// one short IRAM handler per byte received.
#include <Arduino.h>
#include <atomic>
#include "freertos/queue.h"
#include "fabgl.h"
#include "platform/input_logic.h"
#include "platform/kbd_layouts.h"
#include "platform/platform.h"

using namespace emu;

namespace {

constexpr uint32_t kInputStack = 5120;       // the menu runs here: long file names go on the stack
constexpr UBaseType_t kInputPriority = 2;   // over sysTask, under FabGL's two at 5
constexpr int kInputCore = 0;
// The mouse's packet queue holds one and the mouse sends one per 16 ms at FabGL's 60
// samples/s, so anything under that loses no movement. This is also the only time the
// task waits, so it is how often it wakes when nothing is happening.
constexpr int kPollMs = 8;

Coco3* s_machine;
KeyMapper* s_mapper;
KeyRemap s_remap;
RawHold s_rawHold;
std::atomic<bool> s_mouseLeft{false};
std::atomic<KeyMapMode> s_keyMode{KeyMapMode::Symbol};
std::atomic<KbdLang> s_lang{KbdLang::US};
std::atomic<uint8_t> s_keyJoy{kKeyJoyOff};
KeyJoystick* s_keyStick;     // inputTask's, set before its first key
// The keyboard stick's keys: the arrows, Right Ctrl fire 1, Right Alt fire 2. FabGL 1.0.9
// gives the right-hand Ctrl and Alt (E0 14, E0 11) their own vkeys, apart from the left ones.
constexpr KeyStickKeys kStickKeys = {fabgl::VK_LEFT, fabgl::VK_RIGHT, fabgl::VK_UP, fabgl::VK_DOWN,
                                     fabgl::VK_RCTRL, fabgl::VK_RALT};

#ifdef VGA_STATS
std::atomic<uint32_t> s_busyCycles{0}, s_events{0};
TaskHandle_t s_inputHandle;
#endif

// debug_logic.h's FabGL numbers (the HID table), checked against FabGL here.
static_assert(kVkSpace == fabgl::VK_SPACE, "kVkSpace");
static_assert(kVk0 == fabgl::VK_0, "kVk0");
static_assert(kVk1 == fabgl::VK_1, "kVk1");
static_assert(kVk2 == fabgl::VK_2, "kVk2");
static_assert(kVk3 == fabgl::VK_3, "kVk3");
static_assert(kVk4 == fabgl::VK_4, "kVk4");
static_assert(kVk5 == fabgl::VK_5, "kVk5");
static_assert(kVk6 == fabgl::VK_6, "kVk6");
static_assert(kVk7 == fabgl::VK_7, "kVk7");
static_assert(kVk8 == fabgl::VK_8, "kVk8");
static_assert(kVk9 == fabgl::VK_9, "kVk9");
static_assert(kVkKP_0 == fabgl::VK_KP_0, "kVkKP_0");
static_assert(kVkKP_1 == fabgl::VK_KP_1, "kVkKP_1");
static_assert(kVkKP_2 == fabgl::VK_KP_2, "kVkKP_2");
static_assert(kVkKP_3 == fabgl::VK_KP_3, "kVkKP_3");
static_assert(kVkKP_4 == fabgl::VK_KP_4, "kVkKP_4");
static_assert(kVkKP_5 == fabgl::VK_KP_5, "kVkKP_5");
static_assert(kVkKP_6 == fabgl::VK_KP_6, "kVkKP_6");
static_assert(kVkKP_7 == fabgl::VK_KP_7, "kVkKP_7");
static_assert(kVkKP_8 == fabgl::VK_KP_8, "kVkKP_8");
static_assert(kVkKP_9 == fabgl::VK_KP_9, "kVkKP_9");
static_assert(kVkA == fabgl::VK_a, "kVkA");
static_assert(kVkB == fabgl::VK_b, "kVkB");
static_assert(kVkC == fabgl::VK_c, "kVkC");
static_assert(kVkD == fabgl::VK_d, "kVkD");
static_assert(kVkE == fabgl::VK_e, "kVkE");
static_assert(kVkF == fabgl::VK_f, "kVkF");
static_assert(kVkG == fabgl::VK_g, "kVkG");
static_assert(kVkH == fabgl::VK_h, "kVkH");
static_assert(kVkI == fabgl::VK_i, "kVkI");
static_assert(kVkJ == fabgl::VK_j, "kVkJ");
static_assert(kVkK == fabgl::VK_k, "kVkK");
static_assert(kVkL == fabgl::VK_l, "kVkL");
static_assert(kVkM == fabgl::VK_m, "kVkM");
static_assert(kVkN == fabgl::VK_n, "kVkN");
static_assert(kVkO == fabgl::VK_o, "kVkO");
static_assert(kVkP == fabgl::VK_p, "kVkP");
static_assert(kVkQ == fabgl::VK_q, "kVkQ");
static_assert(kVkR == fabgl::VK_r, "kVkR");
static_assert(kVkS == fabgl::VK_s, "kVkS");
static_assert(kVkT == fabgl::VK_t, "kVkT");
static_assert(kVkU == fabgl::VK_u, "kVkU");
static_assert(kVkV == fabgl::VK_v, "kVkV");
static_assert(kVkW == fabgl::VK_w, "kVkW");
static_assert(kVkX == fabgl::VK_x, "kVkX");
static_assert(kVkY == fabgl::VK_y, "kVkY");
static_assert(kVkZ == fabgl::VK_z, "kVkZ");
static_assert(kVkGraveAccent == fabgl::VK_GRAVEACCENT, "kVkGraveAccent");
static_assert(kVkQuote == fabgl::VK_QUOTE, "kVkQuote");
static_assert(kVkEquals == fabgl::VK_EQUALS, "kVkEquals");
static_assert(kVkMinus == fabgl::VK_MINUS, "kVkMinus");
static_assert(kVkKP_MINUS == fabgl::VK_KP_MINUS, "kVkKP_MINUS");
static_assert(kVkKP_PLUS == fabgl::VK_KP_PLUS, "kVkKP_PLUS");
static_assert(kVkKP_MULTIPLY == fabgl::VK_KP_MULTIPLY, "kVkKP_MULTIPLY");
static_assert(kVkBackslash == fabgl::VK_BACKSLASH, "kVkBackslash");
static_assert(kVkKP_DIVIDE == fabgl::VK_KP_DIVIDE, "kVkKP_DIVIDE");
static_assert(kVkSlash == fabgl::VK_SLASH, "kVkSlash");
static_assert(kVkKP_PERIOD == fabgl::VK_KP_PERIOD, "kVkKP_PERIOD");
static_assert(kVkPeriod == fabgl::VK_PERIOD, "kVkPeriod");
static_assert(kVkComma == fabgl::VK_COMMA, "kVkComma");
static_assert(kVkSemicolon == fabgl::VK_SEMICOLON, "kVkSemicolon");
static_assert(kVkLeftBracket == fabgl::VK_LEFTBRACKET, "kVkLeftBracket");
static_assert(kVkRightBracket == fabgl::VK_RIGHTBRACKET, "kVkRightBracket");
static_assert(kVkEscape == fabgl::VK_ESCAPE, "kVkEscape");
static_assert(kVkPrintScreen == fabgl::VK_PRINTSCREEN, "kVkPrintScreen");
static_assert(kVkInsert == fabgl::VK_INSERT, "kVkInsert");
static_assert(kVkDelete == fabgl::VK_DELETE, "kVkDelete");
static_assert(kVkBackspace == fabgl::VK_BACKSPACE, "kVkBackspace");
static_assert(kVkHome == fabgl::VK_HOME, "kVkHome");
static_assert(kVkEnd == fabgl::VK_END, "kVkEnd");
static_assert(kVkPause == fabgl::VK_PAUSE, "kVkPause");
static_assert(kVkScrollLock == fabgl::VK_SCROLLLOCK, "kVkScrollLock");
static_assert(kVkNumLock == fabgl::VK_NUMLOCK, "kVkNumLock");
static_assert(kVkCapsLock == fabgl::VK_CAPSLOCK, "kVkCapsLock");
static_assert(kVkTab == fabgl::VK_TAB, "kVkTab");
static_assert(kVkReturn == fabgl::VK_RETURN, "kVkReturn");
static_assert(kVkKP_ENTER == fabgl::VK_KP_ENTER, "kVkKP_ENTER");
static_assert(kVkPageUp == fabgl::VK_PAGEUP, "kVkPageUp");
static_assert(kVkPageDown == fabgl::VK_PAGEDOWN, "kVkPageDown");
static_assert(kVkUp == fabgl::VK_UP, "kVkUp");
static_assert(kVkDown == fabgl::VK_DOWN, "kVkDown");
static_assert(kVkLeft == fabgl::VK_LEFT, "kVkLeft");
static_assert(kVkRight == fabgl::VK_RIGHT, "kVkRight");
static_assert(kVkF1 == fabgl::VK_F1, "kVkF1");
static_assert(kVkF2 == fabgl::VK_F2, "kVkF2");
static_assert(kVkF3 == fabgl::VK_F3, "kVkF3");
static_assert(kVkF4 == fabgl::VK_F4, "kVkF4");
static_assert(kVkF5 == fabgl::VK_F5, "kVkF5");
static_assert(kVkF6 == fabgl::VK_F6, "kVkF6");
static_assert(kVkF7 == fabgl::VK_F7, "kVkF7");
static_assert(kVkF8 == fabgl::VK_F8, "kVkF8");
static_assert(kVkF9 == fabgl::VK_F9, "kVkF9");
static_assert(kVkF10 == fabgl::VK_F10, "kVkF10");
static_assert(kVkF11 == fabgl::VK_F11, "kVkF11");
static_assert(kVkF12 == fabgl::VK_F12, "kVkF12");

// The debug API's keys (inputInjectKey): a press held about 2 frames, then as long released
// before the next, so the CoCo's keyboard scan sees each one, the same key twice included.
struct Injected {
    uint16_t vk;
    bool shift, ctrl;
};
constexpr int kInjectDepth = kDbgInjectDepth;
constexpr uint32_t kInjectHoldMs = 33;
QueueHandle_t s_inject;

PcKey toPcKey(fabgl::VirtualKey vk)
{
    using namespace fabgl;
    if (vk >= VK_a && vk <= VK_z) return PcKey(int(PcKey::A) + (vk - VK_a));
    if (vk >= VK_A && vk <= VK_Z) return PcKey(int(PcKey::A) + (vk - VK_A));
    if (vk >= VK_0 && vk <= VK_9) return PcKey(int(PcKey::D0) + (vk - VK_0));
    if (vk >= VK_KP_0 && vk <= VK_KP_9) return PcKey(int(PcKey::D0) + (vk - VK_KP_0));
    switch (vk) {
    case VK_EXCLAIM:    return PcKey::EXCLAIM;
    case VK_QUOTEDBL:   return PcKey::QUOTEDBL;
    case VK_HASH:       return PcKey::HASH;
    case VK_DOLLAR:     return PcKey::DOLLAR;
    case VK_PERCENT:    return PcKey::PERCENT;
    case VK_AMPERSAND:  return PcKey::AMPERSAND;
    case VK_QUOTE:      return PcKey::QUOTE;
    case VK_LEFTPAREN:  return PcKey::LEFTPAREN;
    case VK_RIGHTPAREN: return PcKey::RIGHTPAREN;
    case VK_ASTERISK:
    case VK_KP_MULTIPLY: return PcKey::ASTERISK;
    case VK_PLUS:
    case VK_KP_PLUS:    return PcKey::PLUS;
    case VK_EQUALS:     return PcKey::EQUALS;
    case VK_COLON:      return PcKey::COLON;
    case VK_SEMICOLON:  return PcKey::SEMICOLON;
    case VK_COMMA:      return PcKey::COMMA;
    case VK_MINUS:
    case VK_KP_MINUS:   return PcKey::MINUS;
    case VK_PERIOD:
    case VK_KP_PERIOD:  return PcKey::PERIOD;
    case VK_SLASH:
    case VK_KP_DIVIDE:  return PcKey::SLASH;
    case VK_LESS:       return PcKey::LESS;
    case VK_GREATER:    return PcKey::GREATER;
    case VK_QUESTION:   return PcKey::QUESTION;
    case VK_AT:         return PcKey::AT;
    case VK_ESCAPE:     return PcKey::ESC;
    case VK_HOME:
    case VK_KP_HOME:    return PcKey::HOME;
    case VK_LALT:       return PcKey::LALT;
    case VK_LCTRL:      return PcKey::LCTRL;
    case VK_F1:         return PcKey::F1;
    case VK_F2:         return PcKey::F2;
    case VK_BACKSPACE:  return PcKey::BACKSPACE;
    case VK_UP:
    case VK_KP_UP:      return PcKey::UP;
    case VK_DOWN:
    case VK_KP_DOWN:    return PcKey::DOWN;
    case VK_LEFT:
    case VK_KP_LEFT:    return PcKey::LEFT;
    case VK_RIGHT:
    case VK_KP_RIGHT:   return PcKey::RIGHT;
    case VK_RETURN:
    case VK_KP_ENTER:   return PcKey::ENTER;
    case VK_SPACE:      return PcKey::SPACE;
    case VK_LSHIFT:     return PcKey::LSHIFT;
    case VK_RSHIFT:     return PcKey::RSHIFT;
    case VK_CARET:      return PcKey::CARET;
    case VK_UNDERSCORE: return PcKey::UNDERSCORE;
    case VK_LEFTBRACKET: return PcKey::LEFTBRACKET;
    case VK_LEFTBRACE:  return PcKey::LEFTBRACE;
    default:            return PcKey::None;
    }
}

MenuKey toMenuKey(const fabgl::VirtualKeyItem& item)
{
    using namespace fabgl;
    switch (item.vk) {
    case VK_UP:
    case VK_KP_UP:       return MenuKey::Up;
    case VK_DOWN:
    case VK_KP_DOWN:     return MenuKey::Down;
    case VK_LEFT:
    case VK_KP_LEFT:     return MenuKey::Left;
    case VK_RIGHT:
    case VK_KP_RIGHT:    return MenuKey::Right;
    case VK_PAGEUP:
    case VK_KP_PAGEUP:   return MenuKey::PageUp;
    case VK_PAGEDOWN:
    case VK_KP_PAGEDOWN: return MenuKey::PageDown;
    case VK_HOME:
    case VK_KP_HOME:     return MenuKey::Home;
    case VK_END:
    case VK_KP_END:      return MenuKey::End;
    case VK_RETURN:
    case VK_KP_ENTER:    return MenuKey::Enter;
    case VK_ESCAPE:      return MenuKey::Esc;
    case VK_DELETE:
    case VK_KP_DELETE:   return MenuKey::Del;
    case VK_t:
    case VK_T:           return MenuKey::KeyT;
    case VK_c:
    case VK_C:           return MenuKey::KeyC;
    case VK_r:
    case VK_R:           return MenuKey::KeyR;
    case VK_F3:          return MenuKey::F3;
    case VK_F11:         return MenuKey::F11;
    case VK_F12:         return item.CTRL ? MenuKey::CtrlF12 : MenuKey::F12;
    // The Debug screen's hex address (C is KeyC above).
    case VK_a:
    case VK_A:           return MenuKey::KeyA;
    case VK_b:
    case VK_B:           return MenuKey::KeyB;
    case VK_d:
    case VK_D:           return MenuKey::KeyD;
    case VK_e:
    case VK_E:           return MenuKey::KeyE;
    case VK_f:
    case VK_F:           return MenuKey::KeyF;
    default:             break;
    }
    if (item.vk >= VK_0 && item.vk <= VK_9) return MenuKey(int(MenuKey::Key0) + int(item.vk - VK_0));
    if (item.vk >= VK_KP_0 && item.vk <= VK_KP_9) return MenuKey(int(MenuKey::Key0) + int(item.vk - VK_KP_0));
    return MenuKey::None;
}

// The vkeys the platform keeps for itself, which can't be bound to a CoCo key.
constexpr uint16_t kReserved[] = {fabgl::VK_F3, fabgl::VK_F11, fabgl::VK_F12, fabgl::VK_LSHIFT,
                                  fabgl::VK_RSHIFT, fabgl::VK_ESCAPE, fabgl::VK_DELETE, fabgl::VK_KP_DELETE};

// FabGL 1.0.9 bug guard: virtualKeyToString()'s internal VKTOSTR[] table has only 222
// entries while the VirtualKey enum has 250. Keys added later (VK_TILDE_n = 223 for n with a
// tilde, the accented vowels, ...) index past the table, and dereferencing the garbage
// pointer crashes with LoadProhibited.
constexpr int FABGL_VK_NAME_COUNT = 222;

// FabGL key name without the "VK_" prefix, e.g. "HASH", "F7"; keys beyond the library's
// name table render as "KEY <n>". sv_keymap.cpp's vk_short_name. The result is good until
// the next call.
const char* vkShortName(uint16_t vk)
{
    static char numbuf[12];
    if (vk == 0 || vk >= FABGL_VK_NAME_COUNT) {
        snprintf(numbuf, sizeof(numbuf), "KEY %u", unsigned(vk));
        return numbuf;
    }
    const char* n = fabgl::Keyboard::virtualKeyToString((fabgl::VirtualKey)vk);
    return (n && n[0] == 'V' && n[1] == 'K' && n[2] == '_') ? n + 3 : (n ? n : "?");
}

void handleKey(KeyFeed& feed, const fabgl::VirtualKeyItem& item)
{
    const uint16_t id = keyIdentity(item.scancode, uint16_t(item.vk));
    if (!item.down) {
        s_rawHold.release(id);
        feed.up(id);    // a key held from before the menu or pressed in it comes up the same
        s_keyStick->up(uint16_t(item.vk));
        return;
    }
    // The menu has every key press while it is open. Tracked as None, its slot is what
    // takes the repeats and the release, whenever they come. The menu never sees KeyFeed
    // or KeyMapper, which belong to this task.
    if (menuActive()) {
        const bool first = feed.down(id, PcKey::None, item.SHIFT);
        const MenuKey mk = toMenuKey(item);
        const bool own = mk == MenuKey::Esc || mk == MenuKey::Del || mk == MenuKey::F3;
        switch (menuRoute(first, s_rawHold.holds(id), menuWantsText(), menuWantsRawKey(), own, mk == MenuKey::F3)) {
        case MenuRoute::Drop:
            break;      // a repeat on the Key Mapper's raw screens
        case MenuRoute::Text: {
            // The WiFi name or password: the layout's ASCII (Task 35's language), repeats too.
            using namespace fabgl;
            const TextKey tk = item.vk == VK_ESCAPE ? TextKey::Esc
                               : item.vk == VK_RETURN || item.vk == VK_KP_ENTER ? TextKey::Enter
                               : item.vk == VK_BACKSPACE ? TextKey::Backspace
                                                         : TextKey::Char;
            menuTextKey(tk, item.ASCII, first);
            break;
        }
        case MenuRoute::Raw: {
            // The Key Mapper's Capture and Test screens: the key as it is, once per press.
            // F3 still closes, Esc goes back and Delete clears, through the menu's own keys.
            s_rawHold.press(id);
            char desc[24];
            describeKey(toPcKey(item.vk), s_keyMode.load(std::memory_order_relaxed), desc, sizeof desc);
            menuRawKey(id, uint16_t(item.vk), inputBindable(uint16_t(item.vk)), vkShortName(uint16_t(item.vk)), desc);
            break;
        }
        case MenuRoute::Menu:
            menuKey(mk, first);
            break;
        }
        if (!menuActive()) feed.releaseHeld();
        return;
    }
    // The keyboard stick's keys, while it is on, go to it only: never to the matrix, and
    // before the Key Mapper's bindings. Tracked as None, so a repeat does nothing and a key
    // held across the menu stays muted until it is pressed again.
    if (s_keyStick->owns(uint16_t(item.vk))) {
        if (feed.down(id, PcKey::None, item.SHIFT)) s_keyStick->down(uint16_t(item.vk));
        return;
    }
    // None here gets them tracked, so holding one acts only once.
    const int slot = s_remap.find(id);
    const PcKey key = slot >= 0 ? PcKey(int(PcKey::Remap0) + slot) : toPcKey(item.vk);
    const bool first = feed.down(id, key, item.SHIFT);
    if (!first) return;
    switch (item.vk) {
    case fabgl::VK_F3:
        menuOpen();
        feed.releaseHeld();
        s_keyStick->releaseAll();   // no arrow left held in the stick while the menu has the keys
        break;
    case fabgl::VK_F11:
        perfToggleOverlay();
        break;
    case fabgl::VK_F12:
        menuRequestReset(g_resetRequest, item.CTRL ? kResetHard : kResetSoft);
        break;
    default:
        break;
    }
}

// The key a US keyboard sends for vk with shift held, as FabGL's US layout gives it (a
// PS/2 key arrives already shifted: shift+' is VK_QUOTEDBL). vk itself when shift changes
// nothing (the keypad, the arrows, Enter...).
fabgl::VirtualKey usShifted(fabgl::VirtualKey vk)
{
    using namespace fabgl;
    if (vk >= VK_a && vk <= VK_z) return VirtualKey(VK_A + (vk - VK_a));
    switch (vk) {
    case VK_1:            return VK_EXCLAIM;
    case VK_2:            return VK_AT;
    case VK_3:            return VK_HASH;
    case VK_4:            return VK_DOLLAR;
    case VK_5:            return VK_PERCENT;
    case VK_6:            return VK_CARET;
    case VK_7:            return VK_AMPERSAND;
    case VK_8:            return VK_ASTERISK;
    case VK_9:            return VK_LEFTPAREN;
    case VK_0:            return VK_RIGHTPAREN;
    case VK_MINUS:        return VK_UNDERSCORE;
    case VK_EQUALS:       return VK_PLUS;
    case VK_LEFTBRACKET:  return VK_LEFTBRACE;
    case VK_RIGHTBRACKET: return VK_RIGHTBRACE;
    case VK_BACKSLASH:    return VK_VERTICALBAR;
    case VK_SEMICOLON:    return VK_COLON;
    case VK_QUOTE:        return VK_QUOTEDBL;
    case VK_GRAVEACCENT:  return VK_TILDE;
    case VK_COMMA:        return VK_LESS;
    case VK_PERIOD:       return VK_GREATER;
    case VK_SLASH:        return VK_QUESTION;
    default:              return vk;
    }
}

// One injected event, as the PS/2 path would have it: no scancode (keyIdentity then keys it
// by vk), the modifier flags, and the ASCII the menu's text entry reads.
void injectEvent(KeyFeed& feed, fabgl::VirtualKey vk, bool down, bool shift, bool ctrl)
{
    fabgl::VirtualKeyItem item = {};
    item.vk = vk;
    item.down = down;
    item.SHIFT = shift;
    item.CTRL = ctrl;
    const int ascii = fabgl::virtualKeyToASCII(item, &fabgl::CodePage437);
    item.ASCII = ascii > 0 && ascii < 0x80 ? uint8_t(ascii) : 0;
    handleKey(feed, item);
}

// inputTask's side of the queue, once a pass: a timestamped press, release and gap, so the
// task goes on draining PS/2 meanwhile. During an API pause a key for the CoCo stays queued,
// or held down, until the machine runs (dbgInjectWaits), so its scan sees it.
class Injector {
public:
    void poll(KeyFeed& feed)
    {
        if (!s_inject) return;
        const uint32_t now = millis();
        switch (state_) {
        case State::Idle:
            // The key in hand (taken, not peeked: xQueuePeek would add 330 B of IRAM) waits
            // there, ahead of the queue, as long as dbgInjectWaits says so.
            if (!have_ && xQueueReceive(s_inject, &cur_, 0) != pdTRUE) return;
            have_ = true;
            if (dbgInjectWaits(cur_.vk, pauseHeld(PauseOwner::Api), menuActive())) return;
            have_ = false;
            vk_ = cur_.shift ? usShifted(fabgl::VirtualKey(cur_.vk)) : fabgl::VirtualKey(cur_.vk);
            if (cur_.ctrl) injectEvent(feed, fabgl::VK_LCTRL, true, cur_.shift, true);
            if (cur_.shift) injectEvent(feed, fabgl::VK_LSHIFT, true, true, cur_.ctrl);
            injectEvent(feed, vk_, true, cur_.shift, cur_.ctrl);
            state_ = State::Down;
            at_ = now;
            return;
        case State::Down:
            // Paused with the key down: the hold starts again once the machine runs.
            if (dbgInjectWaits(cur_.vk, pauseHeld(PauseOwner::Api), menuActive())) at_ = now;
            if (now - at_ < kInjectHoldMs) return;
            injectEvent(feed, vk_, false, cur_.shift, cur_.ctrl);
            if (cur_.shift) injectEvent(feed, fabgl::VK_LSHIFT, false, false, cur_.ctrl);
            if (cur_.ctrl) injectEvent(feed, fabgl::VK_LCTRL, false, false, false);
            state_ = State::Gap;
            at_ = now;
            return;
        case State::Gap:
            if (now - at_ >= kInjectHoldMs) state_ = State::Idle;
            return;
        }
    }

private:
    enum class State : uint8_t { Idle, Down, Gap };
    State state_ = State::Idle;
    Injected cur_{};
    bool have_ = false;     // Idle: cur_ is taken from the queue and waits for the resume
    fabgl::VirtualKey vk_ = fabgl::VK_NONE;
    uint32_t at_ = 0;
};

} // namespace

bool inputInjectKey(uint16_t vk, bool shift, bool ctrl)
{
    if (!s_inject) return false;
    const Injected k{vk, shift, ctrl};
    return xQueueSend(s_inject, &k, 0) == pdTRUE;
}

void inputTask(void*)
{
    fabgl::Keyboard* const keyboard = fabgl::PS2Controller::keyboard();
    fabgl::Mouse* const mouse = fabgl::PS2Controller::mouse();
    const bool haveMouse = mouse->isMouseAvailable();

    KeyFeed feed(*s_mapper);
    KeyMapMode mode = KeyMapMode::Symbol;
    JoyButtons buttons;
    MouseJoystick stick(s_machine->joy, buttons);    // inputBegin has centred the sticks
    KeyJoystick keyStick(s_machine->joy, buttons, kStickKeys);
    s_keyStick = &keyStick;
    Injector injector;

    keyboardConfigLoad();       // the language and the bindings, before the first key
    KbdLang appliedLang = s_lang.load(std::memory_order_relaxed);
    keyboard->setLayout(kbdLayout(appliedLang));    // before the first key (Symbol mode at start)

    for (;;) {
        fabgl::VirtualKeyItem item;
        const bool got = keyboard->getNextVirtualKey(&item, kPollMs);
#ifdef VGA_STATS
        const uint32_t t0 = ESP.getCycleCount();
#endif
        if (got) handleKey(feed, item);
        injector.poll(feed);
        menuPoll();

        const KeyMapMode wantMode = s_keyMode.load(std::memory_order_relaxed);
        if (wantMode != mode) {
            mode = wantMode;
            feed.setMode(mode);
        }
        // Positional means US positions, so the language only shows in Symbol mode.
        const KbdLang wantLang = mode == KeyMapMode::Positional ? KbdLang::US : s_lang.load(std::memory_order_relaxed);
        if (wantLang != appliedLang) {
            appliedLang = wantLang;
            keyboard->setLayout(kbdLayout(wantLang));
        }
        stick.select(s_mouseLeft.load(std::memory_order_relaxed));
        keyStick.select(s_keyJoy.load(std::memory_order_relaxed));

        if (haveMouse) {
            fabgl::MouseDelta d;
            while (mouse->deltaAvailable()) {
                if (!mouse->getNextDelta(&d, 0, false)) break;
                // Moving it in the menu doesn't move the stick. Buttons always follow, so
                // a release isn't lost.
                if (!menuActive()) stick.move(d.deltaX, d.deltaY, d.overflowX, d.overflowY);
                stick.buttons(d.buttons.left, d.buttons.right);
#ifdef VGA_STATS
                s_events.fetch_add(1, std::memory_order_relaxed);
#endif
            }
        }
#ifdef VGA_STATS
        if (got) s_events.fetch_add(1, std::memory_order_relaxed);
        s_busyCycles.fetch_add(ESP.getCycleCount() - t0, std::memory_order_relaxed);
#endif
    }
}

void inputBegin(Coco3& machine, KeyMapper& mapper)
{
    s_machine = &machine;
    s_mapper = &mapper;
    s_inject = xQueueCreate(kInjectDepth, sizeof(Injected));
    JoyButtons none;
    MouseJoystick(machine.joy, none).begin();   // before the search: it takes seconds

    const uint32_t t0 = millis();
    fabgl::PS2Controller::begin(fabgl::PS2Preset::KeyboardPort0_MousePort1);
    fabgl::Keyboard* const keyboard = fabgl::PS2Controller::keyboard();
    fabgl::Mouse* const mouse = fabgl::PS2Controller::mouse();
    Serial.printf("ps2 keyboard: %s, mouse: %s (%u ms)\n", keyboard->isKeyboardAvailable() ? "found" : "not found",
                  mouse->isMouseAvailable() ? "found" : "not found", unsigned(millis() - t0));

#ifdef VGA_STATS
    if (xTaskCreatePinnedToCore(inputTask, "input", kInputStack, nullptr, kInputPriority, &s_inputHandle, kInputCore) != pdPASS)
#else
    if (xTaskCreatePinnedToCore(inputTask, "input", kInputStack, nullptr, kInputPriority, nullptr, kInputCore) != pdPASS)
#endif
        Serial.println("ps2: cannot start input task");    // past fatalHalt: emulation goes on without input
}

void inputSetMouseLeftJoystick(bool left)
{
    s_mouseLeft.store(left, std::memory_order_relaxed);
}

void inputSetKeyJoystick(uint8_t mode)
{
    s_keyJoy.store(mode < kKeyJoyCount ? mode : kKeyJoyOff, std::memory_order_relaxed);
}

uint8_t inputKeyJoystick()
{
    return s_keyJoy.load(std::memory_order_relaxed);
}

KeyRemap& inputRemap()
{
    return s_remap;
}

bool inputBindable(uint16_t vk)
{
    return KeyRemap::bindable(vk, kReserved, int(sizeof kReserved / sizeof kReserved[0]));
}

const char* inputKeyName(uint16_t vk)
{
    return vkShortName(vk);
}

void inputSetLanguage(KbdLang lang)
{
    s_lang.store(lang, std::memory_order_relaxed);
}

KbdLang inputLanguage()
{
    return s_lang.load(std::memory_order_relaxed);
}

void inputSetKeyMapMode(KeyMapMode mode)
{
    s_keyMode.store(mode, std::memory_order_relaxed);
}

#ifdef VGA_STATS
void inputPrintStats()
{
    const uint32_t busy = s_busyCycles.exchange(0, std::memory_order_relaxed);
    const uint32_t events = s_events.exchange(0, std::memory_order_relaxed);
    Serial.printf("input core0Pct=%u.%02u events=%u stackFree=%u\n", unsigned(uint64_t(busy) / 240 / 10000),
                  unsigned(uint64_t(busy) / 240 / 100 % 100), unsigned(events),
                  s_inputHandle ? unsigned(uxTaskGetStackHighWaterMark(s_inputHandle)) : 0u);
}
#endif
