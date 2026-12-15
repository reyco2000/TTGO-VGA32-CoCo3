// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/coco3.cpp
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  CoCo 3 machine: bus decode and device wiring, after MAME mame/trs/coco3.cpp,
//  coco3_m.cpp and coco.cpp.
// ============================================================================
#include "emu/coco3.h"
#include <cstring>
#include "emu/vhd.h"
#include "emu/wd1793.h"

namespace emu {

EMU_CPU6809_RUNNER(runCoco3Cpu, Coco3)
EMU_CPU6309_EXT(runCoco3Cpu6309, Coco3)

namespace {
// MAME mc6847.cpp / gime.cpp: FS falls on line 25+192+26+1 and rises one line
// before the end of the 6-line retrace, in the numbering where line 0 is the
// first line of the top border and the bottom border starts at 25+192.
constexpr int kFsFallLine = 244;
constexpr int kFsRiseLine = 248;
// The drive's clock does not follow the GIME's speed: one line is always this
// many E clocks for the FDC, at either rate.
constexpr int kFdcCyclesPerLine = 57;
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
    cpu.setCycleNoteHandler(onSoundNote, this);
    cpu.setExt6309(runCoco3Cpu6309);   // the 6309 extension in IRAM too; setCpuModel() picks the model
}

void Coco3::attachRam(int block, uint8_t* p) { mem.attachBlock(block, p); }

void Coco3::loadRoms(const uint8_t* coco3, const uint8_t* disk)
{
    mem.loadRoms(coco3, disk, disk ? 0x2000 : 0);
    // MAME floating_bus_read(): the byte at $FFFF, except that LDA ,X style
    // reads see the next opcode. That exception is not modelled.
    gime.setFloatingBus(mem.romVector(0xFFFF));
}

void Coco3::attachPak(const uint8_t* image, uint32_t size, PakKind kind)
{
    mem.attachPak(image, size, kind);
    pakIn_ = mem.pakKind() != PakKind::None;
    if (pakIn_) fdc = nullptr;
}

// MAME cococart.cpp set_line for line_value::Q, with the CART line's delay of 0: each step
// flips the line and, while q_count++ < 4, sets a timer for the next, so 5 flips back to back
// (the line ends inverted), from the pak's device_reset and from every write to $FF20-$FF2F
// (coco.cpp ff20_write -> twiddle_q_lines, which zeroes q_count). Each flip is cart_w: PIA1
// CB1 and the GIME's EI0 (coco3_m.cpp). Here the flips are all at the write, not 5 timer
// callbacks after it: a zero-delay timer ends MAME's timeslice, so they fire once the writing
// instruction is done, and the PIA's and the GIME's flags are the same when the next one
// looks. Nothing runs per cycle. One instruction that writes twice (STD $FF22) gives 6 flips in
// MAME, whose two chains share q_count, and 10 here; both are even, so the final level, the
// CB1 flag and EI0 come out the same.
void Coco3::twiddleCart()
{
    for (int q = 0; q < 5; q++) {
        cartLine_ = !cartLine_;
        pia1.setCb1(cartLine_);
        if (cartLine_) gime.cartEdge();
    }
}

void Coco3::attachVhd(Vhd* v)
{
    vhd_ = v;
    if (v) v->setBus(vhdRead, vhdWrite, this);
}

uint8_t Coco3::vhdRead(void* self, uint16_t a) { return static_cast<Coco3*>(self)->read(a); }
void Coco3::vhdWrite(void* self, uint16_t a, uint8_t v) { static_cast<Coco3*>(self)->write(a, v); }

void Coco3::reset(bool hard, ClearMode clear)
{
    if (hard) {
        // Only the size the machine now has: blocks past 512K are out of sight at 512K.
        // Task 27: 2 MB in one memset, 1.9 MB of it PSRAM, took 142 ms and left the VGA
        // interrupt ~430 late lines short of PSRAM, hence Spread from the running machine.
        mem.setBlockCount(ramBlocks_);
        clearPos_ = 0;
        clearEnd_ = mem.blockCount() * kBlockSize;
        if (clear == ClearMode::Now) {
            for (uint32_t b = 0; b < mem.blockCount(); b++) memset(mem.blockPtr(b), 0x00, kBlockSize);
            clearPos_ = clearEnd_;
        }
        hold_ = clearPos_ < clearEnd_ ? kHoldClear : 0;
        cpu.setModel(cpuModel_);        // cpu.reset() below applies it; a soft one re-applies the current model
    }
    gime.reset();
#ifdef GIME_TRACE
    trace.forget();
#endif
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
    muxOut_ = kAudioIdle;               // PA high is 0xFC on the DAC, but a1 = 0, a0 = 1 isn't the DAC
    soundEnable_ = true;
    singleBit_ = false;
    prevAnyPressed_ = false;
    accum_ = 0;
    soundNow_ = soundLevel();
    soundAt_ = 0;
    soundSum_ = 0;
    // The bitbanger: TXD is PA1, high now; a frame under way either side is dropped.
    txBits_ = uint8_t(pia1.paOutput() & txMask_);
    txEdge_ = false;
    serial.lineReset(txBits_ != 0 || !serialOn_);
    rxBusy_ = false;
    rxLevel_ = rxOn_ ? 1 : 0;
    pieceBase_ = 0;
    refreshPia0Inputs();

    // The pak's device_reset: bank 0 (coco_pak_banked), and the CART line set to Q.
    if (pakIn_) {
        fdc = nullptr;
        mem.setPakBank(0);
        twiddleCart();
    }

    // The cartridge lines first: the CPU keeps HALT's level through a reset.
    if (fdc) fdc->reset();
    fdcNmi_ = fdcHalt_ = false;
    cpu.setHalt(false);
    if (vhd_) vhd_->reset();            // a command in flight lets go of the CPU
    if (beckerOn_) becker.coreReset();  // a half-done DriveWire exchange is dropped
    hold_ &= uint8_t(~kHoldVhd);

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

// MAME coco_fdc.cpp update_lines, coco3.cpp: NMI goes to the CPU as an edge.
// HALT lets one more instruction finish, which is what stores the byte a
// `LDB $FF4B` just fetched. Falling, it releases at once, together with the NMI
// of the INTRQ that dropped it, so the CPU wakes into the handler.
EMU_HOT void Coco3::syncFdcLines()
{
    const bool halt = fdc->halt();
    if (halt != fdcHalt_) {
        fdcHalt_ = halt;
        if (halt) cpu.setHaltAfterNext();
        else cpu.setHalt(false);
    }
    const bool nmi = fdc->nmi();
    if (nmi && !fdcNmi_) cpu.pulseNmi();
    fdcNmi_ = nmi;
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
    // MAME pia1_pb_r: RAMSZ, with more than 32K fitted, follows PIA0 PB6; PB0 is RXD.
    pia1.setPbInput(uint8_t(((pb & 0x40) ? 0x04 : 0x00) | rxLevel_));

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
    m->cpu.requestCycleNote();
    m->refreshComparator();
}

void Coco3::onPia0Cb2(void* self, bool level)
{
    auto* m = static_cast<Coco3*>(self);
    m->muxAddr_ = uint8_t((m->muxAddr_ & 1) | (level ? 2 : 0));
    m->cpu.requestCycleNote();
    m->refreshComparator();
}

void Coco3::onPia1Pa(void* self, uint8_t v)
{
    auto* m = static_cast<Coco3*>(self);
    m->dac_ = uint8_t(v >> 2);
    m->cpu.requestCycleNote();
    m->refreshComparator();
    // MAME pia1_pa_w: PA1 is TXD. Its edge is timed by the cycle note just asked for (onSerialNote).
    // With the port off txMask_ is 0 and this never differs.
    const uint8_t tx = uint8_t(v & m->txMask_);
    if (__builtin_expect(tx != m->txBits_, 0)) {
        m->txBits_ = tx;
        m->txEdge_ = true;
    }
}

void Coco3::setSerial(SerialMode mode, uint32_t baud)
{
    serial.setMode(mode);
    serial.setBaud(baud);
    serialOn_ = mode != SerialMode::Off;
    rxOn_ = mode == SerialMode::Terminal;
    txMask_ = serialOn_ ? 0x02 : 0x00;
    txBits_ = uint8_t(pia1.paOutput() & txMask_);
    txEdge_ = false;
    serial.lineReset(txBits_ != 0 || !serialOn_);
    rxBusy_ = false;
    lineShift_ = gime.fastClock() ? 15 : 16;
    pieceBase_ = 0;
    cpu.setCycleNoteHandler(serialOn_ ? onSerialNote : onSoundNote, this);
    setRxLevel(rxOn_);
}

void Coco3::onPia1Pb(void* self, uint8_t v)
{
    auto* m = static_cast<Coco3*>(self);
    m->singleBit_ = v & 0x02;
    m->cpu.requestCycleNote();
}

void Coco3::onPia1Cb2(void* self, bool level)
{
    auto* m = static_cast<Coco3*>(self);
    m->soundEnable_ = level;
    m->cpu.requestCycleNote();
}

// --------------------------------------------------------------------------
//  Bus: $FE00-$FFFF (MAME coco3.cpp coco3_mem)
// --------------------------------------------------------------------------

// $FF40-$FF5F: MAME coco3_m.cpp ff40_read, cococart.cpp scs_read, coco_fdc.cpp
// scs_read. FF90 bit 2 gates the range. Only 8-11 read as anything but 0.
// MAME coco.cpp ff40_read: offsets 1-2 to the Becker port when it is on, before the cartridge.
EMU_HOT uint8_t Coco3::readScs(uint16_t a)
{
    if (!gime.spareChipSelect()) return 0;
    const unsigned off = a & 0x1F;
    if (__builtin_expect(beckerOn_, 0) && off - 1u < 2u) return beckerRead(off);
    if (!fdc || off < 8 || off > 11) return 0;
    const uint8_t v = fdc->read(uint8_t(off - 8));
    fdc->tick(0);
    syncFdcLines();
    return v;
}

// coco_fdc.cpp scs_write: 0-7 are all the latch, 8-11 the chip, the rest nothing.
// ff40_write: the Becker port's two first, as for reads; $FF41 (its status) ignores writes.
EMU_HOT void Coco3::writeScs(uint16_t a, uint8_t v)
{
    if (!gime.spareChipSelect()) return;
    const unsigned off = a & 0x1F;
    if (__builtin_expect(beckerOn_, 0) && off - 1u < 2u) {
        beckerWrite(off, v);
        return;
    }
    if (!fdc) {
        // coco_pak_banked scs_write: offset 0 is the bank. A plain pak or an empty slot
        // ignores the write.
        if (off == 0) mem.setPakBank(v);
        return;
    }
    if (off < 8) fdc->writeLatch(v);
    else if (off < 12) fdc->write(uint8_t(off - 8), v);
    else return;
    fdc->tick(0);
    syncFdcLines();
}

EMU_HOT uint8_t Coco3::readHigh(uint16_t a)
{
    if (a < 0xFF00) {
        // MAME update_memory() bank 8: block 0x3F at any RAM size.
        if (gime.constPage()) return mem.blockPtr(0x3F)[0x1E00 | (a & 0xFF)];
        return mem.read(a);
    }
    if (a >= 0xFFE0) return mem.romVector(a);

    uint8_t v;
    if (a >= 0xFF90)      v = gime.read(a);
    else if (a < 0xFF10)  v = pia0.read(a & 3);
    else if (a >= 0xFF20 && a < 0xFF30) v = pia1.read(a & 3);
    else if (a >= 0xFF40 && a < 0xFF60) return readScs(a);
    else                  return readOther(a);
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
#ifdef GIME_TRACE
    if ((a >= 0xFF90 && (a & 0xFFF0) != 0xFFA0) || a == 0xFF22 || a == 0xFF23) traceWrite(a, v);
#endif

    if (a >= 0xFF90)      gime.write(a, v);
    else if (a < 0xFF10)  pia0.write(a & 3, v);
    else if (a >= 0xFF20 && a < 0xFF30) {
        pia1.write(a & 3, v);
        // MAME coco.cpp ff20_write: the cartridge's Q lines move on every write here.
        if (__builtin_expect(pakIn_, 0)) twiddleCart();
    }
    else if (a >= 0xFF40 && a < 0xFF60) { writeScs(a, v); return; }
    else { writeOther(a, v); return; }
    syncIrqLines();
}

#ifdef GIME_TRACE
// In flash, called before the write reaches the chip, so a SAM strobe sees the bit it
// is about to change. The PC is where the writing instruction starts (Cpu6809::opPc).
void Coco3::traceWrite(uint16_t a, uint8_t v)
{
    const uint32_t f = uint32_t(frameCount);
    if (a >= 0xFFC0) {
        const int bit = (a - 0xFFC0) >> 1;
        const bool set = a & 1;
        trace.samWrite(f, traceLine_, cpu.opPc, a, v, bool((gime.samBits() >> bit) & 1) != set);
    } else {
        trace.write(f, traceLine_, cpu.opPc, a, v);
    }
}

// After newFrame(): the state the next frame starts with, so it carries that frame's number.
void Coco3::traceFrame()
{
    const uint8_t* r = gime.regs();
    FrameSnap s;
    s.coco = gime.legacyLatched() ? 1 : 0;
    s.r98 = r[0x8];
    s.r99 = r[0x9];
    s.r9c = r[0xC];
    s.r9d = r[0xD];
    s.r9e = r[0xE];
    s.r9f = r[0xF];
    s.samV = gime.samVdgMode();
    s.samF = uint8_t((gime.samBits() >> 3) & 0x7F);
    s.pb = pia1.pbLatch();
    s.vbl = int16_t(gime.vblankStartLine());
    s.base = gime.traceVideoBase();
    trace.frame(uint32_t(frameCount + 1), s);
}
#endif

// In flash, as Becker's own calls: offset 1 status, 2 data (MAME DWS_STATUS, DWS_DATA).
uint8_t Coco3::beckerRead(unsigned off) { return off == 1 ? becker.readStatus() : becker.readData(); }
void Coco3::beckerWrite(unsigned off, uint8_t v)
{
    if (off == 2) becker.writeData(v);
}

// Off the hot path, in flash: only what no chip claims gets here.
// MAME coco.cpp ff60_read: $FF80-$FF85 (offsets 32-37) to current_vhd(), the rest
// floating. MAME floating_bus_read(): the byte at $FFFF.
uint8_t Coco3::readOther(uint16_t a)
{
    if (vhd_ && a >= 0xFF80 && a <= 0xFF85 && vhd_->selected()) return vhd_->read(uint8_t(a - 0xFF80));
    return mem.romVector(0xFFFF);
}

// ff60_write: $FF86 (offset 38) selects the drive whatever is selected now.
void Coco3::writeOther(uint16_t a, uint8_t v)
{
    if (!vhd_ || a < 0xFF80 || a > 0xFF86) return;
    if (a == 0xFF86) vhd_->write(6, v);
    else if (vhd_->selected()) vhd_->write(uint8_t(a - 0xFF80), v);
    if (vhd_->busy() && !(hold_ & kHoldVhd)) {
        // MAME is done inside this write. Here the CPU stops after this instruction
        // and waits for the sector, so the next one sees the final status.
        hold_ |= kHoldVhd;
        cpu.setHalt(true);
    }
}

void Coco3::clearStep(uint32_t maxBytes)
{
    while (maxBytes && clearPos_ < clearEnd_) {
        const uint32_t off = clearPos_ % kBlockSize;
        uint32_t n = kBlockSize - off;
        if (n > maxBytes) n = maxBytes;
        if (n > clearEnd_ - clearPos_) n = clearEnd_ - clearPos_;
        memset(mem.blockPtr(clearPos_ / kBlockSize) + off, 0x00, n);
        clearPos_ += n;
        maxBytes -= n;
    }
    if (clearPos_ >= clearEnd_) hold_ &= uint8_t(~kHoldClear);
}

// A line in which the CPU is held: it gets the line's cycles and runs none of them,
// as in a HALT, unless what held it lets go here. The clear isn't done here: per line
// it would go out in one burst a frame, held lines costing nothing (ClearPacer).
int Coco3::holdLine(int budget)
{
    if (hold_ & kHoldVhd) {
        vhd_->tick();
        if (!vhd_->busy()) {
            hold_ &= uint8_t(~kHoldVhd);
            if (!fdcHalt_) cpu.setHalt(false);  // the cartridge's HALT may still want it
        }
    }
    return hold_ ? budget : runCoco3Cpu(cpu, budget);
}

// A command dropped by a reset or a remount leaves its answer in the port with nothing
// held to poll it: taken here, so the port is free before the next command.
void Coco3::collectVhd()
{
    if (!(hold_ & kHoldVhd)) vhd_->tick();
}

// --------------------------------------------------------------------------
//  Frame
// --------------------------------------------------------------------------

EMU_HOT uint8_t Coco3::soundLevel()
{
    // MAME coco12.cpp coco_sound(), mc14529.cpp: the DAC reaches the speaker
    // through channel 0 of the mux. Channels 1-3 are cassette, cartridge SND
    // and ground: silent here, which is the idle level and not 0, or each change of
    // channel would be a step of half the range. CB2 low inhibits the selector, which then
    // holds its last value. The single-bit output is wired to the speaker directly, and from
    // the idle level it clips, at half the swing it has on top of a DAC at 0.
    if (soundEnable_) muxOut_ = muxAddr_ == 0 ? uint8_t(dac_ << 2) : kAudioIdle;
    const unsigned s = muxOut_ + (singleBit_ ? 0xFCu : 0u);
    return s > 0xFF ? 0xFF : uint8_t(s);
}

EMU_HOT void Coco3::onSoundNote(void* self, int cycle) { static_cast<Coco3*>(self)->noteSound(cycle); }

EMU_HOT void Coco3::noteSound(int cycle)
{
    soundSum_ += soundNow_ * uint32_t(cycle - soundAt_);
    soundAt_ = cycle;
    soundNow_ = soundLevel();
}

// --------------------------------------------------------------------------
//  The bitbanger (emu/bitbanger.h)
// --------------------------------------------------------------------------

// The cycle note's handler with the port on (setSerial swaps it in for onSoundNote): the cycle
// made line-relative (serialLine may run a line in pieces), then a TXD edge onPia1Pa saw, at
// the cycle its instruction ended, then the sound's note as with the port off. An edge left
// pending at the end of a run() is noted at the start of the next, cycle 0 of the next piece or
// line: the same instant, give or take the last instruction's overshoot.
void Coco3::onSerialNote(void* self, int cycle)
{
    auto* m = static_cast<Coco3*>(self);
    cycle += m->pieceBase_;
    if (m->txEdge_) {
        m->txEdge_ = false;
        m->serial.txEdge(m->lineT_ + (uint32_t(cycle) << m->lineShift_), m->txBits_ != 0);
    }
    m->noteSound(cycle);
}

// A line's CPU run with the port on, in place of runFrame's own. The line's cycle size first,
// from the rate its budget was taken at. While an rx frame is in flight the budget goes in
// pieces that end at each cell edge, PB0 set before each; a held CPU reads nothing, so it gets
// the line whole. Then the clock moves on by the cycles run, the TX decoder takes the samples
// that fell in the line, and in Terminal mode the rx frame moves on, or the next waiting byte
// starts at the line's end.
int Coco3::serialLine(int budget)
{
    // A $FFD8/$FFD9 write mid-line reaches the decoder at the next line, as it reaches the CPU:
    // the line's budget is fixed in cycles at the rate the line started with, so this stamping
    // matches the machine's own model (video, sound, timer). Against real hardware the rest of
    // that one line is at the wrong scale: at most ~57 cycles, so at most ~28.5 E of error, once
    // per switch. At 9600 baud (a cell is 93.2 E) that moves one sample by under 31% of a cell,
    // inside the 50% margin; only at 19200 can the one byte that spans a switch be lost. Doing
    // better needs a hook on the GIME write in IRAM (writeHigh) and would put the decoder out of
    // step with the CPU's line, so it isn't done.
    lineShift_ = gime.fastClock() ? 15 : 16;
    int used = 0;
    if (hold_) used = holdLine(budget);
    else if (!rxBusy_) used = runCoco3Cpu(cpu, budget);
    else used = rxPieces(budget);
    lineT_ += uint32_t(used) << lineShift_;
    if (serial.txBusy()) serial.txPoll(lineT_);
    // A byte after an idle gap starts at a line's end: up to a line (57 E, ~64 us) after core 0
    // pushed it. That push isn't tied to emulated time anyway (it comes from the host over USB,
    // ms of jitter), so the line adds nothing a receiver could see: it syncs on the falling
    // edge. Inside a burst, rxStep chains the next byte at the exact end of the stop bit.
    if (rxOn_ && (rxBusy_ || (serial.rxWaiting() && serial.rxStart(lineT_)))) {
        rxBusy_ = serial.rxStep(lineT_);
        setRxLevel(serial.rxLevel());
    }
    return used;
}

int Coco3::rxPieces(int budget)
{
    int used = 0;
    while (used < budget) {
        int piece = budget - used;
        if (rxBusy_) {
            const uint32_t now = lineT_ + (uint32_t(used) << lineShift_);
            rxBusy_ = serial.rxStep(now);
            setRxLevel(serial.rxLevel());
            if (rxBusy_) {
                const uint32_t toEdge = (serial.rxEdgeAt() - now + (1u << lineShift_) - 1) >> lineShift_;
                if (toEdge < uint32_t(piece)) piece = int(toEdge);
            }
        }
        pieceBase_ = used;
        used += runCoco3Cpu(cpu, piece);
    }
    pieceBase_ = 0;
    return used;
}

// One sample a line, the level averaged over the line. A point sample would move every
// edge of a tone to a line boundary, 64 us of jitter that repeats and folds high harmonics
// down as inharmonic tones, heard as steady tics. The average keeps where in the line the
// edge fell. Only lines with an edge in them do the division.
EMU_HOT void Coco3::pushSample(int lineCycles)
{
    uint8_t s = soundNow_;
    if (soundAt_ != 0) {
        const uint32_t sum = soundSum_ + soundNow_ * uint32_t(lineCycles - soundAt_);
        s = uint8_t((sum + uint32_t(lineCycles) / 2) / uint32_t(lineCycles));
        soundSum_ = 0;
        soundAt_ = 0;
    }
    audio.push(s);                                        // dropped when full
}

EMU_HOT void Coco3::runFrame()
{
    uint32_t total = 0;
    const uint32_t stamp = uint32_t(frameCount) << 16;
    for (int line = 0; line < kLinesPerFrame; line++) {
        traceStamp_ = stamp | uint32_t(line);       // one store a line: the Becker trace's stamp
#ifdef GIME_TRACE
        traceLine_ = uint16_t(line);
#endif
        accum_ += int32_t(gime.fastClock() ? kCyclesPerLineFast : kCyclesPerLineNormal);
        const int budget = accum_ >> 16;
        int used = 0;
        if (budget > 0) {
            if (__builtin_expect(serialOn_, 0)) used = serialLine(budget);
            else used = __builtin_expect(hold_ != 0, 0) ? holdLine(budget) : runCoco3Cpu(cpu, budget);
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
        if (fdc) {
            fdc->tick(kFdcCyclesPerLine);
            syncFdcLines();
        }
        pushSample(used);
    }
    if (vhd_ && __builtin_expect(vhd_->ioBusy(), 0)) collectVhd();
    gime.newFrame();
#ifdef GIME_TRACE
    traceFrame();
#endif
    video.publish();
    cpuCyclesLastFrame = total;
    frameCount++;
}

} // namespace emu
