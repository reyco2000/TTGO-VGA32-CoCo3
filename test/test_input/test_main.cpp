// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_input/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: PS/2 key identity and mapping.
// ============================================================================
#include <unity.h>
#include <cstring>
#include "emu/keyboard.h"
#include "emu/keymap.h"
#include "platform/input_logic.h"

using namespace emu;

static KeyMatrix km;
static KeyMapper* mapper;
static KeyFeed* feed;
static JoystickState js;
static JoyButtons buttons;
static MouseJoystick* mouse;
static KeyJoystick* keys;
// Made-up key codes: the class only compares them.
enum : uint16_t { kL = 10, kR = 11, kU = 12, kD = 13, kF1 = 14, kF2 = 15, kOther = 16 };
static const KeyStickKeys kKeys = {kL, kR, kU, kD, kF1, kF2};

void setUp()
{
    km.clear();
    mapper = new KeyMapper(km);
    feed = new KeyFeed(*mapper);
    js = JoystickState{};
    buttons = JoyButtons{};
    mouse = new MouseJoystick(js, buttons);
    mouse->begin();
    keys = new KeyJoystick(js, buttons, kKeys);
}
void tearDown() { delete feed; delete mapper; delete mouse; delete keys; }

static bool down(CocoKey k)
{
    const uint8_t v = static_cast<uint8_t>(k);
    return km.row[v >> 3] & (1u << (v & 7));
}
static int count()
{
    int n = 0;
    for (int i = 0; i < 7; i++) for (int b = 0; b < 8; b++) n += (km.row[i] >> b) & 1;
    return n;
}

// PS/2 set 2 codes as FabGL leaves them in VirtualKeyItem.scancode.
static constexpr uint16_t kApostrophe = 0x52, kLShift = 0x12, kF12 = 0x07;

// --- key identity from the scancode bytes -----------------------------------

void test_identity_same_for_down_and_up()
{
    const uint8_t dn[8] = {0x52, 0}, up[8] = {0xF0, 0x52, 0};
    TEST_ASSERT_EQUAL_HEX16(0x52, keyIdentity(dn, 7));
    TEST_ASSERT_EQUAL_HEX16(0x52, keyIdentity(up, 8));
}
void test_identity_extended_keys_are_distinct()
{
    const uint8_t dn[8] = {0xE0, 0x75, 0}, up[8] = {0xE0, 0xF0, 0x75, 0}, plain[8] = {0x75, 0};
    TEST_ASSERT_EQUAL_HEX16(keyIdentity(dn, 1), keyIdentity(up, 2));
    TEST_ASSERT_NOT_EQUAL(keyIdentity(plain, 1), keyIdentity(dn, 1));
}
void test_identity_without_scancode_uses_the_vk()
{
    // Items from Keyboard::injectVirtualKey carry no scancode.
    const uint8_t none[8] = {0};
    TEST_ASSERT_EQUAL_HEX16(keyIdentity(none, 42), keyIdentity(none, 42));
    TEST_ASSERT_NOT_EQUAL(keyIdentity(none, 42), keyIdentity(none, 43));
}

// --- unshifted identity -----------------------------------------------------

void test_unshifted_identity_table()
{
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::QUOTEDBL) == PcKey::QUOTE);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::LESS) == PcKey::COMMA);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::GREATER) == PcKey::PERIOD);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::QUESTION) == PcKey::SLASH);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::COLON) == PcKey::SEMICOLON);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::PLUS) == PcKey::EQUALS);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::EXCLAIM) == PcKey::D1);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::AT) == PcKey::D2);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::HASH) == PcKey::D3);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::DOLLAR) == PcKey::D4);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::PERCENT) == PcKey::D5);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::AMPERSAND) == PcKey::D7);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::ASTERISK) == PcKey::D8);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::LEFTPAREN) == PcKey::D9);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::RIGHTPAREN) == PcKey::D0);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::CARET) == PcKey::D6);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::UNDERSCORE) == PcKey::MINUS);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::LEFTBRACE) == PcKey::LEFTBRACKET);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::A) == PcKey::A);
    TEST_ASSERT_TRUE(unshiftedIdentity(PcKey::QUOTE) == PcKey::QUOTE);
}

// --- keys through the mapper ------------------------------------------------

