// license:BSD-3-Clause
// copyright-holders:Nathan Woods, reyco
// MC6809 cycle tables. Base counts from the MC6809 datasheet, cross-checked
// against MAME src/devices/cpu/m6809/m6809.lst / base6x09.lst (Nathan Woods).
// Undocumented opcodes follow MAME's behaviour with approximate cycle counts.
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
} // namespace detail

constexpr std::array<uint8_t, 256> kCycles0 = detail::build0();
// Page 2 ($10 xx) and page 3 ($11 xx): full counts (prefix included).
// 0 = not a page-2/3 opcode: MAME re-dispatches it as a page-0 opcode.
constexpr std::array<uint8_t, 256> kCycles10 = detail::build(detail::kPage2);
constexpr std::array<uint8_t, 256> kCycles11 = detail::build(detail::kPage3);

// Indexed post-byte extra cycles (datasheet table, incl. +3 for indirect).
constexpr std::array<uint8_t, 256> kIdxCycles = detail::buildIdx();

} // namespace cpu6809_tables
} // namespace emu
