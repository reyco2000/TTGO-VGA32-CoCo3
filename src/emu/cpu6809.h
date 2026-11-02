// license:BSD-3-Clause
// copyright-holders:Nathan Woods, reyco
// MC6809 interpreter. Instruction semantics, flag rules, indexed post-byte
// decoding and undocumented-opcode behaviour follow MAME
// src/devices/cpu/m6809/{m6809.lst,base6x09.lst,m6809inl.h} (Nathan Woods).
// Rewritten as a flat switch interpreter templated on Bus: no virtual calls,
// no dummy bus cycles, cycle counts from cpu6809_tables.h.
//
// IRAM placement: GCC 8 (xtensa-esp32) silently ignores section attributes
// (IRAM_ATTR) on template member functions, so EMU_HOT on run() has no effect
// there. The whole interpreter is therefore force-inlined into run(), and the
// owner of the concrete Bus must create a non-template IRAM entry point with
// EMU_CPU6809_RUNNER(name, BusType) (see bottom of this file).
#pragma once
#include <cstdint>
#include "emu/config.h"
#include "emu/cpu6809_tables.h"

namespace emu {

static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "Regs6809::d union assumes a little-endian host");

struct Regs6809 {
    union {
        struct { uint8_t b, a; };
        uint16_t d;
    };
    uint16_t x, y, u, s, pc;
    uint8_t  dp, cc;
};

enum : uint8_t { CC_C = 1, CC_V = 2, CC_Z = 4, CC_N = 8, CC_I = 0x10, CC_H = 0x20, CC_F = 0x40, CC_E = 0x80 };

#define CPU6809_INLINE inline __attribute__((always_inline))

template<class Bus>
class Cpu6809 {
public:
    explicit Cpu6809(Bus& bus) : r{}, bus_(bus)
    {
        r.cc = CC_I | CC_F;
        idx_[0] = &r.x; idx_[1] = &r.y; idx_[2] = &r.u; idx_[3] = &r.s;
    }
    Cpu6809(const Cpu6809&) = delete;
    Cpu6809& operator=(const Cpu6809&) = delete;

    // PC = [FFFE], CC |= I|F, DP = 0, NMI disarmed until S is loaded,
    // pending NMI and CWAI/SYNC waits dropped. IRQ/FIRQ/HALT are input lines
    // and keep their level.
    void reset()
    {
        r.dp = 0;
        r.cc |= CC_I | CC_F;
        nmiArmed_ = false;
        pend_ &= uint16_t(~(P_NMI | P_CWAI | P_SYNC));
        r.pc = rd16(0xFFFE);
    }

    // Executes until at least `cycles` cycles are spent and returns the cycles
    // used. Interrupts are sampled before every instruction. Each loop step is
    // either one instruction or one interrupt entry, so run(1) does exactly
    // one of those. While halted or waiting in CWAI/SYNC, the rest of the
    // budget is consumed and run() returns.
    EMU_HOT CPU6809_INLINE int run(int cycles)
    {
        int used = 0;
        do {
            if (__builtin_expect(pend_ != 0, 0)) {
                const int s = service(used, cycles);
                if (s > 0) continue;        // interrupt entered
                if (s < 0) break;           // halted / waiting: budget consumed
            }
            used += step();
        } while (used < cycles);
        return used;
    }

    // Input lines. IRQ/FIRQ/HALT are level-sensitive; NMI is an edge and is
    // ignored until S has been loaded (LDS, LEAS, TFR/EXG to S), as in MAME.
    void setIrq(bool level) { pend_ = level ? uint16_t(pend_ | P_IRQ) : uint16_t(pend_ & ~P_IRQ); }
    void setFirq(bool level) { pend_ = level ? uint16_t(pend_ | P_FIRQ) : uint16_t(pend_ & ~P_FIRQ); }
    void pulseNmi() { if (nmiArmed_) pend_ |= P_NMI; }
    void setHalt(bool level)
    {
        pend_ = level ? uint16_t(pend_ | P_HALT) : uint16_t(pend_ & ~(P_HALT | P_HALT_NEXT | P_HALT_ARMED));
    }
    // HALT as the cartridge slot delivers it: one more instruction finishes
    // first (MAME coco.cpp set_line_delay). setHalt(false) releases it.
    void setHaltAfterNext() { pend_ |= P_HALT_NEXT; }
    bool nmiArmed() const { return nmiArmed_; }

    // For a bus that wants to know when in the budget a write fell, with no work per
    // instruction: requestCycleNote() from the write, and the handler gets the cycles
    // used in this run() so far, the instruction included, before the next one starts.
    void setCycleNoteHandler(void (*fn)(void*, int), void* ctx) { noteFn_ = fn; noteCtx_ = ctx; }
    void requestCycleNote() { pend_ |= P_NOTE; }

    Regs6809 r;

private:
    // pend_: every condition that needs attention before the next opcode, so
    // the hot loop tests one 16-bit value.
    enum : uint16_t {
        P_IRQ = 1, P_FIRQ = 2, P_NMI = 4, P_HALT = 8, P_CWAI = 0x10, P_SYNC = 0x20,
        P_HALT_NEXT = 0x40, P_HALT_ARMED = 0x80, P_NOTE = 0x100,
    };
    enum { kIrqCycles = 19, kFirqCycles = 10, kNmiCycles = 19, kSyncWakeCycles = 1 };