void test_symbol_shift_quote_gives_coco_double_quote()
{
    feed->down(kLShift, PcKey::LSHIFT, false);
    feed->down(kApostrophe, PcKey::QUOTEDBL, true);
    TEST_ASSERT_TRUE(down(CocoKey::K2));
    TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
    feed->up(kApostrophe);
    feed->up(kLShift);
    TEST_ASSERT_EQUAL(0, count());
}
void test_positional_shift_quote_is_the_key_at_that_position()
{
    feed->setMode(KeyMapMode::Positional);
    feed->down(kLShift, PcKey::LSHIFT, false);
    feed->down(kApostrophe, PcKey::QUOTEDBL, true);  // FabGL's distinct shifted vkey
    TEST_ASSERT_TRUE(down(CocoKey::K7));
    TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
    TEST_ASSERT_FALSE(down(CocoKey::K2));
    feed->up(kApostrophe);
    feed->up(kLShift);
    TEST_ASSERT_EQUAL(0, count());
}
void test_positional_shift_2_is_coco_shift_2()
{
    feed->setMode(KeyMapMode::Positional);
    feed->down(kLShift, PcKey::LSHIFT, false);
    feed->down(0x1E, PcKey::AT, true);
    TEST_ASSERT_TRUE(down(CocoKey::K2));
    TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
    TEST_ASSERT_FALSE(down(CocoKey::AT));
}
// Each is the CoCo key at that place on the keyboard, per MAME coco12.cpp: 0 : - in the
// number row, @ next to P.
static void checkPositional(uint16_t id, PcKey key, bool shift, CocoKey coco)
{
    feed->setMode(KeyMapMode::Positional);
    if (shift) feed->down(kLShift, PcKey::LSHIFT, false);
    feed->down(id, key, shift);
    TEST_ASSERT_TRUE(down(coco));
    TEST_ASSERT_EQUAL(shift, down(CocoKey::SHIFT));
    TEST_ASSERT_EQUAL(shift ? 2 : 1, count());
    feed->up(id);
    if (shift) feed->up(kLShift);
    TEST_ASSERT_EQUAL(0, count());
}
void test_positional_colon_is_the_minus_key() { checkPositional(0x4E, PcKey::MINUS, false, CocoKey::COLON); }
void test_positional_star_is_shift_minus() { checkPositional(0x4E, PcKey::UNDERSCORE, true, CocoKey::COLON); }
void test_positional_minus_is_the_equals_key() { checkPositional(0x55, PcKey::EQUALS, false, CocoKey::MINUS); }
void test_positional_equals_is_shift_equals() { checkPositional(0x55, PcKey::PLUS, true, CocoKey::MINUS); }
void test_positional_at_is_the_bracket_key() { checkPositional(0x54, PcKey::LEFTBRACKET, false, CocoKey::AT); }
void test_positional_shift_at_is_shift_bracket() { checkPositional(0x54, PcKey::LEFTBRACE, true, CocoKey::AT); }
void test_positional_ampersand_is_shift_6() { checkPositional(0x36, PcKey::CARET, true, CocoKey::K6); }
void test_positional_plus_is_shift_semicolon() { checkPositional(0x4C, PcKey::COLON, true, CocoKey::SEMI); }
void test_symbol_mode_has_no_caret_or_underscore_or_bracket()
{
    feed->down(0x36, PcKey::CARET, false);
    feed->down(0x4E, PcKey::UNDERSCORE, false);
    feed->down(0x54, PcKey::LEFTBRACKET, false);
    TEST_ASSERT_EQUAL(0, count());
}
// The vkey at release may differ from the one at press; the key must still come up.
void test_release_by_scancode_when_shift_went_first()
{
    feed->down(kLShift, PcKey::LSHIFT, false);
    feed->down(kApostrophe, PcKey::QUOTEDBL, true);
    feed->up(kLShift);
    TEST_ASSERT_TRUE(down(CocoKey::K2));
    feed->up(kApostrophe);
    TEST_ASSERT_EQUAL(0, count());
}
void test_repeat_after_shift_change_keeps_the_first_key()
{
    TEST_ASSERT_TRUE(feed->down(kApostrophe, PcKey::QUOTE, false));
    TEST_ASSERT_FALSE(feed->down(kApostrophe, PcKey::QUOTEDBL, true));   // typematic, now shifted
    TEST_ASSERT_TRUE(down(CocoKey::K7));
    TEST_ASSERT_FALSE(down(CocoKey::K2));
    feed->up(kApostrophe);
    TEST_ASSERT_EQUAL(0, count());
}
void test_action_key_fires_once_while_held()
{
    TEST_ASSERT_TRUE(feed->down(kF12, PcKey::None, false));
    TEST_ASSERT_FALSE(feed->down(kF12, PcKey::None, false));
    feed->up(kF12);
    TEST_ASSERT_TRUE(feed->down(kF12, PcKey::None, false));
    TEST_ASSERT_EQUAL(0, count());
}
void test_up_of_unknown_key_is_harmless()
{
    feed->up(0x33);
    TEST_ASSERT_EQUAL(0, count());
}
// --- the menu's side of it ---------------------------------------------------

