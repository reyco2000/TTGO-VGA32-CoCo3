// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_cpu6309/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Task 24: the MAME HD6309 reference traces parse and are self-consistent.
//  Task 25: the CPU core replays them register for register and cycle for
//  cycle, 6809 mode is unchanged (golden digests), and hand tests for what the
//  traces can't show.
// ============================================================================
#include <unity.h>
#include <climits>
#include <cstring>
#include <initializer_list>
#include <cstdio>
#include <string>
#include <vector>
#include "ref_reader.h"
#include "emu/cpu6809.h"
#include "sweep6809.h"
#include "golden6809.h"

using namespace ref6309;
using emu::Cpu6809;
using emu::CpuModel;
using namespace emu;   // CC_* flags

static std::vector<Trace> g_traces;

static void loadAll()
{
    if (!g_traces.empty()) return;
    for (const std::string& f : readIndex()) {
        Trace t;
        std::string err;
        if (!load(refDir() + "/" + f, t, err)) TEST_FAIL_MESSAGE(err.c_str());
        g_traces.push_back(t);
    }
}

void setUp() {}
void tearDown() {}

static bool inBlock(const std::vector<Block>& blocks, uint16_t a)
{
    for (const Block& b : blocks)
        if (a >= b.addr && a < b.addr + b.bytes.size()) return true;
    return false;
}

static uint16_t vec(const uint8_t* m, uint16_t a) { return uint16_t(m[a] << 8 | m[a + 1]); }

void test_index_lists_every_reference()
{
    const std::vector<std::string> names = readIndex();
    TEST_ASSERT_TRUE_MESSAGE(names.size() >= 28, "INDEX missing or short");
    loadAll();
    TEST_ASSERT_EQUAL_size_t(names.size(), g_traces.size());
    for (size_t i = 0; i < names.size(); ++i)
        TEST_ASSERT_EQUAL_STRING((g_traces[i].name + ".txt").c_str(), names[i].c_str());
}

void test_each_trace_is_self_consistent()
{
    loadAll();
    static uint8_t m[0x10000];
    char msg[160];
    for (const Trace& t : g_traces) {
        const char* nm = t.name.c_str();
        snprintf(msg, sizeof msg, "%s: needs states", nm);
        TEST_ASSERT_TRUE_MESSAGE(t.steps.size() >= 3 && t.steps.front().kind == 's' && t.steps.back().kind == 's', msg);
        snprintf(msg, sizeof msg, "%s: starts at org, cycle 0", nm);
        TEST_ASSERT_TRUE_MESSAGE(t.steps.front().st.pc == t.org && t.steps.front().st.cycles == 0, msg);
        snprintf(msg, sizeof msg, "%s: ends at end", nm);
        TEST_ASSERT_TRUE_MESSAGE(t.steps.back().st.pc == t.end, msg);
        snprintf(msg, sizeof msg, "%s: program and vectors in memory", nm);
        TEST_ASSERT_TRUE_MESSAGE(inBlock(t.mem, t.org) && inBlock(t.mem, t.end) && inBlock(t.mem, 0xFFFF), msg);

        fillMemory(t, m);
        uint32_t last = 0;
        for (size_t i = 0; i < t.steps.size(); ++i) {
            const Step& s = t.steps[i];
            if (s.kind == 'i') {
                // An entry is followed by the state at its vector's target, or by
                // another entry (an NMI taken right after an entry).
                snprintf(msg, sizeof msg, "%s: step %u interrupt not followed by a state", nm, unsigned(i));
                TEST_ASSERT_TRUE_MESSAGE(i + 1 < t.steps.size(), msg);
                const Step& nx = t.steps[i + 1];
                const uint16_t v = vec(m, s.line == IRQ ? 0xFFF8 : s.line == FIRQ ? 0xFFF6 : 0xFFFC);
                snprintf(msg, sizeof msg, "%s: step %u entry lands off its vector", nm, unsigned(i));
                TEST_ASSERT_TRUE_MESSAGE(nx.kind == 'i' || nx.st.pc == v, msg);
                continue;
            }
            snprintf(msg, sizeof msg, "%s: step %u PC %04X outside the loaded code", nm, unsigned(i), s.st.pc);
            TEST_ASSERT_TRUE_MESSAGE(inBlock(t.mem, s.st.pc), msg);
            snprintf(msg, sizeof msg, "%s: step %u cycles not increasing", nm, unsigned(i));
            TEST_ASSERT_TRUE_MESSAGE(i == 0 || s.st.cycles > last, msg);
            last = s.st.cycles;
        }
        for (const Block& b : t.final) {
            bool inside = false;
            for (const auto& c : t.checks)
                if (b.addr >= c.first && b.addr + b.bytes.size() <= size_t(c.first) + c.second) inside = true;
            snprintf(msg, sizeof msg, "%s: final block %04X outside the check regions", nm, b.addr);
            TEST_ASSERT_TRUE_MESSAGE(inside, msg);
        }
    }
}

