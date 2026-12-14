// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_bitbanger/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: the bitbanger serial port (emu/bitbanger.h): the TX decoder and RX framer on
//  their own, then on the machine with hand-assembled 6809 bit-bang loops, then Color BASIC's
//  PRINT#-2 and LLIST with coco3.rom.
// ============================================================================
#include <unity.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <vector>
#include "emu/bitbanger.h"
#include "emu/coco3.h"

using namespace emu;

static uint8_t g_blocks[64][0x2000];
static uint8_t g_rom[0x8000];
static uint8_t g_cart[0x2000];
static Coco3   g_m;
static RomBuffers g_romBuf;
static Bitbanger g_b;
// The machine's counters run on from test to test: each test sees what it added.
static uint32_t g_tx0, g_rx0, g_fe0;
static uint32_t txCount() { return g_m.serial.txBytes() - g_tx0; }
static uint32_t rxCount() { return g_m.serial.rxBytes() - g_rx0; }
static uint32_t feCount() { return g_m.serial.framingErrors() - g_fe0; }

static std::string drainTx(Bitbanger& b)
{
    std::string out;
    uint8_t buf[64];
    size_t n;
    while ((n = b.txPop(buf, sizeof buf)) != 0) out.append(reinterpret_cast<char*>(buf), n);
    return out;
}

void setUp()
{
    g_b.~Bitbanger();
    new (&g_b) Bitbanger();
    g_m.attachRomBuffers(&g_romBuf);
    for (int i = 0; i < 64; i++) g_m.attachRam(i, g_blocks[i]);
    g_m.setRamBlocks(64);
    g_m.setCpuModel(CpuModel::MC6809);
    memset(g_rom, 0x12, sizeof g_rom);          // NOP
    memset(g_cart, 0x12, sizeof g_cart);
    g_rom[0] = 0x20; g_rom[1] = 0xFE;           // BRA *
    g_rom[0x7FFE] = 0x80; g_rom[0x7FFF] = 0x00;
    g_m.attachPak(nullptr, 0, PakKind::None);
    g_m.fdc = nullptr;
    g_m.keys.clear();
    g_m.setSerial(SerialMode::Off, 600);
    drainTx(g_m.serial);
    g_tx0 = g_m.serial.txBytes();
    g_rx0 = g_m.serial.rxBytes();
    g_fe0 = g_m.serial.framingErrors();
    // Whatever an earlier test left in rx goes the only way it can: framed out in Terminal mode.
    g_m.loadRoms(g_rom, g_cart);
    g_m.reset(true);
}
void tearDown() {}

// --- the decoder on its own --------------------------------------------------------------

// A sender of edges: time in E clocks (double), stamped as a CPU on a cycle grid would stamp
// it: cycles at shift 16 (normal rate, 1 E each) or 15 (fast, 1/2 E each).
struct Sender {
    Bitbanger& b;
    int shift;
    double t = 1000.0;                          // E clocks
    bool level = true;
    uint32_t rng = 12345;

    uint32_t stamp(double e) const
    {
        const double perCycle = shift == 16 ? 1.0 : 0.5;
        const uint64_t cycles = uint64_t(std::llround(e / perCycle));
        return uint32_t(cycles << shift);
    }
    double jit(double cell, double frac)
    {
        rng = rng * 1103515245u + 12345u;
        const double r = double((rng >> 8) & 0xFFFF) / 32767.5 - 1.0;    // -1 .. 1
        return r * frac * cell;
    }
    void edge(double at, bool l)
    {
        if (l == level) return;
        level = l;
        b.txEdge(stamp(at), l);
    }
    // One frame, start .. stop, each edge moved by up to frac of a cell; then gap cells idle.
    void frame(uint8_t v, double cell, double frac = 0.0, bool stop = true, double gap = 0.0)
    {
        for (int k = 0; k < 10; k++) {
            const bool l = k == 0 ? false : k == 9 ? stop : bool((v >> (k - 1)) & 1);
            edge(t + k * cell + (frac != 0.0 ? jit(cell, frac) : 0.0), l);
        }
        t += 10 * cell;
        if (!stop) edge(t, true);
        t += gap * cell;
    }
    // Within half a 16.16 wrap (32768 E) of the next sample, as Coco3's line-end poll always is.
    void flush() { b.txPoll(stamp(t + 100.0)); }
};

static void allBytes(uint32_t baud, int shift, double frac)
{
    g_b.setBaud(baud);
    Sender s{g_b, shift};
    const double cell = double(Bitbanger::kEClockHz) / baud;
    std::string got;
    for (int i = 0; i < 256; i++) {
        s.frame(uint8_t(i), cell, frac);
        if ((i & 63) == 63) {                   // the ring holds 256: drain as core 0 would
            s.flush();
            got += drainTx(g_b);
        }
    }
    s.flush();
    got += drainTx(g_b);
    char msg[64];
    snprintf(msg, sizeof msg, "baud %u shift %d jitter %.2f", unsigned(baud), shift, frac);
    TEST_ASSERT_EQUAL_INT_MESSAGE(256, int(got.size()), msg);
    for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_HEX8_MESSAGE(uint8_t(i), uint8_t(got[i]), msg);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, g_b.framingErrors(), msg);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(256, g_b.txBytes(), msg);
}

void test_decoder_all_bytes_300_600_9600_normal_clock()
{
    for (uint32_t baud : {300u, 600u, 9600u}) {
        setUp();
        allBytes(baud, 16, 0.0);
    }
}

