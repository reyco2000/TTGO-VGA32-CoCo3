// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_cpu/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: MC6809 instructions, flags and addressing modes.
// ============================================================================
#include <unity.h>
#include <cstring>
#include <initializer_list>
#include "emu/cpu6809.h"

using namespace emu;

struct FlatBus {
    uint8_t m[65536];
    void (*hook)(uint16_t, uint8_t);   // optional write hook (tests raise IRQ from the bus)
    uint8_t read(uint16_t a) { return m[a]; }
    void write(uint16_t a, uint8_t v) { m[a] = v; if (hook) hook(a, v); }
};

static FlatBus g_bus;
static Cpu6809<FlatBus> g_cpu(g_bus);

static void load(uint16_t addr, std::initializer_list<uint8_t> bytes)
{
    for (uint8_t b : bytes) g_bus.m[addr++] = b;
}

// Load code at $1000, point PC there, execute exactly one instruction.
static int exec(std::initializer_list<uint8_t> code)
{
    load(0x1000, code);
    g_cpu.r.pc = 0x1000;
    return g_cpu.run(1);
}

void setUp()
{
    memset(g_bus.m, 0, sizeof g_bus.m);
    g_bus.hook = nullptr;
    g_cpu.setIrq(false);
    g_cpu.setFirq(false);
    g_cpu.setHalt(false);
    g_bus.m[0xFFFE] = 0x10;
    g_bus.m[0xFFFF] = 0x00;
    g_cpu.reset();
    g_cpu.r.cc = 0;
    g_cpu.r.d = 0; g_cpu.r.x = 0; g_cpu.r.y = 0; g_cpu.r.u = 0; g_cpu.r.s = 0x8000;
}
void tearDown() {}

void test_reset_vector()
{
    g_bus.m[0xFFFE] = 0x12;
    g_bus.m[0xFFFF] = 0x34;
    g_cpu.r.cc = 0;
    g_cpu.r.dp = 0x55;
    g_cpu.reset();
    TEST_ASSERT_EQUAL_HEX16(0x1234, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX8(CC_I | CC_F, g_cpu.r.cc & (CC_I | CC_F));
    TEST_ASSERT_EQUAL_HEX8(0, g_cpu.r.dp);
    TEST_ASSERT_FALSE(g_cpu.nmiArmed());
}

void test_lda_imm_flags()
{
    g_cpu.r.cc = CC_V | CC_Z;
    int c = exec({0x86, 0x80});
    TEST_ASSERT_EQUAL_HEX8(0x80, g_cpu.r.a);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_N);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_Z);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_V);
    TEST_ASSERT_EQUAL_INT(2, c);
    TEST_ASSERT_EQUAL_HEX16(0x1002, g_cpu.r.pc);
}

void test_adda_carry_half_overflow()
{
    g_cpu.r.a = 0x7F;
    int c = exec({0x8B, 0x01});
    TEST_ASSERT_EQUAL_HEX8(0x80, g_cpu.r.a);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_V);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_N);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_H);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_C);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_Z);
    TEST_ASSERT_EQUAL_INT(2, c);

    // ADDB carry out, ADCA uses carry in
    g_cpu.r.b = 0xFF;
    exec({0xCB, 0x01});
    TEST_ASSERT_EQUAL_HEX8(0x00, g_cpu.r.b);
    TEST_ASSERT_EQUAL_HEX8(CC_C | CC_Z | CC_H, g_cpu.r.cc & (CC_C | CC_Z | CC_H | CC_V | CC_N));
    g_cpu.r.a = 0x10;
    exec({0x89, 0x05});
    TEST_ASSERT_EQUAL_HEX8(0x16, g_cpu.r.a);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_C);

    // ADDD 16-bit
    g_cpu.r.d = 0x7FFF;
    int c2 = exec({0xC3, 0x00, 0x01});
    TEST_ASSERT_EQUAL_HEX16(0x8000, g_cpu.r.d);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_V, g_cpu.r.cc & (CC_N | CC_V | CC_C | CC_Z));
    TEST_ASSERT_EQUAL_INT(4, c2);
}

void test_suba_borrow()
{
    g_cpu.r.a = 0;
    exec({0x80, 0x01});
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_cpu.r.a);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_C);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_N);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_V);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_Z);

    // SUBA overflow: $80 - 1 = $7F, V set, no carry
    g_cpu.r.a = 0x80;
    exec({0x80, 0x01});
    TEST_ASSERT_EQUAL_HEX8(0x7F, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(CC_V, g_cpu.r.cc & (CC_N | CC_Z | CC_V | CC_C));

    // SBCB with carry in
    g_cpu.r.b = 0x10;
    g_cpu.r.cc = CC_C;
    exec({0xC2, 0x05});
    TEST_ASSERT_EQUAL_HEX8(0x0A, g_cpu.r.b);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_C);

    // CMPA leaves A, sets flags
    g_cpu.r.a = 0x42;
    exec({0x81, 0x42});
    TEST_ASSERT_EQUAL_HEX8(0x42, g_cpu.r.a);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);

    // SUBD
    g_cpu.r.d = 0x0000;
    int c = exec({0x83, 0x00, 0x01});
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, g_cpu.r.d);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_C, g_cpu.r.cc & (CC_N | CC_V | CC_C | CC_Z));
    TEST_ASSERT_EQUAL_INT(4, c);
}

void test_cmpx_ext()
{
    g_cpu.r.x = 0x1234;
    load(0x2000, {0x12, 0x34});
    int c = exec({0xBC, 0x20, 0x00});
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_C);
    TEST_ASSERT_EQUAL_INT(7, c);
    TEST_ASSERT_EQUAL_HEX16(0x1003, g_cpu.r.pc);

    g_cpu.r.x = 0x1000;
    exec({0xBC, 0x20, 0x00});
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_C);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_N);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_Z);
}