void test_coverage_both_modes_and_every_interrupt()
{
    loadAll();
    size_t states = 0, irq = 0, firq = 0, nmi = 0, traps = 0, emu = 0, nat = 0;
    for (const Trace& t : g_traces) {
        if (t.name.size() > 4 && t.name.compare(t.name.size() - 4, 4, "_emu") == 0) ++emu;
        if (t.name.size() > 4 && t.name.compare(t.name.size() - 4, 4, "_nat") == 0) ++nat;
        for (const Step& s : t.steps) {
            if (s.kind == 's') {
                ++states;
                if (s.st.pc == 0x0000) ++traps;      // $FFF0 trap vector -> $0000
            } else {
                (s.line == IRQ ? irq : s.line == FIRQ ? firq : nmi)++;
            }
        }
    }
    char msg[160];
    snprintf(msg, sizeof msg, "%u traces, %u states; entries IRQ %u FIRQ %u NMI %u; traps %u",
             unsigned(g_traces.size()), unsigned(states), unsigned(irq), unsigned(firq), unsigned(nmi), unsigned(traps));
    TEST_MESSAGE(msg);
    TEST_ASSERT_EQUAL_size_t(emu, nat);
    TEST_ASSERT_TRUE(emu >= 12);
    TEST_ASSERT_TRUE(irq > 0 && firq > 0 && nmi > 0 && traps > 0);
}

// ---- Task 25: replay ---------------------------------------------------------

// Flat 64K bus. `raiseAfter` writes from now, `raise` is called (the replay
// uses it to raise an interrupt line part-way through a TFM).
struct ReplayBus {
    uint8_t m[65536];
    int     raiseAfter = -1;
    void  (*raise)() = nullptr;
    uint8_t read(uint16_t a) { return m[a]; }
    void write(uint16_t a, uint8_t v)
    {
        m[a] = v;
        if (raiseAfter > 0 && --raiseAfter == 0) raise();
    }
};

static ReplayBus g_rb;
static Cpu6809<ReplayBus> g_rc(g_rb);
static int g_line = 0;

static void assertLine(int line)
{
    if (line == IRQ) g_rc.setIrq(true);
    else if (line == FIRQ) g_rc.setFirq(true);
    else g_rc.pulseNmi();
}
static void raiseLine() { assertLine(g_line); }

static std::string stateStr(const State& s)
{
    char b[200];
    snprintf(b, sizeof b, "PC=%04X A=%02X B=%02X E=%02X F=%02X X=%04X Y=%04X U=%04X S=%04X DP=%02X CC=%02X V=%04X MD=%02X cyc=%u",
             s.pc, s.a, s.b, s.e, s.f, s.x, s.y, s.u, s.s, s.dp, s.cc, s.v, s.md, unsigned(s.cycles));
    return b;
}

static State cpuState(uint32_t cycles)
{
    const emu::Regs6809& r = g_rc.r;
    return State{r.pc, r.a, r.b, r.e, r.f, r.x, r.y, r.u, r.s, r.dp, r.cc, r.v, r.md, cycles};
}