    Bus&      bus_;
    uint16_t* idx_[4];
    uint16_t   pend_ = 0;
    bool      nmiArmed_ = false;
    void    (*noteFn_)(void*, int) = nullptr;
    void*     noteCtx_ = nullptr;

    // Slow path of run(): HALT, CWAI/SYNC waits, NMI/FIRQ/IRQ entry
    // (MAME m6809.lst MAIN / base6x09.lst NMI, FIRQ, IRQ, CWAI, SYNC).
    // Returns 1 if an interrupt was entered, 0 to execute the next opcode,
    // -1 if the CPU is halted or waiting (budget consumed).
    CPU6809_INLINE int service(int& used, int cycles)
    {
        if (pend_ & P_NOTE) {
            pend_ &= uint16_t(~P_NOTE);
            noteFn_(noteCtx_, used);
        }
        const uint16_t p = pend_;
        if (p & P_HALT) goto idle;
        if (p & P_HALT_ARMED) {
            pend_ = uint16_t((pend_ & ~P_HALT_ARMED) | P_HALT);
            goto idle;
        }
        if (p & P_HALT_NEXT) pend_ = uint16_t((pend_ & ~P_HALT_NEXT) | P_HALT_ARMED);
        if (p & P_SYNC) {                   // any request line ends SYNC, masked or not
            if (!(p & (P_IRQ | P_FIRQ | P_NMI))) goto idle;
            pend_ &= uint16_t(~P_SYNC);
            used += kSyncWakeCycles;
        }
        {
            uint16_t vec;
            if (p & P_NMI) vec = 0xFFFC;
            else if ((p & P_FIRQ) && !(r.cc & CC_F)) vec = 0xFFF6;
            else if ((p & P_IRQ) && !(r.cc & CC_I)) vec = 0xFFF8;
            else if (p & P_CWAI) goto idle;
            else return 0;
            pend_ &= uint16_t(~P_NMI);
            if (p & P_CWAI) {               // state already stacked by CWAI (its 20 cycles include the vector)
                pend_ &= uint16_t(~P_CWAI);
                r.cc |= uint8_t(CC_I | (vec != 0xFFF8 ? CC_F : 0));
                r.pc = rd16(vec);
            } else if (vec == 0xFFF6) {     // FIRQ: PC and CC only, E clear
                r.cc &= uint8_t(~CC_E);
                push16(r.pc);
                push8(r.cc);
                r.cc |= CC_I | CC_F;
                r.pc = rd16(vec);
                used += kFirqCycles;
            } else {                        // NMI / IRQ: entire state, E set
                pushEntireAndVector(vec, CC_E, vec == 0xFFFC ? uint8_t(CC_I | CC_F) : uint8_t(CC_I));
                used += kIrqCycles;         // == kNmiCycles
            }
            return 1;
        }
    idle:
        if (used < cycles) used = cycles;
        return -1;
    }

    // ---- bus -------------------------------------------------------------
    CPU6809_INLINE uint8_t  rd(uint16_t a) { return bus_.read(a); }
    CPU6809_INLINE void     wr(uint16_t a, uint8_t v) { bus_.write(a, v); }
    CPU6809_INLINE uint16_t rd16(uint16_t a) { return uint16_t((rd(a) << 8) | rd(uint16_t(a + 1))); }
    CPU6809_INLINE void     wr16(uint16_t a, uint16_t v) { wr(a, uint8_t(v >> 8)); wr(uint16_t(a + 1), uint8_t(v)); }
    CPU6809_INLINE uint8_t  fetch() { return rd(r.pc++); }
    CPU6809_INLINE uint16_t fetch16() { uint16_t v = rd16(r.pc); r.pc += 2; return v; }
    CPU6809_INLINE void     push8(uint8_t v) { wr(--r.s, v); }
    CPU6809_INLINE void     push16(uint16_t v) { push8(uint8_t(v)); push8(uint8_t(v >> 8)); }

    // ---- TFR / EXG register access (MAME m6809.cpp) -----------------------
    // 8-bit sources read as $FF:r, except CC/DP which read as r:r when the
    // 16-bit view is "816" (TFR, and EXG with an 8-bit first operand).
    CPU6809_INLINE uint16_t tfrRead(uint8_t n, bool ccdpDup) const
    {
        switch (n & 0x0F) {
        case 0: return r.d;
        case 1: return r.x;
        case 2: return r.y;
        case 3: return r.u;
        case 4: return r.s;
        case 5: return r.pc;
        case 8: return uint16_t(0xFF00 | r.a);
        case 9: return uint16_t(0xFF00 | r.b);
        case 10: return uint16_t((ccdpDup ? r.cc << 8 : 0xFF00) | r.cc);
        case 11: return uint16_t((ccdpDup ? r.dp << 8 : 0xFF00) | r.dp);
        default: return 0xFFFF;
        }
    }
    CPU6809_INLINE void tfrWrite(uint8_t n, uint16_t v)
    {
        switch (n & 0x0F) {
        case 0: r.d = v; break;
        case 1: r.x = v; break;
        case 2: r.y = v; break;
        case 3: r.u = v; break;
        case 4: r.s = v; nmiArmed_ = true; break;
        case 5: r.pc = v; break;
        case 8: r.a = uint8_t(v); break;
        case 9: r.b = uint8_t(v); break;
        case 10: r.cc = uint8_t(v); break;
        case 11: r.dp = uint8_t(v); break;
        default: break;
        }
    }