void test_decoder_all_bytes_300_600_9600_fast_clock()
{
    for (uint32_t baud : {300u, 600u, 9600u}) {
        setUp();
        allBytes(baud, 15, 0.0);
    }
}

void test_decoder_jitter_of_a_tenth_of_a_cell()
{
    for (uint32_t baud : {300u, 600u, 2400u, 9600u}) {
        for (int shift : {16, 15}) {
            setUp();
            allBytes(baud, shift, 0.10);
        }
    }
}

void test_decoder_framing_error_drops_the_byte_and_recovers()
{
    g_b.setBaud(600);
    Sender s{g_b, 16};
    const double cell = double(Bitbanger::kEClockHz) / 600;
    s.frame('A', cell);
    s.frame('B', cell, 0.0, false, 2.0);        // stop bit low: framing error
    s.frame('C', cell);
    s.flush();
    TEST_ASSERT_EQUAL_STRING("AC", drainTx(g_b).c_str());
    TEST_ASSERT_EQUAL_UINT32(1, g_b.framingErrors());
    TEST_ASSERT_EQUAL_UINT32(2, g_b.txBytes());
}

// A low pulse shorter than half a cell is no start bit (BASIC's DDR-then-data set-up makes one).
void test_decoder_ignores_a_glitch()
{
    g_b.setBaud(600);
    Sender s{g_b, 16};
    const double cell = double(Bitbanger::kEClockHz) / 600;
    s.edge(s.t, false);
    s.edge(s.t + 20, true);
    s.t += 3 * cell;
    s.frame('Z', cell);
    s.flush();
    TEST_ASSERT_EQUAL_STRING("Z", drainTx(g_b).c_str());
    TEST_ASSERT_EQUAL_UINT32(0, g_b.framingErrors());
}

// The glitch rule's boundary: the line back high just before the start bit's middle, or exactly
// at it (a sample on an edge takes the new level), is a glitch; just after, it is a start bit, and
// a line left high reads as 0xFF.
void test_decoder_glitch_boundary_at_mid_start()
{
    g_b.setBaud(600);
    const uint32_t half = g_b.cell() >> 1, t0 = 0x10000000u;
    const int32_t offs[] = {-1, 0, 1};
    const char* want[] = {"", "", "\xFF"};
    for (int i = 0; i < 3; i++) {
        const uint32_t t = t0 + uint32_t(i) * 0x01000000u;
        g_b.txEdge(t, false);
        g_b.txEdge(t + half + uint32_t(offs[i]), true);
        g_b.txPoll(t + 11 * g_b.cell());
        TEST_ASSERT_FALSE(g_b.txBusy());
        TEST_ASSERT_EQUAL_STRING_MESSAGE(want[i], drainTx(g_b).c_str(), i == 0 ? "before" : i == 1 ? "at" : "after");
    }
    TEST_ASSERT_EQUAL_UINT32(0, g_b.framingErrors());
}

// An edge to the level the line already has is no edge: it can't start a frame.
void test_decoder_ignores_a_non_edge()
{
    g_b.setBaud(600);
    g_b.txEdge(1000u << 16, true);
    TEST_ASSERT_FALSE(g_b.txBusy());
    g_b.txEdge(2000u << 16, false);
    TEST_ASSERT_TRUE(g_b.txBusy());
    const uint32_t next = (2000u << 16) + (g_b.cell() >> 1);
    g_b.txEdge(next - 10, false);               // a repeat of the low level: the frame goes on
    TEST_ASSERT_TRUE(g_b.txBusy());
}

// A frame takes its cell when it starts: a baud change in the middle of one, on either side,
// finishes it at the old rate, and the next one is at the new rate.
void test_baud_change_mid_frame()
{
    g_b.setBaud(600);
    Sender s{g_b, 16};
    const double c600 = double(Bitbanger::kEClockHz) / 600, c1200 = c600 / 2;
    // TX: the edges of 'A' at 600, the rate moved to 1200 after the start bit.
    s.edge(s.t, false);
    g_b.setBaud(1200);
    for (int k = 1; k < 10; k++) s.edge(s.t + k * c600, k == 9 ? true : bool(('A' >> (k - 1)) & 1));
    s.t += 10 * c600;
    s.frame('B', c1200);
    s.flush();
    TEST_ASSERT_EQUAL_STRING("AB", drainTx(g_b).c_str());
    TEST_ASSERT_EQUAL_UINT32(0, g_b.framingErrors());
    // RX: a frame started at 600 keeps 600's cells after the change.
    g_b.setBaud(600);
    const uint8_t v = 0x0F;
    g_b.rxPush(&v, 1);
    TEST_ASSERT_TRUE(g_b.rxStart(0));
    const uint32_t c = g_b.cell();
    g_b.setBaud(1200);
    for (int k = 1; k < 10; k++) {
        g_b.rxStep(c * uint32_t(k) + c / 2);
        TEST_ASSERT_EQUAL(k == 9 ? true : bool((v >> (k - 1)) & 1), g_b.rxLevel());
    }
    TEST_ASSERT_TRUE(g_b.rxBusy());
    TEST_ASSERT_FALSE(g_b.rxStep(10 * c));
}