static bool same(const State& a, const State& b)
{
    return a.pc == b.pc && a.a == b.a && a.b == b.b && a.e == b.e && a.f == b.f && a.x == b.x && a.y == b.y &&
           a.u == b.u && a.s == b.s && a.dp == b.dp && a.cc == b.cc && a.v == b.v && a.md == b.md &&
           a.cycles == b.cycles;
}

// Replays one trace; returns an empty string or the first mismatch.
static std::string replay(const Trace& t, size_t& checked)
{
    fillMemory(t, g_rb.m);
    g_rb.raiseAfter = -1;
    g_rc.setIrq(false);
    g_rc.setFirq(false);
    g_rc.setHalt(false);
    g_rc.setModel(CpuModel::HD6309);
    g_rc.reset();
    const State& s0 = t.steps[0].st;
    emu::Regs6809& r = g_rc.r;
    r.pc = s0.pc; r.a = s0.a; r.b = s0.b; r.e = s0.e; r.f = s0.f; r.x = s0.x; r.y = s0.y; r.u = s0.u;
    r.s = s0.s; r.dp = s0.dp; r.cc = s0.cc; r.v = s0.v; r.md = s0.md;
    g_rc.syncMode();
    uint32_t total = 0;
    size_t k = 0;
    while (true) {
        const Step& cur = t.steps[k];
        const State got = cpuState(total);
        ++checked;
        if (!same(got, cur.st)) {
            std::string prev;
            for (size_t p = k; p-- > 0;)
                if (t.steps[p].kind == 's') { prev = t.steps[p].dasm; break; }
            char b[64];
            snprintf(b, sizeof b, "%s step %u after [", t.name.c_str(), unsigned(k));
            return std::string(b) + prev + "]\n  want " + stateStr(cur.st) + "\n  got  " + stateStr(got);
        }
        if (k + 1 >= t.steps.size()) break;
        size_t j = k + 1;
        // An interrupt after a TFM that left bytes to move: MAME aborted it
        // after (W before - W in the handler) bytes; raise the line then.
        const uint16_t pc = cur.st.pc;
        const bool isTfm = g_rb.m[pc] == 0x11 && (g_rb.m[uint16_t(pc + 1)] & 0xFC) == 0x38;
        if (isTfm && t.steps[j].kind == 'i') {
            size_t h = j;
            while (t.steps[h].kind == 'i') ++h;
            const uint16_t wBefore = uint16_t(cur.st.e << 8 | cur.st.f);
            const uint16_t wAfter = uint16_t(t.steps[h].st.e << 8 | t.steps[h].st.f);
            if (wAfter != 0) {
                g_line = t.steps[j].line;
                const int bytes = int(uint16_t(wBefore - wAfter));
                if (bytes == 0) raiseLine();
                else { g_rb.raiseAfter = bytes; g_rb.raise = raiseLine; }
            }
        }
        total += uint32_t(g_rc.stepOnce(INT_MAX));
        g_rb.raiseAfter = -1;
        while (j < t.steps.size() && t.steps[j].kind == 'i') {
            assertLine(t.steps[j].line);
            total += uint32_t(g_rc.run(1));
            g_rc.setIrq(false);
            g_rc.setFirq(false);
            ++j;
        }
        k = j;
    }
    static uint8_t want[0x10000];
    memcpy(want, g_rb.m, sizeof want);
    expectedFinal(t, want);
    for (const auto& c : t.checks)
        for (unsigned a = c.first; a < unsigned(c.first) + c.second; ++a)
            if (g_rb.m[a] != want[a]) {
                char b[120];
                snprintf(b, sizeof b, "%s final memory at %04X: want %02X got %02X", t.name.c_str(), a, want[a], g_rb.m[a]);
                return b;
            }
    return "";
}

