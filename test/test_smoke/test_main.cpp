// license:BSD-3-Clause
// copyright-holders:reyco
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