// A frame whose last edge comes long before its stop sample is done by txPoll alone.
void test_decoder_poll_finishes_a_frame_with_no_more_edges()
{
    g_b.setBaud(600);
    Sender s{g_b, 16};
    const double cell = double(Bitbanger::kEClockHz) / 600;
    s.frame(0xFF, cell);                        // only the start bit's two edges
    TEST_ASSERT_TRUE(g_b.txBusy());
    g_b.txPoll(s.stamp(s.t - cell * 0.6));      // before the stop bit's middle
    TEST_ASSERT_TRUE(g_b.txBusy());
    g_b.txPoll(s.stamp(s.t - cell * 0.4));
    TEST_ASSERT_FALSE(g_b.txBusy());
    TEST_ASSERT_EQUAL_STRING("\xFF", drainTx(g_b).c_str());
}

void test_decoder_full_tx_ring_drops_and_counts()
{
    g_b.setBaud(9600);
    Sender s{g_b, 16};
    const double cell = double(Bitbanger::kEClockHz) / 9600;
    for (int i = 0; i < 300; i++) s.frame(uint8_t(i), cell);
    s.flush();
    TEST_ASSERT_EQUAL_UINT32(256, g_b.txBytes());
    TEST_ASSERT_EQUAL_UINT32(44, g_b.txDropped());
    const std::string got = drainTx(g_b);
    TEST_ASSERT_EQUAL_INT(256, int(got.size()));
    TEST_ASSERT_EQUAL_HEX8(0xFF, uint8_t(got[255]));
}

void test_decoder_time_wraps()
{
    g_b.setBaud(300);
    Sender s{g_b, 16};
    const double cell = double(Bitbanger::kEClockHz) / 300;
    s.t = 65536.0 - 5 * cell;                   // the 16.16 stamp wraps mid-frame
    s.frame('W', cell);
    s.flush();
    TEST_ASSERT_EQUAL_STRING("W", drainTx(g_b).c_str());
}

// --- the RX framer on its own ------------------------------------------------------------

void test_rx_framer_levels_mid_cell()
{
    g_b.setBaud(600);
    const uint8_t v = 0xA5;
    TEST_ASSERT_EQUAL(1, int(g_b.rxPush(&v, 1)));
    TEST_ASSERT_FALSE(g_b.rxBusy());
    TEST_ASSERT_TRUE(g_b.rxLevel());
    const uint32_t t0 = 0xFFF00000u;            // near the wrap
    TEST_ASSERT_TRUE(g_b.rxStart(t0));
    const uint32_t c = g_b.cell();
    for (int k = 0; k < 10; k++) {
        const bool want = k == 0 ? false : k == 9 ? true : bool((v >> (k - 1)) & 1);
        g_b.rxStep(t0 + c * uint32_t(k) + c / 2);
        TEST_ASSERT_EQUAL_MESSAGE(want, g_b.rxLevel(), "cell");
        TEST_ASSERT_TRUE(g_b.rxBusy());
    }
    TEST_ASSERT_FALSE(g_b.rxStep(t0 + 10 * c));
    TEST_ASSERT_TRUE(g_b.rxLevel());
    TEST_ASSERT_EQUAL_UINT32(1, g_b.rxBytes());
}

// The next byte starts as the stop bit ends: one stop bit between bytes.
void test_rx_framer_back_to_back()
{
    g_b.setBaud(1200);
    const uint8_t two[] = {0x00, 0x00};
    g_b.rxPush(two, 2);
    TEST_ASSERT_TRUE(g_b.rxStart(0));
    const uint32_t c = g_b.cell();
    g_b.rxStep(9 * c + c / 2);
    TEST_ASSERT_TRUE(g_b.rxLevel());            // stop bit
    TEST_ASSERT_TRUE(g_b.rxStep(10 * c + c / 2));
    TEST_ASSERT_FALSE(g_b.rxLevel());           // the second start bit, at once
    g_b.rxStep(19 * c + c / 2);
    TEST_ASSERT_TRUE(g_b.rxLevel());
    TEST_ASSERT_FALSE(g_b.rxStep(20 * c));
    TEST_ASSERT_EQUAL_UINT32(2, g_b.rxBytes());
}

void test_rx_push_drops_what_does_not_fit()
{
    uint8_t buf[300];
    for (int i = 0; i < 300; i++) buf[i] = uint8_t(i);
    TEST_ASSERT_EQUAL(256, int(g_b.rxPush(buf, 300)));
    TEST_ASSERT_EQUAL_UINT32(44, g_b.rxDropped());
    TEST_ASSERT_EQUAL(0, int(g_b.rxSpace()));
    TEST_ASSERT_EQUAL(0, int(g_b.rxPush(buf, 1)));
    TEST_ASSERT_EQUAL_UINT32(45, g_b.rxDropped());
}

// --- on the machine ----------------------------------------------------------------------

// PIA1 PB with CRB selecting the data register.
static uint8_t pia1Pb()
{
    g_m.write(0xFF23, 0x04);
    return g_m.read(0xFF22);
}

