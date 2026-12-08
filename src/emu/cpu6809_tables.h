// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/cpu6809_tables.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  MC6809 cycle tables.
// ============================================================================

// MC6809 cycle tables. Base counts from the MC6809 datasheet, cross-checked
// against MAME src/devices/cpu/m6809/m6809.lst / base6x09.lst (Nathan Woods).
// Undocumented opcodes follow MAME's behaviour with approximate cycle counts.
//
// HD6309 tables (Task 25): one set for emulation mode (MD bit 0 clear) and one
// for native mode, measured from MAME's hd6309 (machine coco3h) with the
// reference traces in test/test_cpu6309/ref/ and cross-checked against the
// cycle accounting of MAME hd6309.lst / base6x09.lst (Nathan Woods). In
// emulation mode every opcode the 6809 also has costs what it costs on the 6809.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace emu {
namespace cpu6809_tables {

// Dispatch tables: bits 0-6 = base cycles, bit 7 (kIdxFlag) = opcode uses
// indexed addressing (the interpreter decodes the post-byte before the switch,
// adding kIdxCycles[postbyte]). Prefixes $10/$11 are 0 in page 0: the page-2/3
// tables hold full counts. Page-2 long branches add 1 when taken.
constexpr uint8_t kIdxFlag = 0x80;

namespace detail {
// clang-format off
constexpr uint8_t kBase0[256] = {
//   0  1  2  3  4  5  6  7  8  9  A  B  C  D  E  F
     6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 3, 6,  // 0x  direct RMW, JMP
     0, 0, 2, 4, 2, 2, 5, 9, 2, 2, 3, 2, 3, 2, 8, 6,  // 1x
     3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,  // 2x  short branches
     4, 4, 4, 4, 5, 5, 5, 5, 4, 5, 3, 6,20,11,19,19,  // 3x
     2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,  // 4x  inherent A
     2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,  // 5x  inherent B
     6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 3, 6,  // 6x  indexed RMW
     7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 4, 7,  // 7x  extended RMW
     2, 2, 2, 4, 2, 2, 2, 2, 2, 2, 2, 2, 4, 7, 3, 3,  // 8x  imm A / X
     4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 6, 7, 5, 5,  // 9x  direct
     4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 6, 7, 5, 5,  // Ax  indexed
     5, 5, 5, 7, 5, 5, 5, 5, 5, 5, 5, 5, 7, 8, 6, 6,  // Bx  extended
     2, 2, 2, 4, 2, 2, 2, 2, 2, 2, 2, 2, 3, 2, 3, 3,  // Cx  imm B / D / U
     4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,  // Dx  direct
     4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,  // Ex  indexed
     5, 5, 5, 7, 5, 5, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6,  // Fx  extended
};
// clang-format on

constexpr bool isIdxColumn(int op) { return (op >= 0xA0 && op <= 0xAF) || (op >= 0xE0 && op <= 0xEF); }

constexpr std::array<uint8_t, 256> build0()
{
    std::array<uint8_t, 256> t{};
    for (int op = 0; op < 256; op++) {
        const bool idx = isIdxColumn(op) || (op >= 0x60 && op <= 0x6F) || (op >= 0x30 && op <= 0x33);
        t[op] = uint8_t(kBase0[op] | (idx ? kIdxFlag : 0));
    }
    return t;
}

struct Entry { uint8_t op, cyc; };

template<std::size_t N>
constexpr std::array<uint8_t, 256> build(const Entry (&e)[N])
{
    std::array<uint8_t, 256> t{};
    for (std::size_t i = 0; i < N; i++) t[e[i].op] = uint8_t(e[i].cyc | (isIdxColumn(e[i].op) ? kIdxFlag : 0));
    return t;
}

constexpr Entry kPage2[] = {
    {0x20, 5}, {0x21, 5}, {0x22, 5}, {0x23, 5}, {0x24, 5}, {0x25, 5}, {0x26, 5}, {0x27, 5},
    {0x28, 5}, {0x29, 5}, {0x2A, 5}, {0x2B, 5}, {0x2C, 5}, {0x2D, 5}, {0x2E, 5}, {0x2F, 5},
    {0x3E, 20}, {0x3F, 20},
    {0x83, 5}, {0x87, 3}, {0x8C, 5}, {0x8E, 4}, {0x8F, 4},
    {0x93, 7}, {0x9C, 7}, {0x9E, 6}, {0x9F, 6},
    {0xA3, 7}, {0xAC, 7}, {0xAE, 6}, {0xAF, 6},
    {0xB3, 8}, {0xBC, 8}, {0xBE, 7}, {0xBF, 7},
    {0xC3, 5}, {0xC7, 3}, {0xCE, 4}, {0xCF, 4},
    {0xD3, 7}, {0xDE, 6}, {0xDF, 6},
    {0xE3, 7}, {0xEE, 6}, {0xEF, 6},
    {0xF3, 8}, {0xFE, 7}, {0xFF, 7},
};

constexpr Entry kPage3[] = {
    {0x3E, 20}, {0x3F, 20},
    {0x83, 5}, {0x87, 3}, {0x8C, 5}, {0x8F, 4},
    {0x93, 7}, {0x9C, 7},
    {0xA3, 7}, {0xAC, 7},
    {0xB3, 8}, {0xBC, 8},
    {0xC3, 5}, {0xC7, 3}, {0xCF, 4},
    {0xD3, 7}, {0xE3, 7}, {0xF3, 8},
};

// Extra cycles by post-byte low nibble (bit7 set), non-indirect.
constexpr uint8_t kIdxMode[16] = {
    2, 3, 2, 3, 0, 1, 1, 0, 1, 4, 0, 4, 1, 5, 0, 2,
    // ,R+ ,R++ ,-R ,--R ,R B,R A,R  -  n8 n16  -  D,R n8PC n16PC - [n]
};

constexpr std::array<uint8_t, 256> buildIdx()
{
    std::array<uint8_t, 256> t{};
    for (int pb = 0; pb < 256; pb++) {
        if (!(pb & 0x80)) { t[pb] = 1; continue; }        // 5-bit offset
        t[pb] = kIdxMode[pb & 0x0F] + ((pb & 0x10) ? 3 : 0); // indirect +3
    }
    return t;
}

// ---- HD6309 ----------------------------------------------------------------
// Same encoding as the 6809 tables. Page 0: opcodes the 6309 does not have
// hold the trap's total (the extension computes it anyway); OIM/AIM/EIM/TIM
// indexed ($61 $62 $65 $6B) are not flagged indexed because their post-byte
// follows the immediate byte, so the extension decodes it. Page 2/3: 0 = not a
// 6309 opcode, which traps (illegal instruction, vector $FFF0). Some entries
// are only the addressing part, the extension adding the rest: page 2
// $30-$37 (register-register: +1 in emulation mode for 16-bit ADD/ADC/SUB/
// SBC/CMP), page 3 $38-$3B (TFM: +3 a byte, +3 at the end) and DIVD/DIVQ
// (MAME divd()/divq() add 23-26 or 14-15 internal cycles).
constexpr uint8_t I = kIdxFlag;
// clang-format off
constexpr uint8_t k6309Emu0[256] = {
//    0    1    2    3    4    5    6    7    8    9    A    B    C    D    E    F
     6,   7,   7,   6,   6,   7,   6,   6,   6,   6,   6,   7,   6,   6,   3,   6,  // 0x
     0,   0,   2,   4,   1,  19,   5,   9,  19,   2,   3,  19,   3,   2,   8,   6,  // 1x
     3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,  // 2x
   I+4, I+4, I+4, I+4,   5,   5,   5,   5,  19,   5,   3,   6,  20,  11,  19,  19,  // 3x
     2,  19,  19,   2,   2,  19,   2,   2,   2,   2,   2,  19,   2,   2,  19,   2,  // 4x
     2,  19,  19,   2,   2,  19,   2,   2,   2,   2,   2,  19,   2,   2,  19,   2,  // 5x
   I+6,   7,   7, I+6, I+6,   7, I+6, I+6, I+6, I+6, I+6,   7, I+6, I+6, I+3, I+6,  // 6x
     7,   8,   8,   7,   7,   8,   7,   7,   7,   7,   7,   8,   7,   7,   4,   7,  // 7x
     2,   2,   2,   4,   2,   2,   2,  19,   2,   2,   2,   2,   4,   7,   3,  19,  // 8x
     4,   4,   4,   6,   4,   4,   4,   4,   4,   4,   4,   4,   6,   7,   5,   5,  // 9x
   I+4, I+4, I+4, I+6, I+4, I+4, I+4, I+4, I+4, I+4, I+4, I+4, I+6, I+7, I+5, I+5,  // Ax
     5,   5,   5,   7,   5,   5,   5,   5,   5,   5,   5,   5,   7,   8,   6,   6,  // Bx
     2,   2,   2,   4,   2,   2,   2,  19,   2,   2,   2,   2,   3,   5,   3,  19,  // Cx
     4,   4,   4,   6,   4,   4,   4,   4,   4,   4,   4,   4,   5,   5,   5,   5,  // Dx
   I+4, I+4, I+4, I+6, I+4, I+4, I+4, I+4, I+4, I+4, I+4, I+4, I+5, I+5, I+5, I+5,  // Ex
     5,   5,   5,   7,   5,   5,   5,   5,   5,   5,   5,   5,   6,   6,   6,   6,  // Fx
};
constexpr uint8_t k6309Emu2[256] = {
//    0    1    2    3    4    5    6    7    8    9    A    B    C    D    E    F
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 0x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 1x
     0,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,  // 2x
     4,   4,   4,   4,   4,   4,   4,   4,   6,   7,   6,   7,   0,   0,   0,  20,  // 3x
     3,   0,   0,   3,   3,   0,   3,   3,   3,   3,   3,   0,   3,   3,   0,   3,  // 4x
     3,   0,   0,   3,   3,   0,   3,   3,   3,   3,   3,   0,   3,   3,   0,   3,  // 5x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 6x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 7x
     5,   5,   5,   5,   4,   4,   4,   0,   4,   5,   4,   5,   5,   0,   4,   0,  // 8x
     7,   7,   7,   7,   6,   6,   6,   6,   6,   7,   6,   7,   7,   0,   6,   6,  // 9x
   I+7, I+7, I+7, I+7, I+6, I+6, I+6, I+6, I+6, I+7, I+6, I+7, I+7,   0, I+6, I+6,  // Ax
     8,   8,   8,   8,   7,   7,   7,   7,   7,   8,   7,   8,   8,   0,   7,   7,  // Bx
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   4,   0,  // Cx
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   8,   8,   6,   6,  // Dx
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0, I+8, I+8, I+6, I+6,  // Ex
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   9,   9,   7,   7,  // Fx
};
constexpr uint8_t k6309Emu3[256] = {
//    0    1    2    3    4    5    6    7    8    9    A    B    C    D    E    F
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 0x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 1x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 2x
    10,  10,  10,  10,  10,  10,  10,   9,   3,   3,   3,   3,   3,   3,   0,  20,  // 3x
     0,   0,   0,   3,   0,   0,   0,   0,   0,   0,   3,   0,   3,   3,   0,   3,  // 4x
     0,   0,   0,   3,   0,   0,   0,   0,   0,   0,   3,   0,   3,   3,   0,   3,  // 5x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 6x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 7x
     3,   3,   0,   5,   0,   0,   3,   0,   0,   0,   0,   3,   5,   3,   4,   4,  // 8x
     5,   5,   0,   7,   0,   0,   5,   5,   0,   0,   0,   5,   7,   5,   6,   6,  // 9x
   I+5, I+5,   0, I+7,   0,   0, I+5, I+5,   0,   0,   0, I+5, I+7, I+5, I+6, I+6,  // Ax
     6,   6,   0,   8,   0,   0,   6,   6,   0,   0,   0,   6,   8,   6,   7,   7,  // Bx
     3,   3,   0,   0,   0,   0,   3,   0,   0,   0,   0,   3,   0,   0,   0,   0,  // Cx
     5,   5,   0,   0,   0,   0,   5,   5,   0,   0,   0,   5,   0,   0,   0,   0,  // Dx
   I+5, I+5,   0,   0,   0,   0, I+5, I+5,   0,   0,   0, I+5,   0,   0,   0,   0,  // Ex
     6,   6,   0,   0,   0,   0,   6,   6,   0,   0,   0,   6,   0,   0,   0,   0,  // Fx
};
constexpr uint8_t k6309Nat0[256] = {
//    0    1    2    3    4    5    6    7    8    9    A    B    C    D    E    F
     4,   6,   6,   4,   4,   6,   4,   4,   4,   4,   5,   6,   5,   4,   2,   5,  // 0x
     0,   0,   1,   4,   1,  21,   4,   7,  21,   1,   2,  21,   2,   1,   5,   4,  // 1x
     3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,   3,  // 2x
   I+4, I+4, I+4, I+4,   4,   4,   4,   4,  21,   4,   1,   6,  22,  10,  21,  21,  // 3x
     1,  21,  21,   1,   1,  21,   1,   1,   1,   1,   1,  21,   1,   1,  21,   1,  // 4x
     1,  21,  21,   1,   1,  21,   1,   1,   1,   1,   1,  21,   1,   1,  21,   1,  // 5x
   I+5,   7,   7, I+5, I+5,   7, I+5, I+5, I+5, I+5, I+6,   7, I+6, I+5, I+3, I+6,  // 6x
     5,   7,   7,   5,   5,   7,   5,   5,   5,   5,   6,   7,   6,   5,   3,   6,  // 7x
     2,   2,   2,   3,   2,   2,   2,  21,   2,   2,   2,   2,   3,   6,   3,  21,  // 8x
     3,   3,   3,   4,   3,   3,   3,   3,   3,   3,   3,   3,   4,   6,   4,   4,  // 9x
   I+4, I+4, I+4, I+5, I+4, I+4, I+4, I+4, I+4, I+4, I+4, I+4, I+5, I+6, I+5, I+5,  // Ax
     4,   4,   4,   5,   4,   4,   4,   4,   4,   4,   4,   4,   5,   7,   5,   5,  // Bx
     2,   2,   2,   3,   2,   2,   2,  21,   2,   2,   2,   2,   3,   5,   3,  21,  // Cx
     3,   3,   3,   4,   3,   3,   3,   3,   3,   3,   3,   3,   4,   4,   4,   4,  // Dx
   I+4, I+4, I+4, I+5, I+4, I+4, I+4, I+4, I+4, I+4, I+4, I+4, I+5, I+5, I+5, I+5,  // Ex
     4,   4,   4,   5,   4,   4,   4,   4,   4,   4,   4,   4,   5,   5,   5,   5,  // Fx
};
constexpr uint8_t k6309Nat2[256] = {
//    0    1    2    3    4    5    6    7    8    9    A    B    C    D    E    F
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 0x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 1x
     0,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,  // 2x
     4,   4,   4,   4,   4,   4,   4,   4,   6,   7,   6,   7,   0,   0,   0,  22,  // 3x
     2,   0,   0,   2,   2,   0,   2,   2,   2,   2,   2,   0,   2,   2,   0,   2,  // 4x
     2,   0,   0,   2,   2,   0,   2,   2,   2,   2,   2,   0,   2,   2,   0,   2,  // 5x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 6x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 7x
     4,   4,   4,   4,   4,   4,   4,   0,   4,   4,   4,   4,   4,   0,   4,   0,  // 8x
     5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   0,   5,   5,  // 9x
   I+6, I+6, I+6, I+6, I+6, I+6, I+6, I+6, I+6, I+6, I+6, I+6, I+6,   0, I+6, I+6,  // Ax
     6,   6,   6,   6,   6,   6,   6,   6,   6,   6,   6,   6,   6,   0,   6,   6,  // Bx
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   4,   0,  // Cx
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   7,   7,   5,   5,  // Dx
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0, I+8, I+8, I+6, I+6,  // Ex
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   8,   8,   6,   6,  // Fx
};
constexpr uint8_t k6309Nat3[256] = {
//    0    1    2    3    4    5    6    7    8    9    A    B    C    D    E    F
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 0x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 1x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 2x
     9,   9,   9,   9,   9,   9,   9,   8,   3,   3,   3,   3,   3,   3,   0,  22,  // 3x
     0,   0,   0,   2,   0,   0,   0,   0,   0,   0,   2,   0,   2,   2,   0,   2,  // 4x
     0,   0,   0,   2,   0,   0,   0,   0,   0,   0,   2,   0,   2,   2,   0,   2,  // 5x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 6x
     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  // 7x
     3,   3,   0,   4,   0,   0,   3,   0,   0,   0,   0,   3,   4,   3,   4,   4,  // 8x
     4,   4,   0,   5,   0,   0,   4,   4,   0,   0,   0,   4,   5,   4,   5,   5,  // 9x
   I+5, I+5,   0, I+6,   0,   0, I+5, I+5,   0,   0,   0, I+5, I+6, I+5, I+6, I+6,  // Ax
     5,   5,   0,   6,   0,   0,   5,   5,   0,   0,   0,   5,   6,   5,   6,   6,  // Bx
     3,   3,   0,   0,   0,   0,   3,   0,   0,   0,   0,   3,   0,   0,   0,   0,  // Cx
     4,   4,   0,   0,   0,   0,   4,   4,   0,   0,   0,   4,   0,   0,   0,   0,  // Dx
   I+5, I+5,   0,   0,   0,   0, I+5, I+5,   0,   0,   0, I+5,   0,   0,   0,   0,  // Ex
     5,   5,   0,   0,   0,   0,   5,   5,   0,   0,   0,   5,   0,   0,   0,   0,  // Fx
};
constexpr uint8_t k6309IdxEmu[256] = {
//    0    1    2    3    4    5    6    7    8    9    A    B    C    D    E    F
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 0x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 1x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 2x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 3x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 4x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 5x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 6x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 7x
     2,   3,   2,   3,   0,   1,   1,   1,   1,   4,   1,   4,   1,   5,   4,   0,  // 8x
     3,   6,   0,   6,   3,   4,   4,   4,   4,   7,   4,   7,   4,   8,   7,   5,  // 9x
     2,   3,   2,   3,   0,   1,   1,   1,   1,   4,   1,   4,   1,   5,   4,   6,  // Ax
     9,   6,   0,   6,   3,   4,   4,   4,   4,   7,   4,   7,   4,   8,   7,   5,  // Bx
     2,   3,   2,   3,   0,   1,   1,   1,   1,   4,   1,   4,   1,   5,   4,   3,  // Cx
     6,   6,   0,   6,   3,   4,   4,   4,   4,   7,   4,   7,   4,   8,   7,   5,  // Dx
     2,   3,   2,   3,   0,   1,   1,   1,   1,   4,   1,   4,   1,   5,   4,   3,  // Ex
     6,   6,   0,   6,   3,   4,   4,   4,   4,   7,   4,   7,   4,   8,   7,   5,  // Fx
};
constexpr uint8_t k6309IdxNat[256] = {
//    0    1    2    3    4    5    6    7    8    9    A    B    C    D    E    F
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 0x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 1x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 2x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 3x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 4x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 5x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 6x
     1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,  // 7x
     1,   2,   1,   2,   0,   1,   1,   1,   1,   3,   1,   2,   1,   3,   1,   0,  // 8x
     3,   6,   0,   6,   3,   4,   4,   4,   4,   6,   4,   7,   4,   8,   7,   5,  // 9x
     1,   2,   1,   2,   0,   1,   1,   1,   1,   3,   1,   2,   1,   3,   1,   2,  // Ax
     5,   6,   0,   6,   3,   4,   4,   4,   4,   6,   4,   7,   4,   8,   7,   5,  // Bx
     1,   2,   1,   2,   0,   1,   1,   1,   1,   3,   1,   2,   1,   3,   1,   1,  // Cx
     6,   6,   0,   6,   3,   4,   4,   4,   4,   6,   4,   7,   4,   8,   7,   5,  // Dx
     1,   2,   1,   2,   0,   1,   1,   1,   1,   3,   1,   2,   1,   3,   1,   1,  // Ex
     6,   6,   0,   6,   3,   4,   4,   4,   4,   6,   4,   7,   4,   8,   7,   5,  // Fx
};

// clang-format on

template<std::size_t N>
constexpr std::array<uint8_t, N> toArray(const uint8_t (&a)[N])
{
    std::array<uint8_t, N> t{};
    for (std::size_t i = 0; i < N; i++) t[i] = a[i];
    return t;
}
} // namespace detail

constexpr std::array<uint8_t, 256> kCycles0 = detail::build0();
// Page 2 ($10 xx) and page 3 ($11 xx): full counts (prefix included).
// 0 = not a page-2/3 opcode: MAME re-dispatches it as a page-0 opcode.
constexpr std::array<uint8_t, 256> kCycles10 = detail::build(detail::kPage2);
constexpr std::array<uint8_t, 256> kCycles11 = detail::build(detail::kPage3);

// Indexed post-byte extra cycles (datasheet table, incl. +3 for indirect).
constexpr std::array<uint8_t, 256> kIdxCycles = detail::buildIdx();

// Everything the interpreter looks up that depends on the CPU model and mode,
// behind one pointer held by the CPU.
struct CycleSet {
    std::array<uint8_t, 256> p0, p2, p3, idx;   // as kCycles0/10/11 and kIdxCycles
    uint8_t lbccTaken;                          // extra cycle for a taken long branch
};

inline constexpr CycleSet kSet6809 = {
    kCycles0, kCycles10, kCycles11, kIdxCycles, 1,
};
inline constexpr CycleSet kSet6309Emu = {
    detail::toArray(detail::k6309Emu0), detail::toArray(detail::k6309Emu2), detail::toArray(detail::k6309Emu3),
    detail::toArray(detail::k6309IdxEmu), 1,
};
inline constexpr CycleSet kSet6309Nat = {
    detail::toArray(detail::k6309Nat0), detail::toArray(detail::k6309Nat2), detail::toArray(detail::k6309Nat3),
    detail::toArray(detail::k6309IdxNat), 0,
};

} // namespace cpu6809_tables
} // namespace emu
