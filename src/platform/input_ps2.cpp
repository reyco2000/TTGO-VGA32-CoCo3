// license:BSD-3-Clause
// copyright-holders:reyco
// PS/2 keyboard and mouse. inputTask, on core 0, is the only writer of the key matrix
// and the joystick state, which are the fields core 1 allows another core to write.
//
// FabGL's two tasks are on core 0 too, see task_pin.cpp. Its RTC interrupt is forced to
// core 1 (ps2controller.cpp:1175), a narrow exception to core 1 being emulation only:
// one short IRAM handler per byte received.
#include <Arduino.h>
#include <atomic>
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

#ifdef VGA_STATS
std::atomic<uint32_t> s_busyCycles{0}, s_events{0};
TaskHandle_t s_inputHandle;
#endif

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
    case VK_ASTERISK:   return PcKey::ASTERISK;
    case VK_PLUS:       return PcKey::PLUS;
    case VK_EQUALS:     return PcKey::EQUALS;
    case VK_COLON:      return PcKey::COLON;
    case VK_SEMICOLON:  return PcKey::SEMICOLON;
    case VK_COMMA:      return PcKey::COMMA;
    case VK_MINUS:      return PcKey::MINUS;
    case VK_PERIOD:
    case VK_KP_PERIOD:  return PcKey::PERIOD;
    case VK_SLASH:      return PcKey::SLASH;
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
    default:             return MenuKey::None;
    }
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
    // None here gets them tracked, so holding one acts only once.
    const int slot = s_remap.find(id);
    const PcKey key = slot >= 0 ? PcKey(int(PcKey::Remap0) + slot) : toPcKey(item.vk);
    const bool first = feed.down(id, key, item.SHIFT);
    if (!first) return;
    switch (item.vk) {
    case fabgl::VK_F3:
        menuOpen();
        feed.releaseHeld();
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

} // namespace

void inputTask(void*)
{
    fabgl::Keyboard* const keyboard = fabgl::PS2Controller::keyboard();
    fabgl::Mouse* const mouse = fabgl::PS2Controller::mouse();
    const bool haveMouse = mouse->isMouseAvailable();

    KeyFeed feed(*s_mapper);
    KeyMapMode mode = KeyMapMode::Symbol;
    MouseJoystick stick(s_machine->joy);    // inputBegin has centred the sticks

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
    MouseJoystick(machine.joy).begin();     // before the search: it takes seconds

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
