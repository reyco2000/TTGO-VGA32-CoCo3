// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_bench/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host throughput spike: how many host microseconds one emulated frame costs
//  with BASIC spinning in fast mode (the heaviest CPU load). Host numbers only.
// ============================================================================
#include <unity.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "emu/coco3.h"

using namespace emu;

static uint8_t g_blocks[64][0x2000];
static Coco3   g_m;
static RomBuffers g_romBuf;

void setUp() {}
void tearDown() {}

static bool readRom(const std::string& path, uint8_t* out, size_t len)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    const size_t n = fread(out, 1, len, f);
    fclose(f);
    return n == len;
}

static void frames(int n) { for (int i = 0; i < n; i++) g_m.runFrame(); }

static void tap(CocoKey k, bool shift)
{
    if (shift) g_m.keys.press(CocoKey::SHIFT);
    g_m.keys.press(k);
    frames(6);
    g_m.keys.release(k);
    g_m.keys.release(CocoKey::SHIFT);
    frames(6);
}

static void typeLine(const char* s)
{
    for (; *s; s++) {
        const char c = *s;
        if (c >= 'A' && c <= 'Z')      tap(CocoKey(uint8_t(CocoKey::A) + (c - 'A')), false);
        else if (c >= '0' && c <= '9') tap(CocoKey(uint8_t(CocoKey::K0) + (c - '0')), false);
        else if (c == ' ') tap(CocoKey::SPACE, false);
        else if (c == ':') tap(CocoKey::COLON, false);
        else if (c == ',') tap(CocoKey::COMMA, false);
        else if (c == '=') tap(CocoKey::MINUS, true);
        else if (c == '+') tap(CocoKey::SEMI, true);
        else TEST_FAIL_MESSAGE("untypable char");
    }
    tap(CocoKey::ENTER, false);
}

static uint8_t logical(uint16_t a) { return g_m.mem.readPhys(0x70000u + a); }

// Simple-variable table starts at VARTAB ($1B/$1C). Return the 5 float bytes of A.
static bool readVarA(uint8_t out[5])
{
    uint16_t p = uint16_t(logical(0x1B) << 8 | logical(0x1C));
    const uint16_t end = uint16_t(logical(0x1D) << 8 | logical(0x1E));   // ARYTAB
    for (; p + 7 <= end && p < 0x7FF0; p += 7) {
        if (logical(p) == 'A' && logical(p + 1) == 0) {
            for (int i = 0; i < 5; i++) out[i] = logical(p + 2 + i);
            return true;
        }
    }
    return false;
}

static bool screenHas(const char* needle)
{
    // Screen codes for upper-case text: ASCII - 0x40 when letters (0x01..0x1A); '?' = 0x2F.
    std::string scr;
    for (int i = 0; i < 32 * 16; i++) scr += char(g_m.mem.readPhys(0x70400 + i));
    std::string pat;
    for (const char* c = needle; *c; c++) pat += (*c >= 'A' && *c <= 'Z') ? char(*c - 0x40) : (*c == '?' ? char(0x2F) : *c);
    return scr.find(pat) != std::string::npos;
}

void test_bench_fast_mode_frames()
{
    const char* dir = getenv("COCO_ROMS");
    if (!dir) TEST_IGNORE_MESSAGE("COCO_ROMS not set");
    static uint8_t coco3[0x8000], disk[0x2000];
    TEST_ASSERT_TRUE_MESSAGE(readRom(std::string(dir) + "/coco3.rom", coco3, sizeof coco3), "coco3.rom");
    TEST_ASSERT_TRUE_MESSAGE(readRom(std::string(dir) + "/disk11.rom", disk, sizeof disk), "disk11.rom");
    for (int i = 0; i < 64; i++) g_m.attachRam(i, g_blocks[i]);
    g_m.attachRomBuffers(&g_romBuf);
    g_m.loadRoms(coco3, disk);
    g_m.reset(true);
    frames(120);

    typeLine("10 POKE65497,0:A=A+1:GOTO10");
    typeLine("RUN");
    frames(60);                                 // let the program reach fast mode
    TEST_ASSERT_FALSE_MESSAGE(screenHas("?SN ERROR"), "syntax error on screen");

    uint8_t a0[5], a1[5];
    TEST_ASSERT_TRUE_MESSAGE(readVarA(a0), "variable A not found: program not running");

    using clk = std::chrono::steady_clock;
    uint64_t cycles = 0;
    const int N = 600;
    const auto t0 = clk::now();
    for (int i = 0; i < N; i++) { g_m.runFrame(); cycles += g_m.cpuCyclesLastFrame; }
    const auto t1 = clk::now();
    const double us = std::chrono::duration<double, std::micro>(t1 - t0).count() / N;
    const double cpf = double(cycles) / N;
    printf("BENCH: %.1f host us/frame, %.1f emulated cycles/frame (%d frames)\n", us, cpf, N);

    TEST_ASSERT_TRUE(readVarA(a1));
    TEST_ASSERT_TRUE_MESSAGE(memcmp(a0, a1, 5) != 0, "A did not change: BASIC is idle");
    printf("BENCH: A bytes %02X%02X%02X%02X%02X -> %02X%02X%02X%02X%02X\n",
           a0[0], a0[1], a0[2], a0[3], a0[4], a1[0], a1[1], a1[2], a1[3], a1[4]);
    TEST_ASSERT_TRUE_MESSAGE(cpf > 29802.0 * 0.99 && cpf < 29802.0 * 1.01, "cycles/frame outside 29802 +-1%");
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_bench_fast_mode_frames);
    return UNITY_END();
}
