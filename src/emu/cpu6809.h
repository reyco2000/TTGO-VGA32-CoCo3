// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/cpu6809.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  MC6809 / HD6309 interpreter, after MAME's m6809 and hd6309 cores.
// ============================================================================

// MC6809 / HD6309 interpreter. Instruction semantics, flag rules, indexed post-byte
// decoding and undocumented-opcode behaviour follow MAME
// src/devices/cpu/m6809/{m6809.lst,base6x09.lst,m6809inl.h} (Nathan Woods);
// the HD6309 model follows MAME hd6309.lst / hd6309.cpp (Nathan Woods, Tim
// Lindner and others). Rewritten as a flat switch interpreter templated on Bus:
// no virtual calls, no dummy bus cycles, cycle counts from cpu6809_tables.h.
//
// HD6309 (Task 25): setModel() picks the model, applied at reset(). One
// interpreter serves both. On the 6809 path the cycle tables are read through
// a pointer, cyc_, which also selects the 6309's emulation- or native-mode
// tables; the opcode semantics are those of the 6809-only core. Everything
// only the 6309 does runs in ext6309(), reached through the ext_ pointer:
// - from the opcode slots that are undocumented or undefined on the 6809, and
//   eaIdx()'s undefined or undocumented post-byte slots (a test of mode_);
// - a test of the model in five places in documented 6809 code:
//   - EXG/TFR ($1E/$1F): the 6309's register map differs (8-bit registers read
//     as r:r and A/DP/E take the high byte, codes 6/7/C-F are W/V/0/E/F). A
//     table-driven map in the interpreter cost ~700 bytes of IRAM; the test
//     costs 6 bytes and a load and branch;
//   - where native mode stacks E and F (a test of mode_ == 2 on instructions
//     of 15 cycles or more): SWI/SWI2/SWI3, RTI with E set, CWAI, and interrupt
//     entry (service(), already the slow path).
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
    // HD6309 only: W = E:F, Q = D:W, V, MD (bit 0 native mode, bit 1 FIRQ
    // saves the entire state, bit 6 illegal-instruction trap, bit 7 divide by 0).
    union {
        struct { uint8_t f, e; };
        uint16_t w;
    };
    uint16_t v;
    uint8_t  md;
    uint32_t q() const { return uint32_t(d) << 16 | w; }
    void     setQ(uint32_t val) { d = uint16_t(val >> 16); w = uint16_t(val); }
};

enum class CpuModel : uint8_t { MC6809, HD6309 };

enum : uint8_t { CC_C = 1, CC_V = 2, CC_Z = 4, CC_N = 8, CC_I = 0x10, CC_H = 0x20, CC_F = 0x40, CC_E = 0x80 };

#define CPU6809_INLINE inline __attribute__((always_inline))

template<class Bus>
class Cpu6809 {
public:
    // The 6309 extension routine (see ext6309() and EMU_CPU6309_EXT below).
    using Ext6309Fn = int (*)(Cpu6809&, int kind, int op, int c, uint16_t ea, int left);

    explicit Cpu6809(Bus& bus) : r{}, bus_(bus)
    {
        r.cc = CC_I | CC_F;
        r.v = 0xFFFF;                   // MAME hd6309 device_start (not touched by reset)
        idx_[0] = &r.x; idx_[1] = &r.y; idx_[2] = &r.u; idx_[3] = &r.s;
        uint16_t* const r16[16] = {&r.d, &r.x, &r.y, &r.u, &r.s, &r.pc, &r.w, &r.v,
                                   &r.d, &r.d, &z16_, &z16_, &z16_, &z16_, &r.w, &r.w};
        uint8_t* const r8[16] = {&z8_, &z8_, &z8_, &z8_, &z8_, &z8_, &z8_, &z8_,
                                 &r.a, &r.b, &r.cc, &r.dp, &z8_, &z8_, &r.e, &r.f};
        for (int i = 0; i < 16; ++i) { rr16_[i] = r16[i]; rr8_[i] = r8[i]; }
        auto lo = [](uint16_t& v) { return reinterpret_cast<uint8_t*>(&v); };
        uint8_t* const st[14] = {lo(r.pc), lo(r.pc) + 1, lo(r.u), lo(r.u) + 1, lo(r.y), lo(r.y) + 1,
                                 lo(r.x), lo(r.x) + 1, &r.dp, &r.f, &r.e, &r.b, &r.a, &r.cc};
        for (int i = 0; i < 14; ++i) stk_[i] = st[i];
    }
    Cpu6809(const Cpu6809&) = delete;
    Cpu6809& operator=(const Cpu6809&) = delete;

    // Model for the next reset(); the CPU starts as an MC6809.
    void setModel(CpuModel m) { nextModel_ = m; }
    CpuModel model() const { return model_; }
    // Where the 6309 extension runs. The default works anywhere; on the ESP32
    // the owner passes its EMU_CPU6309_EXT function so that it sits in IRAM.
    void setExt6309(Ext6309Fn fn) { ext_ = fn; }
    // After writing r.md directly (tests, state restore): pick the cycle tables
    // for the model and MD bit 0 again.
    void syncMode() { setMode(); }

    // PC = [FFFE], CC |= I|F, DP = 0, NMI disarmed until S is loaded,
    // pending NMI and CWAI/SYNC waits dropped. IRQ/FIRQ/HALT are input lines
    // and keep their level. The model set by setModel() takes effect; on the
    // 6309 MD = 0 (emulation mode), as MAME hd6309 device_reset.
    void reset()
    {
        model_ = nextModel_;
        if (model_ == CpuModel::HD6309) r.md = 0;
        setMode();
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
            used += step(cycles - used);
        } while (used < cycles);
        return used;
    }

    // One instruction with `budget` cycles left for TFM, without sampling
    // interrupts first (tests replaying traces).
    int stepOnce(int budget) { return step(budget); }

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
#ifdef GIME_TRACE
    uint16_t opPc = 0;              // where the instruction being run starts (video trace)