    // ---- effective addresses --------------------------------------------
    CPU6809_INLINE uint16_t eaDir() { return uint16_t((r.dp << 8) | fetch()); }
    CPU6809_INLINE uint16_t eaExt() { return fetch16(); }

    // Indexed post-byte decode (MAME m6809.lst INDEXED). Adds the post-byte's
    // extra cycles to c. Single call site in step() (opcodes flagged with
    // kIdxFlag are decoded before the switch), so inlining costs one copy.
    CPU6809_INLINE uint16_t eaIdx(int& c)
    {
        const uint8_t pb = fetch();
        c += cpu6809_tables::kIdxCycles[pb];
        uint16_t& R = *idx_[(pb >> 5) & 3];
        if (!(pb & 0x80)) return uint16_t(R + (int(pb & 0x0F) - int(pb & 0x10)));    // 5-bit signed
        uint16_t ea;
        switch (pb & 0x0F) {
        case 0x0: ea = R; R += 1; break;                                             // ,R+
        case 0x1: ea = R; R += 2; break;                                             // ,R++
        case 0x2: R -= 1; ea = R; break;                                             // ,-R
        case 0x3: R -= 2; ea = R; break;                                             // ,--R
        case 0x4: ea = R; break;                                                     // ,R
        case 0x5: ea = uint16_t(R + int8_t(r.b)); break;                             // B,R
        case 0x6: ea = uint16_t(R + int8_t(r.a)); break;                             // A,R
        case 0x8: { const int8_t o = int8_t(fetch()); ea = uint16_t(R + o); break; }     // n8,R
        case 0x9: { const uint16_t o = fetch16(); ea = uint16_t(R + o); break; }         // n16,R
        case 0xB: ea = uint16_t(R + r.d); break;                                     // D,R
        case 0xC: { const int8_t o = int8_t(fetch()); ea = uint16_t(r.pc + o); break; }  // n8,PCR
        case 0xD: { const uint16_t o = fetch16(); ea = uint16_t(r.pc + o); break; }      // n16,PCR
        case 0xF: ea = fetch16(); break;                                             // [n16]
        default:  ea = 0; break;                                                     // undefined (MAME: 0)
        }
        if (pb & 0x10) ea = rd16(ea);                                                // indirect
        return ea;
    }

    // ---- flags / ALU (semantics of MAME base6x09.lst) -------------------
    static CPU6809_INLINE uint8_t nz8(uint8_t v) { return uint8_t(((v & 0x80) >> 4) | (v ? 0 : CC_Z)); }
    static CPU6809_INLINE uint8_t nz16(uint16_t v) { return uint8_t(((v & 0x8000) >> 12) | (v ? 0 : CC_Z)); }

