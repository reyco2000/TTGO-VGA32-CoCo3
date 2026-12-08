// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_cpu6309/sweep6809.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Deterministic 6809-mode opcode sweep, each case reduced to a digest.
// ============================================================================

// Deterministic 6809-mode sweep: every page-0, page-2 and page-3 opcode, every
// indexed post-byte (through LDA, STA, LEAX, JMP and LDY), and every TFR/EXG,
// PSHS and PULU post-byte, each from several pseudo-random register/memory
// states. Each case is reduced to one 32-bit digest of the registers, cycles,
// NMI arming and every bus write (address, value, order). The digests in
// golden6809.h were captured with this file against the 6809-only core before
// the HD6309 model was added (Task 25), so the test proves 6809 mode is
// unchanged, undocumented opcodes included.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include "emu/cpu6809.h"

namespace sweep6809 {

struct Bus {
    uint8_t  m[65536];
    uint32_t wlog;          // digest of every write, in order
    uint8_t read(uint16_t a) { return m[a]; }
    void write(uint16_t a, uint8_t v)
    {
        m[a] = v;
        wlog = (wlog ^ (uint32_t(a) << 8 | v)) * 16777619u;
    }
};

inline uint32_t lcg(uint32_t& s) { s = s * 1664525u + 1013904223u; return s >> 8; }

inline uint32_t fnv(uint32_t h, uint32_t v)
{
    for (int i = 0; i < 4; ++i) { h ^= (v >> (8 * i)) & 0xFF; h *= 16777619u; }
    return h;
}

constexpr int kSeeds = 4;

// One case: `code` (6 bytes) at $1000 over memory image `img`, run(1).
// Returns the digest of the registers, cycles, NMI arming and every write.
inline uint32_t runCase(Bus& bus, emu::Cpu6809<Bus>& cpu, const uint8_t* img, const uint8_t* code, int len,
                        uint32_t seed)
{
    uint32_t s = seed * 2654435761u + 12345u;
    memcpy(bus.m, img, 65536);
    bus.m[0xFFFE] = 0x10; bus.m[0xFFFF] = 0x00;
    cpu.setIrq(false); cpu.setFirq(false); cpu.setHalt(false);
    cpu.reset();
    cpu.r.d = uint16_t(lcg(s)); cpu.r.x = uint16_t(lcg(s)); cpu.r.y = uint16_t(lcg(s));
    cpu.r.u = uint16_t(lcg(s)); cpu.r.s = uint16_t(lcg(s)); cpu.r.dp = uint8_t(lcg(s));
    cpu.r.cc = uint8_t(lcg(s));
    if (seed & 2) cpu.r.cc = uint8_t(cpu.r.cc & ~0x0F);   // all branch conditions both ways over the seeds
    cpu.r.pc = 0x1000;
    for (int i = 0; i < len; ++i) bus.m[0x1000 + i] = code[i];
    bus.wlog = 2166136261u;
    const int c = cpu.run(1);
    uint32_t h = 2166136261u;
    h = fnv(h, cpu.r.d); h = fnv(h, cpu.r.x); h = fnv(h, cpu.r.y); h = fnv(h, cpu.r.u);
    h = fnv(h, cpu.r.s); h = fnv(h, cpu.r.pc); h = fnv(h, cpu.r.dp); h = fnv(h, cpu.r.cc);
    h = fnv(h, uint32_t(c)); h = fnv(h, cpu.nmiArmed() ? 1 : 0); h = fnv(h, bus.wlog);
    return h;
}

// All cases in a fixed order; operand bytes after the opcode come from the
// case number so that every case has its own.
inline void run(std::vector<uint32_t>& out)
{
    static Bus bus;
    static emu::Cpu6809<Bus> cpu(bus);
    static uint8_t img[kSeeds][65536];
    for (uint32_t sd = 0; sd < kSeeds; ++sd) {
        uint32_t s = 0x9E3779B9u * (sd + 1);
        for (int i = 0; i < 65536; ++i) img[sd][i] = uint8_t(lcg(s));
    }
    out.clear();
    auto doCase = [&](std::initializer_list<uint8_t> pre, int k) {
        uint8_t code[8];
        int n = 0;
        for (uint8_t b : pre) code[n++] = b;
        while (n < 6) { code[n] = uint8_t(0x5A ^ (k * 37 + n * 11)); ++n; }
        for (uint32_t sd = 0; sd < kSeeds; ++sd) out.push_back(runCase(bus, cpu, img[sd], code, 6, uint32_t(k) * 16 + sd));
    };
    int k = 0;
    for (int op = 0; op < 256; ++op) doCase({uint8_t(op)}, k++);                      // page 0
    for (int op = 0; op < 256; ++op) doCase({0x10, uint8_t(op)}, k++);                // page 2
    for (int op = 0; op < 256; ++op) doCase({0x11, uint8_t(op)}, k++);                // page 3
    for (int pb = 0; pb < 256; ++pb) doCase({0xA6, uint8_t(pb)}, k++);                // LDA indexed
    for (int pb = 0; pb < 256; ++pb) doCase({0xA7, uint8_t(pb)}, k++);                // STA indexed
    for (int pb = 0; pb < 256; ++pb) doCase({0x30, uint8_t(pb)}, k++);                // LEAX
    for (int pb = 0; pb < 256; ++pb) doCase({0x6E, uint8_t(pb)}, k++);                // JMP indexed
    for (int pb = 0; pb < 256; ++pb) doCase({0x10, 0xAE, uint8_t(pb)}, k++);          // LDY indexed
    for (int pb = 0; pb < 256; ++pb) doCase({0x1F, uint8_t(pb)}, k++);                // TFR
    for (int pb = 0; pb < 256; ++pb) doCase({0x1E, uint8_t(pb)}, k++);                // EXG
    for (int pb = 0; pb < 256; ++pb) doCase({0x34, uint8_t(pb)}, k++);                // PSHS
    for (int pb = 0; pb < 256; ++pb) doCase({0x37, uint8_t(pb)}, k++);                // PULU
}

} // namespace sweep6809
