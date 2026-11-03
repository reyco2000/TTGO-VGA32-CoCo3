// license:BSD-3-Clause
// copyright-holders:reyco
// Task 24: the MAME HD6309 reference traces parse and are self-consistent.
// Replaying them on the CPU core is Task 25.
#include <unity.h>
#include <cstdio>
#include <string>
#include <vector>
#include "ref_reader.h"

using namespace ref6309;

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

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_index_lists_every_reference);
    RUN_TEST(test_each_trace_is_self_consistent);
    RUN_TEST(test_coverage_both_modes_and_every_interrupt);
    return UNITY_END();
}
