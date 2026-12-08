// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_pia/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: the MC6821 PIA.
// ============================================================================
#include <unity.h>
#include "emu/pia6821.h"

using namespace emu;

static Pia6821 pia;
static int     paCalls, pbCalls, ca2Calls, cb2Calls;
static uint8_t lastPa, lastPb;
static bool    lastCa2, lastCb2;

static void onPa(void*, uint8_t v)  { paCalls++; lastPa = v; }
static void onPb(void*, uint8_t v)  { pbCalls++; lastPb = v; }
static void onCa2(void*, bool v)    { ca2Calls++; lastCa2 = v; }
static void onCb2(void*, bool v)    { cb2Calls++; lastCb2 = v; }

void setUp()
{
    pia = Pia6821();
    paCalls = pbCalls = ca2Calls = cb2Calls = 0;
    lastPa = lastPb = 0; lastCa2 = lastCb2 = false;
    pia.onPaWrite = onPa; pia.onPbWrite = onPb;
    pia.onCa2 = onCa2; pia.onCb2 = onCb2;
    pia.reset();
    paCalls = pbCalls = ca2Calls = cb2Calls = 0;
}
void tearDown() {}

void test_ddr_select()
{
    pia.write(0, 0xF0);                 // CR bit2=0 -> DDR
    TEST_ASSERT_EQUAL_UINT8(0xF0, pia.ddrA());
    TEST_ASSERT_EQUAL_UINT8(0xF0, pia.read(0));
    pia.write(1, 0x04);                 // select data
    pia.write(0, 0xA5);
    TEST_ASSERT_EQUAL_UINT8(0xF0, pia.ddrA());
    pia.setPaInput(0x0F);
    TEST_ASSERT_EQUAL_UINT8(0xA0 | 0x0F, pia.read(0));
    pia.write(3, 0x00);
    pia.write(2, 0x3C);
    TEST_ASSERT_EQUAL_UINT8(0x3C, pia.ddrB());
}

void test_ca1_falling_edge_sets_irq()
{
    pia.write(1, 0x01);                 // irq enable, falling edge
    TEST_ASSERT_FALSE(pia.irqA());
    pia.setCa1(false);
    TEST_ASSERT_TRUE(pia.irqA());
    TEST_ASSERT_EQUAL_UINT8(0x80, pia.read(1) & 0x80);
}

void test_ca1_rising_ignored_when_falling_selected()
{
    pia.write(1, 0x01);
    pia.setCa1(false); pia.read(0 + 0);   // DDR read does not clear
    pia.write(1, 0x05);
    pia.read(0);                          // clear
    pia.setCa1(true);
    TEST_ASSERT_FALSE(pia.irqA());
}

void test_read_data_clears_irq()
{
    pia.write(1, 0x05);                 // enable + data select
    pia.setCa1(false);
    TEST_ASSERT_TRUE(pia.irqA());
    pia.read(0);
    TEST_ASSERT_FALSE(pia.irqA());
    TEST_ASSERT_EQUAL_UINT8(0, pia.read(1) & 0x80);
}

void test_irq_masked_when_disabled()
{
    pia.write(1, 0x00);
    pia.setCa1(false);
    TEST_ASSERT_FALSE(pia.irqA());
    TEST_ASSERT_EQUAL_UINT8(0x80, pia.read(1) & 0x80);
}

void test_ca2_manual_output()
{
    pia.write(1, 0x30);                 // 110 -> low
    TEST_ASSERT_FALSE(pia.ca2Out());
    TEST_ASSERT_TRUE(ca2Calls > 0);
    TEST_ASSERT_FALSE(lastCa2);
    pia.write(1, 0x38);                 // 111 -> high
    TEST_ASSERT_TRUE(pia.ca2Out());
    TEST_ASSERT_TRUE(lastCa2);
}

void test_cb2_manual_output()
{
    pia.write(3, 0x30);
    TEST_ASSERT_FALSE(pia.cb2Out());
    pia.write(3, 0x38);
    TEST_ASSERT_TRUE(pia.cb2Out());
    TEST_ASSERT_TRUE(lastCb2);
}

void test_cb1_rising_edge()
{
    pia.write(3, 0x03);                 // enable, rising
    pia.setCb1(false);
    TEST_ASSERT_FALSE(pia.irqB());
    pia.setCb1(true);
    TEST_ASSERT_TRUE(pia.irqB());
    TEST_ASSERT_EQUAL_UINT8(0x80, pia.read(3) & 0x80);
    pia.write(3, 0x07);
    pia.read(2);
    TEST_ASSERT_FALSE(pia.irqB());
}

void test_output_callback_on_write()
{
    pia.write(0, 0xFF);                 // DDR A all out (fires callback)
    pia.write(1, 0x04);
    paCalls = 0;
    pia.write(0, 0x5A);
    TEST_ASSERT_EQUAL_INT(1, paCalls);
    TEST_ASSERT_EQUAL_UINT8(0x5A, lastPa);
    TEST_ASSERT_EQUAL_UINT8(0x5A, pia.paOutput());

    pia.write(2, 0xFF);
    pia.write(3, 0x04);
    pbCalls = 0;
    pia.write(2, 0xC3);
    TEST_ASSERT_EQUAL_INT(1, pbCalls);
    TEST_ASSERT_EQUAL_UINT8(0xC3, lastPb);
    TEST_ASSERT_EQUAL_UINT8(0xC3, pia.pbOutput());
}

void test_port_a_input_mixing()
{
    pia.write(0, 0x0F);
    pia.write(1, 0x04);
    pia.write(0, 0x05);
    pia.setPaInput(0xA0);
    TEST_ASSERT_EQUAL_UINT8(0xA5, pia.read(0));
    TEST_ASSERT_EQUAL_UINT8(0xA5, pia.paOutput());
}

void test_cb2_strobe_on_port_b_write()
{
    pia.write(2, 0xFF);
    pia.write(3, 0x24);                 // CB2 strobe, reset by CB1 (bit3=0), data select
    TEST_ASSERT_TRUE(pia.cb2Out());
    pia.write(2, 0x11);
    TEST_ASSERT_FALSE(pia.cb2Out());
    pia.setCb1(true); pia.setCb1(false);  // falling edge? bit1=0 -> falling sets flag
    pia.read(2);
    TEST_ASSERT_TRUE(pia.cb2Out());
}

void test_reset_state()
{
    pia.write(1, 0x3F);
    pia.reset();
    TEST_ASSERT_EQUAL_UINT8(0, pia.read(1));
    TEST_ASSERT_FALSE(pia.irqA());
    TEST_ASSERT_EQUAL_UINT8(0, pia.ddrA());
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_ddr_select);
    RUN_TEST(test_ca1_falling_edge_sets_irq);
    RUN_TEST(test_ca1_rising_ignored_when_falling_selected);
    RUN_TEST(test_read_data_clears_irq);
    RUN_TEST(test_irq_masked_when_disabled);
    RUN_TEST(test_ca2_manual_output);
    RUN_TEST(test_cb2_manual_output);
    RUN_TEST(test_cb1_rising_edge);
    RUN_TEST(test_output_callback_on_write);
    RUN_TEST(test_port_a_input_mixing);
    RUN_TEST(test_cb2_strobe_on_port_b_write);
    RUN_TEST(test_reset_state);
    return UNITY_END();
}