void test_replay_mame_traces()
{
    loadAll();
    std::string fails;
    size_t checked = 0;
    int bad = 0;
    for (const Trace& t : g_traces) {
        const std::string e = replay(t, checked);
        if (!e.empty()) { fails += e + "\n"; ++bad; }
    }
    char msg[120];
    snprintf(msg, sizeof msg, "%u traces replayed, %u states compared, %d failing", unsigned(g_traces.size()),
             unsigned(checked), bad);
    TEST_MESSAGE(msg);
    if (bad) {
        printf("%s", fails.c_str());
        TEST_FAIL_MESSAGE("MAME trace mismatch (details above)");
    }
}

// ---- 6809 mode is unchanged ----------------------------------------------------

void test_6809_mode_matches_pre_6309_core()
{
    std::vector<uint32_t> got;
    sweep6809::run(got);
    const size_t n = sizeof sweep6809::kGolden / sizeof sweep6809::kGolden[0];
    TEST_ASSERT_EQUAL_size_t(n, got.size());
    int bad = 0;
    for (size_t i = 0; i < n; ++i)
        if (got[i] != sweep6809::kGolden[i]) {
            if (bad++ < 10) printf("6809 sweep case %u (group %u, byte %02X, seed %u) differs\n", unsigned(i),
                                   unsigned(i / 4 / 256), unsigned(i / 4 % 256), unsigned(i % 4));
        }
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, bad, "6809 behaviour changed");
}


// ---- hand tests: what the traces can't show ------------------------------------

struct HandBus {
    uint8_t m[65536];
    int     raiseAfter = -1;
    void  (*raise)() = nullptr;
    uint8_t read(uint16_t a) { return m[a]; }
    void write(uint16_t a, uint8_t v)
    {
        m[a] = v;
        if (raiseAfter > 0 && --raiseAfter == 0) raise();
    }
};
static HandBus g_hb;
static Cpu6809<HandBus> g_hc(g_hb);
static void hcIrq() { g_hc.setIrq(true); }

// Fresh 6309 (or 6809) at $1000 with `code`, stack at $8000, vectors at $Fxxx.
static void hand(CpuModel model, uint8_t md, std::initializer_list<uint8_t> code)
{
    memset(g_hb.m, 0, sizeof g_hb.m);
    g_hb.raiseAfter = -1;
    const uint8_t vecs[16] = {0xF0, 0x00, 0xF2, 0x00, 0xF4, 0x00, 0xF6, 0x00,
                              0xF8, 0x00, 0xFA, 0x00, 0xFC, 0x00, 0x10, 0x00};
    memcpy(g_hb.m + 0xFFF0, vecs, sizeof vecs);
    g_hc.setIrq(false); g_hc.setFirq(false); g_hc.setHalt(false);
    g_hc.setModel(model);
    g_hc.reset();
    g_hc.r.md = md;
    g_hc.syncMode();
    g_hc.r.cc = 0; g_hc.r.d = 0; g_hc.r.w = 0; g_hc.r.x = 0; g_hc.r.y = 0; g_hc.r.u = 0x7000; g_hc.r.s = 0x8000;
    uint16_t a = 0x1000;
    for (uint8_t b : code) g_hb.m[a++] = b;
}

void test_model_applies_at_reset_md_cleared_v_kept()
{
    hand(CpuModel::MC6809, 0, {0x14});                  // 6809: FREERUN, PC stays
    g_hc.setModel(CpuModel::HD6309);                    // not until reset
    TEST_ASSERT_EQUAL_INT(2, g_hc.stepOnce(INT_MAX));
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_hc.r.pc);
    TEST_ASSERT_TRUE(g_hc.model() == CpuModel::MC6809);

    g_hc.r.md = 0x83;
    g_hc.r.v = 0x1234;
    g_hc.reset();                                       // PC = $1000 from the reset vector
    TEST_ASSERT_TRUE(g_hc.model() == CpuModel::HD6309);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_hc.r.md);           // MAME device_reset
    TEST_ASSERT_EQUAL_HEX16(0x1234, g_hc.r.v);          // V survives reset
    g_hc.r.w = 0x8000;
    TEST_ASSERT_EQUAL_INT(1, g_hc.stepOnce(INT_MAX));   // SEXW (MAME: 1 cycle)
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, g_hc.r.d);
    TEST_ASSERT_EQUAL_HEX16(0x1001, g_hc.r.pc);

    g_hc.setModel(CpuModel::MC6809);
    g_hc.reset();
    TEST_ASSERT_TRUE(g_hc.model() == CpuModel::MC6809);
    TEST_ASSERT_EQUAL_INT(2, g_hc.stepOnce(INT_MAX));   // FREERUN again
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_hc.r.pc);
}