#endif

    // ---- HD6309 extension ---------------------------------------------------
    enum : int {
        kExtP0, kExtP2, kExtP3,     // a 6309-only opcode on page 0 / 2 / 3
        kExtIll23,                  // not an opcode on page 2/3: trap
        kExtIdx0, kExtIdx23,        // a 6309-only indexed post-byte (page 0 / page 2-3 opcode)
        kExtSwi, kExtRti, kExtInt, kExtCwai,   // stacking E and F
    };
    // Returns the instruction's cycles. kExtIdx*: the EA is left in extEa_,
    // and a negative result ~c means the post-byte trapped. kExtSwi: `ea` is
    // the vector. Common 6309 work is inlined here (IRAM on the ESP32); the
    // rest is in x6309Cold() (flash).
    CPU6809_INLINE int ext6309(int kind, int op, int c, uint16_t ea, int left);
    static int extDefault(Cpu6809& cpu, int kind, int op, int c, uint16_t ea, int left)
    {
        return cpu.ext6309(kind, op, c, ea, left);
    }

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
    const cpu6809_tables::CycleSet* cyc_ = &cpu6809_tables::kSet6809;
    uint8_t   mode_ = 0;            // 0 = MC6809, 1 = HD6309 emulation mode, 2 = HD6309 native mode
    CpuModel  model_ = CpuModel::MC6809, nextModel_ = CpuModel::MC6809;
    Ext6309Fn ext_ = &Cpu6809::extDefault;
    uint16_t  extEa_ = 0;
    // 6309 register maps by TFR/EXG code: 16-bit view (8/9 -> D, A-D -> zero,
    // E/F -> W) and 8-bit view (A-D: A B CC DP, C/D -> zero, E F); stk_ is the
    // entire state in push order (PC U Y X DP F E B A CC, low byte first).
    uint16_t* rr16_[16];
    uint8_t*  rr8_[16];
    uint8_t*  stk_[14];
    uint16_t  z16_ = 0;
    uint8_t   z8_ = 0;

    enum : uint8_t { kMdIllegal = 0x40, kMdDivZero = 0x80 };

    void setMode()
    {
        mode_ = model_ == CpuModel::HD6309 ? uint8_t(1 + (r.md & 1)) : uint8_t(0);
        cyc_ = mode_ == 0 ? &cpu6809_tables::kSet6809
             : mode_ == 1 ? &cpu6809_tables::kSet6309Emu : &cpu6809_tables::kSet6309Nat;
    }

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
            } else if (mode_) {             // 6309: E and F in native mode, FIRQ entire state with MD bit 1
                used += ext_(*this, kExtInt, 0, 0, vec, 0);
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
    // extra cycles to c. Two call sites in step() (page 0, pages 2/3: opcodes
    // flagged with kIdxFlag are decoded before the switch). The post-bytes
    // the 6809 leaves undefined or undocumented ([,R+], [,-R], R+n16 without
    // indirection, and low nibbles 7/A/E) are the 6309's W and E/F/W modes and
    // illegal post-bytes, so only those slots test the model. A 6309 illegal
    // post-byte traps there and turns `op` into $12, which every switch ends.
    CPU6809_INLINE uint16_t eaIdx(int& c, uint8_t& op, bool paged)
    {
        const uint8_t pb = fetch();
        c += cyc_->idx[pb];
        uint16_t& R = *idx_[(pb >> 5) & 3];
        if (!(pb & 0x80)) return uint16_t(R + (int(pb & 0x0F) - int(pb & 0x10)));    // 5-bit signed
        uint16_t ea;
        switch (pb & 0x1F) {
        case 0x10: if (__builtin_expect(mode_ != 0, 0)) goto ext; [[fallthrough]];  // [,R+]
        case 0x00: ea = R; R += 1; break;                                            // ,R+
        case 0x01: case 0x11: ea = R; R += 2; break;                                 // ,R++
        case 0x12: if (__builtin_expect(mode_ != 0, 0)) goto ext; [[fallthrough]];  // [,-R]
        case 0x02: R -= 1; ea = R; break;                                            // ,-R
        case 0x03: case 0x13: R -= 2; ea = R; break;                                 // ,--R
        case 0x04: case 0x14: ea = R; break;                                         // ,R
        case 0x05: case 0x15: ea = uint16_t(R + int8_t(r.b)); break;                 // B,R
        case 0x06: case 0x16: ea = uint16_t(R + int8_t(r.a)); break;                 // A,R
        case 0x08: case 0x18: { const int8_t o = int8_t(fetch()); ea = uint16_t(R + o); break; }     // n8,R
        case 0x09: case 0x19: { const uint16_t o = fetch16(); ea = uint16_t(R + o); break; }         // n16,R
        case 0x0B: case 0x1B: ea = uint16_t(R + r.d); break;                         // D,R
        case 0x0C: case 0x1C: { const int8_t o = int8_t(fetch()); ea = uint16_t(r.pc + o); break; }  // n8,PCR
        case 0x0D: case 0x1D: { const uint16_t o = fetch16(); ea = uint16_t(r.pc + o); break; }      // n16,PCR
        case 0x0F: if (__builtin_expect(mode_ != 0, 0)) goto ext; [[fallthrough]];  // n16 (undocumented)
        case 0x1F: ea = fetch16(); break;                                            // [n16]
        default:                                                                     // undefined (MAME: 0)
            if (__builtin_expect(mode_ != 0, 0)) goto ext;
            ea = 0;
            break;
        }
        if (pb & 0x10) ea = rd16(ea);                                                // indirect
        return ea;
    ext: {
        const int rc = ext_(*this, paged ? kExtIdx23 : kExtIdx0, pb, c, 0, 0);
        if (rc < 0) { c = ~rc; op = 0x12; return 0; }
        c = rc;
        return extEa_;
    }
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

    // ---- HD6309 helpers (only reached through ext6309) ---------------------
    // MAME hd6309.lst / hd6309.cpp / base6x09.lst, ported per routine. Register
    // selection goes through rr16_/rr8_/stk_ and memory through as few rd/wr
    // sites as possible: every site inlines the owner's bus decode.

    // Entire state as the 6309 stacks it: E and F between DP and B in native
    // mode (MAME PUSH_REGISTERS / PULL_REGISTERS, entire_state_registers() = $3FF).
    CPU6809_INLINE void pushEntire6309()
    {
        for (int i = 0; i < 14; ++i) {
            if ((i == 9 || i == 10) && mode_ != 2) continue;
            wr(--r.s, *stk_[i]);
        }
    }
    CPU6809_INLINE void pullEntireAfterCc6309()
    {
        for (int i = 12; i >= 0; --i) {
            if ((i == 9 || i == 10) && mode_ != 2) continue;
            *stk_[i] = rd(r.s++);
        }
    }

    // MAME ILLEGAL / DIVIDE_BY_ZERO -> SOFTWARE_INTERRUPT: MD flag, entire
    // state, vector $FFF0, I and F untouched. `c` = cycles spent before it.
    CPU6809_INLINE int trap6309(int c, uint8_t mdFlag)
    {
        r.md |= mdFlag;
        r.cc |= CC_E;
        pushEntire6309();
        r.pc = rd16(0xFFF0);
        return c + (mode_ == 2 ? 20 : 18);
    }

    CPU6809_INLINE bool interruptPending() const    // MAME get_pending_interrupt() != 0
    {
        return (pend_ & P_NMI) || ((pend_ & P_FIRQ) && !(r.cc & CC_F)) || ((pend_ & P_IRQ) && !(r.cc & CC_I));
    }

    // 6309 indexed post-byte (MAME hd6309.lst INDEXED), post-byte already
    // fetched, cycles not included. False for an illegal post-byte.
    CPU6809_INLINE bool idx6309(uint8_t pb, uint16_t& ea)
    {
        uint16_t& R = *idx_[(pb >> 5) & 3];
        if (!(pb & 0x80)) { ea = uint16_t(R + (int(pb & 0x0F) - int(pb & 0x10))); return true; }
        const uint8_t lo = pb & 0x1F;
        if (lo == 0x0F || lo == 0x10) {                     // W modes; $9x/$Bx/$Dx/$Fx 0 are indirect
            switch ((pb >> 5) & 3) {
            case 0: ea = r.w; break;                                                  // ,W
            case 1: { const uint16_t o = fetch16(); ea = uint16_t(r.w + o); break; }  // n16,W
            case 2: ea = r.w; r.w += 2; break;                                        // ,W++
            default: r.w -= 2; ea = r.w; break;                                       // ,--W
            }
        } else {
            switch (lo & 0x0F) {
            case 0x0: ea = R; R += 1; break;
            case 0x1: ea = R; R += 2; break;
            case 0x2: if (pb & 0x10) return false; R -= 1; ea = R; break;            // [,-R] illegal
            case 0x3: R -= 2; ea = R; break;
            case 0x4: ea = R; break;
            case 0x5: ea = uint16_t(R + int8_t(r.b)); break;
            case 0x6: ea = uint16_t(R + int8_t(r.a)); break;
            case 0x7: ea = uint16_t(R + int8_t(r.e)); break;                         // E,R
            case 0x8: { const int8_t o = int8_t(fetch()); ea = uint16_t(R + o); break; }
            case 0x9: { const uint16_t o = fetch16(); ea = uint16_t(R + o); break; }
            case 0xA: ea = uint16_t(R + int8_t(r.f)); break;                         // F,R
            case 0xB: ea = uint16_t(R + r.d); break;
            case 0xC: { const int8_t o = int8_t(fetch()); ea = uint16_t(r.pc + o); break; }
            case 0xD: { const uint16_t o = fetch16(); ea = uint16_t(r.pc + o); break; }
            case 0xE: ea = uint16_t(R + r.w); break;                                 // W,R
            default: ea = fetch16(); break;                                          // [n16] (lo == $1F)
            }
        }
        if (pb & 0x10) ea = rd16(ea);
        return true;
    }

    CPU6809_INLINE uint16_t adc16(uint16_t a, uint16_t b)
    {
        const uint32_t res = uint32_t(a) + b + (r.cc & CC_C);
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V | CC_C)) | nz16(uint16_t(res)) |
                       (((a ^ b ^ res ^ (res >> 1)) & 0x8000) >> 14) | ((res >> 16) & 1));
        return uint16_t(res);
    }
    CPU6809_INLINE uint16_t sbc16(uint16_t a, uint16_t b)
    {
        const uint32_t res = uint32_t(a) - b - (r.cc & CC_C);
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V | CC_C)) | nz16(uint16_t(res)) |
                       (((a ^ b ^ res ^ (res >> 1)) & 0x8000) >> 14) | ((res >> 16) & 1));
        return uint16_t(res);
    }
    CPU6809_INLINE void flagsQ()    // MAME set_flags<uint32_t>(CC_NZV, Q)
    {
        const uint32_t q = r.q();
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V)) | ((q >> 28) & CC_N) | (q ? 0 : CC_Z));
    }

    // D/W inherent group (MAME base6x09.lst NEG16..CLR16), low nibble of the opcode.
    CPU6809_INLINE uint16_t op16(int n, uint16_t v)
    {
        uint16_t res;
        switch (n) {
        case 0x0: return sub16(0, v);                                                // NEG
        case 0x3:                                                                    // COM
            res = uint16_t(~v);
            r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V)) | nz16(res) | CC_C);
            return res;
        case 0x4:                                                                    // LSR
            res = uint16_t(v >> 1);
            r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_C)) | nz16(res) | (v & 1));
            return res;
        case 0x6:                                                                    // ROR
            res = uint16_t((v >> 1) | ((r.cc & CC_C) << 15));
            r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_C)) | nz16(res) | (v & 1));
            return res;
        case 0x7:                                                                    // ASR
            res = uint16_t((v >> 1) | (v & 0x8000));
            r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_C)) | nz16(res) | (v & 1));
            return res;
        case 0x8:                                                                    // ASL: V = b15 ^ b14
            res = uint16_t(v << 1);
            r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V | CC_C)) | nz16(res) | (((v ^ res) & 0x8000) >> 14) | (v >> 15));
            return res;
        case 0x9:                                                                    // ROL: MAME clears V
            res = uint16_t((v << 1) | (r.cc & CC_C));
            r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V | CC_C)) | nz16(res) | (v >> 15));
            return res;
        case 0xA: return sub16(v, 1);                                                // DEC (MAME: C too)
        case 0xC: return add16(v, 1);                                                // INC (MAME: C too)
        case 0xD: return ld16(v);                                                    // TST
        default:                                                                     // CLR
            r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V | CC_C)) | CC_Z);
            return 0;
        }
    }

    // OIM/AIM/EIM/TIM (MAME hd6309.lst): N,Z, V cleared, TIM does not write.
    CPU6809_INLINE int imOp(int op, uint8_t im, uint16_t ea, int c)
    {
        const uint8_t v = rd(ea);
        uint8_t res;
        switch (op & 0x0F) {
        case 0x1: res = uint8_t(v | im); break;
        case 0x5: res = uint8_t(v ^ im); break;
        default: res = uint8_t(v & im); break;
        }
        r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V)) | nz8(res));
        if ((op & 0x0F) != 0x0B) wr(ea, res);
        return c;
    }

    // ADDR..CMPR (MAME register_register_op and the 8/16-bit ALU routines).
    // Sizes differ -> both promoted to 16 bits (A/B -> D, E/F -> W, CC/DP/0
    // -> 0). 8-bit sources CC, DP and 0, which MAME cannot run
    // (read_operand() has no case), read CC, DP and 0 here, as in its
    // register maps. ADDR/ADCR don't touch H (MAME add8_sets_h()).
    // A "0" destination is MAME's m_temp, which the routines load with the
    // operand before using it: so it reads as the source, except for the
    // 8-bit AND/OR/EOR, which don't, where it reads 0. The result is dropped.
    // A write to S here does not arm NMI (MAME).
    CPU6809_INLINE int regReg(int op, int c)
    {
        const uint8_t pb = fetch();
        const bool promote = bool(pb & 0x80) != bool(pb & 0x08);
        const int dn = pb & 0x0F, fn = op & 7;
        if (dn < 8 || promote) {
            z16_ = 0;
            uint16_t* const d = rr16_[dn];
            const uint16_t s = *rr16_[pb >> 4];
            const uint16_t a = d == &z16_ ? s : *d;
            uint16_t res;
            switch (fn) {
            case 0: res = add16(a, s); break;
            case 1: res = adc16(a, s); break;
            case 2: case 7: res = sub16(a, s); break;
            case 3: res = sbc16(a, s); break;
            case 4: res = ld16(uint16_t(a & s)); break;
            case 5: res = ld16(uint16_t(a | s)); break;
            default: res = ld16(uint16_t(a ^ s)); break;
            }
            if (fn != 7) *d = res;
            if (mode_ == 1 && (fn < 4 || fn == 7)) c += 1;   // emulation mode: ADD16..SBC16, CMP16 dummy cycle
            return c;
        }
        z8_ = 0;
        uint8_t* const d = rr8_[dn];
        const uint8_t s = *rr8_[pb >> 4];
        const uint8_t a = d == &z8_ && (fn < 4 || fn == 7) ? s : *d, h = r.cc & CC_H;
        uint8_t res;
        switch (fn) {
        case 0: res = add8(a, s, 0); r.cc = uint8_t((r.cc & ~CC_H) | h); break;
        case 1: res = add8(a, s, r.cc & CC_C); r.cc = uint8_t((r.cc & ~CC_H) | h); break;
        case 2: case 7: res = sub8(a, s, 0); break;
        case 3: res = sub8(a, s, r.cc & CC_C); break;
        case 4: res = ld8(uint8_t(a & s)); break;
        case 5: res = ld8(uint8_t(a | s)); break;
        default: res = ld8(uint8_t(a ^ s)); break;
        }
        if (fn != 7) *d = res;
        return c;
    }

    // EXG/TFR with the 6309 register map (MAME hd6309.cpp read/write_exgtfr_register):
    // 8-bit registers read as r:r; A, DP and E take the high byte, B, CC and F
    // the low one; codes C/D read 0. A write to S does not arm NMI (MAME).
    CPU6809_INLINE uint16_t tfrGet6309(int n)
    {
        if (n < 8) return *rr16_[n];
        z8_ = 0;
        const uint8_t v = *rr8_[n];
        return uint16_t(v << 8 | v);
    }
    CPU6809_INLINE void tfrPut6309(int n, uint16_t v)
    {
        if (n < 8) *rr16_[n] = v;
        else *rr8_[n] = uint8_t(((0x4900 >> n) & 1) ? v >> 8 : v);   // codes 8, B, E: high byte
    }

    // Page 0: OIM/AIM/EIM/TIM direct and extended, SEXW, LDQ #, EXG/TFR. The
    // indexed OIM group and the illegal slots are in x6309Cold().
    CPU6809_INLINE int x6309Page0(int op, int c, int left)
    {
        switch (op) {
        case 0x01: case 0x02: case 0x05: case 0x0B:
        case 0x71: case 0x72: case 0x75: case 0x7B: {
            const uint8_t im = fetch();
            return imOp(op, im, op < 0x70 ? eaDir() : eaExt(), c);
        }
        case 0x14:                                                                   // SEXW: N, Z on Q
            r.d = (r.w & 0x8000) ? 0xFFFF : 0x0000;
            r.cc = uint8_t((r.cc & ~(CC_N | CC_Z)) | ((r.d >> 12) & CC_N) | ((r.d | r.w) ? 0 : CC_Z));
            return c;
        case 0xCD: {                                                                 // LDQ #
            const uint32_t hi = fetch16();       // its own statement: in one expression the order is unspecified
            r.setQ(hi << 16 | fetch16());
            flagsQ();
            return c;
        }
        case 0x1E: case 0x1F: {                                                      // EXG / TFR
            const uint8_t pb = fetch();
            const int r1 = pb >> 4, r2 = pb & 0x0F;
            const uint16_t v1 = tfrGet6309(r1);
            if (op == 0x1E) tfrPut6309(r1, tfrGet6309(r2));
            tfrPut6309(r2, v1);
            return c;
        }
        default: return x6309Cold(kExtP0, op, c, 0, left);
        }
    }

    // Page 2: everything the 6809 does not share.
    CPU6809_INLINE int x6309Page2(int op, int c, uint16_t iea)
    {
        if (op < 0x38) return regReg(op, c);                                        // $30-$37
        if (op < 0x3C) {                                                             // PSHSW PULSW PSHUW PULUW
            uint16_t& S = (op & 2) ? r.u : r.s;
            for (int i = 0; i < 2; ++i) {
                if (op & 1) *rr8_[14 + i] = rd(S++);                                 // E then F
                else wr(--S, *rr8_[15 - i]);                                         // F then E
            }
            return c;
        }
        if (op < 0x60) {                                                             // D ($4x) and W ($5x) inherent
            uint16_t& R = (op & 0x10) ? r.w : r.d;
            const uint16_t v = op16(op & 0x0F, R);
            if ((op & 0x0F) != 0x0D) R = v;
            return c;
        }
        uint16_t ea = 0;
        switch (op & 0x30) {
        case 0x00: ea = r.pc; r.pc += 2; break;                                      // immediate: read in place
        case 0x10: ea = eaDir(); break;
        case 0x20: ea = iea; break;
        default: ea = eaExt(); break;
        }
        const int col = op & 0x0F;
        if (op >= 0xC0) {                                                            // LDQ / STQ: A B E F
            static constexpr uint8_t kQ[4] = {8, 9, 14, 15};
            for (int i = 0; i < 4; ++i) {
                if (col == 0xC) *rr8_[kQ[i]] = rd(uint16_t(ea + i));
                else wr(uint16_t(ea + i), *rr8_[kQ[i]]);
            }
            flagsQ();
            return c;
        }
        if (col == 0x7) { st16(ea, r.w); return c; }                                 // STW
        const uint16_t v = rd16(ea);
        switch (col) {
        case 0x0: r.w = sub16(r.w, v); break;                                        // SUBW
        case 0x1: sub16(r.w, v); break;                                              // CMPW
        case 0x2: r.d = sbc16(r.d, v); break;                                        // SBCD
        case 0x4: r.d = ld16(uint16_t(r.d & v)); break;                              // ANDD
        case 0x5: ld16(uint16_t(r.d & v)); break;                                    // BITD
        case 0x6: r.w = ld16(v); break;                                              // LDW
        case 0x8: r.d = ld16(uint16_t(r.d ^ v)); break;                              // EORD
        case 0x9: r.d = adc16(r.d, v); break;                                        // ADCD
        case 0xA: r.d = ld16(uint16_t(r.d | v)); break;                              // ORD
        default: r.w = add16(r.w, v); break;                                         // ADDW
        }
        return c;
    }

    // Page 3: E/F ops; the rest is in x6309Cold().
    CPU6809_INLINE int x6309Page3(int op, int c, uint16_t iea, int left)
    {
        const int col = op & 0x0F;
        if (op < 0x40 || (op >= 0x80 && col >= 0xD)) return x6309Cold(kExtP3, op, c, iea, left);
        uint8_t& R = (op < 0x60 ? op & 0x10 : op & 0x40) ? r.f : r.e;                // $5x and $Cx-$Fx: F
        if (op < 0x60) {                                                             // E ($4x) and F ($5x) inherent
            switch (col) {
            case 0x3: R = com8(R); break;
            case 0xA: R = dec8(R); break;
            case 0xC: R = inc8(R); break;
            case 0xD: ld8(R); break;
            default: R = clr8(); break;
            }
            return c;
        }
        uint16_t ea = 0;
        switch (op & 0x30) {
        case 0x00: ea = r.pc++; break;                                               // immediate: read in place
        case 0x10: ea = eaDir(); break;
        case 0x20: ea = iea; break;
        default: ea = eaExt(); break;
        }
        if (col == 0x7) { st8(ea, R); return c; }                                    // STE / STF
        const uint8_t v = rd(ea);
        switch (col) {
        case 0x0: R = sub8(R, v, 0); break;                                          // SUBE / SUBF
        case 0x1: sub8(R, v, 0); break;                                              // CMPE / CMPF
        case 0x6: R = ld8(v); break;                                                 // LDE / LDF
        default: R = add8(R, v, 0); break;                                           // ADDE / ADDF
        }
        return c;
    }

    // MAME hd6309.cpp divd(): D / 8-bit operand, cycle adjustments from XRoar.
    CPU6809_INLINE int divd(uint8_t operand, int c)
    {
        int target = mode_ == 2 ? 24 : 25;
        if (operand == 0) {
            if (mode_ != 2) target -= 2;
            return trap6309(c + target, kMdDivZero);
        }
        uint16_t tmp1 = r.d;
        uint8_t tmp2 = operand;
        bool nsign = false, vsign = false;
        if ((tmp1 >> 15) & 1) { tmp1 = uint16_t(~tmp1 + 1); r.d = tmp1; nsign = true; target += 1; }
        if ((tmp2 >> 7) & 1) { tmp2 = uint8_t(~tmp2 + 1); vsign = true; target += 1; }
        uint16_t quotient = uint16_t(tmp1 / tmp2);
        uint8_t remainder = uint8_t(tmp1 % tmp2);
        r.cc &= uint8_t(~(CC_N | CC_Z | CC_V | CC_C));
        if ((quotient >> 8) != 0) {                                                  // range overflow
            r.cc |= CC_V;
            if (nsign) r.cc |= CC_N;
            return c + target - 13;
        }
        if (nsign) remainder = uint8_t(~remainder + 1);
        if (nsign != vsign) {
            const uint16_t nq = uint16_t(~quotient + 1);
            if ((nq & 0x80) && !(quotient & 0x80)) quotient = nq;
        }
        r.a = remainder;
        r.b = uint8_t(quotient);
        if (r.b & 1) r.cc |= CC_C;
        if ((((quotient >> 15) ^ (r.b >> 7)) & 1) == 0) {
            if (r.b == 0) r.cc |= CC_Z;
            if (r.b & 0x80) r.cc |= CC_N;
        } else {                                                                     // 2's complement overflow
            r.cc |= CC_N | CC_V;
            target -= 1;
        }
        return c + target;
    }

    // MAME hd6309.cpp divq(): Q / 16-bit operand.
    CPU6809_INLINE int divq(uint16_t operand, int c)
    {
        int target = mode_ == 2 ? 24 : 25;
        if (operand == 0) {
            if (mode_ != 2) target -= 2;
            return trap6309(c + target, kMdDivZero);
        }
        uint32_t tmp1 = r.q();
        uint16_t tmp2 = operand;
        bool nsign = false, vsign = false;
        if ((tmp1 >> 31) & 1) { tmp1 = ~tmp1 + 1; r.setQ(tmp1); nsign = true; target += 1; }
        if ((tmp2 >> 15) & 1) { tmp2 = uint16_t(~tmp2 + 1); vsign = true; target += 1; }
        uint32_t quotient = tmp1 / tmp2;
        uint16_t remainder = uint16_t(tmp1 % tmp2);
        r.cc &= uint8_t(~(CC_N | CC_Z | CC_V | CC_C));
        if ((quotient >> 16) != 0) {
            r.cc |= CC_V;
            if (nsign) r.cc |= CC_N;
            return c + target - 13;
        }
        if (nsign) remainder = uint16_t(~remainder + 1);
        if (nsign != vsign) {
            const uint32_t nq = ~quotient + 1;
            if ((nq & 0x8000) && !(quotient & 0x8000)) quotient = nq;
        }
        r.d = remainder;
        r.w = uint16_t(quotient);
        if (r.w & 1) r.cc |= CC_C;
        if ((((quotient >> 31) ^ (r.w >> 15)) & 1) == 0) {
            if (r.w == 0) r.cc |= CC_Z;
            if (r.w & 0x8000) r.cc |= CC_N;
        } else {
            r.cc |= CC_N | CC_V;
            target -= 1;
        }
        return c + target;
    }

    // TFM (MAME hd6309.lst TFM, tfr_read/tfr_write): 3 cycles a byte, 3 at the
    // end. Before each byte it stops, with PC back on the opcode so that it
    // resumes, for a pending interrupt (as MAME) or, once a byte has moved,
    // when the run budget is spent (MAME's pre-0.149 core). Registers D X Y U S
    // only; any other code traps, but only once a byte is due (W != 0).
    CPU6809_INLINE int tfm(int op, int c, int left)
    {
        const uint8_t pb = fetch();
        const int mode = op & 3;            // 0 R+,R+  1 R-,R-  2 R+,R  3 R,R+
        const int sn = pb >> 4, dn = pb & 0x0F;
        bool moved = false;
        while (r.w != 0) {
            if (interruptPending() || (moved && c >= left)) { r.pc = uint16_t(r.pc - 3); return c; }
            if (sn > 4) return trap6309(c, kMdIllegal);
            uint16_t& s = *rr16_[sn];
            const uint8_t v = rd(s);
            if (mode == 0 || mode == 2) ++s;
            else if (mode == 1) --s;
            c += 1;
            if (dn > 4) return trap6309(c, kMdIllegal);
            uint16_t& d = *rr16_[dn];
            wr(d, v);
            if (mode == 0 || mode == 3) ++d;
            else if (mode == 1) --d;
            c += 2;
            --r.w;
            moved = true;
        }
        return c + 3;
    }

    // Bit ops on a direct-page byte (MAME BAND..STBT, bittest_*). Register
    // code 3 is MAME's scratch byte: a discarded copy for BAND..LDBT, and for
    // STBT a stale value, taken as 0 here.
    CPU6809_INLINE int bitOp(int op, int c)
    {
        const uint8_t pb = fetch();
        const uint16_t ea = eaDir();
        const uint8_t mem = rd(ea);
        const int dbit = pb & 7, sbit = (pb >> 3) & 7;
        uint8_t tmp = op == 0x37 ? 0 : mem;
        uint8_t& reg = (pb & 0xC0) == 0x00 ? r.cc : (pb & 0xC0) == 0x40 ? r.a : (pb & 0xC0) == 0x80 ? r.b : tmp;
        if (op == 0x37) {                                                            // STBT
            wr(ea, ((reg >> sbit) & 1) ? uint8_t(mem | (1 << dbit)) : uint8_t(mem & ~(1 << dbit)));
            return c;
        }
        const bool s = (mem >> sbit) & 1, d = (reg >> dbit) & 1;
        bool res;
        switch (op) {
        case 0x30: res = d && s; break;                                              // BAND
        case 0x31: res = d && !s; break;                                             // BIAND
        case 0x32: res = d || s; break;                                              // BOR
        case 0x33: res = d || !s; break;                                             // BIOR
        case 0x34: res = d != s; break;                                              // BEOR
        case 0x35: res = d != !s; break;                                             // BIEOR
        default: res = s; break;                                                     // LDBT
        }
        reg = res ? uint8_t(reg | (1 << dbit)) : uint8_t(reg & ~(1 << dbit));
        return c;
    }

    // The rarer 6309 work, kept out of the IRAM routine (a template member
    // lands in flash on the ESP32): illegal opcodes and post-bytes, indexed
    // OIM..TIM, the W indexed modes, interrupt entry, CWAI, bit ops, TFM,
    // BITMD/LDMD, DIVD/DIVQ/MULD.
    __attribute__((noinline)) int x6309Cold(int kind, int op, int c, uint16_t iea, int left)
    {
        switch (kind) {
        case kExtP0:
            if ((op & 0xF0) == 0x60 && (op == 0x61 || op == 0x62 || op == 0x65 || op == 0x6B)) {
                const uint8_t im = fetch(), pb = fetch();
                uint16_t ea;
                if (!idx6309(pb, ea)) return trap6309(3, kMdIllegal);
                return imOp(op, im, ea, c + cyc_->idx[pb]);
            }
            return trap6309(1, kMdIllegal);
        case kExtIll23: return trap6309(2, kMdIllegal);
        case kExtIdx0:
        case kExtIdx23: {
            uint16_t e;
            if (!idx6309(uint8_t(op), e)) return ~trap6309(kind == kExtIdx0 ? 2 : 3, kMdIllegal);
            extEa_ = e;
            return c;
        }
        case kExtInt: {             // FIRQ stacks the entire state with MD bit 1
            int cyc;
            if (iea == 0xFFF6 && !(r.md & 0x02)) {
                r.cc &= uint8_t(~CC_E);
                push16(r.pc);
                push8(r.cc);
                cyc = kFirqCycles;
            } else {
                r.cc |= CC_E;
                pushEntire6309();
                cyc = mode_ == 2 ? kIrqCycles + 2 : kIrqCycles;
            }
            r.cc |= uint8_t(iea == 0xFFF8 ? CC_I : CC_I | CC_F);
            r.pc = rd16(iea);
            return cyc;
        }
        case kExtCwai:              // native mode
            r.cc &= fetch();
            r.cc |= CC_E;
            pushEntire6309();
            pend_ |= P_CWAI;
            return c;
        default: break;             // kExtP3
        }
        if (op < 0x38) return bitOp(op, c);
        if (op < 0x3C) return tfm(op, c, left);
        if (op == 0x3C) {                                                            // BITMD: N, Z, V cleared
            const uint8_t im = fetch();
            r.cc = uint8_t((r.cc & ~(CC_N | CC_Z | CC_V)) | nz8(uint8_t(r.md & im)));
            return c;
        }
        if (op == 0x3D) {                                                            // LDMD: all 8 bits, N Z V (MAME)
            r.md = ld8(fetch());
            setMode();
            return c;
        }
        uint16_t ea = 0;
        switch (op & 0x30) {
        case 0x00: ea = r.pc; r.pc += (op & 0x0F) == 0xD ? 1 : 2; break;            // immediate: read in place
        case 0x10: ea = eaDir(); break;
        case 0x20: ea = iea; break;
        default: ea = eaExt(); break;
        }
        switch (op & 0x0F) {
        case 0xD: return divd(rd(ea), c);
        case 0xE: return divq(rd16(ea), c);
        default: {                                                                   // MULD
            const uint16_t v = rd16(ea);
            r.setQ(uint32_t(int32_t(int16_t(r.d)) * int32_t(int16_t(v))));
            flagsQ();
            r.cc &= uint8_t(~(CC_V | CC_C));
            return c;
        }
        }
    }

    // ---- dispatch ---------------------------------------------------------
    // Indexed opcodes get their EA (`iea`) decoded before the switch, so
    // auto-increment/decrement has happened before the case reads registers
    // (MAME order). Direct/extended EAs are computed first in each case.