void test_release_held_clears_the_matrix_and_mutes_the_key_until_its_release()
{
    feed->down(kLShift, PcKey::LSHIFT, false);
    feed->down(0x1C, PcKey::A, true);
    TEST_ASSERT_TRUE(down(CocoKey::A));
    feed->releaseHeld();
    TEST_ASSERT_EQUAL(0, count());
    TEST_ASSERT_FALSE(feed->down(0x1C, PcKey::A, true));    // typematic, still the same press
    TEST_ASSERT_EQUAL(0, count());
    feed->up(0x1C);
    TEST_ASSERT_EQUAL(0, count());
    feed->up(kLShift);
    TEST_ASSERT_EQUAL(0, count());
    TEST_ASSERT_TRUE(feed->down(0x1C, PcKey::A, false));    // a new press counts again
    TEST_ASSERT_TRUE(down(CocoKey::A));
    TEST_ASSERT_FALSE(down(CocoKey::SHIFT));
}
void test_keys_pressed_in_the_menu_stay_out_of_the_matrix_after_it()
{
    constexpr uint16_t kEsc = 0x76;
    TEST_ASSERT_TRUE(feed->down(kEsc, PcKey::None, false));     // closes the menu
    feed->releaseHeld();
    TEST_ASSERT_FALSE(feed->down(kEsc, PcKey::ESC, false));     // Esc still held, typematic
    TEST_ASSERT_EQUAL(0, count());
    feed->up(kEsc);
    TEST_ASSERT_TRUE(feed->down(kEsc, PcKey::ESC, false));
    TEST_ASSERT_TRUE(down(CocoKey::BREAK));
}
void test_more_keys_than_slots_leave_nothing_stuck()
{
    for (uint16_t id = 1; id <= 40; id++) feed->down(id, PcKey::A, false);
    TEST_ASSERT_TRUE(down(CocoKey::A));
    for (uint16_t id = 1; id <= 40; id++) feed->up(id);
    TEST_ASSERT_EQUAL(0, count());
}
void test_mode_change_keeps_what_is_held()
{
    feed->down(kApostrophe, PcKey::QUOTE, false);
    feed->setMode(KeyMapMode::Positional);
    feed->up(kApostrophe);
    TEST_ASSERT_EQUAL(0, count());
}

// --- mouse ------------------------------------------------------------------

void test_mouse_starts_centred_on_both_sticks()
{
    for (int i = 0; i < 4; i++) TEST_ASSERT_EQUAL(31, js.axis[i]);
    TEST_ASSERT_EQUAL(0, js.buttons);
}
void test_mouse_axis_is_position_over_four()
{
    mouse->move(4, 0, false, false);
    TEST_ASSERT_EQUAL(32, js.axis[0]);
    TEST_ASSERT_EQUAL(31, js.axis[1]);
    mouse->move(-1, 0, false, false);       // 127 / 4
    TEST_ASSERT_EQUAL(31, js.axis[0]);
}
void test_mouse_y_up_lowers_the_axis()
{
    mouse->move(0, 8, false, false);        // PS/2: up is positive
    TEST_ASSERT_EQUAL(29, js.axis[1]);
}
void test_mouse_clamps_at_both_ends()
{
    mouse->move(-1000, 1000, false, false);
    TEST_ASSERT_EQUAL(0, js.axis[0]);
    TEST_ASSERT_EQUAL(0, js.axis[1]);
    mouse->move(4, 0, false, false);        // no travel stored past the edge
    TEST_ASSERT_EQUAL(1, js.axis[0]);
    mouse->move(1000, -1000, false, false);
    TEST_ASSERT_EQUAL(63, js.axis[0]);
    TEST_ASSERT_EQUAL(63, js.axis[1]);
}
void test_mouse_overflow_is_ignored_per_axis()
{
    mouse->move(200, 8, true, false);
    TEST_ASSERT_EQUAL(31, js.axis[0]);
    TEST_ASSERT_EQUAL(29, js.axis[1]);
}
void test_mouse_leaves_the_other_stick_alone()
{
    mouse->move(40, 40, false, false);
    TEST_ASSERT_EQUAL(31, js.axis[2]);
    TEST_ASSERT_EQUAL(31, js.axis[3]);
}
void test_mouse_buttons_right_stick()
{
    mouse->buttons(true, false);
    TEST_ASSERT_EQUAL_HEX8(0x01, js.buttons);   // left -> right fire 1, PA0
    mouse->buttons(false, true);
    TEST_ASSERT_EQUAL_HEX8(0x04, js.buttons);   // right -> right fire 2, PA2
    mouse->buttons(false, false);
    TEST_ASSERT_EQUAL_HEX8(0x00, js.buttons);
}
void test_mouse_buttons_left_stick()
{
    mouse->select(true);
    mouse->buttons(true, false);
    TEST_ASSERT_EQUAL_HEX8(0x02, js.buttons);   // left -> left fire 1, PA1
    mouse->buttons(false, true);
    TEST_ASSERT_EQUAL_HEX8(0x08, js.buttons);   // right -> left fire 2, PA3
}
void test_mouse_select_moves_to_the_left_stick()
{
    mouse->move(40, 0, false, false);
    mouse->buttons(true, false);
    mouse->select(true);
    TEST_ASSERT_EQUAL(31, js.axis[0]);          // right stick back to centre, released
    TEST_ASSERT_EQUAL(41, js.axis[2]);
    TEST_ASSERT_EQUAL_HEX8(0x00, js.buttons);
    mouse->move(4, 0, false, false);
    TEST_ASSERT_EQUAL(42, js.axis[2]);
    TEST_ASSERT_EQUAL(31, js.axis[0]);
}
void test_mouse_select_same_stick_changes_nothing()
{
    mouse->buttons(true, false);
    mouse->select(false);
    TEST_ASSERT_EQUAL_HEX8(0x01, js.buttons);
}
// PEEK(65280) must change with the buttons: scan with no strobe active.
void test_mouse_buttons_reach_pa_through_the_scan()
{
    mouse->buttons(true, false);
    TEST_ASSERT_EQUAL_HEX8(0x7E, scanMatrix(km, 0xFF, 0xFF, js.buttons).paIn);
    mouse->buttons(false, true);
    TEST_ASSERT_EQUAL_HEX8(0x7B, scanMatrix(km, 0xFF, 0xFF, js.buttons).paIn);
}