void test_indexed_modes()
{
    // LDA ,X+
    g_cpu.r.x = 0x2000; g_bus.m[0x2000] = 0x11;
    TEST_ASSERT_EQUAL_INT(6, exec({0xA6, 0x80}));
    TEST_ASSERT_EQUAL_HEX8(0x11, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX16(0x2001, g_cpu.r.x);

    // LDA ,--Y
    g_cpu.r.y = 0x2002; g_bus.m[0x2000] = 0x22;
    TEST_ASSERT_EQUAL_INT(7, exec({0xA6, 0xA3}));
    TEST_ASSERT_EQUAL_HEX8(0x22, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu.r.y);

    // LDA 5,U (5-bit offset)
    g_cpu.r.u = 0x2000; g_bus.m[0x2005] = 0x33;
    TEST_ASSERT_EQUAL_INT(5, exec({0xA6, 0x45}));
    TEST_ASSERT_EQUAL_HEX8(0x33, g_cpu.r.a);

    // LDA -1,S (5-bit negative)
    g_cpu.r.s = 0x2001; g_bus.m[0x2000] = 0x3A;
    TEST_ASSERT_EQUAL_INT(5, exec({0xA6, 0x7F}));
    TEST_ASSERT_EQUAL_HEX8(0x3A, g_cpu.r.a);

    // LDA A,X (A signed)
    g_cpu.r.x = 0x2000; g_cpu.r.a = 0xFE; g_bus.m[0x1FFE] = 0x44;
    TEST_ASSERT_EQUAL_INT(5, exec({0xA6, 0x86}));
    TEST_ASSERT_EQUAL_HEX8(0x44, g_cpu.r.a);

    // LDA [,X]
    g_cpu.r.x = 0x2000; load(0x2000, {0x30, 0x00}); g_bus.m[0x3000] = 0x55;
    TEST_ASSERT_EQUAL_INT(7, exec({0xA6, 0x94}));
    TEST_ASSERT_EQUAL_HEX8(0x55, g_cpu.r.a);

    // LDA $10,PCR (pc after instruction = $1003)
    g_bus.m[0x1013] = 0x66;
    TEST_ASSERT_EQUAL_INT(5, exec({0xA6, 0x8C, 0x10}));
    TEST_ASSERT_EQUAL_HEX8(0x66, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX16(0x1003, g_cpu.r.pc);

    // LDA $1000,PCR (16-bit) -> $1004 + $1000
    g_bus.m[0x2004] = 0x67;
    TEST_ASSERT_EQUAL_INT(9, exec({0xA6, 0x8D, 0x10, 0x00}));
    TEST_ASSERT_EQUAL_HEX8(0x67, g_cpu.r.a);

    // LDA $0100,X (16-bit offset)
    g_cpu.r.x = 0x2000; g_bus.m[0x2100] = 0x77;
    TEST_ASSERT_EQUAL_INT(8, exec({0xA6, 0x89, 0x01, 0x00}));
    TEST_ASSERT_EQUAL_HEX8(0x77, g_cpu.r.a);

    // LDA D,Y
    g_cpu.r.y = 0x2000; g_cpu.r.d = 0x0010; g_bus.m[0x2010] = 0x78;
    TEST_ASSERT_EQUAL_INT(8, exec({0xA6, 0xAB}));
    TEST_ASSERT_EQUAL_HEX8(0x78, g_cpu.r.a);

    // LDD ,X++
    g_cpu.r.x = 0x2000; load(0x2000, {0xAB, 0xCD});
    TEST_ASSERT_EQUAL_INT(8, exec({0xEC, 0x81}));
    TEST_ASSERT_EQUAL_HEX16(0xABCD, g_cpu.r.d);
    TEST_ASSERT_EQUAL_HEX16(0x2002, g_cpu.r.x);

    // LDA ,-X
    g_cpu.r.x = 0x2001; g_bus.m[0x2000] = 0x79;
    TEST_ASSERT_EQUAL_INT(6, exec({0xA6, 0x82}));
    TEST_ASSERT_EQUAL_HEX8(0x79, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu.r.x);

    // LDA [$3000] (extended indirect)
    load(0x3000, {0x40, 0x00}); g_bus.m[0x4000] = 0x88;
    TEST_ASSERT_EQUAL_INT(9, exec({0xA6, 0x9F, 0x30, 0x00}));
    TEST_ASSERT_EQUAL_HEX8(0x88, g_cpu.r.a);

    // LEAX 1,X: Z flag on result
    g_cpu.r.x = 0xFFFF;
    TEST_ASSERT_EQUAL_INT(5, exec({0x30, 0x01}));
    TEST_ASSERT_EQUAL_HEX16(0x0000, g_cpu.r.x);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);

    // STX ,X++ stores the post-incremented X (EA decoded first, MAME order)
    g_cpu.r.x = 0x2200;
    TEST_ASSERT_EQUAL_INT(8, exec({0xAF, 0x81}));
    TEST_ASSERT_EQUAL_HEX16(0x2202, g_cpu.r.x);
    TEST_ASSERT_EQUAL_HEX8(0x22, g_bus.m[0x2200]);
    TEST_ASSERT_EQUAL_HEX8(0x02, g_bus.m[0x2201]);

    // LEAU -2,U: no flags
    g_cpu.r.u = 0x0002; g_cpu.r.cc = 0;
    exec({0x33, 0x5E});
    TEST_ASSERT_EQUAL_HEX16(0x0000, g_cpu.r.u);
    TEST_ASSERT_EQUAL_HEX8(0, g_cpu.r.cc);
}

void test_branches_taken_not_taken()
{
    struct Case { uint8_t op; uint8_t cc; bool taken; };
    const Case cases[] = {
        {0x27, CC_Z, true},  {0x27, 0, false},           // BEQ
        {0x26, 0, true},     {0x26, CC_Z, false},        // BNE
        {0x2E, 0, true},     {0x2E, CC_Z, false},        // BGT
        {0x2E, CC_N, false}, {0x2E, CC_N | CC_V, true},  // BGT N^V
        {0x2F, CC_Z, true},  {0x2F, CC_N, true},         // BLE
        {0x2F, 0, false},
        {0x22, 0, true},     {0x22, CC_C, false},        // BHI
        {0x22, CC_Z, false},
        {0x23, CC_C, true},  {0x23, CC_Z, true},         // BLS
        {0x23, 0, false},
        {0x20, 0, true},     {0x21, 0xFF, false},        // BRA / BRN
        {0x2D, CC_N, true},  {0x2C, CC_N, false},        // BLT / BGE
        {0x25, CC_C, true},  {0x24, CC_C, false},        // BCS / BCC
        {0x29, CC_V, true},  {0x28, CC_V, false},        // BVS / BVC
        {0x2B, CC_N, true},  {0x2A, CC_N, false},        // BMI / BPL
    };
    for (const Case& k : cases) {
        g_cpu.r.cc = k.cc;
        int c = exec({k.op, 0x10});
        TEST_ASSERT_EQUAL_INT(3, c);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(k.taken ? 0x1012 : 0x1002, g_cpu.r.pc, "short branch");
    }
    // backward branch
    g_cpu.r.cc = 0;
    exec({0x20, 0xFE});
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_cpu.r.pc);

    // LBRA
    TEST_ASSERT_EQUAL_INT(5, exec({0x16, 0x01, 0x00}));
    TEST_ASSERT_EQUAL_HEX16(0x1103, g_cpu.r.pc);

    // LBEQ taken / not taken
    g_cpu.r.cc = CC_Z;
    TEST_ASSERT_EQUAL_INT(6, exec({0x10, 0x27, 0xFF, 0x00}));
    TEST_ASSERT_EQUAL_HEX16(0x0F04, g_cpu.r.pc);
    g_cpu.r.cc = 0;
    TEST_ASSERT_EQUAL_INT(5, exec({0x10, 0x27, 0xFF, 0x00}));
    TEST_ASSERT_EQUAL_HEX16(0x1004, g_cpu.r.pc);

    // JMP extended / direct
    TEST_ASSERT_EQUAL_INT(4, exec({0x7E, 0x40, 0x00}));
    TEST_ASSERT_EQUAL_HEX16(0x4000, g_cpu.r.pc);
    g_cpu.r.dp = 0x20;
    TEST_ASSERT_EQUAL_INT(3, exec({0x0E, 0x34}));
    TEST_ASSERT_EQUAL_HEX16(0x2034, g_cpu.r.pc);
}

