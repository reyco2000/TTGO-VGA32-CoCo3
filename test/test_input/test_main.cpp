// license:BSD-3-Clause
// copyright-holders:reyco
#include <unity.h>
#include "emu/keyboard.h"
#include "emu/keymap.h"
#include "platform/input_logic.h"

using namespace emu;

static KeyMatrix km;
static KeyMapper* mapper;
static KeyFeed* feed;
static JoystickState js;
static MouseJoystick* mouse;

void setUp()
{
    km.clear();
    mapper = new KeyMapper(km);
    feed = new KeyFeed(*mapper);
    js = JoystickState{};
    mouse = new MouseJoystick(js);
    mouse->begin();
}
void tearDown() { delete feed; delete mapper; delete mouse; }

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

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_identity_same_for_down_and_up);
    RUN_TEST(test_identity_extended_keys_are_distinct);
    RUN_TEST(test_identity_without_scancode_uses_the_vk);
    RUN_TEST(test_unshifted_identity_table);
    RUN_TEST(test_symbol_shift_quote_gives_coco_double_quote);
    RUN_TEST(test_positional_shift_quote_is_the_key_at_that_position);
    RUN_TEST(test_positional_shift_2_is_coco_shift_2);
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
    return UNITY_END();
}