// 8-bit ADDR..CMPR with CC, DP or 0 as the source: MAME stops on these
// (fatalerror), so the values come from its register maps: CC, DP and 0.
void test_regreg_8bit_cc_dp_zero_sources()
{
    hand(CpuModel::HD6309, 0, {0x10, 0x30, 0xA8});      // ADDR CC,A
    g_hc.r.a = 0x10; g_hc.r.cc = CC_Z | CC_C | CC_H;
    TEST_ASSERT_EQUAL_INT(4, g_hc.stepOnce(INT_MAX));
    TEST_ASSERT_EQUAL_HEX8(0x35, g_hc.r.a);             // $10 + $25
    TEST_ASSERT_EQUAL_HEX8(CC_H, g_hc.r.cc);            // H untouched by ADDR, N Z V C from the add

    hand(CpuModel::HD6309, 1, {0x10, 0x30, 0xB9});      // ADDR DP,B (native)
    g_hc.r.dp = 0x30; g_hc.r.b = 0xF0;
    TEST_ASSERT_EQUAL_INT(4, g_hc.stepOnce(INT_MAX));
    TEST_ASSERT_EQUAL_HEX8(0x20, g_hc.r.b);
    TEST_ASSERT_EQUAL_HEX8(CC_C, g_hc.r.cc);

    hand(CpuModel::HD6309, 0, {0x10, 0x32, 0xC8});      // SUBR 0,A
    g_hc.r.a = 0x80;
    TEST_ASSERT_EQUAL_INT(4, g_hc.stepOnce(INT_MAX));
    TEST_ASSERT_EQUAL_HEX8(0x80, g_hc.r.a);
    TEST_ASSERT_EQUAL_HEX8(CC_N, g_hc.r.cc);

    hand(CpuModel::HD6309, 0, {0x10, 0x35, 0xAE});      // ORR CC,E
    g_hc.r.e = 0x40; g_hc.r.cc = CC_C;
    g_hc.stepOnce(INT_MAX);
    TEST_ASSERT_EQUAL_HEX8(0x41, g_hc.r.e);
    TEST_ASSERT_EQUAL_HEX8(CC_C, g_hc.r.cc);            // C kept, V cleared, N Z from $41

    hand(CpuModel::HD6309, 0, {0x10, 0x37, 0xBF});      // CMPR DP,F
    g_hc.r.dp = 0x01; g_hc.r.f = 0x00;
    g_hc.stepOnce(INT_MAX);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_hc.r.f);
    TEST_ASSERT_EQUAL_HEX8(CC_N | CC_C, g_hc.r.cc);     // 0 - 1

    hand(CpuModel::HD6309, 0, {0x10, 0x34, 0xCB});      // ANDR 0,DP
    g_hc.r.dp = 0x7F;
    g_hc.stepOnce(INT_MAX);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_hc.r.dp);
    TEST_ASSERT_EQUAL_HEX8(CC_Z, g_hc.r.cc);
}