void test_st_and_ld_16()
{
    TEST_ASSERT_EQUAL_INT(3, exec({0xCC, 0xBE, 0xEF}));
    TEST_ASSERT_EQUAL_HEX16(0xBEEF, g_cpu.r.d);
    TEST_ASSERT_EQUAL_HEX8(0xBE, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(0xEF, g_cpu.r.b);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_N);
    TEST_ASSERT_EQUAL_INT(6, exec({0xFD, 0x20, 0x00}));
    TEST_ASSERT_EQUAL_HEX8(0xBE, g_bus.m[0x2000]);
    TEST_ASSERT_EQUAL_HEX8(0xEF, g_bus.m[0x2001]);

    TEST_ASSERT_EQUAL_INT(3, exec({0x8E, 0x12, 0x34}));
    TEST_ASSERT_EQUAL_HEX16(0x1234, g_cpu.r.x);
    TEST_ASSERT_EQUAL_INT(3, exec({0xCE, 0x00, 0x00}));
    TEST_ASSERT_EQUAL_HEX16(0x0000, g_cpu.r.u);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);

    TEST_ASSERT_FALSE(g_cpu.nmiArmed());
    TEST_ASSERT_EQUAL_INT(4, exec({0x10, 0xCE, 0x7F, 0x00}));
    TEST_ASSERT_EQUAL_HEX16(0x7F00, g_cpu.r.s);
    TEST_ASSERT_TRUE(g_cpu.nmiArmed());

    // STX direct, STU indexed, STS extended
    g_cpu.r.dp = 0x30;
    TEST_ASSERT_EQUAL_INT(5, exec({0x9F, 0x10}));
    TEST_ASSERT_EQUAL_HEX8(0x12, g_bus.m[0x3010]);
    TEST_ASSERT_EQUAL_HEX8(0x34, g_bus.m[0x3011]);
    g_cpu.r.u = 0xCAFE; g_cpu.r.y = 0x3100;
    TEST_ASSERT_EQUAL_INT(5, exec({0xEF, 0xA4}));
    TEST_ASSERT_EQUAL_HEX8(0xCA, g_bus.m[0x3100]);
    TEST_ASSERT_EQUAL_HEX8(0xFE, g_bus.m[0x3101]);
    TEST_ASSERT_EQUAL_INT(7, exec({0x10, 0xFF, 0x32, 0x00}));
    TEST_ASSERT_EQUAL_HEX8(0x7F, g_bus.m[0x3200]);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_bus.m[0x3201]);

    // STA / LDB direct
    g_cpu.r.a = 0x5A;
    TEST_ASSERT_EQUAL_INT(4, exec({0x97, 0x20}));
    TEST_ASSERT_EQUAL_HEX8(0x5A, g_bus.m[0x3020]);
    TEST_ASSERT_EQUAL_INT(4, exec({0xD6, 0x20}));
    TEST_ASSERT_EQUAL_HEX8(0x5A, g_cpu.r.b);
}

