// license:BSD-3-Clause
// copyright-holders:reyco
#include <unity.h>
#include "emu/keymap.h"

using namespace emu;

static KeyMatrix km;
static KeyMapper* mp;
void setUp() { km.clear(); mp = new KeyMapper(km); }
void tearDown() { delete mp; }

static bool down(CocoKey k) {
  uint8_t v = static_cast<uint8_t>(k);
  return km.row[v >> 3] & (1u << (v & 7));
}
static int count() {
  int n = 0;
  for (int i = 0; i < 7; i++) for (int b = 0; b < 8; b++) n += (km.row[i] >> b) & 1;
  return n;
}

void test_letter_A() {
  mp->keyDown(PcKey::A, false);
  TEST_ASSERT_TRUE(down(CocoKey::A)); TEST_ASSERT_EQUAL(1, count());
  mp->keyUp(PcKey::A);
  TEST_ASSERT_EQUAL(0, count());
}
void test_letter_passes_real_shift() {
  mp->keyDown(PcKey::A, true);
  TEST_ASSERT_TRUE(down(CocoKey::A)); TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
}
void test_quote_forces_shift() {
  mp->keyDown(PcKey::QUOTEDBL, false);
  TEST_ASSERT_TRUE(down(CocoKey::K2)); TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::QUOTEDBL);
  TEST_ASSERT_EQUAL(0, count());
}
void test_at_suppresses_shift() {
  mp->keyDown(PcKey::LSHIFT, true);
  mp->keyDown(PcKey::AT, true);
  TEST_ASSERT_TRUE(down(CocoKey::AT)); TEST_ASSERT_FALSE(down(CocoKey::SHIFT));
}
void test_release_restores_real_shift() {
  mp->keyDown(PcKey::LSHIFT, true);
  mp->keyDown(PcKey::AT, true);
  mp->keyUp(PcKey::AT);
  TEST_ASSERT_TRUE(down(CocoKey::SHIFT));  // still physically held
  mp->keyDown(PcKey::COLON, true);         // suppress too
  TEST_ASSERT_FALSE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::COLON);
  TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::LSHIFT);
  TEST_ASSERT_EQUAL(0, count());
}
void test_forced_mappings() {
  mp->keyDown(PcKey::ASTERISK, false); TEST_ASSERT_TRUE(down(CocoKey::COLON)); TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::ASTERISK);
  mp->keyDown(PcKey::EQUALS, false); TEST_ASSERT_TRUE(down(CocoKey::MINUS)); TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::EQUALS);
  mp->keyDown(PcKey::PLUS, false); TEST_ASSERT_TRUE(down(CocoKey::SEMI)); TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::PLUS);
  mp->keyDown(PcKey::QUOTE, false); TEST_ASSERT_TRUE(down(CocoKey::K7)); TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::QUOTE);
  TEST_ASSERT_EQUAL(0, count());
}
void test_colon_suppresses_shift() {
  mp->keyDown(PcKey::COLON, true);
  TEST_ASSERT_TRUE(down(CocoKey::COLON)); TEST_ASSERT_FALSE(down(CocoKey::SHIFT));
}
void test_escape_is_break() {
  mp->keyDown(PcKey::ESC, false); TEST_ASSERT_TRUE(down(CocoKey::BREAK));
  mp->keyDown(PcKey::HOME, false); TEST_ASSERT_TRUE(down(CocoKey::CLEAR));
  mp->keyDown(PcKey::LALT, false); TEST_ASSERT_TRUE(down(CocoKey::ALT));
  mp->keyDown(PcKey::LCTRL, false); TEST_ASSERT_TRUE(down(CocoKey::CTRL));
  mp->keyDown(PcKey::F1, false); TEST_ASSERT_TRUE(down(CocoKey::F1));
  mp->keyDown(PcKey::F2, false); TEST_ASSERT_TRUE(down(CocoKey::F2));
  mp->keyDown(PcKey::BACKSPACE, false); TEST_ASSERT_TRUE(down(CocoKey::LEFT));
  mp->keyDown(PcKey::UP, false); TEST_ASSERT_TRUE(down(CocoKey::UP));
  mp->keyDown(PcKey::DOWN, false); TEST_ASSERT_TRUE(down(CocoKey::DOWN));
  mp->keyDown(PcKey::RIGHT, false); TEST_ASSERT_TRUE(down(CocoKey::RIGHT));
  mp->keyDown(PcKey::ENTER, false); TEST_ASSERT_TRUE(down(CocoKey::ENTER));
  mp->keyDown(PcKey::SPACE, false); TEST_ASSERT_TRUE(down(CocoKey::SPACE));
}
void test_f3_f12_not_mapped() {
  mp->keyDown(PcKey::F3, false); mp->keyDown(PcKey::F12, false);
  TEST_ASSERT_EQUAL(0, count());
}
void test_positional_mode_quote() {
  mp->setMode(KeyMapMode::Positional);
  mp->keyDown(PcKey::QUOTE, false);
  TEST_ASSERT_TRUE(down(CocoKey::K7)); TEST_ASSERT_FALSE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::QUOTE);
  mp->keyDown(PcKey::QUOTE, true);
  TEST_ASSERT_TRUE(down(CocoKey::K7)); TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
}
void test_release_all_after_menu() {
  mp->keyDown(PcKey::LSHIFT, true);
  mp->keyDown(PcKey::A, true);
  mp->keyDown(PcKey::QUOTEDBL, true);
  mp->keyDown(PcKey::LCTRL, true);
  mp->releaseAll();
  for (int i = 0; i < 7; i++) TEST_ASSERT_EQUAL_HEX8(0, km.row[i]);
  mp->keyUp(PcKey::A);  // late ups are harmless
  TEST_ASSERT_EQUAL(0, count());
  mp->keyDown(PcKey::A, false);  // shift state also reset
  TEST_ASSERT_FALSE(down(CocoKey::SHIFT));
}
void test_shift_changes_between_press_and_release() {
  mp->keyDown(PcKey::LSHIFT, true);
  mp->keyDown(PcKey::D2, true);
  TEST_ASSERT_TRUE(down(CocoKey::K2)); TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::LSHIFT);
  mp->keyUp(PcKey::D2);
  TEST_ASSERT_EQUAL(0, count());
  // reverse: press 2 unshifted, then shift, release 2 while shifted
  mp->keyDown(PcKey::D2, false);
  mp->keyDown(PcKey::LSHIFT, true);
  mp->keyUp(PcKey::D2);
  TEST_ASSERT_FALSE(down(CocoKey::K2));
  mp->keyUp(PcKey::LSHIFT);
  TEST_ASSERT_EQUAL(0, count());
}
void test_forced_key_survives_shift_change() {
  mp->keyDown(PcKey::LSHIFT, true);
  mp->keyDown(PcKey::AT, true);
  mp->keyUp(PcKey::LSHIFT);
  TEST_ASSERT_TRUE(down(CocoKey::AT)); TEST_ASSERT_FALSE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::AT);
  TEST_ASSERT_EQUAL(0, count());
}
void test_conflict_newest_forcing_key_wins() {
  mp->keyDown(PcKey::QUOTEDBL, false);  // force
  mp->keyDown(PcKey::AT, false);        // suppress, newer
  TEST_ASSERT_TRUE(down(CocoKey::K2)); TEST_ASSERT_TRUE(down(CocoKey::AT));
  TEST_ASSERT_FALSE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::AT);                 // older force takes over again
  TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::QUOTEDBL);
  TEST_ASSERT_EQUAL(0, count());
}
void test_two_pc_keys_same_coco_key() {
  mp->keyDown(PcKey::D7, false);
  mp->setMode(KeyMapMode::Positional);
  mp->keyDown(PcKey::QUOTE, false);
  mp->keyUp(PcKey::D7);
  TEST_ASSERT_TRUE(down(CocoKey::K7));  // still held by the other
  mp->keyUp(PcKey::QUOTE);
  TEST_ASSERT_EQUAL(0, count());
}
void test_key_repeat_no_duplicate() {
  mp->keyDown(PcKey::A, false);
  mp->keyDown(PcKey::A, false);
  mp->keyUp(PcKey::A);
  TEST_ASSERT_EQUAL(0, count());
}