    CPU6809_INLINE void daa()   // MAME m6809inl.h daa(): N,Z set, V cleared, C only ever set
    {
        const uint8_t msn = r.a & 0xF0, lsn = r.a & 0x0F;
        unsigned cf = 0;
        if (lsn > 0x09 || (r.cc & CC_H)) cf |= 0x06;
        if (msn > 0x80 && lsn > 0x09) cf |= 0x60;
        if (msn > 0x90 || (r.cc & CC_C)) cf |= 0x60;
        const unsigned t = r.a + cf;
        r.a = uint8_t(t);
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V)) | nz8(r.a) | ((t >> 8) & CC_C));
    }

    CPU6809_INLINE uint8_t ld8(uint8_t v)
    {
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V)) | nz8(v));
        return v;
    }
    CPU6809_INLINE uint16_t ld16(uint16_t v)
    {
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V)) | nz16(v));
        return v;
    }
    // V = (a ^ b ^ r ^ (r >> 1)) at the sign bit, C = carry/borrow bit (MAME set_flags).
    CPU6809_INLINE uint8_t add8(uint8_t a, uint8_t b, unsigned cin)
    {
        const unsigned res = unsigned(a) + b + cin;
        r.cc = uint8_t((r.cc & ~(CC_H | CC_N | CC_Z | CC_V | CC_C)) | (((a ^ b ^ res) & 0x10) << 1) | nz8(uint8_t(res)) |
                       (((a ^ b ^ res ^ (res >> 1)) & 0x80) >> 6) | ((res >> 8) & 1));
        return uint8_t(res);
    }
    CPU6809_INLINE uint8_t sub8(uint8_t a, uint8_t b, unsigned cin)   // H unaffected
    {
        const unsigned res = unsigned(a) - b - cin;
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V | CC_C)) | nz8(uint8_t(res)) |
                       (((a ^ b ^ res ^ (res >> 1)) & 0x80) >> 6) | ((res >> 8) & 1));
        return uint8_t(res);
    }
    CPU6809_INLINE uint16_t add16(uint16_t a, uint16_t b)
    {
        const uint32_t res = uint32_t(a) + b;
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V | CC_C)) | nz16(uint16_t(res)) |
                       (((a ^ b ^ res ^ (res >> 1)) & 0x8000) >> 14) | ((res >> 16) & 1));
        return uint16_t(res);
    }
    CPU6809_INLINE uint16_t sub16(uint16_t a, uint16_t b)
    {
        const uint32_t res = uint32_t(a) - b;
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V | CC_C)) | nz16(uint16_t(res)) |
                       (((a ^ b ^ res ^ (res >> 1)) & 0x8000) >> 14) | ((res >> 16) & 1));
        return uint16_t(res);
    }

    CPU6809_INLINE uint8_t neg8(uint8_t v) { return sub8(0, v, 0); }
    CPU6809_INLINE uint8_t com8(uint8_t v)
    {
        v = uint8_t(~v);
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V)) | nz8(v) | CC_C);
        return v;
    }
    CPU6809_INLINE uint8_t xnc8(uint8_t v) { return (r.cc & CC_C) ? com8(v) : neg8(v); }   // undocumented $x2
    CPU6809_INLINE uint8_t lsr8(uint8_t v)
    {
        const uint8_t res = uint8_t(v >> 1);
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_C)) | nz8(res) | (v & 1));
        return res;
    }
    CPU6809_INLINE uint8_t ror8(uint8_t v)
    {
        const uint8_t res = uint8_t((v >> 1) | ((r.cc & CC_C) << 7));
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_C)) | nz8(res) | (v & 1));
        return res;
    }
    CPU6809_INLINE uint8_t asr8(uint8_t v)
    {
        const uint8_t res = uint8_t((v >> 1) | (v & 0x80));
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_C)) | nz8(res) | (v & 1));
        return res;
    }
    CPU6809_INLINE uint8_t asl8(uint8_t v)   // V = b7 ^ b6, C = b7
    {
        const uint8_t res = uint8_t(v << 1);
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V | CC_C)) | nz8(res) | (((v ^ res) & 0x80) >> 6) | (v >> 7));
        return res;
    }
    CPU6809_INLINE uint8_t rol8(uint8_t v)   // V = b7 ^ b6, C = b7
    {
        const uint8_t res = uint8_t((v << 1) | (r.cc & CC_C));
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V | CC_C)) | nz8(res) | (((v ^ (v << 1)) & 0x80) >> 6) | (v >> 7));
        return res;
    }
    CPU6809_INLINE uint8_t dec8(uint8_t v)
    {
        const uint8_t res = uint8_t(v - 1);
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V)) | nz8(res) | (v == 0x80 ? CC_V : 0));
        return res;
    }
    CPU6809_INLINE uint8_t xdec8(uint8_t v)   // undocumented $xB: C = (v != 0)
    {
        r.cc = uint8_t((r.cc & ~CC_C) | (v ? CC_C : 0));
        return dec8(v);
    }
    CPU6809_INLINE uint8_t inc8(uint8_t v)
    {
        const uint8_t res = uint8_t(v + 1);
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V)) | nz8(res) | (v == 0x7F ? CC_V : 0));
        return res;
    }
    CPU6809_INLINE uint8_t clr8()
    {
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V | CC_C)) | CC_Z);
        return 0;
    }
    CPU6809_INLINE uint8_t xclr8()   // undocumented $4E/$5E: C preserved
    {
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V)) | CC_Z);
        return 0;
    }
    CPU6809_INLINE void st8(uint16_t ea, uint8_t v) { wr(ea, ld8(v)); }
    CPU6809_INLINE void st16(uint16_t ea, uint16_t v) { wr16(ea, ld16(v)); }
    // Undocumented store-immediate ($87/$C7, $8F/$CF ...): MAME XST8 / XST16.
    CPU6809_INLINE void xst8(uint8_t v) { (void)fetch(); ld8(v); }
    CPU6809_INLINE void xst16(uint16_t v) { (void)fetch(); wr(r.pc++, uint8_t(v)); ld16(v); }

    // Branch condition for opcode low nibble (even = condition, odd = inverse).
    CPU6809_INLINE bool cond(uint8_t op) const
    {
        const uint8_t cc = r.cc;
        bool t;
        switch ((op >> 1) & 7) {
        case 0: t = true; break;                                              // BRA / BRN
        case 1: t = !(cc & (CC_C | CC_Z)); break;                             // BHI / BLS
        case 2: t = !(cc & CC_C); break;                                      // BCC / BCS
        case 3: t = !(cc & CC_Z); break;                                      // BNE / BEQ
        case 4: t = !(cc & CC_V); break;                                      // BVC / BVS
        case 5: t = !(cc & CC_N); break;                                      // BPL / BMI
        case 6: t = !((cc ^ (cc >> 2)) & CC_V); break;                        // BGE / BLT (N == V)
        default: t = !((cc ^ (cc >> 2)) & CC_V) && !(cc & CC_Z); break;      // BGT / BLE
        }
        return t ^ bool(op & 1);
    }

    // Push entire state on S (PC, U, Y, X, DP, B, A, CC) and jump through
    // `vector`. Used by SWI/SWI2/SWI3 and undocumented XRES/XSWI2/XFIRQ (one
    // shared call site in step()); reusable by Task 4 interrupt entry.
    CPU6809_INLINE void pushEntireAndVector(uint16_t vector, uint8_t ccSetBefore, uint8_t ccSetAfter)
    {
        r.cc |= ccSetBefore;
        push16(r.pc);
        push16(r.u);
        push16(r.y);
        push16(r.x);
        push8(r.dp);
        push8(r.b);
        push8(r.a);
        push8(r.cc);
        r.cc |= ccSetAfter;
        r.pc = rd16(vector);
    }

    // ---- dispatch ---------------------------------------------------------
    // Indexed opcodes get their EA (`iea`) decoded before the switch, so
    // auto-increment/decrement has happened before the case reads registers
    // (MAME order). Direct/extended EAs are computed first in each case.