void test_modes_set_pb0()
{
    g_m.setSerial(SerialMode::Off, 600);
    TEST_ASSERT_EQUAL_HEX8(0x00, pia1Pb() & 0x01);
    g_m.setSerial(SerialMode::Printer, 600);
    TEST_ASSERT_EQUAL_HEX8(0x00, pia1Pb() & 0x01);
    g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(0x00, pia1Pb() & 0x01);
    g_m.setSerial(SerialMode::Terminal, 600);
    TEST_ASSERT_EQUAL_HEX8(0x01, pia1Pb() & 0x01);
    g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(0x01, pia1Pb() & 0x01);
    g_m.reset(false);
    TEST_ASSERT_EQUAL_HEX8(0x01, pia1Pb() & 0x01);
    // RAMSZ (PB2) still follows PIA0 PB6 beside it.
    g_m.write(0xFF03, 0x00);                    // PIA0 B: DDR all out, then PB6 high
    g_m.write(0xFF02, 0xFF);
    g_m.write(0xFF03, 0x04);
    g_m.write(0xFF02, 0x40);
    TEST_ASSERT_EQUAL_HEX8(0x05, pia1Pb() & 0x05);
    g_m.setSerial(SerialMode::Off, 600);
    TEST_ASSERT_EQUAL_HEX8(0x04, pia1Pb() & 0x05);
}

// A tiny 6809 assembler: bytes, labels and 8-bit relative branches, for programs at $8000.
struct Asm {
    std::vector<uint8_t> code;
    std::map<std::string, int> labels;
    std::vector<std::pair<int, std::string>> fix;
    Asm& b(std::initializer_list<int> bytes) { for (int v : bytes) code.push_back(uint8_t(v)); return *this; }
    Asm& w(uint16_t v) { code.push_back(uint8_t(v >> 8)); code.push_back(uint8_t(v)); return *this; }
    Asm& label(const char* n) { labels[n] = int(code.size()); return *this; }
    Asm& br(int op, const char* n) { code.push_back(uint8_t(op)); fix.push_back({int(code.size()), n}); code.push_back(0); return *this; }
    void install()
    {
        for (auto& f : fix) {
            const int rel = labels.at(f.second) - (f.first + 1);
            TEST_ASSERT_TRUE(rel >= -128 && rel <= 127);
            code[size_t(f.first)] = uint8_t(int8_t(rel));
        }
        memcpy(g_rom, code.data(), code.size());
    }
};
enum : int { BRA = 0x20, BNE = 0x26, BCS = 0x25, BSR = 0x8D };

// Common set-up: stack, PIA1 A with PA1 an output high (as BASIC's DDR $FE, then data), PB's
// data register, optionally the fast rate. The DDR write before the data makes the glitch
// BASIC makes.
static void prologue(Asm& a, bool fast)
{
    a.b({0x10, 0xCE}).w(0x1000);                // LDS #$1000
    a.b({0x86, 0xFE, 0xB7, 0xFF, 0x20});        // LDA #$FE; STA $FF20 (DDR)
    a.b({0x86, 0x04, 0xB7, 0xFF, 0x21});        // LDA #$04; STA $FF21
    a.b({0x86, 0x02, 0xB7, 0xFF, 0x20});        // LDA #$02; STA $FF20 (mark)
    a.b({0x86, 0x04, 0xB7, 0xFF, 0x23});        // LDA #$04; STA $FF23
    if (fast) a.b({0xB7, 0xFF, 0xD9});          // STA $FFD9
}

// delay: LDY count; loop LEAY -1,Y / BNE: 6 + 8n + RTS 5, plus the caller's BSR 7.
static void delayRoutine(Asm& a, const char* name, uint16_t countAt)
{
    a.label(name).b({0x10, 0xBE}).w(countAt);   // LDY countAt
    std::string loop = std::string(name) + "_l";
    a.labels[loop] = int(a.code.size());
    a.b({0x31, 0x3F});                          // LEAY -1,Y
    a.code.push_back(BNE);
    a.code.push_back(uint8_t(int8_t(a.labels[loop] - int(a.code.size() + 1))));
    a.b({0x39});                                // RTS
}

static void put16(uint16_t addr, uint16_t v)
{
    g_blocks[0x38][addr] = uint8_t(v >> 8);
    g_blocks[0x38][addr + 1] = uint8_t(v);
}

// Sends count bytes from $0400, 8N1. A data bit's loop is 41 + 8n cycles.
static void txProgram(const uint8_t* bytes, int count, uint32_t baud, bool fast)
{
    Asm a;
    prologue(a, fast);
    a.b({0x8E}).w(0x0400);                      // LDX #$0400
    a.label("next").b({0xA6, 0x80});            // LDA ,X+
    a.br(BSR, "send");
    a.b({0x7A, 0x03, 0xFF});                    // DEC $03FF
    a.br(BNE, "next");
    a.label("done").br(BRA, "done");
    a.label("send").b({0x5F, 0xF7, 0xFF, 0x20}); // CLRB; STB $FF20 (start bit)
    a.br(BSR, "delay");
    a.b({0xC6, 0x08, 0xF7, 0x03, 0xFE});        // LDB #8; STB $03FE
    a.label("bit").b({0x44, 0xC6, 0x00, 0x59, 0x58});  // LSRA; LDB #0; ROLB; ASLB
    a.b({0xF7, 0xFF, 0x20});                    // STB $FF20
    a.br(BSR, "delay");
    a.b({0x7A, 0x03, 0xFE});                    // DEC $03FE
    a.br(BNE, "bit");
    a.b({0xC6, 0x02, 0xF7, 0xFF, 0x20});        // LDB #2; STB $FF20 (stop bit)
    a.br(BSR, "delay");
    a.b({0x39});                                // RTS
    delayRoutine(a, "delay", 0x03FC);
    a.install();
    const double cellCycles = double(Bitbanger::kEClockHz) / baud * (fast ? 2 : 1);
    put16(0x03FC, uint16_t(std::lround((cellCycles - 41) / 8)));
    g_blocks[0x38][0x03FF] = uint8_t(count);
    memcpy(&g_blocks[0x38][0x0400], bytes, size_t(count));
}