// --- key remap --------------------------------------------------------------

void test_remap_set_find_clear()
{
    KeyRemap r;
    TEST_ASSERT_EQUAL(-1, r.find(0x1C));
    r.set(3, 0x1C, 65);
    TEST_ASSERT_EQUAL(3, r.find(0x1C));
    TEST_ASSERT_EQUAL_HEX16(0x1C, r.id(3));
    TEST_ASSERT_EQUAL(65, r.vk(3));
    r.clear(3);
    TEST_ASSERT_EQUAL(-1, r.find(0x1C));
    TEST_ASSERT_EQUAL(0, r.id(3));
}
void test_remap_set_steals_the_key()
{
    KeyRemap r;
    r.set(3, 0x1C, 65);
    r.set(7, 0x1C, 65);
    TEST_ASSERT_EQUAL(7, r.find(0x1C));
    TEST_ASSERT_EQUAL(0, r.id(3));
    r.set(7, 0x1C, 65);     // again on the same slot keeps it
    TEST_ASSERT_EQUAL(7, r.find(0x1C));
}
void test_remap_set_out_of_range_and_zero_id()
{
    KeyRemap r;
    r.set(-1, 5, 5);
    r.set(kRemapCount, 5, 5);
    TEST_ASSERT_EQUAL(-1, r.find(5));
    r.set(2, 5, 5);
    r.set(2, 0, 0);         // id 0 is "none"
    TEST_ASSERT_EQUAL(-1, r.find(5));
    TEST_ASSERT_EQUAL(-1, r.find(0));
}
void test_remap_clear_all()
{
    KeyRemap r;
    r.set(0, 1, 1);
    r.set(30, 2, 2);
    r.clearAll();
    TEST_ASSERT_EQUAL(-1, r.find(1));
    TEST_ASSERT_EQUAL(-1, r.find(2));
}
void test_remap_bindable()
{
    const uint16_t reserved[] = {10, 20};
    TEST_ASSERT_TRUE(KeyRemap::bindable(30, reserved, 2));
    TEST_ASSERT_FALSE(KeyRemap::bindable(10, reserved, 2));
    TEST_ASSERT_FALSE(KeyRemap::bindable(20, reserved, 2));
    TEST_ASSERT_FALSE(KeyRemap::bindable(0, reserved, 2));
}
void test_remap_round_trip()
{
    KeyRemap a;
    a.set(0, 0x1C, 65);
    a.set(26, 0x1E1, 120);
    a.set(30, 0x8000 | 77, 77);
    char buf[512];
    TEST_ASSERT_TRUE(a.serialize(buf, sizeof buf, "fr"));
    TEST_ASSERT_EQUAL_STRING_LEN("keyboard v1\nlang=fr\n", buf, 20);
    KeyRemap b;
    b.set(5, 9, 9);                 // parse starts clean
    char lang[8];
    TEST_ASSERT_TRUE(b.parse(buf, lang, sizeof lang));
    TEST_ASSERT_EQUAL_STRING("fr", lang);
    for (int i = 0; i < kRemapCount; i++) {
        TEST_ASSERT_EQUAL_HEX16(a.id(i), b.id(i));
        TEST_ASSERT_EQUAL(a.vk(i), b.vk(i));
    }
}
void test_remap_serialize_too_small()
{
    KeyRemap a;
    a.set(0, 0x1C, 65);
    char buf[64];
    TEST_ASSERT_FALSE(a.serialize(buf, 10, "us"));
    TEST_ASSERT_FALSE(a.serialize(buf, 34, "us"));    // header and kjoy fit, the map line doesn't
    TEST_ASSERT_FALSE(a.serialize(buf, 0, "us"));
    TEST_ASSERT_TRUE(a.serialize(buf, sizeof buf, "us"));
}
void test_remap_parse_skips_bad_lines()
{
    const char* text =
        "keyboard v1\r\n"
        "lang=de\n"
        "junk line\n"
        "map 1 1c 65\n"
        "map 99 1d 66\n"       // out of range
        "map -1 1d 66\n"
        "map 2 zz 66\n"        // bad id
        "map 3 0 66\n"         // id 0
        "map 4 1e\n"           // no vk
        "map 5 1f 67 extra\n"
        "map 6 10000 67\n"     // id too big
        "future thing\n"
        "map 30 2a 68";         // no final newline
    KeyRemap r;
    char lang[8];
    TEST_ASSERT_TRUE(r.parse(text, lang, sizeof lang));
    TEST_ASSERT_EQUAL_STRING("de", lang);
    TEST_ASSERT_EQUAL(1, r.find(0x1C));
    TEST_ASSERT_EQUAL(30, r.find(0x2A));
    int n = 0;
    for (int i = 0; i < kRemapCount; i++) n += r.id(i) != 0;
    TEST_ASSERT_EQUAL(2, n);
}
void test_remap_parse_missing_header()
{
    KeyRemap r;
    r.set(1, 7, 7);
    char lang[8] = "zz";
    TEST_ASSERT_FALSE(r.parse("lang=us\nmap 1 1c 65\n", lang, sizeof lang));
    TEST_ASSERT_EQUAL(-1, r.find(0x1C));
    TEST_ASSERT_EQUAL(-1, r.find(7));
    TEST_ASSERT_FALSE(r.parse("", lang, sizeof lang));
    TEST_ASSERT_FALSE(r.parse("keyboard v2\n", lang, sizeof lang));
    TEST_ASSERT_TRUE(r.parse("keyboard v1\n", nullptr, 0));
}
void test_remap_lang_truncated()
{
    KeyRemap r;
    char lang[3];
    TEST_ASSERT_TRUE(r.parse("keyboard v1\nlang=abcdef\n", lang, sizeof lang));
    TEST_ASSERT_EQUAL_STRING("ab", lang);
}

