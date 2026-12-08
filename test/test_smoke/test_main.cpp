// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_smoke/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: smoke checks (cycle ratio, RAM size).
// ============================================================================
#include <unity.h>
#include "emu/config.h"

using namespace emu;

void setUp() {}
void tearDown() {}

void test_cycle_ratio() { TEST_ASSERT_TRUE(kCyclesPerLineNormal * 2 == kCyclesPerLineFast); }
void test_ram_size() { TEST_ASSERT_TRUE(kBlockCount * kBlockSize == 512u * 1024u); }

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_cycle_ratio);
    RUN_TEST(test_ram_size);
    return UNITY_END();
}
