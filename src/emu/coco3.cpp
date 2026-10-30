// license:BSD-3-Clause
// copyright-holders:Nathan Woods, reyco
#include "emu/coco3.h"
#include <cstring>

namespace emu {

EMU_CPU6809_RUNNER(runCoco3Cpu, Coco3)

namespace {
// MAME mc6847.cpp / gime.cpp: FS falls on line 25+192+26+1 and rises one line
// before the end of the 6-line retrace, in the numbering where line 0 is the
// first line of the top border and the bottom border starts at 25+192.
constexpr int kFsFallLine = 244;
constexpr int kFsRiseLine = 248;
}

Coco3::Coco3() : gime(mem), cpu(*this)
{
    pia0.ctx = pia1.ctx = this;
    pia0.onPaWrite = onPia0Port;
    pia0.onPbWrite = onPia0Port;
    pia0.onCa2 = onPia0Ca2;
    pia0.onCb2 = onPia0Cb2;
    pia1.onPaWrite = onPia1Pa;
    pia1.onPbWrite = onPia1Pb;
    pia1.onCb2 = onPia1Cb2;
}

void Coco3::attachRam(int block, uint8_t* p) { mem.attachBlock(block, p); }

void Coco3::loadRoms(const uint8_t* coco3, const uint8_t* disk)
{
    mem.loadRoms(coco3, disk, disk ? 0x2000 : 0);
    // MAME floating_bus_read(): the byte at $FFFF, except that LDA ,X style
    // reads see the next opcode. That exception is not modelled.
    gime.setFloatingBus(mem.romVector(0xFFFF));
}

void Coco3::reset(bool hard)
{
    if (hard) {
        for (uint32_t b = 0; b < kBlockCount; b++) memset(mem.blockPtr(int(b)), 0x00, kBlockSize);
    }
    gime.reset();
    pia0.reset();
    pia1.reset();
    // Line 0 of a frame: both syncs idle high. Keeps the first FS fall an edge.
    pia0.setCa1(true);
    pia0.setCb1(true);

    // Pia6821::reset() fires no callbacks. What MAME's handlers are left with:
    // PIA reset drives PA high and CA2 high; CB2 gets no handler call, so the
    // mux keeps a1 = 0 and an uninhibited sound selector (mc14529 device_reset).
    pia0.setPaInput(0xFF);
    pia1.setPaInput(0xFF);              // pia1_pa_r with no cassette
    dac_ = uint8_t(pia1.paOutput() >> 2);
    muxAddr_ = 0x01;
    muxOut_ = 0;
    soundEnable_ = true;
    singleBit_ = false;
    prevAnyPressed_ = false;
    accum_ = 0;
    refreshPia0Inputs();

    syncIrqLines();
    cpu.reset();
}

// --------------------------------------------------------------------------
//  Wiring
// --------------------------------------------------------------------------

EMU_HOT void Coco3::syncIrqLines()
{
    cpu.setIrq(pia0.irqA() || pia0.irqB() || gime.irq());
    cpu.setFirq(pia1.irqA() || pia1.irqB() || gime.firq());
}

EMU_HOT void Coco3::updateComparator()
{
    comparatorBit_ = joyComparator(dac_, joy.axis[muxAddr_]) ? 0x80 : 0;
}

EMU_HOT void Coco3::refreshPia0Inputs()
{
    // Pins the PIA does not drive read high (MAME: tspb_handler is 0xFF).
    const uint8_t pa = uint8_t((pia0.paOutput() & pia0.ddrA()) | ~pia0.ddrA());
    const uint8_t pb = uint8_t(pia0.pbOutput() | ~pia0.ddrB());
    const ScanResult scan = scanMatrix(keys, pa, pb, joy.buttons);

    pia0PaScan_ = scan.paIn;
    refreshComparator();
    pia0.setPbInput(scan.pbIn);
    // MAME pia1_pb_r: RAMSZ, with more than 32K fitted, follows PIA0 PB6.
    pia1.setPbInput((pb & 0x40) ? 0x04 : 0x00);

    if (scan.anyPressed != prevAnyPressed_) {
        prevAnyPressed_ = scan.anyPressed;
        gime.keyboardEdge();
    }
}

// MAME pia0_pa7_w: the DAC and the mux only move the comparator, on top of the
// PA buffer the last scan left.
EMU_HOT void Coco3::refreshComparator()
{
    updateComparator();
    pia0.setPaInput(uint8_t(pia0PaScan_ | comparatorBit_));
}

void Coco3::onPia0Port(void* self, uint8_t) { static_cast<Coco3*>(self)->refreshPia0Inputs(); }

void Coco3::onPia0Ca2(void* self, bool level)
{
    auto* m = static_cast<Coco3*>(self);
    m->muxAddr_ = uint8_t((m->muxAddr_ & 2) | (level ? 1 : 0));
    m->refreshComparator();
}

void Coco3::onPia0Cb2(void* self, bool level)
{
    auto* m = static_cast<Coco3*>(self);
    m->muxAddr_ = uint8_t((m->muxAddr_ & 1) | (level ? 2 : 0));
    m->refreshComparator();
}

void Coco3::onPia1Pa(void* self, uint8_t v)
{
    auto* m = static_cast<Coco3*>(self);
    m->dac_ = uint8_t(v >> 2);
    m->refreshComparator();
}

void Coco3::onPia1Pb(void* self, uint8_t v) { static_cast<Coco3*>(self)->singleBit_ = v & 0x02; }
void Coco3::onPia1Cb2(void* self, bool level) { static_cast<Coco3*>(self)->soundEnable_ = level; }

// --------------------------------------------------------------------------
//  Bus: $FE00-$FFFF (MAME coco3.cpp coco3_mem)
// --------------------------------------------------------------------------

EMU_HOT uint8_t Coco3::readHigh(uint16_t a)
{
    if (a < 0xFF00) {
        if (gime.constPage()) return mem.blockPtr(0x3F)[0x1E00 | (a & 0xFF)];
        return mem.read(a);
    }
    if (a >= 0xFFE0) return mem.romVector(a);

    uint8_t v;
    if (a >= 0xFF90)      v = gime.read(a);
    else if (a < 0xFF10)  v = pia0.read(a & 3);
    else if (a >= 0xFF20 && a < 0xFF30) v = pia1.read(a & 3);
    else                  return mem.romVector(0xFFFF);   // floating; FDC comes in Task 14
    syncIrqLines();                                       // reads acknowledge interrupts
    return v;
}

EMU_HOT void Coco3::writeHigh(uint16_t a, uint8_t v)
{
    if (a < 0xFF00) {
        if (gime.constPage()) mem.blockPtr(0x3F)[0x1E00 | (a & 0xFF)] = v;
        else mem.write(a, v);
        return;
    }
    if (a >= 0xFFE0) return;

    if (a >= 0xFF90)      gime.write(a, v);
    else if (a < 0xFF10)  pia0.write(a & 3, v);
    else if (a >= 0xFF20 && a < 0xFF30) pia1.write(a & 3, v);
    else return;                                          // FDC comes in Task 14
    syncIrqLines();
}

// --------------------------------------------------------------------------
//  Frame
// --------------------------------------------------------------------------

EMU_HOT void Coco3::pushSample()
{
    // MAME coco12.cpp coco_sound(), mc14529.cpp: the DAC reaches the speaker
    // through channel 0 of the mux. Channels 1-3 are cassette, cartridge SND
    // and ground: silent here. CB2 low inhibits the selector, which then holds
    // its last value. The single-bit output is wired to the speaker directly.
    if (soundEnable_) muxOut_ = muxAddr_ == 0 ? uint8_t(dac_ << 2) : 0;
    const unsigned s = muxOut_ + (singleBit_ ? 0xFCu : 0u);
    audio.push(s > 0xFF ? 0xFF : uint8_t(s));             // dropped when full
}

EMU_HOT void Coco3::runFrame()
{
    uint32_t total = 0;
    for (int line = 0; line < kLinesPerFrame; line++) {
        accum_ += int32_t(gime.fastClock() ? kCyclesPerLineFast : kCyclesPerLineNormal);
        const int budget = accum_ >> 16;
        if (budget > 0) {
            const int used = runCoco3Cpu(cpu, budget);
            accum_ -= int32_t(used) * 0x10000;
            total += uint32_t(used);
        }

        // MAME records the line on HS rising, then steps to the next one.
        if (line < kVisibleLines) {
            const uint8_t vdgBits = pia1.pbLatch();
            gime.recordLine(line, video.backLines()[line], vdgBits);
            gime.advanceVideoLine(vdgBits);
        }

        // The bottom border starts on the next line (MAME enter_bottom_border).
        gime.lineTick(true, line + 1 == gime.vblankStartLine());
        pia0.setCa1(false);
        pia0.setCa1(true);
        if (line == kFsFallLine) pia0.setCb1(false);
        else if (line == kFsRiseLine) pia0.setCb1(true);

        refreshPia0Inputs();
        syncIrqLines();
        pushSample();
    }
    gime.newFrame();
    video.publish();
    cpuCyclesLastFrame = total;
    frameCount++;
}

} // namespace emu