// A 6809 undocumented slot that is a different opcode (or illegal) on the 6309.
#define CPU6309_EXT0 if (__builtin_expect(mode_ != 0, 0)) goto ext0;

// Read-modify-write group on memory: NEG..CLR (low nibble selects op).
// $x1/$x2/$x5/$xB are OIM/AIM/EIM/TIM on the 6309.
#define CPU6809_RMW(base, EA)                                                             \
    case base + 0x1: CPU6309_EXT0 [[fallthrough]];                                        \
    case base + 0x0: { uint16_t ea = EA; wr(ea, neg8(rd(ea))); break; }                   \
    case base + 0x2: { CPU6309_EXT0 uint16_t ea = EA; wr(ea, xnc8(rd(ea))); break; }      \
    case base + 0x3: { uint16_t ea = EA; wr(ea, com8(rd(ea))); break; }                   \
    case base + 0x5: CPU6309_EXT0 [[fallthrough]];                                        \
    case base + 0x4: { uint16_t ea = EA; wr(ea, lsr8(rd(ea))); break; }                   \
    case base + 0x6: { uint16_t ea = EA; wr(ea, ror8(rd(ea))); break; }                   \
    case base + 0x7: { uint16_t ea = EA; wr(ea, asr8(rd(ea))); break; }                   \
    case base + 0x8: { uint16_t ea = EA; wr(ea, asl8(rd(ea))); break; }                   \
    case base + 0x9: { uint16_t ea = EA; wr(ea, rol8(rd(ea))); break; }                   \
    case base + 0xA: { uint16_t ea = EA; wr(ea, dec8(rd(ea))); break; }                   \
    case base + 0xB: { CPU6309_EXT0 uint16_t ea = EA; wr(ea, xdec8(rd(ea))); break; }     \
    case base + 0xC: { uint16_t ea = EA; wr(ea, inc8(rd(ea))); break; }                   \
    case base + 0xD: ld8(rd(EA)); break;                                                  \
    case base + 0xE: r.pc = EA; break;                                                    \
    case base + 0xF: { uint16_t ea = EA; (void)rd(ea); wr(ea, clr8()); break; }