void test_tfm_resumes_at_run_budget()
{
    hand(CpuModel::HD6309, 0, {0x11, 0x38, 0x12, 0x20, 0xFE});   // TFM X+,Y+ ; BRA *
    g_hc.r.x = 0x2000; g_hc.r.y = 0x3000; g_hc.r.w = 10;
    for (int i = 0; i < 10; ++i) g_hb.m[0x2000 + i] = uint8_t(0xA0 + i);
    // Budget 7: setup 3, two bytes (9), then the budget is spent: PC back on the TFM.
    TEST_ASSERT_EQUAL_INT(9, g_hc.run(7));
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_hc.r.pc);
    TEST_ASSERT_EQUAL_HEX16(8, g_hc.r.w);
    TEST_ASSERT_EQUAL_HEX8(0xA1, g_hb.m[0x3001]);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_hb.m[0x3002]);
    int runs = 1, cycles = 9;
    while (g_hc.r.pc == 0x1000 && runs < 20) { cycles += g_hc.run(7); ++runs; }
    TEST_ASSERT_EQUAL_HEX16(0x1003, g_hc.r.pc);         // finished: 4 more runs of 2 bytes
    TEST_ASSERT_EQUAL_INT(5, runs);
    TEST_ASSERT_EQUAL_INT(5 * 3 + 10 * 3 + 3, cycles);  // the opcode is fetched again on every resume
    TEST_ASSERT_EQUAL_HEX16(0, g_hc.r.w);
    for (int i = 0; i < 10; ++i) TEST_ASSERT_EQUAL_HEX8(0xA0 + i, g_hb.m[0x3000 + i]);

    // A budget smaller than the setup still moves one byte, so it always progresses.
    hand(CpuModel::HD6309, 0, {0x11, 0x3B, 0x12});      // TFM X,Y+
    g_hc.r.x = 0x2000; g_hc.r.y = 0x3000; g_hc.r.w = 3;
    TEST_ASSERT_EQUAL_INT(6, g_hc.run(1));
    TEST_ASSERT_EQUAL_HEX16(2, g_hc.r.w);
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_hc.r.pc);
}

void test_tfm_stops_for_pending_interrupt()
{
    hand(CpuModel::HD6309, 1, {0x11, 0x39, 0x12});      // TFM X-,Y- (native)
    g_hc.r.x = 0x2009; g_hc.r.y = 0x3009; g_hc.r.w = 10;
    g_hb.raiseAfter = 3; g_hb.raise = hcIrq;            // IRQ rises with the third byte
    TEST_ASSERT_EQUAL_INT(3 + 3 * 3, g_hc.stepOnce(INT_MAX));
    TEST_ASSERT_EQUAL_HEX16(7, g_hc.r.w);
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_hc.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x2006, g_hc.r.x);
    TEST_ASSERT_EQUAL_INT(21, g_hc.run(1));             // native IRQ entry: E and F stacked
    TEST_ASSERT_EQUAL_HEX16(0xF800, g_hc.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000 - 14, g_hc.r.s);
    TEST_ASSERT_EQUAL_HEX8(0x10, g_hb.m[0x8000 - 2]);   // stacked PC = the TFM
    TEST_ASSERT_EQUAL_HEX8(0x00, g_hb.m[0x8000 - 1]);
    // Masked: not pending, the transfer runs to the end.
    hand(CpuModel::HD6309, 0, {0x11, 0x38, 0x12});
    g_hc.r.x = 0x2000; g_hc.r.y = 0x3000; g_hc.r.w = 4; g_hc.r.cc = CC_I;
    g_hc.setIrq(true);
    TEST_ASSERT_EQUAL_INT(6 + 4 * 3, g_hc.stepOnce(INT_MAX));
    TEST_ASSERT_EQUAL_HEX16(0x1003, g_hc.r.pc);
}