static void applyAndCheck(const uint8_t cur[7], const uint8_t next[7],
                          bool (*bad)(const uint8_t*)) {
  RowWrite w[21];
  int n = planKeyWrites(cur, next, w);
  uint8_t st[7];
  for (int i = 0; i < 7; i++) st[i] = cur[i];
  for (int i = 0; i < n; i++) {
    st[w[i].row] = w[i].value;
    TEST_ASSERT_FALSE(bad(st));
  }
  for (int i = 0; i < 7; i++) TEST_ASSERT_EQUAL_HEX8(next[i], st[i]);
}
static bool has(const uint8_t* r, CocoKey k) {
  uint8_t v = static_cast<uint8_t>(k);
  return r[v >> 3] & (1u << (v & 7));
}
static void setk(uint8_t* r, CocoKey k) {
  uint8_t v = static_cast<uint8_t>(k);
  r[v >> 3] |= 1u << (v & 7);
}
static bool bad2Unshifted(const uint8_t* r) { return has(r, CocoKey::K2) && !has(r, CocoKey::SHIFT); }
static bool badAtShifted(const uint8_t* r) { return has(r, CocoKey::AT) && has(r, CocoKey::SHIFT); }

void test_write_order_press_quote() {
  uint8_t a[7] = {0}, b[7] = {0};
  setk(b, CocoKey::K2); setk(b, CocoKey::SHIFT);
  applyAndCheck(a, b, bad2Unshifted);
}
void test_write_order_release_quote() {
  uint8_t a[7] = {0}, b[7] = {0};
  setk(a, CocoKey::K2); setk(a, CocoKey::SHIFT);
  applyAndCheck(a, b, bad2Unshifted);
}
void test_write_order_press_at_with_shift() {
  uint8_t a[7] = {0}, b[7] = {0};
  setk(a, CocoKey::SHIFT); setk(b, CocoKey::AT);
  applyAndCheck(a, b, badAtShifted);
}
void test_write_order_release_at_with_shift() {
  uint8_t a[7] = {0}, b[7] = {0};
  setk(a, CocoKey::AT); setk(b, CocoKey::SHIFT);
  applyAndCheck(a, b, badAtShifted);
}
void test_flag_shift_clears_when_keys_released() {
  mp->keyDown(PcKey::A, true);
  TEST_ASSERT_TRUE(down(CocoKey::SHIFT));
  mp->keyUp(PcKey::A);
  TEST_ASSERT_FALSE(down(CocoKey::SHIFT));
  TEST_ASSERT_EQUAL(0, count());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_letter_A);
  RUN_TEST(test_letter_passes_real_shift);
  RUN_TEST(test_quote_forces_shift);
  RUN_TEST(test_at_suppresses_shift);
  RUN_TEST(test_release_restores_real_shift);
  RUN_TEST(test_forced_mappings);
  RUN_TEST(test_colon_suppresses_shift);
  RUN_TEST(test_escape_is_break);
  RUN_TEST(test_f3_f12_not_mapped);
  RUN_TEST(test_positional_mode_quote);
  RUN_TEST(test_release_all_after_menu);
  RUN_TEST(test_shift_changes_between_press_and_release);
  RUN_TEST(test_forced_key_survives_shift_change);
  RUN_TEST(test_conflict_newest_forcing_key_wins);
  RUN_TEST(test_two_pc_keys_same_coco_key);
  RUN_TEST(test_key_repeat_no_duplicate);
  RUN_TEST(test_write_order_press_quote);
  RUN_TEST(test_write_order_release_quote);
  RUN_TEST(test_write_order_press_at_with_shift);
  RUN_TEST(test_write_order_release_at_with_shift);
  RUN_TEST(test_flag_shift_clears_when_keys_released);
  return UNITY_END();
}