// The key a binding names is what goes down, and a rebind while it is held still releases.
void test_remap_through_the_feed_and_rebind_while_held()
{
    KeyRemap r;
    r.set(2, 0x1C, 65);
    const PcKey t = PcKey(int(PcKey::Remap0) + r.find(0x1C));
    feed->down(0x1C, t, false);
    TEST_ASSERT_TRUE(down(CocoKey::K3));
    TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
    r.clear(r.find(0x1C));              // rebound (here cleared) with the key still down
    r.set(22, 0x1D, 66);
    feed->up(0x1C);
    TEST_ASSERT_EQUAL(0, count());
}

void test_lang_codes_round_trip()
{
    for (unsigned i = 0; i < unsigned(KbdLang::Count); i++) {
        const KbdLang l = KbdLang(i);
        TEST_ASSERT_TRUE(kbdLangFromCode(kbdLangCode(l)) == l);
        TEST_ASSERT_TRUE(strlen(kbdLangName(l)) > 0);
    }
    TEST_ASSERT_EQUAL_STRING("es-la", kbdLangCode(KbdLang::EsLatam));
    TEST_ASSERT_EQUAL_STRING("Portuguese BR", kbdLangName(KbdLang::PtBr));
}
void test_lang_unknown_code_is_us()
{
    TEST_ASSERT_TRUE(kbdLangFromCode("") == KbdLang::US);
    TEST_ASSERT_TRUE(kbdLangFromCode("klingon") == KbdLang::US);
    TEST_ASSERT_TRUE(kbdLangFromCode("PT-BR") == KbdLang::US);      // codes are lower case
    TEST_ASSERT_TRUE(kbdLangFromCode(nullptr) == KbdLang::US);
}
void test_lang_survives_a_serialize_parse_cycle()
{
    KeyRemap r;
    r.set(3, 0x1C, 70);
    char buf[256], code[16];
    for (unsigned i = 0; i < unsigned(KbdLang::Count); i++) {
        TEST_ASSERT_TRUE(r.serialize(buf, sizeof buf, kbdLangCode(KbdLang(i))));
        KeyRemap back;
        TEST_ASSERT_TRUE(back.parse(buf, code, sizeof code));
        TEST_ASSERT_TRUE(kbdLangFromCode(code) == KbdLang(i));
        TEST_ASSERT_EQUAL_INT(1, back.count());
    }
}
void test_remap_count()
{
    KeyRemap r;
    TEST_ASSERT_EQUAL_INT(0, r.count());
    r.set(0, 5, 1);
    r.set(1, 6, 1);
    r.set(2, 5, 1);     // steals id 5 from slot 0
    TEST_ASSERT_EQUAL_INT(2, r.count());
    r.clearAll();
    TEST_ASSERT_EQUAL_INT(0, r.count());
}

static bool notOdd(uint16_t vk) { return (vk & 1) == 0; }
void test_drop_unbindable_clears_only_refused_keys()
{
    KeyRemap r;
    r.set(0, 0x10, 3);      // odd vk: refused
    r.set(1, 0x11, 4);
    r.set(2, 0x12, 7);      // refused
    r.dropUnbindable(notOdd);
    TEST_ASSERT_EQUAL_INT(1, r.count());
    TEST_ASSERT_EQUAL_UINT16(0, r.id(0));
    TEST_ASSERT_EQUAL_UINT16(0x11, r.id(1));
    TEST_ASSERT_EQUAL_UINT16(0, r.id(2));
}

// --- keyboard stick ---------------------------------------------------------