void test_illegal_postbyte_on_page2_traps()
{
    hand(CpuModel::HD6309, 0, {0x10, 0xAE, 0x92});      // LDY [,-X]: not a 6309 post-byte
    g_hc.r.x = 0x2000; g_hc.r.y = 0x5555;
    TEST_ASSERT_EQUAL_INT(3 + 18, g_hc.stepOnce(INT_MAX));
    TEST_ASSERT_EQUAL_HEX16(0xF000, g_hc.r.pc);
    TEST_ASSERT_EQUAL_HEX8(0x40, g_hc.r.md);
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_hc.r.x);          // not decremented
    TEST_ASSERT_EQUAL_HEX16(0x5555, g_hc.r.y);
    TEST_ASSERT_EQUAL_HEX16(0x8000 - 12, g_hc.r.s);
    TEST_ASSERT_EQUAL_HEX8(0x03, g_hb.m[0x8000 - 1]);   // stacked PC $1003, after the post-byte
    TEST_ASSERT_EQUAL_HEX8(CC_E, g_hc.r.cc);            // I and F untouched (MAME)
}

void test_native_cwai_stacks_e_f()
{
    hand(CpuModel::HD6309, 1, {0x3C, 0xEF});            // CWAI #$EF
    g_hc.r.e = 0x12; g_hc.r.f = 0x34; g_hc.r.cc = CC_I;
    TEST_ASSERT_EQUAL_INT(22, g_hc.stepOnce(INT_MAX));
    TEST_ASSERT_EQUAL_HEX16(0x8000 - 14, g_hc.r.s);
    TEST_ASSERT_EQUAL_HEX8(0x12, g_hb.m[0x8000 - 14 + 3]);   // CC A B E F DP ...
    TEST_ASSERT_EQUAL_HEX8(0x34, g_hb.m[0x8000 - 14 + 4]);
    TEST_ASSERT_EQUAL_INT(100, g_hc.run(100));          // waiting
    g_hb.m[0xF800] = 0x3B;                              // handler: RTI, pulls E and F back
    g_hc.r.e = 0; g_hc.r.f = 0;
    g_hc.setIrq(true);
    // The wake costs nothing more (CWAI's 22 include the vector fetch), so
    // run(1) also runs the handler's RTI: 17 cycles in native mode.
    TEST_ASSERT_EQUAL_INT(17, g_hc.run(1));
    g_hc.setIrq(false);
    TEST_ASSERT_EQUAL_HEX8(0x12, g_hc.r.e);
    TEST_ASSERT_EQUAL_HEX8(0x34, g_hc.r.f);
    TEST_ASSERT_EQUAL_HEX16(0x1002, g_hc.r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x8000, g_hc.r.s);
}

static int g_extCalls = 0;
static int countingExt(Cpu6809<HandBus>& cpu, int kind, int op, int c, uint16_t ea, int left)
{
    ++g_extCalls;
    return cpu.ext6309(kind, op, c, ea, left);
}

void test_extension_entry_point_is_used()
{
    hand(CpuModel::HD6309, 0, {0x10, 0x86, 0x12, 0x34, 0x86, 0x01});   // LDW #$1234 ; LDA #1
    g_hc.setExt6309(countingExt);
    g_extCalls = 0;
    g_hc.stepOnce(INT_MAX);
    g_hc.stepOnce(INT_MAX);
    g_hc.setExt6309(&Cpu6809<HandBus>::extDefault);
    TEST_ASSERT_EQUAL_INT(1, g_extCalls);               // LDW only
    TEST_ASSERT_EQUAL_HEX16(0x1234, g_hc.r.w);
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_index_lists_every_reference);
    RUN_TEST(test_each_trace_is_self_consistent);
    RUN_TEST(test_coverage_both_modes_and_every_interrupt);
    RUN_TEST(test_6809_mode_matches_pre_6309_core);
    RUN_TEST(test_replay_mame_traces);
    RUN_TEST(test_model_applies_at_reset_md_cleared_v_kept);
    RUN_TEST(test_regreg_8bit_cc_dp_zero_sources);
    RUN_TEST(test_tfm_resumes_at_run_budget);
    RUN_TEST(test_tfm_stops_for_pending_interrupt);
    RUN_TEST(test_illegal_postbyte_on_page2_traps);
    RUN_TEST(test_native_cwai_stacks_e_f);
    RUN_TEST(test_extension_entry_point_is_used);
    return UNITY_END();
}
