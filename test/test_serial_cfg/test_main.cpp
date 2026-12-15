// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_serial_cfg/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  /coco/serial.cfg (Tasks 70 and 71, serial_logic.h): parsing, defaults, writing, the summary.
// ============================================================================
#include <unity.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "platform/serial_logic.h"

void setUp() {}
void tearDown() {}

static void assertDefaults(const SerialCfg& c)
{
    TEST_ASSERT_FALSE(c.on);
    TEST_ASSERT_FALSE(c.terminal);
    TEST_ASSERT_EQUAL_UINT32(600, c.baud);
    TEST_ASSERT_TRUE(c.dest == SerialDest::Console);
}

void test_no_file_is_the_defaults()
{
    SerialCfg c;
    c.on = c.terminal = true;
    c.baud = 9600;
    TEST_ASSERT_EQUAL_INT(0, serialCfgParse(nullptr, &c));
    assertDefaults(c);
    c.on = true;
    TEST_ASSERT_EQUAL_INT(0, serialCfgParse("", &c));
    assertDefaults(c);
    TEST_ASSERT_EQUAL_INT(0, serialCfgParse("# nothing here\nother=1\n", &c));
    assertDefaults(c);
}

void test_every_key_and_value()
{
    SerialCfg c;
    TEST_ASSERT_EQUAL_INT(0, serialCfgParse("port=console\nmode=terminal\nbaud=9600\ndest=both\n", &c));
    TEST_ASSERT_TRUE(c.on);
    TEST_ASSERT_TRUE(c.terminal);
    TEST_ASSERT_EQUAL_UINT32(9600, c.baud);
    TEST_ASSERT_TRUE(c.dest == SerialDest::Both);
    TEST_ASSERT_EQUAL_INT(0, serialCfgParse("port=off\nmode=printer\nbaud=300\ndest=file\n", &c));
    TEST_ASSERT_FALSE(c.on);
    TEST_ASSERT_FALSE(c.terminal);
    TEST_ASSERT_EQUAL_UINT32(300, c.baud);
    TEST_ASSERT_TRUE(c.dest == SerialDest::File);
    for (uint32_t b : kSerialBauds) {
        char t[32];
        snprintf(t, sizeof t, "baud=%u", unsigned(b));
        TEST_ASSERT_EQUAL_INT(0, serialCfgParse(t, &c));
        TEST_ASSERT_EQUAL_UINT32(b, c.baud);
    }
}

// net_config.h's rules: key and value in any case, blanks trimmed, CRLF, the last line counts.
void test_case_blanks_crlf_and_last_line_wins()
{
    SerialCfg c;
    TEST_ASSERT_EQUAL_INT(0, serialCfgParse("  PORT =  Console \r\nMode\t=\tTERMINAL\r\nBaud = 2400\r\n", &c));
    TEST_ASSERT_TRUE(c.on);
    TEST_ASSERT_TRUE(c.terminal);
    TEST_ASSERT_EQUAL_UINT32(2400, c.baud);
    TEST_ASSERT_EQUAL_INT(0, serialCfgParse("port=console\nport=off\nbaud=1200\nbaud=4800", &c));
    TEST_ASSERT_FALSE(c.on);
    TEST_ASSERT_EQUAL_UINT32(4800, c.baud);
}

// A bad value is skipped and counted: the key keeps its default, or an earlier good line's.
void test_bad_values_fall_back()
{
    SerialCfg c;
    TEST_ASSERT_EQUAL_INT(4, serialCfgParse("port=yes\nmode=modem\nbaud=19200\ndest=printer\n", &c));
    assertDefaults(c);
    for (const char* b : {"baud=", "baud=600x", "baud=-600", "baud=0600000", "baud=1234", "baud=0", "baud=600 baud"}) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, serialCfgParse(b, &c), b);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(600, c.baud, b);
    }
    TEST_ASSERT_EQUAL_INT(1, serialCfgParse("baud=2400\nbaud=abc\n", &c));
    TEST_ASSERT_EQUAL_UINT32(2400, c.baud);
    TEST_ASSERT_EQUAL_INT(1, serialCfgParse("port=consoles\n", &c));
    TEST_ASSERT_FALSE(c.on);
    // Not a key= line of ours: ignored, not counted.
    TEST_ASSERT_EQUAL_INT(0, serialCfgParse("portx=console\nport console\n", &c));
    TEST_ASSERT_FALSE(c.on);
}