static void runTx(uint32_t baud, bool fast)
{
    const uint8_t msg[] = {'H', 'e', 'l', 'l', 'o', 0x00, 0xFF, 0x55, 0xAA, '\r'};
    g_m.setSerial(SerialMode::Printer, baud);
    txProgram(msg, sizeof msg, baud, fast);
    g_m.loadRoms(g_rom, g_cart);
    g_m.reset(true);
    txProgram(msg, sizeof msg, baud, fast);     // the hard reset cleared RAM
    const int frames = int(sizeof msg * 10.0 * 60 / baud) + 10;
    for (int f = 0; f < frames; f++) g_m.runFrame();
    char m[48];
    snprintf(m, sizeof m, "baud %u fast %d", unsigned(baud), int(fast));
    TEST_ASSERT_EQUAL_MESSAGE(fast, g_m.gime.fastClock(), m);
    const std::string got = drainTx(g_m.serial);
    TEST_ASSERT_EQUAL_INT_MESSAGE(int(sizeof msg), int(got.size()), m);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(msg, got.data(), sizeof msg, m);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, feCount(), m);
}

void test_tx_program_600_and_2400_normal_clock()
{
    runTx(600, false);
    setUp();
    runTx(2400, false);
}

void test_tx_program_600_and_2400_fast_clock()
{
    runTx(600, true);
    setUp();
    runTx(2400, true);
}

// Off: the same program sends nothing anywhere.
void test_tx_off_ignores_txd()
{
    const uint8_t msg[] = {'X'};
    txProgram(msg, 1, 600, false);
    g_m.loadRoms(g_rom, g_cart);
    g_m.reset(true);
    txProgram(msg, 1, 600, false);
    for (int f = 0; f < 10; f++) g_m.runFrame();
    TEST_ASSERT_FALSE(g_m.serial.txPending());
    TEST_ASSERT_EQUAL_UINT32(0, txCount());
}

// The CPU's speed switches in the middle of a byte: the cell is E clocks, so a sender that
// halves its own loop as it doubles the rate keeps the byte. Here the switch is at the 4th data
// bit, and the delay count doubles with it.
void test_tx_speed_switch_mid_byte()
{
    Asm a;
    prologue(a, false);
    a.b({0x86, 0x55});                          // LDA #$55
    a.b({0x5F, 0xF7, 0xFF, 0x20});              // CLRB; STB $FF20 (start bit)
    a.br(BSR, "delay");
    a.b({0xC6, 0x08, 0xF7, 0x03, 0xFE});        // LDB #8; STB $03FE
    a.label("bit").b({0x44, 0xC6, 0x00, 0x59, 0x58});  // LSRA; LDB #0; ROLB; ASLB
    a.b({0xF7, 0xFF, 0x20});                    // STB $FF20
    a.b({0x7D, 0x03, 0xF0});                    // TST $03F0 (7 cycles)
    a.br(BNE, "keep");                          // 3
    a.b({0xF7, 0xFF, 0xD9});                    // STB $FFD9: the fast rate (5)
    a.b({0x10, 0xBE}).w(0x03FA);                // LDY $03FA (6)
    a.b({0x10, 0xBF}).w(0x03FC);                // STY $03FC (6)
    a.label("keep").b({0x7A, 0x03, 0xF0});      // DEC $03F0 (7)
    a.br(BSR, "delay");
    a.b({0x7A, 0x03, 0xFE});                    // DEC $03FE
    a.br(BNE, "bit");
    a.b({0xC6, 0x02, 0xF7, 0xFF, 0x20});        // LDB #2; STB $FF20 (stop bit)
    a.br(BSR, "delay");
    a.label("done").br(BRA, "done");
    delayRoutine(a, "delay", 0x03FC);
    a.install();
    g_m.setSerial(SerialMode::Printer, 600);
    g_m.loadRoms(g_rom, g_cart);
    g_m.reset(true);
    // 600 baud: 1491.5 cycles a cell normal, 2983 fast. The loop's extra 17 (TST, BNE, DEC)
    // come out of the delay.
    put16(0x03FC, uint16_t(std::lround((1491.5 - 41 - 17) / 8)));
    put16(0x03FA, uint16_t(std::lround((2983.0 - 41 - 17) / 8)));
    g_blocks[0x38][0x03F0] = 4;
    for (int f = 0; f < 4; f++) g_m.runFrame();
    TEST_ASSERT_TRUE(g_m.gime.fastClock());
    TEST_ASSERT_EQUAL_STRING("U", drainTx(g_m.serial).c_str());
    TEST_ASSERT_EQUAL_UINT32(0, feCount());
}