// Inherent A/B group. The undocumented slots are illegal on the 6309.
#define CPU6809_RMWR(base, R)                              \
    case base + 0x1: CPU6309_EXT0 [[fallthrough]];         \
    case base + 0x0: R = neg8(R); break;                   \
    case base + 0x2: CPU6309_EXT0 R = xnc8(R); break;      \
    case base + 0x3: R = com8(R); break;                   \
    case base + 0x5: CPU6309_EXT0 [[fallthrough]];         \
    case base + 0x4: R = lsr8(R); break;                   \
    case base + 0x6: R = ror8(R); break;                   \
    case base + 0x7: R = asr8(R); break;                   \
    case base + 0x8: R = asl8(R); break;                   \
    case base + 0x9: R = rol8(R); break;                   \
    case base + 0xA: R = dec8(R); break;                   \
    case base + 0xB: CPU6309_EXT0 R = xdec8(R); break;     \
    case base + 0xC: R = inc8(R); break;                   \
    case base + 0xD: ld8(R); break;                        \
    case base + 0xE: CPU6309_EXT0 R = xclr8(); break;      \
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

#define CPU6309_EXT3 if (__builtin_expect(mode_ != 0, 0)) goto ext3;

// Page 3 memory modes: CMPU, CMPS, XADD16 on U (flags only).
#define CPU6809_MEM_P3(hi, lo, EA)                                       \
    case hi + 0x3: { uint16_t ea = EA; sub16(r.u, rd16(ea)); break; }    \
    case hi + 0xC: { uint16_t ea = EA; sub16(r.s, rd16(ea)); break; }    \
    case lo + 0x3: { uint16_t ea = EA; add16(r.u, rd16(ea)); break; }

    // `left`: cycles left in this run(), for TFM only.
    CPU6809_INLINE int step(int left)
    {
        using cpu6809_tables::kIdxFlag;
        int      c = 0;
        uint16_t iea = 0;                       // indexed EA, valid when the table flags kIdxFlag
        uint16_t swiVec = 0;                    // shared SWI-family tail
        uint8_t  swiBefore = 0, swiAfter = 0;
        uint16_t* sp;                           // shared PSH/PUL tail: stack register
        uint8_t  mask;                          // and register mask
        uint8_t  t;
        int      xk;                            // 6309 extension: kind of call
#ifdef GIME_TRACE
        opPc = r.pc;
#endif
        uint8_t  op = fetch();
    dispatch0:
        t = cyc_->p0[op];
        c += t & 0x7F;
        if (t & kIdxFlag) iea = eaIdx(c, op, false);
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
            t = page2 ? cyc_->p2[op] : cyc_->p3[op];
            if (!t) {                                                      // not an opcode of this page ($10/$11 included)
                if (__builtin_expect(mode_ != 0, 0)) { xk = kExtIll23; goto ext; }   // 6309: trap
                while (op == 0x10 || op == 0x11) { c += 1; op = fetch(); }   // MAME: extra prefixes keep the first page
                t = page2 ? cyc_->p2[op] : cyc_->p3[op];
                if (!t) { c += 1; goto dispatch0; }                        // MAME: not a page-2/3 op -> run as page 0
            }
            c += t & 0x7F;
            if (t & kIdxFlag) iea = eaIdx(c, op, true);
            if (page2) {
                switch (op) {
                case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27:
                case 0x28: case 0x29: case 0x2A: case 0x2B: case 0x2C: case 0x2D: case 0x2E: case 0x2F: {
                    const uint16_t o = fetch16();                                 // LBcc: +1 cycle if taken
                    if (cond(op)) { r.pc = uint16_t(r.pc + o); c += cyc_->lbccTaken; }   // (6309 native: +0)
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
                case 0x12: break;                                               // 6309 post-byte trapped in eaIdx
                default: goto ext2;                                             // 6309 only (never on the 6809)
                }
            } else {
                switch (op) {
                case 0x3E: swiVec = 0xFFF6; goto swi;                           // XFIRQ (undocumented)
                case 0x3F: swiVec = 0xFFF2; swiBefore = CC_E; goto swi;         // SWI3
                case 0x83: sub16(r.u, fetch16()); break;                        // CMPU #
                case 0x87: xst8(r.a); break;
                case 0x8C: sub16(r.s, fetch16()); break;                        // CMPS #
                case 0x8F: CPU6309_EXT3 xst16(r.x); break;                      // (6309: MULD #)
                case 0xC3: add16(r.u, fetch16()); break;                        // XADD16
                case 0xC7: xst8(r.b); break;
                case 0xCF: xst16(r.u); break;
                CPU6809_MEM_P3(0x90, 0xD0, eaDir())
                CPU6809_MEM_P3(0xA0, 0xE0, iea)
                CPU6809_MEM_P3(0xB0, 0xF0, eaExt())
                case 0x12: break;                                               // 6309 post-byte trapped in eaIdx
                default: goto ext3;                                             // 6309 only (never on the 6809)
                }
            }
            break;
        }

        case 0x1B: CPU6309_EXT0 [[fallthrough]];
        case 0x12: break;                                                       // NOP
        case 0x13: pend_ |= P_SYNC; break;                                      // SYNC: wait in run()
        case 0x17: { const uint16_t o = fetch16(); push16(r.pc); r.pc = uint16_t(r.pc + o); break; }   // LBSR
        case 0x19: daa(); break;
        case 0x1D:                                                              // SEX: N,Z only
            r.a = uint8_t(-(r.b >> 7));
            r.cc = uint8_t((r.cc & ~(CC_N | CC_Z)) | nz16(r.d));
            break;
        case 0x1E: {                                                            // EXG
            CPU6309_EXT0                                                        // (6309 register map)
            const uint8_t pb = fetch();
            const bool dup = pb & 0x80;
            const uint16_t v1 = tfrRead(pb >> 4, dup), v2 = tfrRead(pb, dup);
            tfrWrite(pb, v1);
            tfrWrite(pb >> 4, v2);
            break;
        }
        case 0x1F: { CPU6309_EXT0 const uint8_t pb = fetch(); tfrWrite(pb, tfrRead(pb >> 4, true)); break; }   // TFR
        case 0x14: case 0x15: case 0xCD: CPU6309_EXT0 r.pc--; break;            // FREERUN: spin until reset (6309: SEXW, -, LDQ #)
        case 0x16: { const uint16_t o = fetch16(); r.pc = uint16_t(r.pc + o); break; }   // LBRA
        case 0x18: {                                                            // X18 (undocumented, MAME)
            CPU6309_EXT0
            const uint8_t t = rd(r.pc);
            r.cc = uint8_t(((r.cc & t) << 1) | ((r.cc & CC_Z) >> 1));
            break;
        }
        case 0x1A: r.cc |= fetch(); break;                                      // ORCC
        case 0x38: CPU6309_EXT0 [[fallthrough]];                                // XANDCC
        case 0x1C: r.cc &= fetch(); break;                                      // ANDCC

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
            if (r.cc & CC_E) {
                if (__builtin_expect(mode_ == 2, 0)) { xk = kExtRti; goto ext; }   // E and F too
                mask = 0xFE;                                                    // entire adds 9 via per-byte cost
            } else {
                mask = 0x80;
            }
            c -= 2;                                                             // table counts the PC pull
            goto pull;
        case 0x3C:                                                              // CWAI: push entire state, wait
            if (__builtin_expect(mode_ == 2, 0)) { xk = kExtCwai; goto ext; }   // E and F too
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

        case 0x3E: CPU6309_EXT0 swiVec = 0xFFFE; goto swi;                      // XRES (undocumented)
        case 0x3F: swiVec = 0xFFFA; swiBefore = CC_E; swiAfter = CC_I | CC_F; goto swi;   // SWI

        // Immediate, A side
        CPU6809_ALU8(0x80, r.a, fetch())
        case 0x83: r.d = sub16(r.d, fetch16()); break;                          // SUBD #
        case 0x87: CPU6309_EXT0 xst8(r.a); break;
        case 0x8C: sub16(r.x, fetch16()); break;                                // CMPX #
        case 0x8D: { const int8_t o = int8_t(fetch()); push16(r.pc); r.pc = uint16_t(r.pc + o); break; }   // BSR
        case 0x8E: r.x = ld16(fetch16()); break;                                // LDX #
        case 0x8F: CPU6309_EXT0 xst16(r.x); break;
        CPU6809_MEM_A(0x90, eaDir())
        CPU6809_MEM_A(0xA0, iea)
        CPU6809_MEM_A(0xB0, eaExt())
        case 0x9D: { const uint16_t ea = eaDir(); push16(r.pc); r.pc = ea; break; }   // JSR
        case 0xAD: push16(r.pc); r.pc = iea; break;
        case 0xBD: { const uint16_t ea = eaExt(); push16(r.pc); r.pc = ea; break; }

        // Immediate, B side
        CPU6809_ALU8(0xC0, r.b, fetch())
        case 0xC3: r.d = add16(r.d, fetch16()); break;                          // ADDD #
        case 0xC7: CPU6309_EXT0 xst8(r.b); break;
        case 0xCC: r.d = ld16(fetch16()); break;                                // LDD #
        case 0xCE: r.u = ld16(fetch16()); break;                                // LDU #
        case 0xCF: CPU6309_EXT0 xst16(r.u); break;
        CPU6809_MEM_B(0xD0, eaDir())
        CPU6809_MEM_B(0xE0, iea)
        CPU6809_MEM_B(0xF0, eaExt())

        default: break;
        }
        return c;
    swi:
        if (__builtin_expect(mode_ == 2, 0)) { xk = kExtSwi; iea = swiVec; goto ext; }   // native: E and F too
        pushEntireAndVector(swiVec, swiBefore, swiAfter);
        return c;
    ext0:
        xk = kExtP0;
        goto ext;
    ext2:
        xk = kExtP2;
        goto ext;
    ext3:
        xk = kExtP3;
    ext:
        return ext_(*this, xk, op, c, iea, left);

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
#undef CPU6309_EXT0
#undef CPU6309_EXT3
};