// Read-modify-write group on memory: NEG..CLR (low nibble selects op).
#define CPU6809_RMW(base, EA)                                                             \
    case base + 0x0: case base + 0x1: { uint16_t ea = EA; wr(ea, neg8(rd(ea))); break; }  \
    case base + 0x2: { uint16_t ea = EA; wr(ea, xnc8(rd(ea))); break; }                   \
    case base + 0x3: { uint16_t ea = EA; wr(ea, com8(rd(ea))); break; }                   \
    case base + 0x4: case base + 0x5: { uint16_t ea = EA; wr(ea, lsr8(rd(ea))); break; }  \
    case base + 0x6: { uint16_t ea = EA; wr(ea, ror8(rd(ea))); break; }                   \
    case base + 0x7: { uint16_t ea = EA; wr(ea, asr8(rd(ea))); break; }                   \
    case base + 0x8: { uint16_t ea = EA; wr(ea, asl8(rd(ea))); break; }                   \
    case base + 0x9: { uint16_t ea = EA; wr(ea, rol8(rd(ea))); break; }                   \
    case base + 0xA: { uint16_t ea = EA; wr(ea, dec8(rd(ea))); break; }                   \
    case base + 0xB: { uint16_t ea = EA; wr(ea, xdec8(rd(ea))); break; }                  \
    case base + 0xC: { uint16_t ea = EA; wr(ea, inc8(rd(ea))); break; }                   \
    case base + 0xD: ld8(rd(EA)); break;                                                  \
    case base + 0xE: r.pc = EA; break;                                                    \
    case base + 0xF: { uint16_t ea = EA; (void)rd(ea); wr(ea, clr8()); break; }

// Inherent A/B group.
#define CPU6809_RMWR(base, R)                              \
    case base + 0x0: case base + 0x1: R = neg8(R); break;  \
    case base + 0x2: R = xnc8(R); break;                   \
    case base + 0x3: R = com8(R); break;                   \
    case base + 0x4: case base + 0x5: R = lsr8(R); break;  \
    case base + 0x6: R = ror8(R); break;                   \
    case base + 0x7: R = asr8(R); break;                   \
    case base + 0x8: R = asl8(R); break;                   \
    case base + 0x9: R = rol8(R); break;                   \
    case base + 0xA: R = dec8(R); break;                   \
    case base + 0xB: R = xdec8(R); break;                  \
    case base + 0xC: R = inc8(R); break;                   \
    case base + 0xD: ld8(R); break;                        \
    case base + 0xE: R = xclr8(); break;                   \
    case base + 0xF: R = clr8(); break;

// 8-bit accumulator ALU columns 0,1,2,4,5,6,8,9,A,B. V is evaluated once per
// case and never modifies R.
#define CPU6809_ALU8(base, R, V)                                   \
    case base + 0x0: R = sub8(R, V, 0); break;                     \
    case base + 0x1: sub8(R, V, 0); break;                         \
    case base + 0x2: R = sub8(R, V, r.cc & CC_C); break;           \
    case base + 0x4: R = ld8(uint8_t(R & V)); break;               \
    case base + 0x5: ld8(uint8_t(R & V)); break;                   \
    case base + 0x6: R = ld8(V); break;                            \
    case base + 0x8: R = ld8(uint8_t(R ^ V)); break;               \
    case base + 0x9: R = add8(R, V, r.cc & CC_C); break;           \
    case base + 0xA: R = ld8(uint8_t(R | V)); break;               \
    case base + 0xB: R = add8(R, V, 0); break;

// Memory-mode columns for the A side ($9x/$Ax/$Bx). $xD (JSR) is Task 4.
#define CPU6809_MEM_A(base, EA)                                                  \
    CPU6809_ALU8(base, r.a, rd(EA))                                              \
    case base + 0x3: { uint16_t ea = EA; r.d = sub16(r.d, rd16(ea)); break; }    \
    case base + 0x7: { uint16_t ea = EA; st8(ea, r.a); break; }                  \
    case base + 0xC: { uint16_t ea = EA; sub16(r.x, rd16(ea)); break; }          \
    case base + 0xE: { uint16_t ea = EA; r.x = ld16(rd16(ea)); break; }          \
    case base + 0xF: { uint16_t ea = EA; st16(ea, r.x); break; }