void test_logic_shift()
{
    // ANDA / ORA / EORA / BITA
    g_cpu.r.a = 0xF0; g_cpu.r.cc = CC_V | CC_C;
    exec({0x84, 0x0F});
    TEST_ASSERT_EQUAL_HEX8(0x00, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(CC_Z | CC_C, g_cpu.r.cc);
    exec({0x8A, 0x81});
    TEST_ASSERT_EQUAL_HEX8(0x81, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_C, g_cpu.r.cc);
    exec({0x88, 0x81});
    TEST_ASSERT_EQUAL_HEX8(0x00, g_cpu.r.a);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);
    g_cpu.r.a = 0x80;
    exec({0x85, 0x80});
    TEST_ASSERT_EQUAL_HEX8(0x80, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_C, g_cpu.r.cc);

    // ASLA: $C0 -> $80, C set, V clear (bit7^bit6 = 0)
    g_cpu.r.a = 0xC0; g_cpu.r.cc = 0;
    TEST_ASSERT_EQUAL_INT(2, exec({0x48}));
    TEST_ASSERT_EQUAL_HEX8(0x80, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_C, g_cpu.r.cc);
    // ASLA: $40 -> $80, V set
    g_cpu.r.a = 0x40; g_cpu.r.cc = 0;
    exec({0x48});
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_V, g_cpu.r.cc);

    // ASRB: $81 -> $C0, C set
    g_cpu.r.b = 0x81; g_cpu.r.cc = 0;
    exec({0x57});
    TEST_ASSERT_EQUAL_HEX8(0xC0, g_cpu.r.b);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_C, g_cpu.r.cc);

    // LSRA: $01 -> $00, Z C
    g_cpu.r.a = 0x01; g_cpu.r.cc = CC_N;
    exec({0x44});
    TEST_ASSERT_EQUAL_HEX8(0x00, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(CC_Z | CC_C, g_cpu.r.cc);

    // ROLA with carry in: $80 -> $01, C set, V = 1^0 = 1
    g_cpu.r.a = 0x80; g_cpu.r.cc = CC_C;
    exec({0x49});
    TEST_ASSERT_EQUAL_HEX8(0x01, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(CC_C | CC_V, g_cpu.r.cc);

    // RORB with carry in: $01 -> $80, C set, N set
    g_cpu.r.b = 0x01; g_cpu.r.cc = CC_C;
    exec({0x56});
    TEST_ASSERT_EQUAL_HEX8(0x80, g_cpu.r.b);
    TEST_ASSERT_EQUAL_HEX8(CC_C | CC_N, g_cpu.r.cc);

    // COMA: $00 -> $FF, C set, V clear
    g_cpu.r.a = 0x00; g_cpu.r.cc = CC_V;
    exec({0x43});
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_C, g_cpu.r.cc);

    // NEGA: $80 -> $80, V N C; $00 -> $00, Z only
    g_cpu.r.a = 0x80; g_cpu.r.cc = 0;
    exec({0x40});
    TEST_ASSERT_EQUAL_HEX8(0x80, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_V | CC_C, g_cpu.r.cc);
    g_cpu.r.a = 0x00;
    exec({0x40});
    TEST_ASSERT_EQUAL_HEX8(CC_Z, g_cpu.r.cc);
    g_cpu.r.b = 0x01;
    exec({0x50});
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_cpu.r.b);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_C, g_cpu.r.cc);

    // INCA $7F -> $80 V; DECB $80 -> $7F V; C untouched
    g_cpu.r.a = 0x7F; g_cpu.r.cc = CC_C;
    exec({0x4C});
    TEST_ASSERT_EQUAL_HEX8(0x80, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_V | CC_C, g_cpu.r.cc);
    g_cpu.r.b = 0x80; g_cpu.r.cc = 0;
    exec({0x5A});
    TEST_ASSERT_EQUAL_HEX8(0x7F, g_cpu.r.b);
    TEST_ASSERT_EQUAL_HEX8(CC_V, g_cpu.r.cc);

    // TSTA / CLRB
    g_cpu.r.a = 0x00; g_cpu.r.cc = CC_V | CC_C;
    exec({0x4D});
    TEST_ASSERT_EQUAL_HEX8(CC_Z | CC_C, g_cpu.r.cc);
    g_cpu.r.b = 0x55; g_cpu.r.cc = CC_N | CC_V | CC_C;
    exec({0x5F});
    TEST_ASSERT_EQUAL_HEX8(0x00, g_cpu.r.b);
    TEST_ASSERT_EQUAL_HEX8(CC_Z, g_cpu.r.cc);

    // Memory forms: INC direct (6), NEG extended (7), CLR indexed (6), TST ext (7)
    g_cpu.r.dp = 0x20; g_bus.m[0x2040] = 0xFF; g_cpu.r.cc = 0;
    TEST_ASSERT_EQUAL_INT(6, exec({0x0C, 0x40}));
    TEST_ASSERT_EQUAL_HEX8(0x00, g_bus.m[0x2040]);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);
    g_bus.m[0x2050] = 0x01;
    TEST_ASSERT_EQUAL_INT(7, exec({0x70, 0x20, 0x50}));
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_bus.m[0x2050]);
    g_cpu.r.x = 0x2060; g_bus.m[0x2060] = 0x99;
    TEST_ASSERT_EQUAL_INT(6, exec({0x6F, 0x84}));
    TEST_ASSERT_EQUAL_HEX8(0x00, g_bus.m[0x2060]);
    g_bus.m[0x2070] = 0x80;
    TEST_ASSERT_EQUAL_INT(7, exec({0x7D, 0x20, 0x70}));
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_N);
    // ASL direct / ROR indexed / COM extended / DEC direct / LSR direct / ASR direct
    g_bus.m[0x2041] = 0x81; g_cpu.r.cc = 0;
    exec({0x08, 0x41});
    TEST_ASSERT_EQUAL_HEX8(0x02, g_bus.m[0x2041]);
    TEST_ASSERT_EQUAL_HEX8(CC_C | CC_V, g_cpu.r.cc);
    g_cpu.r.x = 0x2042; g_bus.m[0x2042] = 0x02; g_cpu.r.cc = CC_C;
    exec({0x66, 0x84});
    TEST_ASSERT_EQUAL_HEX8(0x81, g_bus.m[0x2042]);
    TEST_ASSERT_EQUAL_HEX8(CC_N, g_cpu.r.cc);
    g_bus.m[0x2043] = 0x0F;
    exec({0x73, 0x20, 0x43});
    TEST_ASSERT_EQUAL_HEX8(0xF0, g_bus.m[0x2043]);
    g_bus.m[0x2044] = 0x01;
    exec({0x0A, 0x44});
    TEST_ASSERT_EQUAL_HEX8(0x00, g_bus.m[0x2044]);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);
    g_bus.m[0x2045] = 0x80;
    exec({0x04, 0x45});
    TEST_ASSERT_EQUAL_HEX8(0x40, g_bus.m[0x2045]);
    g_bus.m[0x2046] = 0x80;
    exec({0x07, 0x46});
    TEST_ASSERT_EQUAL_HEX8(0xC0, g_bus.m[0x2046]);
    g_bus.m[0x2047] = 0x40; g_cpu.r.cc = CC_C;
    exec({0x09, 0x47});
    TEST_ASSERT_EQUAL_HEX8(0x81, g_bus.m[0x2047]);

    // ANDCC / ORCC
    g_cpu.r.cc = 0xFF;
    TEST_ASSERT_EQUAL_INT(3, exec({0x1C, 0xAF}));
    TEST_ASSERT_EQUAL_HEX8(0xAF, g_cpu.r.cc);
    TEST_ASSERT_EQUAL_INT(3, exec({0x1A, 0x50}));
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_cpu.r.cc);

    // NOP
    TEST_ASSERT_EQUAL_INT(2, exec({0x12}));
    TEST_ASSERT_EQUAL_HEX16(0x1001, g_cpu.r.pc);
}