void test_serialize_round_trips()
{
    char out[96];
    for (int k = 0; k < 2 * 2 * kSerialBaudCount * 3; k++) {
        SerialCfg c;
        c.on = k & 1;
        c.terminal = k & 2;
        c.baud = kSerialBauds[(k >> 2) % kSerialBaudCount];
        c.dest = SerialDest((k >> 2) / kSerialBaudCount);
        TEST_ASSERT_TRUE(serialCfgSerialize(c, out, sizeof out));
        TEST_ASSERT_EQUAL_CHAR('\n', out[strlen(out) - 1]);
        SerialCfg back;
        TEST_ASSERT_EQUAL_INT(0, serialCfgParse(out, &back));
        TEST_ASSERT_EQUAL(c.on, back.on);
        TEST_ASSERT_EQUAL(c.terminal, back.terminal);
        TEST_ASSERT_EQUAL_UINT32(c.baud, back.baud);
        TEST_ASSERT_TRUE(c.dest == back.dest);
    }
    SerialCfg c;
    TEST_ASSERT_TRUE(serialCfgSerialize(c, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("port=off\nmode=printer\nbaud=600\ndest=console\n", out);
    // The longest file (port=off is a byte longer than port=on), and one byte short of room for it.
    c.on = false;
    c.terminal = true;
    c.baud = 9600;
    TEST_ASSERT_TRUE(serialCfgSerialize(c, out, sizeof out));
    const size_t len = strlen(out);
    TEST_ASSERT_TRUE(len < sizeof out);
    TEST_ASSERT_FALSE(serialCfgSerialize(c, out, len));
    TEST_ASSERT_TRUE(serialCfgSerialize(c, out, len + 1));
    // A baud with no step is written as the default.
    c.baud = 1234;
    TEST_ASSERT_TRUE(serialCfgSerialize(c, out, sizeof out));
    TEST_ASSERT_NOT_NULL(strstr(out, "baud=600\n"));
}

void test_summary()
{
    char t[32];
    SerialCfg c;
    serialSummary(c, t, sizeof t);
    TEST_ASSERT_EQUAL_STRING("Off", t);
    serialSummary(c, t, sizeof t, true);
    TEST_ASSERT_EQUAL_STRING("Off", t);
    c.on = true;
    serialSummary(c, t, sizeof t);
    TEST_ASSERT_EQUAL_STRING("Console 600 Prn", t);
    serialSummary(c, t, sizeof t, true);                // full means nothing with no file
    TEST_ASSERT_EQUAL_STRING("Console 600 Prn", t);
    c.terminal = true;
    c.baud = 9600;
    serialSummary(c, t, sizeof t);
    TEST_ASSERT_EQUAL_STRING("Console 9600 Term", t);
    c.dest = SerialDest::File;
    c.terminal = false;
    c.baud = 600;
    serialSummary(c, t, sizeof t);
    TEST_ASSERT_EQUAL_STRING("File 600 Prn", t);
    c.dest = SerialDest::Both;
    serialSummary(c, t, sizeof t);
    TEST_ASSERT_EQUAL_STRING("Both 600 Prn", t);
    c.terminal = true;
    c.baud = 9600;
    serialSummary(c, t, sizeof t, true);
    TEST_ASSERT_EQUAL_STRING("Both full 9600 Term", t);
    TEST_ASSERT_EQUAL_INT(-1, serialBaudIndex(115200));
    TEST_ASSERT_EQUAL_INT(kSerialBaudDefault, serialBaudIndex(600));
}

// Task 71: port=on|off is written; Task 70's port=console still reads as on, and with no dest=
// line its bytes go to the console as before.
void test_old_port_console_keeps_its_meaning()
{
    SerialCfg c;
    TEST_ASSERT_EQUAL_INT(0, serialCfgParse("port=console\nmode=printer\nbaud=600\n", &c));
    TEST_ASSERT_TRUE(c.on);
    TEST_ASSERT_TRUE(c.dest == SerialDest::Console);
    TEST_ASSERT_TRUE(serialToConsole(c));
    TEST_ASSERT_FALSE(serialToFile(c));
    TEST_ASSERT_TRUE(serialMutesLog(c));
    TEST_ASSERT_EQUAL_INT(0, serialCfgParse("port=ON\n", &c));
    TEST_ASSERT_TRUE(c.on);
    char out[96];
    TEST_ASSERT_TRUE(serialCfgSerialize(c, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("port=on\nmode=printer\nbaud=600\ndest=console\n", out);
}

// Where the bytes go, and when the log leaves the console: only when the CoCo's bytes go there.
void test_dest_routes_and_log_muting()
{
    SerialCfg c;
    for (int d = 0; d < 3; d++) {
        c.dest = SerialDest(d);
        c.on = false;
        TEST_ASSERT_FALSE(serialToConsole(c));
        TEST_ASSERT_FALSE(serialToFile(c));
        TEST_ASSERT_FALSE(serialMutesLog(c));
        c.on = true;
        TEST_ASSERT_EQUAL(d != int(SerialDest::File), serialToConsole(c));
        TEST_ASSERT_EQUAL(d != int(SerialDest::Console), serialToFile(c));
        TEST_ASSERT_EQUAL(serialToConsole(c), serialMutesLog(c));
    }
    TEST_ASSERT_EQUAL_STRING("Console", serialDestName(SerialDest::Console));
    TEST_ASSERT_EQUAL_STRING("File", serialDestName(SerialDest::File));
    TEST_ASSERT_EQUAL_STRING("Both", serialDestName(SerialDest::Both));
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_no_file_is_the_defaults);
    RUN_TEST(test_every_key_and_value);
    RUN_TEST(test_case_blanks_crlf_and_last_line_wins);
    RUN_TEST(test_bad_values_fall_back);
    RUN_TEST(test_serialize_round_trips);
    RUN_TEST(test_summary);
    RUN_TEST(test_old_port_console_keeps_its_meaning);
    RUN_TEST(test_dest_routes_and_log_muting);
    return UNITY_END();
}