// Memory-mode columns for the B side ($Dx/$Ex/$Fx).
#define CPU6809_MEM_B(base, EA)                                                  \
    CPU6809_ALU8(base, r.b, rd(EA))                                              \
    case base + 0x3: { uint16_t ea = EA; r.d = add16(r.d, rd16(ea)); break; }    \
    case base + 0x7: { uint16_t ea = EA; st8(ea, r.b); break; }                  \
    case base + 0xC: { uint16_t ea = EA; r.d = ld16(rd16(ea)); break; }          \
    case base + 0xD: { uint16_t ea = EA; st16(ea, r.d); break; }                 \
    case base + 0xE: { uint16_t ea = EA; r.u = ld16(rd16(ea)); break; }          \
    case base + 0xF: { uint16_t ea = EA; st16(ea, r.u); break; }

// Page 2 memory modes: CMPD, CMPY, LDY, STY, XADD16 (flags only), LDS, STS.
#define CPU6809_MEM_P2(hi, lo, EA)                                                        \
    case hi + 0x3: { uint16_t ea = EA; sub16(r.d, rd16(ea)); break; }                     \
    case hi + 0xC: { uint16_t ea = EA; sub16(r.y, rd16(ea)); break; }                     \
    case hi + 0xE: { uint16_t ea = EA; r.y = ld16(rd16(ea)); break; }                     \
    case hi + 0xF: { uint16_t ea = EA; st16(ea, r.y); break; }                            \
    case lo + 0x3: { uint16_t ea = EA; add16(r.d, rd16(ea)); break; }                     \
    case lo + 0xE: { uint16_t ea = EA; r.s = ld16(rd16(ea)); nmiArmed_ = true; break; }   \
    case lo + 0xF: { uint16_t ea = EA; st16(ea, r.s); break; }