void test_page2_page3()
{
    TEST_ASSERT_EQUAL_INT(4, exec({0x10, 0x8E, 0x12, 0x34}));
    TEST_ASSERT_EQUAL_HEX16(0x1234, g_cpu.r.y);
    TEST_ASSERT_EQUAL_HEX16(0x1004, g_cpu.r.pc);

    g_cpu.r.u = 0x1234;
    TEST_ASSERT_EQUAL_INT(5, exec({0x11, 0x83, 0x12, 0x34}));
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);
    g_cpu.r.s = 0x0100;
    exec({0x11, 0x8C, 0x01, 0x01});
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_C);

    // CMPD / CMPY extended
    g_cpu.r.d = 0x5555; load(0x2000, {0x55, 0x55});
    TEST_ASSERT_EQUAL_INT(8, exec({0x10, 0xB3, 0x20, 0x00}));
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);

    // SWI2: entire state pushed, E set, I/F untouched, vector $FFF4
    g_cpu.r.s = 0x8000; g_cpu.r.cc = 0;
    g_cpu.r.a = 0x0A; g_cpu.r.b = 0x0B; g_cpu.r.dp = 0x0D;
    g_cpu.r.x = 0x1111; g_cpu.r.y = 0x2222; g_cpu.r.u = 0x3333;
    load(0xFFF4, {0x40, 0x00});
    TEST_ASSERT_EQUAL_INT(20, exec({0x10, 0x3F}));
    TEST_ASSERT_EQUAL_HEX16(0x4000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000 - 12, g_cpu.r.s);
    const uint8_t expect[12] = {CC_E, 0x0A, 0x0B, 0x0D, 0x11, 0x11, 0x22, 0x22, 0x33, 0x33, 0x10, 0x02};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, &g_bus.m[0x8000 - 12], 12);
    TEST_ASSERT_EQUAL_HEX8(CC_E, g_cpu.r.cc);

    // SWI: sets I and F, vector $FFFA
    g_cpu.r.s = 0x8000; g_cpu.r.cc = 0;
    load(0xFFFA, {0x50, 0x00});
    TEST_ASSERT_EQUAL_INT(19, exec({0x3F}));
    TEST_ASSERT_EQUAL_HEX16(0x5000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX8(CC_E | CC_I | CC_F, g_cpu.r.cc);
    TEST_ASSERT_EQUAL_HEX8(CC_E, g_bus.m[0x8000 - 12]);

    // SWI3: vector $FFF2
    g_cpu.r.s = 0x8000; g_cpu.r.cc = 0;
    load(0xFFF2, {0x60, 0x00});
    TEST_ASSERT_EQUAL_INT(20, exec({0x11, 0x3F}));
    TEST_ASSERT_EQUAL_HEX16(0x6000, g_cpu.r.pc);

    // Unknown page-2 opcode re-dispatches as page 0 (MAME): 10 86 xx = LDA #xx
    exec({0x10, 0x86, 0x42});
    TEST_ASSERT_EQUAL_HEX8(0x42, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX16(0x1003, g_cpu.r.pc);
}

void test_run_budget()
{
    // three NOPs (2 cycles each) then budget 5 -> executes 3 instructions, 6 cycles
    load(0x1000, {0x12, 0x12, 0x12, 0x12});
    g_cpu.r.pc = 0x1000;
    TEST_ASSERT_EQUAL_INT(6, g_cpu.run(5));
    TEST_ASSERT_EQUAL_HEX16(0x1003, g_cpu.r.pc);
}

// ---- Task 4: stack, transfer, special ops, interrupts ----------------------

static void setRegs()
{
    g_cpu.r.a = 0x0A; g_cpu.r.b = 0x0B; g_cpu.r.dp = 0x0D;
    g_cpu.r.x = 0x1111; g_cpu.r.y = 0x2222; g_cpu.r.u = 0x3333;
}

void test_pshs_puls_order()
{
    setRegs();
    g_cpu.r.cc = CC_N | CC_C;
    TEST_ASSERT_EQUAL_INT(5 + 12, exec({0x34, 0xFF}));                  // PSHS all
    TEST_ASSERT_EQUAL_HEX16(0x1002, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000 - 12, g_cpu.r.s);
    const uint8_t expect[12] = {CC_N | CC_C, 0x0A, 0x0B, 0x0D, 0x11, 0x11, 0x22, 0x22, 0x33, 0x33, 0x10, 0x02};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, &g_bus.m[0x8000 - 12], 12);

    // PULS everything except PC, then check restore; PC pulled last
    g_cpu.r.d = 0; g_cpu.r.dp = 0; g_cpu.r.x = 0; g_cpu.r.y = 0; g_cpu.r.u = 0; g_cpu.r.cc = 0;
    load(0x2000, {0x35, 0xFF});
    g_cpu.r.pc = 0x2000;
    TEST_ASSERT_EQUAL_INT(5 + 12, g_cpu.run(1));
    TEST_ASSERT_EQUAL_HEX16(0x1002, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000, g_cpu.r.s);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_C, g_cpu.r.cc);
    TEST_ASSERT_EQUAL_HEX8(0x0A, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(0x0B, g_cpu.r.b);
    TEST_ASSERT_EQUAL_HEX8(0x0D, g_cpu.r.dp);
    TEST_ASSERT_EQUAL_HEX16(0x1111, g_cpu.r.x);
    TEST_ASSERT_EQUAL_HEX16(0x2222, g_cpu.r.y);
    TEST_ASSERT_EQUAL_HEX16(0x3333, g_cpu.r.u);

    // PSHU pushes S in the "other stack" slot; PULU restores it
    g_cpu.r.u = 0x6000; g_cpu.r.s = 0x7ABC;
    TEST_ASSERT_EQUAL_INT(5 + 3, exec({0x36, 0x42}));                   // PSHU S,A
    TEST_ASSERT_EQUAL_HEX16(0x6000 - 3, g_cpu.r.u);
    const uint8_t expu[3] = {0x0A, 0x7A, 0xBC};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expu, &g_bus.m[0x6000 - 3], 3);
    g_cpu.r.s = 0; g_cpu.r.a = 0;
    TEST_ASSERT_EQUAL_INT(5 + 3, exec({0x37, 0x42}));                   // PULU S,A
    TEST_ASSERT_EQUAL_HEX16(0x7ABC, g_cpu.r.s);
    TEST_ASSERT_EQUAL_HEX8(0x0A, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX16(0x6000, g_cpu.r.u);
}

void test_tfr_exg()
{
    g_cpu.r.a = 0x42;
    TEST_ASSERT_EQUAL_INT(6, exec({0x1F, 0x8B}));                       // TFR A,DP
    TEST_ASSERT_EQUAL_HEX8(0x42, g_cpu.r.dp);
    TEST_ASSERT_EQUAL_HEX16(0x1002, g_cpu.r.pc);

    g_cpu.r.x = 0x1234; g_cpu.r.y = 0x5678;
    TEST_ASSERT_EQUAL_INT(8, exec({0x1E, 0x12}));                       // EXG X,Y
    TEST_ASSERT_EQUAL_HEX16(0x5678, g_cpu.r.x);
    TEST_ASSERT_EQUAL_HEX16(0x1234, g_cpu.r.y);

    g_cpu.r.b = 0x34;
    exec({0x1F, 0x91});                                                 // TFR B,X -> $FF34
    TEST_ASSERT_EQUAL_HEX16(0xFF34, g_cpu.r.x);
    g_cpu.r.cc = 0x05;
    exec({0x1F, 0xA2});                                                 // TFR CC,Y -> $0505
    TEST_ASSERT_EQUAL_HEX16(0x0505, g_cpu.r.y);
    g_cpu.r.u = 0xBEEF;
    exec({0x1F, 0x38});                                                 // TFR U,A -> low byte
    TEST_ASSERT_EQUAL_HEX8(0xEF, g_cpu.r.a);
    exec({0x1F, 0x61});                                                 // invalid source -> $FFFF
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, g_cpu.r.x);

    // EXG 16,8: X <- $FF:A, A <- low(X)
    g_cpu.r.x = 0x1234; g_cpu.r.a = 0x56;
    exec({0x1E, 0x18});
    TEST_ASSERT_EQUAL_HEX16(0xFF56, g_cpu.r.x);
    TEST_ASSERT_EQUAL_HEX8(0x34, g_cpu.r.a);
    // EXG CC,X (8 first): X <- CC:CC
    g_cpu.r.x = 0x1234; g_cpu.r.cc = 0x03;
    exec({0x1E, 0xA1});
    TEST_ASSERT_EQUAL_HEX16(0x0303, g_cpu.r.x);
    TEST_ASSERT_EQUAL_HEX8(0x34, g_cpu.r.cc);
    // EXG X,CC (16 first): X <- $FF:CC
    g_cpu.r.x = 0x1234; g_cpu.r.cc = 0x03;
    exec({0x1E, 0x1A});
    TEST_ASSERT_EQUAL_HEX16(0xFF03, g_cpu.r.x);
    TEST_ASSERT_EQUAL_HEX8(0x34, g_cpu.r.cc);
    // EXG A,B
    g_cpu.r.a = 1; g_cpu.r.b = 2;
    exec({0x1E, 0x89});
    TEST_ASSERT_EQUAL_HEX8(2, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(1, g_cpu.r.b);

    // TFR X,S arms NMI
    g_cpu.reset(); g_cpu.r.x = 0x7000;
    TEST_ASSERT_FALSE(g_cpu.nmiArmed());
    exec({0x1F, 0x14});
    TEST_ASSERT_EQUAL_HEX16(0x7000, g_cpu.r.s);
    TEST_ASSERT_TRUE(g_cpu.nmiArmed());
    // TFR X,PC jumps
    g_cpu.r.x = 0x3000;
    exec({0x1F, 0x15});
    TEST_ASSERT_EQUAL_HEX16(0x3000, g_cpu.r.pc);
}