// Receives count bytes into $0500. Waits for the start bit's edge as BASIC does, then half a
// cell, then a cell a bit. A bit's loop is 42 + 8n cycles.
static void rxProgram(int count, uint32_t baud)
{
    Asm a;
    prologue(a, false);
    a.b({0x8E}).w(0x0500);                      // LDX #$0500
    a.label("wait").b({0xB6, 0xFF, 0x22, 0x44});  // LDA $FF22; LSRA
    a.br(BCS, "wait");
    a.br(BSR, "half");
    a.b({0xC6, 0x08, 0xF7, 0x03, 0xFE});        // LDB #8; STB $03FE
    a.label("bit").br(BSR, "full");
    a.b({0xB6, 0xFF, 0x22, 0x44});              // LDA $FF22; LSRA
    a.b({0x76, 0x03, 0xF8});                    // ROR $03F8
    a.b({0x7A, 0x03, 0xFE});                    // DEC $03FE
    a.br(BNE, "bit");
    a.br(BSR, "full");                          // into the stop bit
    a.b({0xB6, 0x03, 0xF8, 0xA7, 0x80});        // LDA $03F8; STA ,X+
    a.b({0x7A, 0x03, 0xFF});                    // DEC $03FF
    a.br(BNE, "wait");
    a.label("done").br(BRA, "done");
    delayRoutine(a, "full", 0x03FC);
    delayRoutine(a, "half", 0x03FA);
    a.install();
    const double cell = double(Bitbanger::kEClockHz) / baud;
    put16(0x03FC, uint16_t(std::lround((cell - 42) / 8)));
    put16(0x03FA, uint16_t(std::lround((cell / 2 - 18 - 10) / 8)));
    g_blocks[0x38][0x03FF] = uint8_t(count);
}

static void runRx(uint32_t baud)
{
    std::vector<uint8_t> msg = {'H', 'i', 0x00, 0xFF, 0x55, 0xAA, 0x0D};
    for (int i = 0; i < 16; i++) msg.push_back(uint8_t(i * 17 + 3));
    g_m.setSerial(SerialMode::Terminal, baud);
    rxProgram(int(msg.size()), baud);
    g_m.loadRoms(g_rom, g_cart);
    g_m.reset(true);
    rxProgram(int(msg.size()), baud);
    for (int f = 0; f < 3; f++) g_m.runFrame();  // the program is waiting
    TEST_ASSERT_EQUAL(int(msg.size()), int(g_m.serial.rxPush(msg.data(), msg.size())));
    const int frames = int(msg.size() * 10.0 * 60 / baud) + 10;
    for (int f = 0; f < frames; f++) g_m.runFrame();
    char m[32];
    snprintf(m, sizeof m, "baud %u", unsigned(baud));
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0, g_blocks[0x38][0x03FF], m);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(msg.data(), &g_blocks[0x38][0x0500], msg.size(), m);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(uint32_t(msg.size()), rxCount(), m);
    TEST_ASSERT_FALSE_MESSAGE(g_m.serial.rxBusy(), m);
}

void test_rx_program_600()
{
    runRx(600);
}

void test_rx_program_2400()
{
    runRx(2400);
}

// A reset in the middle of an rx byte: the line goes back to idle, the rest of the ring stays
// and is sent after.
void test_reset_drops_the_frame_keeps_the_ring()
{
    g_m.setSerial(SerialMode::Terminal, 300);
    const uint8_t two[] = {0x00, 0x42};
    g_m.serial.rxPush(two, 2);
    g_m.runFrame();                             // a 300-baud frame is ~2 frames long
    TEST_ASSERT_TRUE(g_m.serial.rxBusy());
    g_m.reset(false);
    TEST_ASSERT_FALSE(g_m.serial.rxBusy());
    TEST_ASSERT_EQUAL_HEX8(0x01, pia1Pb() & 0x01);
    TEST_ASSERT_TRUE(g_m.serial.rxWaiting());
    g_m.runFrame();
    TEST_ASSERT_TRUE(g_m.serial.rxBusy());
    TEST_ASSERT_EQUAL_UINT32(2, rxCount());
    for (int f = 0; f < 4; f++) g_m.runFrame();
    TEST_ASSERT_FALSE(g_m.serial.rxBusy());
}

// Terminal -> Off with a frame in flight each way: both stop at once, PB0 reads 0, nothing is
// decoded or counted, and the rx ring keeps what is waiting; back to Terminal, it is sent.
void test_terminal_to_off_mid_frame()
{
    const uint8_t two[] = {0x41, 0x42};
    g_m.setSerial(SerialMode::Terminal, 300);
    // A TX frame too: TXD low through PA (DDR $FE, data register, PA1 = 0).
    g_m.write(0xFF20, 0xFE);
    g_m.write(0xFF21, 0x04);
    g_m.write(0xFF20, 0x02);
    g_m.runFrame();
    g_m.write(0xFF20, 0x00);
    g_m.serial.rxPush(two, 2);
    g_m.runFrame();                             // a 300-baud frame is ~2 frames long
    TEST_ASSERT_TRUE(g_m.serial.rxBusy());
    TEST_ASSERT_TRUE(g_m.serial.txBusy());
    TEST_ASSERT_EQUAL_UINT32(1, rxCount());
    g_m.setSerial(SerialMode::Off, 300);
    TEST_ASSERT_FALSE(g_m.serial.rxBusy());
    TEST_ASSERT_FALSE(g_m.serial.txBusy());
    TEST_ASSERT_EQUAL_HEX8(0x00, pia1Pb() & 0x01);
    for (int f = 0; f < 6; f++) g_m.runFrame();
    TEST_ASSERT_EQUAL_HEX8(0x00, pia1Pb() & 0x01);
    TEST_ASSERT_EQUAL_UINT32(1, rxCount());
    TEST_ASSERT_EQUAL_UINT32(0, txCount());
    TEST_ASSERT_EQUAL_UINT32(0, feCount());
    TEST_ASSERT_TRUE(g_m.serial.rxWaiting());
    g_m.setSerial(SerialMode::Terminal, 300);
    for (int f = 0; f < 6; f++) g_m.runFrame();
    TEST_ASSERT_EQUAL_UINT32(2, rxCount());
    TEST_ASSERT_FALSE(g_m.serial.rxBusy());
    TEST_ASSERT_FALSE(g_m.serial.rxWaiting());
}