// Page 3 memory modes: CMPU, CMPS, XADD16 on U (flags only).
#define CPU6809_MEM_P3(hi, lo, EA)                                       \
    case hi + 0x3: { uint16_t ea = EA; sub16(r.u, rd16(ea)); break; }    \
    case hi + 0xC: { uint16_t ea = EA; sub16(r.s, rd16(ea)); break; }    \
    case lo + 0x3: { uint16_t ea = EA; add16(r.u, rd16(ea)); break; }

    CPU6809_INLINE int step()
    {
        using cpu6809_tables::kIdxFlag;
        int      c = 0;
        uint16_t iea = 0;                       // indexed EA, valid when the table flags kIdxFlag
        uint16_t swiVec = 0;                    // shared SWI-family tail
        uint8_t  swiBefore = 0, swiAfter = 0;
        uint16_t* sp;                           // shared PSH/PUL tail: stack register
        uint8_t  mask;                          // and register mask
        uint8_t  t;
        uint8_t  op = fetch();
    dispatch0:
        t = cpu6809_tables::kCycles0[op];
        c += t & 0x7F;
        if (t & kIdxFlag) iea = eaIdx(c);
        switch (op) {
        CPU6809_RMW(0x00, eaDir())
        CPU6809_RMWR(0x40, r.a)
        CPU6809_RMWR(0x50, r.b)
        CPU6809_RMW(0x60, iea)
        CPU6809_RMW(0x70, eaExt())

        case 0x10:
        case 0x11: {
            const bool page2 = op == 0x10;
            op = fetch();
            while (op == 0x10 || op == 0x11) { c += 1; op = fetch(); }   // MAME: extra prefixes keep the first page
            t = page2 ? cpu6809_tables::kCycles10[op] : cpu6809_tables::kCycles11[op];
            if (!t) { c += 1; goto dispatch0; }                            // MAME: not a page-2/3 op -> run as page 0
            c += t & 0x7F;
            if (t & kIdxFlag) iea = eaIdx(c);
            if (page2) {
                switch (op) {
                case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27:
                case 0x28: case 0x29: case 0x2A: case 0x2B: case 0x2C: case 0x2D: case 0x2E: case 0x2F: {
                    const uint16_t o = fetch16();                                 // LBcc: +1 cycle if taken
                    if (cond(op)) { r.pc = uint16_t(r.pc + o); c += 1; }
                    break;
                }
                case 0x3E: swiVec = 0xFFF4; goto swi;                           // XSWI2 (E not set)
                case 0x3F: swiVec = 0xFFF4; swiBefore = CC_E; goto swi;         // SWI2
                case 0x83: sub16(r.d, fetch16()); break;                        // CMPD #
                case 0x87: xst8(r.a); break;
                case 0x8C: sub16(r.y, fetch16()); break;                        // CMPY #
                case 0x8E: r.y = ld16(fetch16()); break;                        // LDY #
                case 0x8F: xst16(r.y); break;
                case 0xC3: add16(r.d, fetch16()); break;                        // XADD16
                case 0xC7: xst8(r.b); break;
                case 0xCE: r.s = ld16(fetch16()); nmiArmed_ = true; break;      // LDS #
                case 0xCF: xst16(r.s); break;
                CPU6809_MEM_P2(0x90, 0xD0, eaDir())
                CPU6809_MEM_P2(0xA0, 0xE0, iea)
                CPU6809_MEM_P2(0xB0, 0xF0, eaExt())
                default: break;
                }
            } else {
                switch (op) {
                case 0x3E: swiVec = 0xFFF6; goto swi;                           // XFIRQ (undocumented)
                case 0x3F: swiVec = 0xFFF2; swiBefore = CC_E; goto swi;         // SWI3
                case 0x83: sub16(r.u, fetch16()); break;                        // CMPU #
                case 0x87: xst8(r.a); break;
                case 0x8C: sub16(r.s, fetch16()); break;                        // CMPS #
                case 0x8F: xst16(r.x); break;
                case 0xC3: add16(r.u, fetch16()); break;                        // XADD16
                case 0xC7: xst8(r.b); break;
                case 0xCF: xst16(r.u); break;
                CPU6809_MEM_P3(0x90, 0xD0, eaDir())
                CPU6809_MEM_P3(0xA0, 0xE0, iea)
                CPU6809_MEM_P3(0xB0, 0xF0, eaExt())
                default: break;
                }
            }
            break;
        }

        case 0x12: case 0x1B: break;                                            // NOP
        case 0x13: pend_ |= P_SYNC; break;                                      // SYNC: wait in run()
        case 0x17: { const uint16_t o = fetch16(); push16(r.pc); r.pc = uint16_t(r.pc + o); break; }   // LBSR
        case 0x19: daa(); break;
        case 0x1D:                                                              // SEX: N,Z only
            r.a = uint8_t(-(r.b >> 7));
            r.cc = uint8_t((r.cc & ~(CC_N | CC_Z)) | nz16(r.d));
            break;
        case 0x1E: {                                                            // EXG
            const uint8_t pb = fetch();
            const bool dup = pb & 0x80;
            const uint16_t v1 = tfrRead(pb >> 4, dup), v2 = tfrRead(pb, dup);
            tfrWrite(pb, v1);
            tfrWrite(pb >> 4, v2);
            break;
        }
        case 0x1F: { const uint8_t pb = fetch(); tfrWrite(pb, tfrRead(pb >> 4, true)); break; }   // TFR
        case 0x14: case 0x15: case 0xCD: r.pc--; break;                         // FREERUN: spin until reset
        case 0x16: { const uint16_t o = fetch16(); r.pc = uint16_t(r.pc + o); break; }   // LBRA
        case 0x18: {                                                            // X18 (undocumented, MAME)
            const uint8_t t = rd(r.pc);
            r.cc = uint8_t(((r.cc & t) << 1) | ((r.cc & CC_Z) >> 1));
            break;
        }
        case 0x1A: r.cc |= fetch(); break;                                      // ORCC
        case 0x1C: case 0x38: r.cc &= fetch(); break;                           // ANDCC / XANDCC

        case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27:
        case 0x28: case 0x29: case 0x2A: case 0x2B: case 0x2C: case 0x2D: case 0x2E: case 0x2F: {
            const int8_t o = int8_t(fetch());
            if (cond(op)) r.pc = uint16_t(r.pc + o);
            break;
        }

        case 0x30: r.x = iea; r.cc = uint8_t((r.cc & ~CC_Z) | (iea ? 0 : CC_Z)); break;   // LEAX
        case 0x31: r.y = iea; r.cc = uint8_t((r.cc & ~CC_Z) | (iea ? 0 : CC_Z)); break;   // LEAY
        case 0x32: r.s = iea; nmiArmed_ = true; break;                                    // LEAS
        case 0x33: r.u = iea; break;                                                      // LEAU
        case 0x34: sp = &r.s; mask = fetch(); goto push;                        // PSHS
        case 0x35: sp = &r.s; mask = fetch(); goto pull;                        // PULS
        case 0x36: sp = &r.u; mask = fetch(); goto push;                        // PSHU
        case 0x37: sp = &r.u; mask = fetch(); goto pull;                        // PULU
        case 0x39: sp = &r.s; mask = 0x80; c -= 2; goto pull;                   // RTS = PULS PC (5 cycles)
        case 0x3A: r.x = uint16_t(r.x + r.b); break;                            // ABX
        case 0x3B:                                                              // RTI
            r.cc = rd(r.s++);
            sp = &r.s;
            mask = (r.cc & CC_E) ? 0xFE : 0x80;                                // entire adds 9 via per-byte cost
            c -= 2;                                                             // table counts the PC pull
            goto pull;
        case 0x3C:                                                              // CWAI: push entire state, wait
            r.cc &= fetch();
            r.cc |= CC_E;
            push16(r.pc); push16(r.u); push16(r.y); push16(r.x);
            push8(r.dp); push8(r.b); push8(r.a); push8(r.cc);
            pend_ |= P_CWAI;
            break;
        case 0x3D: {                                                            // MUL: Z, C = bit 7 of B
            r.d = uint16_t(r.a * r.b);
            r.cc = uint8_t((r.cc & ~(CC_Z | CC_C)) | (r.d ? 0 : CC_Z) | ((r.b >> 7) & CC_C));
            break;
        }

        case 0x3E: swiVec = 0xFFFE; goto swi;                                   // XRES (undocumented)
        case 0x3F: swiVec = 0xFFFA; swiBefore = CC_E; swiAfter = CC_I | CC_F; goto swi;   // SWI

        // Immediate, A side
        CPU6809_ALU8(0x80, r.a, fetch())
        case 0x83: r.d = sub16(r.d, fetch16()); break;                          // SUBD #
        case 0x87: xst8(r.a); break;
        case 0x8C: sub16(r.x, fetch16()); break;                                // CMPX #
        case 0x8D: { const int8_t o = int8_t(fetch()); push16(r.pc); r.pc = uint16_t(r.pc + o); break; }   // BSR
        case 0x8E: r.x = ld16(fetch16()); break;                                // LDX #
        case 0x8F: xst16(r.x); break;
        CPU6809_MEM_A(0x90, eaDir())
        CPU6809_MEM_A(0xA0, iea)
        CPU6809_MEM_A(0xB0, eaExt())
        case 0x9D: { const uint16_t ea = eaDir(); push16(r.pc); r.pc = ea; break; }   // JSR
        case 0xAD: push16(r.pc); r.pc = iea; break;
        case 0xBD: { const uint16_t ea = eaExt(); push16(r.pc); r.pc = ea; break; }

        // Immediate, B side
        CPU6809_ALU8(0xC0, r.b, fetch())
        case 0xC3: r.d = add16(r.d, fetch16()); break;                          // ADDD #
        case 0xC7: xst8(r.b); break;
        case 0xCC: r.d = ld16(fetch16()); break;                                // LDD #
        case 0xCE: r.u = ld16(fetch16()); break;                                // LDU #
        case 0xCF: xst16(r.u); break;
        CPU6809_MEM_B(0xD0, eaDir())
        CPU6809_MEM_B(0xE0, iea)
        CPU6809_MEM_B(0xF0, eaExt())

        default: break;
        }
        return c;
    swi:
        pushEntireAndVector(swiVec, swiBefore, swiAfter);
        return c;

    // PSH/PUL (MAME m6809.lst PUSH_REGISTERS / PULL_REGISTERS): +1 cycle per
    // byte. Bit 6 is the other stack pointer (U for S, S for U).
    push: {
        uint16_t& S = *sp;
        if (mask & 0x80) { wr(--S, uint8_t(r.pc)); wr(--S, uint8_t(r.pc >> 8)); c += 2; }
        if (mask & 0x40) { const uint16_t o = sp == &r.s ? r.u : r.s; wr(--S, uint8_t(o)); wr(--S, uint8_t(o >> 8)); c += 2; }
        if (mask & 0x20) { wr(--S, uint8_t(r.y)); wr(--S, uint8_t(r.y >> 8)); c += 2; }
        if (mask & 0x10) { wr(--S, uint8_t(r.x)); wr(--S, uint8_t(r.x >> 8)); c += 2; }
        if (mask & 0x08) { wr(--S, r.dp); c += 1; }
        if (mask & 0x04) { wr(--S, r.b); c += 1; }
        if (mask & 0x02) { wr(--S, r.a); c += 1; }
        if (mask & 0x01) { wr(--S, r.cc); c += 1; }
        return c;
    }
    pull: {
        uint16_t& S = *sp;
        if (mask & 0x01) { r.cc = rd(S++); c += 1; }
        if (mask & 0x02) { r.a = rd(S++); c += 1; }
        if (mask & 0x04) { r.b = rd(S++); c += 1; }
        if (mask & 0x08) { r.dp = rd(S++); c += 1; }
        if (mask & 0x10) { r.x = rd16(S); S += 2; c += 2; }
        if (mask & 0x20) { r.y = rd16(S); S += 2; c += 2; }
        if (mask & 0x40) { uint16_t& o = sp == &r.s ? r.u : r.s; const uint16_t v = rd16(S); S += 2; o = v; c += 2; }
        if (mask & 0x80) { r.pc = rd16(S); S += 2; c += 2; }
        return c;
    }
    }

#undef CPU6809_RMW
#undef CPU6809_RMWR
#undef CPU6809_ALU8
#undef CPU6809_MEM_A
#undef CPU6809_MEM_B
#undef CPU6809_MEM_P2
#undef CPU6809_MEM_P3
};

#undef CPU6809_INLINE

} // namespace emu

// Non-template IRAM entry point for a concrete Bus (see note at top). Use at
// namespace scope in the .cpp that owns the CPU, e.g.
//   EMU_CPU6809_RUNNER(runMainCpu, CocoBus)
//   ... int used = runMainCpu(cpu, budget);
#define EMU_CPU6809_RUNNER(name, BusType) \
    EMU_HOT int name(::emu::Cpu6809<BusType>& cpu, int cycles) { return cpu.run(cycles); }