void test_mul_daa_sex_abx()
{
    g_cpu.r.a = 0xFF; g_cpu.r.b = 0xFF;
    TEST_ASSERT_EQUAL_INT(11, exec({0x3D}));                            // MUL
    TEST_ASSERT_EQUAL_HEX16(0xFE01, g_cpu.r.d);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_C);                               // bit 7 of B ($01) = 0
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_Z);
    g_cpu.r.a = 0x0C; g_cpu.r.b = 0x0C;
    exec({0x3D});                                                       // $90: C = bit7 of B
    TEST_ASSERT_EQUAL_HEX16(0x0090, g_cpu.r.d);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_C);
    g_cpu.r.a = 0; g_cpu.r.b = 0x55;
    exec({0x3D});
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);

    g_cpu.r.cc = 0;
    g_cpu.r.a = 0x19;
    exec({0x8B, 0x28});                                                 // ADDA #$28 -> $41, H set
    TEST_ASSERT_EQUAL_INT(2, exec({0x19}));                             // DAA
    TEST_ASSERT_EQUAL_HEX8(0x47, g_cpu.r.a);
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_C);
    g_cpu.r.a = 0x99; g_cpu.r.cc = 0;
    exec({0x8B, 0x01});                                                 // $9A
    exec({0x19});                                                       // -> $00, C set
    TEST_ASSERT_EQUAL_HEX8(0x00, g_cpu.r.a);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_C);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);

    g_cpu.r.b = 0x80; g_cpu.r.a = 0; g_cpu.r.cc = CC_V;
    TEST_ASSERT_EQUAL_INT(2, exec({0x1D}));                             // SEX
    TEST_ASSERT_EQUAL_HEX16(0xFF80, g_cpu.r.d);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_N);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_V);                                // V untouched (MAME set_flags NZ)
    g_cpu.r.b = 0x00; g_cpu.r.a = 0x12;
    exec({0x1D});
    TEST_ASSERT_EQUAL_HEX16(0x0000, g_cpu.r.d);
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_Z);

    g_cpu.r.x = 0x10F0; g_cpu.r.b = 0xFF; g_cpu.r.cc = 0;
    TEST_ASSERT_EQUAL_INT(3, exec({0x3A}));                             // ABX (unsigned)
    TEST_ASSERT_EQUAL_HEX16(0x11EF, g_cpu.r.x);
    TEST_ASSERT_EQUAL_HEX8(0, g_cpu.r.cc);
}

void test_jsr_rts_bsr_lbsr()
{
    // JSR extended
    TEST_ASSERT_EQUAL_INT(8, exec({0xBD, 0x30, 0x00}));
    TEST_ASSERT_EQUAL_HEX16(0x3000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x7FFE, g_cpu.r.s);
    TEST_ASSERT_EQUAL_HEX8(0x10, g_bus.m[0x7FFE]);
    TEST_ASSERT_EQUAL_HEX8(0x03, g_bus.m[0x7FFF]);
    // RTS
    load(0x3000, {0x39});
    TEST_ASSERT_EQUAL_INT(5, g_cpu.run(1));
    TEST_ASSERT_EQUAL_HEX16(0x1003, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000, g_cpu.r.s);

    // JSR direct
    g_cpu.r.dp = 0x20;
    TEST_ASSERT_EQUAL_INT(7, exec({0x9D, 0x40}));
    TEST_ASSERT_EQUAL_HEX16(0x2040, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x1002, uint16_t((g_bus.m[0x7FFE] << 8) | g_bus.m[0x7FFF]));
    g_cpu.r.s = 0x8000;
    // JSR indexed ,X
    g_cpu.r.x = 0x4000;
    TEST_ASSERT_EQUAL_INT(7, exec({0xAD, 0x84}));
    TEST_ASSERT_EQUAL_HEX16(0x4000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x1002, uint16_t((g_bus.m[0x7FFE] << 8) | g_bus.m[0x7FFF]));
    g_cpu.r.s = 0x8000;

    // BSR backward
    TEST_ASSERT_EQUAL_INT(7, exec({0x8D, 0xFE}));
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x1002, uint16_t((g_bus.m[0x7FFE] << 8) | g_bus.m[0x7FFF]));
    g_cpu.r.s = 0x8000;
    // LBSR forward
    TEST_ASSERT_EQUAL_INT(9, exec({0x17, 0x10, 0x00}));
    TEST_ASSERT_EQUAL_HEX16(0x2003, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x1003, uint16_t((g_bus.m[0x7FFE] << 8) | g_bus.m[0x7FFF]));
}