// The sound note's cycle counts from the line's start while rxPieces runs the line in pieces: a
// DAC square wave keeps its edges' place inside the line (test_coco3's
// test_sound_edges_keep_their_place_inside_a_line) with rx frames in flight all along.
void test_sound_edges_keep_their_place_while_rx_splits_lines()
{
    const uint8_t prog[] = {
        0x86, 0xFE, 0xB7, 0xFF, 0x20,           // LDA #$FE; STA $FF20 (DDR, CRA 0 after reset)
        0x86, 0x04, 0xB7, 0xFF, 0x21,           // LDA #$04; STA $FF21
        0x86, 0xFC,                             // loop: LDA #$FC
        0xB7, 0xFF, 0x20,                       // STA $FF20
        0xC6, 77,                               // LDB #77
        0x5A, 0x26, 0xFD,                       // DECB, BNE *-1
        0x86, 0x00,                             // LDA #0
        0xB7, 0xFF, 0x20,                       // STA $FF20
        0xC6, 77,                               // LDB #77
        0x5A, 0x26, 0xFD,                       // DECB, BNE *-1
        0x20, 0xEA,                             // BRA loop
    };
    memcpy(g_rom, prog, sizeof prog);
    g_m.setSerial(SerialMode::Terminal, 9600);
    g_m.loadRoms(g_rom, g_cart);
    g_m.reset(true);
    g_m.write(0xFF01, 0x34);                    // mux: the DAC
    g_m.write(0xFF03, 0x34);
    g_m.write(0xFF23, 0x3C);                    // sound on
    uint8_t fill[256];
    memset(fill, 0x55, sizeof fill);
    g_m.serial.rxPush(fill, g_m.serial.rxSpace());
    g_m.runFrame();
    uint8_t smp;
    while (g_m.audio.pop(smp)) {}
    std::vector<uint8_t> out;
    for (int f = 0; f < 30; f++) {
        g_m.serial.rxPush(fill, g_m.serial.rxSpace());
        g_m.runFrame();
        TEST_ASSERT_TRUE(g_m.serial.rxBusy());
        while (g_m.audio.pop(smp)) out.push_back(smp);
    }
    TEST_ASSERT_GREATER_THAN_UINT32(480, rxCount());   // 16 bytes a frame at 9600
    std::vector<double> edges;
    for (size_t i = 1; i + 1 < out.size(); i++)
        if (out[i - 1] == 0 && out[i] != 0) edges.push_back(double(i) + 2.0 - (out[i] + out[i + 1]) / 252.0);
    TEST_ASSERT_GREATER_THAN_size_t(400, edges.size());
    double sum = 0, sq = 0;
    const size_t n = edges.size() - 1;
    for (size_t i = 0; i < n; i++) sum += edges[i + 1] - edges[i];
    const double mean = sum / double(n);
    for (size_t i = 0; i < n; i++) sq += (edges[i + 1] - edges[i] - mean) * (edges[i + 1] - edges[i] - mean);
    const double rms = sqrt(sq / double(n));
    char msg[80];
    snprintf(msg, sizeof msg, "period %.3f lines, rms %.3f", mean, rms);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.02f, 791.0f / 56.875f, float(mean), msg);
    TEST_ASSERT_TRUE_MESSAGE(rms < 0.05, msg);
}

// --- Color BASIC (coco3.rom) -------------------------------------------------------------

static bool readRom(const std::string& path, uint8_t* out, size_t len)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    const size_t n = fread(out, 1, len, f);
    fclose(f);
    return n == len;
}

