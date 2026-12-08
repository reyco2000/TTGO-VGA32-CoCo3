// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_keyboard/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: the CoCo keyboard matrix scan.
// ============================================================================
#include <unity.h>
#include "emu/keyboard.h"
#include "emu/joystick.h"

using namespace emu;

static KeyMatrix km;
void setUp() { km.clear(); }
void tearDown() {}

void test_no_keys_pa_7f()
{
    ScanResult r = scanMatrix(km, 0x00, 0x00, 0);
    TEST_ASSERT_EQUAL_HEX8(0x7F, r.paIn);
    TEST_ASSERT_EQUAL_HEX8(0xFF, r.pbIn);
    TEST_ASSERT_FALSE(r.anyPressed);
}

void test_A_key_column_scan()
{
    km.press(CocoKey::A);  // row0 col1
    ScanResult r = scanMatrix(km, 0xFF, static_cast<uint8_t>(~0x02), 0);
    TEST_ASSERT_EQUAL_HEX8(0x7E, r.paIn);
    r = scanMatrix(km, 0xFF, 0xFF, 0);  // no column driven
    TEST_ASSERT_EQUAL_HEX8(0x7F, r.paIn);
}

void test_reverse_scan()
{
    km.press(CocoKey::A);
    ScanResult r = scanMatrix(km, 0xFE, 0xFF, 0);  // row0 low
    TEST_ASSERT_EQUAL_HEX8(0xFD, r.pbIn);
    r = scanMatrix(km, 0xFD, 0xFF, 0);             // row1 low: A not seen
    TEST_ASSERT_EQUAL_HEX8(0xFF, r.pbIn);
}

void test_button_pulls_pa0()
{
    ScanResult r = scanMatrix(km, 0xFF, 0xFF, 0x01);
    TEST_ASSERT_EQUAL_HEX8(0x7E, r.paIn);
    TEST_ASSERT_TRUE(r.anyPressed);
}

void test_any_pressed()
{
    km.press(CocoKey::SHIFT);  // row6 col7
    TEST_ASSERT_TRUE(scanMatrix(km, 0xFF, 0xFF, 0).anyPressed);
    km.release(CocoKey::SHIFT);
    TEST_ASSERT_FALSE(scanMatrix(km, 0xFF, 0xFF, 0).anyPressed);
}

void test_key_positions()
{
    km.press(CocoKey::SPACE);  // row3 bit7
    TEST_ASSERT_EQUAL_HEX8(0x80, km.row[3]);
    km.press(CocoKey::SLASH);  // row5 bit7
    TEST_ASSERT_EQUAL_HEX8(0x80, km.row[5]);
    km.press(CocoKey::ENTER);  // row6 bit0
    TEST_ASSERT_EQUAL_HEX8(0x01, km.row[6]);
}

void test_comparator_threshold()
{
    TEST_ASSERT_TRUE(joyComparator(31, 32));
    TEST_ASSERT_TRUE(joyComparator(32, 32));   // MAME: joy_val >= dac
    TEST_ASSERT_FALSE(joyComparator(33, 32));
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_no_keys_pa_7f);
    RUN_TEST(test_A_key_column_scan);
    RUN_TEST(test_reverse_scan);
    RUN_TEST(test_button_pulls_pa0);
    RUN_TEST(test_any_pressed);
    RUN_TEST(test_key_positions);
    RUN_TEST(test_comparator_threshold);
    return UNITY_END();
}