void test_rti_entire_vs_fast()
{
    // Entire frame (E set): 15 cycles
    const uint8_t frame[12] = {CC_E | CC_N, 0x0A, 0x0B, 0x0D, 0x11, 0x11, 0x22, 0x22, 0x33, 0x33, 0x45, 0x67};
    for (int i = 0; i < 12; i++) g_bus.m[0x8000 - 12 + i] = frame[i];
    g_cpu.r.s = 0x8000 - 12;
    TEST_ASSERT_EQUAL_INT(15, exec({0x3B}));
    TEST_ASSERT_EQUAL_HEX16(0x4567, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000, g_cpu.r.s);
    TEST_ASSERT_EQUAL_HEX8(CC_E | CC_N, g_cpu.r.cc);
    TEST_ASSERT_EQUAL_HEX8(0x0A, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX8(0x0B, g_cpu.r.b);
    TEST_ASSERT_EQUAL_HEX8(0x0D, g_cpu.r.dp);
    TEST_ASSERT_EQUAL_HEX16(0x1111, g_cpu.r.x);
    TEST_ASSERT_EQUAL_HEX16(0x2222, g_cpu.r.y);
    TEST_ASSERT_EQUAL_HEX16(0x3333, g_cpu.r.u);

    // Fast frame (E clear): CC, PC only, 6 cycles
    g_cpu.r.d = 0; g_cpu.r.x = 0;
    load(0x8000 - 3, {CC_Z, 0x56, 0x78});
    g_cpu.r.s = 0x8000 - 3;
    TEST_ASSERT_EQUAL_INT(6, exec({0x3B}));
    TEST_ASSERT_EQUAL_HEX16(0x5678, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000, g_cpu.r.s);
    TEST_ASSERT_EQUAL_HEX8(CC_Z, g_cpu.r.cc);
    TEST_ASSERT_EQUAL_HEX16(0, g_cpu.r.d);
    TEST_ASSERT_EQUAL_HEX16(0, g_cpu.r.x);
}

void test_irq_masked_then_taken()
{
    load(0xFFF8, {0x50, 0x00});
    setRegs();
    load(0x1000, {0x12, 0x12, 0x1C, 0xEF, 0x12});    // NOP; NOP; ANDCC #$EF; NOP
    g_cpu.r.pc = 0x1000;
    g_cpu.r.cc = CC_I;
    g_cpu.setIrq(true);
    TEST_ASSERT_EQUAL_INT(2, g_cpu.run(1));          // masked: executes NOP
    TEST_ASSERT_EQUAL_HEX16(0x1001, g_cpu.r.pc);
    g_cpu.run(1);                                    // NOP
    g_cpu.run(1);                                    // ANDCC clears I
    TEST_ASSERT_EQUAL_HEX16(0x1004, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_INT(19, g_cpu.run(1));         // IRQ entry
    TEST_ASSERT_EQUAL_HEX16(0x5000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000 - 12, g_cpu.r.s);
    const uint8_t expect[12] = {CC_E, 0x0A, 0x0B, 0x0D, 0x11, 0x11, 0x22, 0x22, 0x33, 0x33, 0x10, 0x04};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, &g_bus.m[0x8000 - 12], 12);
    TEST_ASSERT_EQUAL_HEX8(CC_E | CC_I, g_cpu.r.cc);
    // still asserted but now masked: handler runs
    load(0x5000, {0x12});
    TEST_ASSERT_EQUAL_INT(2, g_cpu.run(1));
    TEST_ASSERT_EQUAL_HEX16(0x5001, g_cpu.r.pc);
}

void test_firq_fast_stack()
{
    load(0xFFF6, {0x60, 0x00});
    load(0x1000, {0x12});
    g_cpu.r.pc = 0x1000;
    g_cpu.r.cc = CC_E | CC_C;
    g_cpu.setFirq(true);
    TEST_ASSERT_EQUAL_INT(10, g_cpu.run(1));
    TEST_ASSERT_EQUAL_HEX16(0x6000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000 - 3, g_cpu.r.s);
    const uint8_t expect[3] = {CC_C, 0x10, 0x00};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, &g_bus.m[0x8000 - 3], 3);
    TEST_ASSERT_EQUAL_HEX8(CC_I | CC_F | CC_C, g_cpu.r.cc);

    // FIRQ has priority over IRQ; F masks FIRQ but not IRQ
    g_cpu.setIrq(true);
    load(0xFFF8, {0x70, 0x00});
    g_cpu.r.s = 0x8000; g_cpu.r.pc = 0x1000; g_cpu.r.cc = 0;
    g_cpu.run(1);
    TEST_ASSERT_EQUAL_HEX16(0x6000, g_cpu.r.pc);
    g_cpu.r.s = 0x8000; g_cpu.r.pc = 0x1000; g_cpu.r.cc = CC_F;
    g_cpu.run(1);
    TEST_ASSERT_EQUAL_HEX16(0x7000, g_cpu.r.pc);
}