// The 6309 extension: one routine for everything only the 6309 does.
template<class Bus>
CPU6809_INLINE int Cpu6809<Bus>::ext6309(int kind, int op, int c, uint16_t ea, int left)
{
    switch (kind) {
    case kExtP0: return x6309Page0(op, c, left);
    case kExtP2: return x6309Page2(op, c, ea);
    case kExtP3: return x6309Page3(op, c, ea, left);
    case kExtSwi:                                                                    // SWI/SWI2/SWI3, native mode
        r.cc |= CC_E;
        pushEntire6309();
        if (ea == 0xFFFA) r.cc |= CC_I | CC_F;
        r.pc = rd16(ea);
        return c;
    case kExtRti:                                                                    // RTI, E set, native mode
        pullEntireAfterCc6309();
        return c + 11;
    default: return x6309Cold(kind, op, c, ea, left);
    }
}

#undef CPU6809_INLINE

} // namespace emu

// Non-template IRAM entry point for a concrete Bus (see note at top). Use at
// namespace scope in the .cpp that owns the CPU, e.g.
//   EMU_CPU6809_RUNNER(runMainCpu, CocoBus)
//   ... int used = runMainCpu(cpu, budget);
#define EMU_CPU6809_RUNNER(name, BusType) \
    EMU_HOT int name(::emu::Cpu6809<BusType>& cpu, int cycles) { return cpu.run(cycles); }

// The same for the HD6309 extension routine (ext6309()), which the owner then
// hands to the CPU with setExt6309(name):
//   EMU_CPU6309_EXT(runMainCpu6309, CocoBus)
#define EMU_CPU6309_EXT(name, BusType)                                                           \
    EMU_HOT int name(::emu::Cpu6809<BusType>& cpu, int kind, int op, int c, uint16_t ea, int left) \
    {                                                                                            \
        return cpu.ext6309(kind, op, c, ea, left);                                               \
    }