void test_keystick_off_takes_no_key()
{
    TEST_ASSERT_EQUAL(kKeyJoyOff, keys->mode());
    TEST_ASSERT_FALSE(keys->owns(kL));
    TEST_ASSERT_FALSE(keys->down(kL));
    TEST_ASSERT_FALSE(keys->down(kF1));
    TEST_ASSERT_FALSE(keys->up(kL));
    for (int i = 0; i < 4; i++) TEST_ASSERT_EQUAL(31, js.axis[i]);
    TEST_ASSERT_EQUAL_HEX8(0, js.buttons);
}
void test_keystick_press_and_release_each_axis()
{
    keys->select(kKeyJoyRight);
    TEST_ASSERT_TRUE(keys->owns(kL));
    TEST_ASSERT_FALSE(keys->owns(kOther));
    TEST_ASSERT_FALSE(keys->down(kOther));
    TEST_ASSERT_TRUE(keys->down(kL));
    TEST_ASSERT_EQUAL(0, js.axis[0]);
    TEST_ASSERT_TRUE(keys->up(kL));
    TEST_ASSERT_EQUAL(31, js.axis[0]);
    keys->down(kR);
    TEST_ASSERT_EQUAL(63, js.axis[0]);
    keys->up(kR);
    TEST_ASSERT_EQUAL(31, js.axis[0]);
    keys->down(kU);
    TEST_ASSERT_EQUAL(0, js.axis[1]);           // up is 0, as the mouse has it
    keys->up(kU);
    TEST_ASSERT_EQUAL(31, js.axis[1]);
    keys->down(kD);
    TEST_ASSERT_EQUAL(63, js.axis[1]);
    TEST_ASSERT_EQUAL(31, js.axis[0]);          // one axis a key
    keys->up(kD);
    TEST_ASSERT_EQUAL(31, js.axis[1]);
    TEST_ASSERT_EQUAL(31, js.axis[2]);          // the left stick untouched
    TEST_ASSERT_EQUAL(31, js.axis[3]);
}
void test_keystick_release_with_the_opposite_held_goes_to_it()
{
    keys->select(kKeyJoyRight);
    keys->down(kL);
    keys->down(kR);                             // the last pressed wins
    TEST_ASSERT_EQUAL(63, js.axis[0]);
    keys->up(kR);
    TEST_ASSERT_EQUAL(0, js.axis[0]);           // left is still held
    keys->up(kL);
    TEST_ASSERT_EQUAL(31, js.axis[0]);
}
void test_keystick_last_pressed_wins_and_first_release_keeps_it()
{
    keys->select(kKeyJoyRight);
    keys->down(kU);
    keys->down(kD);
    TEST_ASSERT_EQUAL(63, js.axis[1]);
    keys->up(kU);                               // not its side: down stays
    TEST_ASSERT_EQUAL(63, js.axis[1]);
    keys->up(kD);
    TEST_ASSERT_EQUAL(31, js.axis[1]);
}
void test_keystick_release_leaves_an_axis_the_mouse_moved()
{
    keys->select(kKeyJoyRight);
    keys->down(kL);
    mouse->move(40, 0, false, false);           // the mouse moved it last
    TEST_ASSERT_EQUAL(41, js.axis[0]);
    keys->up(kL);
    TEST_ASSERT_EQUAL(41, js.axis[0]);
}
void test_keystick_fire_buttons_per_side()
{
    keys->select(kKeyJoyRight);
    keys->down(kF1);
    TEST_ASSERT_EQUAL_HEX8(0x01, js.buttons);
    keys->down(kF2);
    TEST_ASSERT_EQUAL_HEX8(0x05, js.buttons);
    keys->up(kF1);
    TEST_ASSERT_EQUAL_HEX8(0x04, js.buttons);
    keys->up(kF2);
    TEST_ASSERT_EQUAL_HEX8(0x00, js.buttons);
    keys->select(kKeyJoyLeft);
    keys->down(kF1);
    TEST_ASSERT_EQUAL_HEX8(0x02, js.buttons);
    keys->down(kF2);
    TEST_ASSERT_EQUAL_HEX8(0x0A, js.buttons);
    keys->down(kL);
    TEST_ASSERT_EQUAL(0, js.axis[2]);
    TEST_ASSERT_EQUAL(31, js.axis[0]);
}
void test_keystick_and_mouse_buttons_are_ored_on_one_stick()
{
    keys->select(kKeyJoyRight);
    keys->down(kF1);
    mouse->buttons(false, true);
    TEST_ASSERT_EQUAL_HEX8(0x05, js.buttons);
    mouse->buttons(false, false);               // a mouse report doesn't drop the held key
    TEST_ASSERT_EQUAL_HEX8(0x01, js.buttons);
    mouse->buttons(true, false);
    keys->up(kF1);                              // nor a key the held mouse button
    TEST_ASSERT_EQUAL_HEX8(0x01, js.buttons);
    // The two sides: the mouse on the left, the keys on the right.
    mouse->select(true);
    mouse->buttons(true, false);
    keys->down(kF2);
    TEST_ASSERT_EQUAL_HEX8(0x06, js.buttons);
}
void test_keystick_select_centres_the_old_stick_and_keeps_the_mouse_buttons()
{
    keys->select(kKeyJoyRight);
    mouse->select(true);
    mouse->buttons(true, false);                // 0x02
    keys->down(kR);
    keys->down(kD);
    keys->down(kF1);
    TEST_ASSERT_EQUAL_HEX8(0x03, js.buttons);
    keys->select(kKeyJoyLeft);
    TEST_ASSERT_EQUAL(31, js.axis[0]);
    TEST_ASSERT_EQUAL(31, js.axis[1]);
    TEST_ASSERT_EQUAL_HEX8(0x02, js.buttons);   // its own bits only
    keys->up(kR);                               // held before the change: nothing moves
    TEST_ASSERT_EQUAL(31, js.axis[2]);
    keys->select(kKeyJoyLeft);                  // the same: no change
    keys->down(kL);
    keys->select(kKeyJoyOff);
    TEST_ASSERT_EQUAL(31, js.axis[2]);
    TEST_ASSERT_FALSE(keys->owns(kL));
    keys->select(7);                            // out of range is off
    TEST_ASSERT_EQUAL(kKeyJoyOff, keys->mode());
}
void test_keystick_release_all_lets_go_of_held_keys()
{
    keys->select(kKeyJoyRight);
    keys->down(kL);
    keys->down(kF2);
    mouse->select(true);
    mouse->move(40, 0, false, false);
    mouse->buttons(true, false);
    keys->releaseAll();
    TEST_ASSERT_EQUAL(31, js.axis[0]);
    TEST_ASSERT_EQUAL(31, js.axis[1]);
    TEST_ASSERT_EQUAL(41, js.axis[2]);          // the mouse's stick as it was
    TEST_ASSERT_EQUAL_HEX8(0x02, js.buttons);
    keys->up(kL);                               // its release later changes nothing
    TEST_ASSERT_EQUAL(31, js.axis[0]);
    TEST_ASSERT_TRUE(keys->owns(kL));           // still on
}
// With the stick on, a key of it goes nowhere near the matrix (input_ps2.cpp: tracked as None).
void test_keystick_key_tracked_as_none_leaves_the_matrix_clear()
{
    keys->select(kKeyJoyRight);
    TEST_ASSERT_TRUE(keys->owns(kL));
    TEST_ASSERT_TRUE(feed->down(0x16B, PcKey::None, false));
    keys->down(kL);
    TEST_ASSERT_FALSE(feed->down(0x16B, PcKey::None, false));   // a repeat
    TEST_ASSERT_EQUAL(0, count());
    feed->up(0x16B);
    keys->up(kL);
    TEST_ASSERT_EQUAL(31, js.axis[0]);
}
void test_keyjoy_codes()
{
    for (uint8_t i = 0; i < kKeyJoyCount; i++) TEST_ASSERT_EQUAL(i, keyJoyFromCode(keyJoyCode(i)));
    TEST_ASSERT_EQUAL_STRING("right", keyJoyCode(kKeyJoyRight));
    TEST_ASSERT_EQUAL_STRING("off", keyJoyCode(9));
    TEST_ASSERT_EQUAL(kKeyJoyOff, keyJoyFromCode("Right"));
    TEST_ASSERT_EQUAL(kKeyJoyOff, keyJoyFromCode(""));
    TEST_ASSERT_EQUAL(kKeyJoyOff, keyJoyFromCode(nullptr));
}
void test_remap_kjoy_round_trip()
{
    KeyRemap r;
    r.set(3, 0x1C, 70);
    char buf[256], code[16];
    for (uint8_t m = 0; m < kKeyJoyCount; m++) {
        TEST_ASSERT_TRUE(r.serialize(buf, sizeof buf, "fr", m));
        KeyRemap back;
        uint8_t kj = 99;
        TEST_ASSERT_TRUE(back.parse(buf, code, sizeof code, &kj));
        TEST_ASSERT_EQUAL(m, kj);
        TEST_ASSERT_EQUAL_STRING("fr", code);
        TEST_ASSERT_EQUAL_INT(1, back.count());
    }
    TEST_ASSERT_TRUE(r.serialize(buf, sizeof buf, "us", kKeyJoyLeft));
    TEST_ASSERT_EQUAL_STRING_LEN("keyboard v1\nlang=us\nkjoy=left\nmap 3 1c 70\n", buf, 41);
    TEST_ASSERT_TRUE(r.serialize(buf, sizeof buf, "us"));           // no mode given: off
    TEST_ASSERT_NOT_NULL(strstr(buf, "\nkjoy=off\n"));
}
void test_remap_kjoy_missing_or_bad_is_off()
{
    KeyRemap r;
    char code[16];
    uint8_t kj = 99;
    // An old v1 file, before kjoy: still parses, the stick off.
    TEST_ASSERT_TRUE(r.parse("keyboard v1\nlang=it\nmap 2 1c 65\n", code, sizeof code, &kj));
    TEST_ASSERT_EQUAL(kKeyJoyOff, kj);
    TEST_ASSERT_EQUAL_STRING("it", code);
    TEST_ASSERT_EQUAL_INT(1, r.count());
    kj = 99;
    TEST_ASSERT_TRUE(r.parse("keyboard v1\nkjoy=sideways\n", code, sizeof code, &kj));
    TEST_ASSERT_EQUAL(kKeyJoyOff, kj);
    TEST_ASSERT_TRUE(r.parse("keyboard v1\nkjoy=\n", code, sizeof code, &kj));
    TEST_ASSERT_EQUAL(kKeyJoyOff, kj);
    TEST_ASSERT_TRUE(r.parse("keyboard v1\nkjoy=right\r\n", code, sizeof code, &kj));   // CRLF
    TEST_ASSERT_EQUAL(kKeyJoyRight, kj);
    kj = 99;
    TEST_ASSERT_FALSE(r.parse("kjoy=left\n", code, sizeof code, &kj));     // no header
    TEST_ASSERT_EQUAL(kKeyJoyOff, kj);
    TEST_ASSERT_TRUE(r.parse("keyboard v1\nkjoy=left\n", code, sizeof code));   // no out: fine
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_remap_set_find_clear);
    RUN_TEST(test_remap_set_steals_the_key);
    RUN_TEST(test_remap_set_out_of_range_and_zero_id);
    RUN_TEST(test_remap_clear_all);
    RUN_TEST(test_remap_bindable);
    RUN_TEST(test_remap_round_trip);
    RUN_TEST(test_remap_serialize_too_small);
    RUN_TEST(test_remap_parse_skips_bad_lines);
    RUN_TEST(test_remap_parse_missing_header);
    RUN_TEST(test_remap_lang_truncated);
    RUN_TEST(test_remap_through_the_feed_and_rebind_while_held);
    RUN_TEST(test_identity_same_for_down_and_up);
    RUN_TEST(test_identity_extended_keys_are_distinct);
    RUN_TEST(test_identity_without_scancode_uses_the_vk);
    RUN_TEST(test_unshifted_identity_table);
    RUN_TEST(test_symbol_shift_quote_gives_coco_double_quote);
    RUN_TEST(test_positional_shift_quote_is_the_key_at_that_position);
    RUN_TEST(test_positional_shift_2_is_coco_shift_2);
    RUN_TEST(test_positional_colon_is_the_minus_key);
    RUN_TEST(test_positional_star_is_shift_minus);
    RUN_TEST(test_positional_minus_is_the_equals_key);
    RUN_TEST(test_positional_equals_is_shift_equals);
    RUN_TEST(test_positional_at_is_the_bracket_key);
    RUN_TEST(test_positional_shift_at_is_shift_bracket);
    RUN_TEST(test_positional_ampersand_is_shift_6);
    RUN_TEST(test_positional_plus_is_shift_semicolon);
    RUN_TEST(test_symbol_mode_has_no_caret_or_underscore_or_bracket);
    RUN_TEST(test_release_held_clears_the_matrix_and_mutes_the_key_until_its_release);
    RUN_TEST(test_keys_pressed_in_the_menu_stay_out_of_the_matrix_after_it);
    RUN_TEST(test_release_by_scancode_when_shift_went_first);
    RUN_TEST(test_repeat_after_shift_change_keeps_the_first_key);
    RUN_TEST(test_action_key_fires_once_while_held);
    RUN_TEST(test_up_of_unknown_key_is_harmless);
    RUN_TEST(test_more_keys_than_slots_leave_nothing_stuck);
    RUN_TEST(test_mode_change_keeps_what_is_held);
    RUN_TEST(test_mouse_starts_centred_on_both_sticks);
    RUN_TEST(test_mouse_axis_is_position_over_four);
    RUN_TEST(test_mouse_y_up_lowers_the_axis);
    RUN_TEST(test_mouse_clamps_at_both_ends);
    RUN_TEST(test_mouse_overflow_is_ignored_per_axis);
    RUN_TEST(test_mouse_leaves_the_other_stick_alone);
    RUN_TEST(test_mouse_buttons_right_stick);
    RUN_TEST(test_mouse_buttons_left_stick);
    RUN_TEST(test_mouse_select_moves_to_the_left_stick);
    RUN_TEST(test_mouse_select_same_stick_changes_nothing);
    RUN_TEST(test_mouse_buttons_reach_pa_through_the_scan);
    RUN_TEST(test_lang_codes_round_trip);
    RUN_TEST(test_lang_unknown_code_is_us);
    RUN_TEST(test_lang_survives_a_serialize_parse_cycle);
    RUN_TEST(test_remap_count);
    RUN_TEST(test_drop_unbindable_clears_only_refused_keys);
    RUN_TEST(test_keystick_off_takes_no_key);
    RUN_TEST(test_keystick_press_and_release_each_axis);
    RUN_TEST(test_keystick_release_with_the_opposite_held_goes_to_it);
    RUN_TEST(test_keystick_last_pressed_wins_and_first_release_keeps_it);
    RUN_TEST(test_keystick_release_leaves_an_axis_the_mouse_moved);
    RUN_TEST(test_keystick_fire_buttons_per_side);
    RUN_TEST(test_keystick_and_mouse_buttons_are_ored_on_one_stick);
    RUN_TEST(test_keystick_select_centres_the_old_stick_and_keeps_the_mouse_buttons);
    RUN_TEST(test_keystick_release_all_lets_go_of_held_keys);
    RUN_TEST(test_keystick_key_tracked_as_none_leaves_the_matrix_clear);
    RUN_TEST(test_keyjoy_codes);
    RUN_TEST(test_remap_kjoy_round_trip);
    RUN_TEST(test_remap_kjoy_missing_or_bad_is_off);
    return UNITY_END();
}