static std::string screenText(int row)
{
    std::string out;
    for (int x = 0; x < 32; x++) {
        const uint8_t c = g_m.mem.readPhys(0x70400 + row * 32 + x);
        char ch = ' ';
        if (c >= 0x40 && c < 0x60) ch = char(c);
        else if (c >= 0x61 && c < 0x80) ch = char(c - 0x40);
        out += ch;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

static std::string screenAll()
{
    std::string all;
    for (int r = 0; r < 16; r++) all += screenText(r) + "\n";
    return all;
}

static std::string lastRow()
{
    for (int r = 15; r >= 0; r--) {
        std::string t = screenText(r);
        if (!t.empty()) return t;
    }
    return "";
}

static void tapKey(CocoKey k, bool shift)
{
    if (shift) g_m.keys.press(CocoKey::SHIFT);
    g_m.keys.press(k);
    for (int f = 0; f < 6; f++) g_m.runFrame();
    g_m.keys.release(k);
    if (shift) g_m.keys.release(CocoKey::SHIFT);
    for (int f = 0; f < 6; f++) g_m.runFrame();
}

static void typeText(const char* text)
{
    for (const char* p = text; *p; p++) {
        const char c = *p;
        if (c >= 'A' && c <= 'Z') tapKey(CocoKey(uint8_t(CocoKey::A) + (c - 'A')), false);
        else if (c >= '0' && c <= '9') tapKey(CocoKey(uint8_t(CocoKey::K0) + (c - '0')), false);
        else if (c == ' ') tapKey(CocoKey::SPACE, false);
        else if (c == '\n') tapKey(CocoKey::ENTER, false);
        else if (c == '"') tapKey(CocoKey::K2, true);
        else if (c == '#') tapKey(CocoKey::K3, true);
        else if (c == '-') tapKey(CocoKey::MINUS, false);
        else if (c == ',') tapKey(CocoKey::COMMA, false);
        else TEST_FAIL_MESSAGE("typeText: no key for that character");
    }
}

static bool waitOk(int maxFrames)
{
    for (int f = 0; f < maxFrames; f++) {
        g_m.runFrame();
        if (lastRow() == "OK") return true;
    }
    return false;
}

static void bootBasic(SerialMode mode)
{
    const char* dir = getenv("COCO_ROMS");
    if (!dir) TEST_IGNORE_MESSAGE("COCO_ROMS not set");
    static uint8_t coco3[0x8000];
    TEST_ASSERT_TRUE_MESSAGE(readRom(std::string(dir) + "/coco3.rom", coco3, sizeof coco3), "coco3.rom");
    g_m.setSerial(mode, 600);                   // BASIC's default rate
    g_m.loadRoms(coco3, nullptr);
    g_m.reset(true);
    for (int f = 0; f < 120; f++) g_m.runFrame();
    TEST_ASSERT_EQUAL_STRING_MESSAGE("OK", lastRow().c_str(), screenAll().c_str());
}

void test_basic_print_to_the_printer()
{
    bootBasic(SerialMode::Printer);
    TEST_ASSERT_EQUAL_STRING("", drainTx(g_m.serial).c_str());     // nothing from the boot
    typeText("PRINT#-2,\"HELLO\"\n");
    TEST_ASSERT_TRUE_MESSAGE(waitOk(600), screenAll().c_str());
    TEST_ASSERT_EQUAL_STRING("HELLO\r", drainTx(g_m.serial).c_str());
    TEST_ASSERT_EQUAL_UINT32(0, feCount());
}

void test_basic_llist()
{
    bootBasic(SerialMode::Printer);
    typeText("10 PRINT 1\n20 END\n");
    typeText("LLIST\n");
    TEST_ASSERT_TRUE_MESSAGE(waitOk(600), screenAll().c_str());
    TEST_ASSERT_EQUAL_STRING("10 PRINT 1\r20 END\r", drainTx(g_m.serial).c_str());
    TEST_ASSERT_EQUAL_UINT32(0, feCount());
}

// Terminal mode with nothing on RXD: it idles at 1, "busy" to BASIC's printer loop, which
// waits as on the real machine.
void test_basic_print_waits_in_terminal_mode()
{
    bootBasic(SerialMode::Terminal);
    typeText("PRINT#-2,\"HELLO\"\n");
    TEST_ASSERT_FALSE_MESSAGE(waitOk(300), screenAll().c_str());
    TEST_ASSERT_FALSE(g_m.serial.txPending());
    TEST_ASSERT_EQUAL_UINT32(0, txCount());
}

// Off: today's machine. PB0 reads 0 so BASIC's loop doesn't wait, and nothing is decoded.
void test_basic_print_with_the_port_off()
{
    bootBasic(SerialMode::Off);
    typeText("PRINT#-2,\"HELLO\"\n");
    TEST_ASSERT_TRUE_MESSAGE(waitOk(600), screenAll().c_str());
    TEST_ASSERT_EQUAL_UINT32(0, txCount());
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_decoder_all_bytes_300_600_9600_normal_clock);
    RUN_TEST(test_decoder_all_bytes_300_600_9600_fast_clock);
    RUN_TEST(test_decoder_jitter_of_a_tenth_of_a_cell);
    RUN_TEST(test_decoder_framing_error_drops_the_byte_and_recovers);
    RUN_TEST(test_decoder_ignores_a_glitch);
    RUN_TEST(test_decoder_glitch_boundary_at_mid_start);
    RUN_TEST(test_decoder_ignores_a_non_edge);
    RUN_TEST(test_baud_change_mid_frame);
    RUN_TEST(test_decoder_poll_finishes_a_frame_with_no_more_edges);
    RUN_TEST(test_decoder_full_tx_ring_drops_and_counts);
    RUN_TEST(test_decoder_time_wraps);
    RUN_TEST(test_rx_framer_levels_mid_cell);
    RUN_TEST(test_rx_framer_back_to_back);
    RUN_TEST(test_rx_push_drops_what_does_not_fit);
    RUN_TEST(test_modes_set_pb0);
    RUN_TEST(test_tx_program_600_and_2400_normal_clock);
    RUN_TEST(test_tx_program_600_and_2400_fast_clock);
    RUN_TEST(test_tx_off_ignores_txd);
    RUN_TEST(test_tx_speed_switch_mid_byte);
    RUN_TEST(test_rx_program_600);
    RUN_TEST(test_rx_program_2400);
    RUN_TEST(test_reset_drops_the_frame_keeps_the_ring);
    RUN_TEST(test_terminal_to_off_mid_frame);
    RUN_TEST(test_sound_edges_keep_their_place_while_rx_splits_lines);
    RUN_TEST(test_basic_print_to_the_printer);
    RUN_TEST(test_basic_llist);
    RUN_TEST(test_basic_print_waits_in_terminal_mode);
    RUN_TEST(test_basic_print_with_the_port_off);
    return UNITY_END();
}