void test_nmi_needs_lds()
{
    load(0xFFFC, {0x70, 0x00});
    load(0x1000, {0x12, 0x10, 0xCE, 0x80, 0x00, 0x12});   // NOP; LDS #$8000; NOP
    g_cpu.r.pc = 0x1000;
    g_cpu.r.cc = CC_I | CC_F;
    TEST_ASSERT_FALSE(g_cpu.nmiArmed());
    g_cpu.pulseNmi();                                 // ignored
    TEST_ASSERT_EQUAL_INT(2, g_cpu.run(1));
    TEST_ASSERT_EQUAL_HEX16(0x1001, g_cpu.r.pc);
    g_cpu.run(1);                                     // LDS
    TEST_ASSERT_EQUAL_HEX16(0x1005, g_cpu.r.pc);
    TEST_ASSERT_TRUE(g_cpu.nmiArmed());
    g_cpu.pulseNmi();
    TEST_ASSERT_EQUAL_INT(19, g_cpu.run(1));          // taken even with I|F set
    TEST_ASSERT_EQUAL_HEX16(0x7000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX8(CC_E | CC_I | CC_F | CC_N, g_cpu.r.cc);       // N from LDS #$8000
    TEST_ASSERT_EQUAL_HEX8(CC_E | CC_I | CC_F | CC_N, g_bus.m[0x8000 - 12]);
    TEST_ASSERT_EQUAL_HEX16(0x1005, uint16_t((g_bus.m[0x8000 - 2] << 8) | g_bus.m[0x8000 - 1]));
    // edge: taken once only
    load(0x7000, {0x12});
    TEST_ASSERT_EQUAL_INT(2, g_cpu.run(1));
    TEST_ASSERT_EQUAL_HEX16(0x7001, g_cpu.r.pc);
}

void test_cwai_sync()
{
    // CWAI #$EF: CC &= $EF, push entire state (E set), then wait
    load(0xFFF8, {0x50, 0x00});
    load(0x5000, {0x12});
    setRegs();
    load(0x1000, {0x3C, 0xEF, 0x12});
    g_cpu.r.pc = 0x1000;
    g_cpu.r.cc = CC_I | CC_F | CC_C;
    TEST_ASSERT_EQUAL_INT(20, g_cpu.run(1));
    TEST_ASSERT_EQUAL_HEX16(0x8000 - 12, g_cpu.r.s);
    const uint8_t expect[12] = {CC_E | CC_F | CC_C, 0x0A, 0x0B, 0x0D, 0x11, 0x11, 0x22, 0x22, 0x33, 0x33, 0x10, 0x02};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, &g_bus.m[0x8000 - 12], 12);
    TEST_ASSERT_EQUAL_INT(100, g_cpu.run(100));      // waiting: budget consumed, nothing executes
    TEST_ASSERT_EQUAL_HEX16(0x1002, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000 - 12, g_cpu.r.s);
    g_cpu.setIrq(true);
    g_cpu.run(1);                                    // vectors (no second push), runs handler NOP
    TEST_ASSERT_EQUAL_HEX16(0x5001, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000 - 12, g_cpu.r.s);
    TEST_ASSERT_EQUAL_HEX8(CC_E | CC_I | CC_F | CC_C, g_cpu.r.cc);   // F was already set by the mask
    g_cpu.setIrq(false);

    // CWAI #$AF woken by FIRQ: sets I and F
    load(0xFFF6, {0x60, 0x00});
    load(0x6000, {0x12});
    g_cpu.r.s = 0x8000; g_cpu.r.cc = CC_I | CC_F;
    exec({0x3C, 0xAF});
    g_cpu.run(10);
    TEST_ASSERT_EQUAL_HEX16(0x1002, g_cpu.r.pc);
    g_cpu.setFirq(true);
    g_cpu.run(1);
    TEST_ASSERT_EQUAL_HEX16(0x6001, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX8(CC_E | CC_I | CC_F, g_cpu.r.cc);
    g_cpu.setFirq(false);

    // SYNC: waits, then resumes on masked IRQ without vectoring
    g_cpu.r.s = 0x8000; g_cpu.r.cc = CC_I | CC_F;
    load(0x1000, {0x13, 0x12, 0x12});
    g_cpu.r.pc = 0x1000;
    g_cpu.run(1);
    TEST_ASSERT_EQUAL_HEX16(0x1001, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_INT(50, g_cpu.run(50));
    TEST_ASSERT_EQUAL_HEX16(0x1001, g_cpu.r.pc);
    g_cpu.setIrq(true);
    g_cpu.run(1);                                    // resumes: next NOP executes
    TEST_ASSERT_EQUAL_HEX16(0x1002, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000, g_cpu.r.s);      // no vector, nothing pushed

    // SYNC with unmasked IRQ: vectors
    g_cpu.setIrq(false);
    g_cpu.r.cc = 0;
    g_cpu.r.pc = 0x1000;
    g_cpu.run(1);
    g_cpu.run(20);
    g_cpu.setIrq(true);
    g_cpu.run(1);
    TEST_ASSERT_EQUAL_HEX16(0x5000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x1001, uint16_t((g_bus.m[0x8000 - 2] << 8) | g_bus.m[0x8000 - 1]));
}

void test_halt()
{
    load(0x1000, {0x4C, 0x4C, 0x4C});                // INCA x3
    g_cpu.r.pc = 0x1000;
    g_cpu.setHalt(true);
    TEST_ASSERT_EQUAL_INT(100, g_cpu.run(100));
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX8(0, g_cpu.r.a);
    g_cpu.setIrq(true);                              // not serviced while halted
    g_cpu.run(100);
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_cpu.r.pc);
    g_cpu.setIrq(false);
    g_cpu.setHalt(false);
    g_cpu.run(1);
    TEST_ASSERT_EQUAL_HEX8(1, g_cpu.r.a);
}

// MAME coco.cpp: the cartridge's HALT lets one more instruction finish.
void test_halt_after_next_instruction()
{
    load(0x1000, {0x4C, 0x4C, 0x4C});                // INCA x3
    g_cpu.r.pc = 0x1000;
    g_cpu.setHaltAfterNext();
    TEST_ASSERT_EQUAL_INT(100, g_cpu.run(100));
    TEST_ASSERT_EQUAL_HEX16(0x1001, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX8(1, g_cpu.r.a);
    g_cpu.run(100);
    TEST_ASSERT_EQUAL_HEX16(0x1001, g_cpu.r.pc);
    g_cpu.setHalt(false);
    g_cpu.run(1);
    TEST_ASSERT_EQUAL_HEX8(2, g_cpu.r.a);
}

void test_halt_after_next_cancelled_by_release()
{
    load(0x1000, {0x4C, 0x4C, 0x4C});
    g_cpu.r.pc = 0x1000;
    g_cpu.setHaltAfterNext();
    g_cpu.run(1);
    g_cpu.setHalt(false);
    g_cpu.run(2);
    TEST_ASSERT_EQUAL_HEX8(2, g_cpu.r.a);
}

void test_nmi_wakes_with_halt_release_before_next_opcode()
{
    load(0x0F00, {0x10, 0xCE, 0x08, 0x00});          // LDS #$0800 arms NMI
    g_cpu.r.pc = 0x0F00;
    g_cpu.run(1);
    load(0x1000, {0x4C, 0x4C});
    load(0xFFFC, {0x20, 0x00});
    load(0x2000, {0x12});
    g_cpu.r.pc = 0x1000;
    g_cpu.setHalt(true);
    g_cpu.pulseNmi();
    g_cpu.run(10);
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_cpu.r.pc);
    g_cpu.setHalt(false);
    g_cpu.run(1);
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX8(0, g_cpu.r.a);
}

static void irqHook(uint16_t a, uint8_t) { if (a == 0x5000) g_cpu.setIrq(true); }

void test_interrupt_checked_every_instruction()
{
    load(0xFFF8, {0x30, 0x00});
    load(0x3000, {0x20, 0xFE});                      // handler: BRA *
    // NOP; STA $5000 (raises IRQ); NOP; NOP; ... BRA *
    load(0x1000, {0x12, 0xB7, 0x50, 0x00, 0x12, 0x12, 0x12, 0x12, 0x20, 0xFE});
    g_cpu.r.pc = 0x1000;
    g_cpu.r.cc = 0;
    g_bus.hook = irqHook;
    g_cpu.run(1000);
    TEST_ASSERT_EQUAL_HEX16(0x3000, g_cpu.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000 - 12, g_cpu.r.s);
    TEST_ASSERT_EQUAL_HEX16(0x1004, uint16_t((g_bus.m[0x8000 - 2] << 8) | g_bus.m[0x8000 - 1]));
}

// Deferred Task 3 regressions
void test_task3_regressions()
{
    // H unaffected by SUBA / NEGA / SBCA
    g_cpu.r.cc = CC_H; g_cpu.r.a = 0x10;
    exec({0x80, 0x01});
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_H);
    exec({0x40});
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_H);
    exec({0x82, 0x01});
    TEST_ASSERT_TRUE(g_cpu.r.cc & CC_H);
    g_cpu.r.cc = 0; g_cpu.r.a = 0x10;
    exec({0x80, 0x01});
    exec({0x40});
    exec({0x82, 0x01});
    TEST_ASSERT_FALSE(g_cpu.r.cc & CC_H);

    // LDA ,X+ with X = $FFFF wraps X to $0000
    g_bus.m[0xFFFF] = 0x77;
    g_cpu.r.x = 0xFFFF;
    exec({0xA6, 0x80});
    TEST_ASSERT_EQUAL_HEX8(0x77, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX16(0x0000, g_cpu.r.x);

    // Undefined post-byte $87 -> EA = 0 (MAME)
    g_bus.m[0x0000] = 0x5A;
    g_cpu.r.x = 0x2000;
    TEST_ASSERT_EQUAL_INT(4, exec({0xA6, 0x87}));
    TEST_ASSERT_EQUAL_HEX8(0x5A, g_cpu.r.a);
    TEST_ASSERT_EQUAL_HEX16(0x1002, g_cpu.r.pc);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_reset_vector);
    RUN_TEST(test_lda_imm_flags);
    RUN_TEST(test_adda_carry_half_overflow);
    RUN_TEST(test_suba_borrow);
    RUN_TEST(test_cmpx_ext);
    RUN_TEST(test_indexed_modes);
    RUN_TEST(test_branches_taken_not_taken);
    RUN_TEST(test_st_and_ld_16);
    RUN_TEST(test_logic_shift);
    RUN_TEST(test_page2_page3);
    RUN_TEST(test_run_budget);
    RUN_TEST(test_pshs_puls_order);
    RUN_TEST(test_tfr_exg);
    RUN_TEST(test_mul_daa_sex_abx);
    RUN_TEST(test_jsr_rts_bsr_lbsr);
    RUN_TEST(test_rti_entire_vs_fast);
    RUN_TEST(test_irq_masked_then_taken);
    RUN_TEST(test_firq_fast_stack);
    RUN_TEST(test_nmi_needs_lds);
    RUN_TEST(test_cwai_sync);
    RUN_TEST(test_halt);
    RUN_TEST(test_halt_after_next_instruction);
    RUN_TEST(test_halt_after_next_cancelled_by_release);
    RUN_TEST(test_nmi_wakes_with_halt_release_before_next_opcode);
    RUN_TEST(test_interrupt_checked_every_instruction);
    RUN_TEST(test_task3_regressions);
    return UNITY_END();
}
