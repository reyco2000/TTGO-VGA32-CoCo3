// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/gime.cpp
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  GIME registers, MMU, SAM bits, timer and interrupts, derived from MAME trs/gime.cpp.
// ============================================================================
#include "emu/gime.h"
#include <cstring>

namespace emu {

void Gime::reset()
{
    memset(regs_, 0, sizeof regs_);
    for (int i = 0; i < 8; i++) mmu_[i] = mmu_[i + 8] = uint8_t(0x38 + i);
    memset(palette_, 0, sizeof palette_);
    sam_ = 0;
    irq_ = firq_ = 0;
    blink_ = false;
    legacy_ = false;            // as MAME device_reset; the next frame latches FF90
    videoPos_ = 0;
    lineInRow_ = 0;
    zoneLine_ = 0;
    zone_ = kTopBorder;
    remap();
    reloadTimer();
}

void Gime::remap()
{
    MapState s;
    s.mmuEnable  = regs_[0] & 0x40;
    s.taskSelect = regs_[1] & 0x01;
    memcpy(s.mmu, mmu_, sizeof s.mmu);
    s.romMode    = regs_[0] & 0x03;
    s.allRam     = sam_ & kSamTy;
    s.ff9b       = regs_[0xB];
    mem_.remap(s);
}

uint8_t Gime::read(uint16_t addr)
{
    const int off = addr & 0x0F;
    switch (addr & 0xF0) {
    case 0x90:
        if (off == 2) { const uint8_t r = irq_;  irq_ = 0;  return r; }
        if (off == 3) { const uint8_t r = firq_; firq_ = 0; return r; }
        return floating_;   // the rest are write-only
    // Up to 512K, MAME read_mmu_register(): 6 bits, the rest the floating bus.
    // Above 512K we depart from MAME, which reads 6 bits at any size, and follow
    // VCC (tcc1014registers.cpp GimeRead) and XRoar (tcc1014_read_mmu): the bits
    // the RAM size keeps (all 8 at 2M) read back as written. NitrOS-9 gshell at 2M
    // reads an MMU byte back to find a block, and with 6 bits draws elsewhere.
    case 0xA0: {
        const uint8_t mask = uint8_t(mem_.blockMask());
        if (mask > 0x3F) return uint8_t(mmu_[off] & mask);
        return uint8_t((mmu_[off] & 0x3F) | (floating_ & 0xC0));
    }
    case 0xB0: return uint8_t(palette_[off] | (floating_ & 0xC0));
    default:   return floating_;
    }
}

void Gime::write(uint16_t addr, uint8_t v)
{
    const int off = addr & 0x0F;
    switch (addr & 0xF0) {
    case 0x90:
        writeRegister(off, v);
        break;
    case 0xA0:
        if (mmu_[off] != v) {
            mmu_[off] = v;
            // A write to the set FF91 has not selected changes no mapping.
            if ((off >> 3) == (regs_[1] & 0x01)) remap();
        }
        break;
    case 0xB0:
        palette_[off] = v & 0x3F;
        break;
    case 0xC0:
    case 0xD0: {
        // $FFC0-$FFDF: even address clears a bit, odd sets it (alter_sam_state).
        const int bit = addr - 0xFFC0;
        const uint16_t mask = uint16_t(1u << (bit >> 1));
        const uint16_t old = sam_;
        sam_ = (bit & 1) ? (sam_ | mask) : (sam_ & ~mask);
        if ((old ^ sam_) & kSamTy) remap();
        break;
    }
    default:
        break;
    }
}

void Gime::writeRegister(int reg, uint8_t v)
{
    const uint8_t changed = regs_[reg] ^ v;
    regs_[reg] = v;
    switch (reg) {
    case 0x0:
        if (changed & 0x43) remap();   // MMU enable, ROM mode; bit3 is decoded by the bus
        break;
    case 0x1:
        if (changed & 0x01) remap();
        if (changed & 0x20) reloadTimer();
        break;
    case 0x2:
    case 0x3:
        // Disabling a source also acknowledges it.
        if (reg == 2) irq_ &= v; else firq_ &= v;
        // MAME's special case: with the timer stopped, changing the TMR enable
        // pulses the source. Both enable registers see that pulse.
        if (timerValue_ == 0 && (changed & GI_TMR)) risingEdge(GI_TMR);
        break;
    case 0x4:
        // FF94 restarts the timer; FF95 is only picked up by the next reload.
        reloadTimer();
        break;
    case 0xB:
        // FF9B, the 2-8 MB upgrade's: no remap, as in MAME, where only the next MMU
        // write latches bits 5-4, and up to 2 MB they wrap away anyway. Bits 3-0 go to
        // the video per line (recordLine).
        break;
    default:
        break;
    }
}

void Gime::risingEdge(uint8_t source)
{
    if (regs_[2] & source) irq_  |= source;
    if (regs_[3] & source) firq_ |= source;
}

void Gime::reloadTimer()
{
    timerValue_ = uint16_t(((regs_[4] & 0x0F) << 8) | regs_[5]);
    // This is the 1986 GIME MAME builds by default (GIME_TYPE_1987 == 0),
    // which counts two more than the programmed value.
    if (timerValue_ > 0) timerValue_ += 2;
    timerLeft_ = int32_t(timerValue_) * 2;
}

void Gime::timerExpired()
{
    const int32_t overshoot = -timerLeft_;
    reloadTimer();
    uint32_t expiries = 1;
    if (timerValue_ > 0) {
        // A short count can run out several times inside one line.
        const int32_t period = timerLeft_;
        expiries += uint32_t(overshoot / period);
        timerLeft_ = period - overshoot % period;
    }
    if (expiries & 1) blink_ = !blink_;
    risingEdge(GI_TMR);
}

EMU_HOT void Gime::lineTick(bool hsyncEdge, bool vsyncEdge)
{
    if (hsyncEdge) risingEdge(GI_HBORD);
    if (vsyncEdge) risingEdge(GI_VBORD);
    if (timerValue_ > 0) {
        // In half-ticks. FF91 bit5 set: 279 ns source, 1820 / 8 = 227.5 per line.
        // Clear: one tick per line (MAME counts 1824 master clocks against a
        // 1820-clock line, which this rounds away).
        timerLeft_ -= (regs_[1] & 0x20) ? 455 : 2;
        if (timerLeft_ <= 0) timerExpired();
    }
}

int Gime::vblankStartLine() const
{
    // update_geometry(): top border + body. The setting applies in legacy modes too.
    switch (regs_[9] & 0x60) {
    case 0x00: return 25 + 192;
    case 0x20: return 23 + 200;
    case 0x60: return 8 + 225;
    default:   return -1;
    }
}

// --------------------------------------------------------------------------
//  Video position
// --------------------------------------------------------------------------

uint32_t Gime::videoBase() const
{
    // get_video_base(): legacy video adds the SAM offset and masks the GIME's.
    const uint32_t hi = uint32_t(regs_[0xD] & (legacy_ ? 0xE0 : 0xFF)) << 11;
    const uint32_t lo = uint32_t(regs_[0xE] & (legacy_ ? 0x3F : 0xFF)) << 3;
    return (legacy_ ? samVideoOffset() : 0u) + (hi | lo);
}

EMU_HOT uint16_t Gime::linesPerRow(uint8_t vdgBits) const
{
    if (legacy_) {
        if (vdgBits & 0x80) {
            static const uint8_t graphic[8] = {3, 3, 3, 2, 2, 1, 1, 1};
            return graphic[samVdgMode()];
        }
        static const uint8_t alpha[16] = {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 4, 3, 2, 1, 12};
        return alpha[regs_[0xC] & 0x0F];
    }
    static const uint16_t gime[8] = {1, 1, 2, 8, 9, 10, 11, 0xFFFF};
    return gime[regs_[8] & 0x07];
}

EMU_HOT uint32_t Gime::rowPitch(uint8_t vdgBits) const
{
    // What record_full_body_scanline() consumes, whatever gets rendered.
    if (legacy_) {
        const uint8_t gm = (vdgBits >> 4) & 7;
        const bool sized = (vdgBits & 0x80) && (gm == 0 || ((gm & 1) && gm != 7));
        return (sized && (samVdgMode() & 1)) ? 16 : 32;
    }
    if (regs_[0xF] & 0x80) return 256;
    if (regs_[8] & 0x80) {
        static const uint8_t bytes[8] = {16, 20, 32, 40, 64, 80, 128, 160};
        return bytes[(regs_[9] >> 2) & 7];
    }
    static const uint8_t cols[4] = {32, 40, 64, 80};
    const uint32_t c = cols[((regs_[9] >> 3) & 2) | ((regs_[9] >> 2) & 1)];
    return (regs_[9] & 1) ? c * 2 : c;
}

EMU_HOT uint8_t Gime::borderColor(uint8_t vdgBits) const
{
    // update_border()
    if (!legacy_) return regs_[0xA] & 0x3F;
    const bool css = vdgBits & 0x08;
    if (vdgBits & 0x80) return css ? 0x3F : 0x12;
    if ((vdgBits & 0x40) && !(vdgBits & 0x20)) return css ? 0x26 : 0x12;
    return 0x00;
}

void Gime::newFrame()
{
    legacy_ = regs_[0] & 0x80;
    videoPos_ = videoBase();
    lineInRow_ = legacy_ ? 0 : regs_[0xC] & 0x0F;
    if (!legacy_ && lineInRow_ >= linesPerRow(0)) lineInRow_ = 0;
    zone_ = kTopBorder;
    zoneLine_ = 0;
}

// The zone comes from the state advanceVideoLine() keeps, so `line` goes unused.
EMU_HOT void Gime::recordLine(int, LineState& out, uint8_t vdgBits) const
{
    out.addr = videoPos_;
    out.ff98 = regs_[8];
    out.ff99 = regs_[9];
    out.ff9a = borderColor(vdgBits);
    out.ff9f = regs_[0xF];
    out.rowInChar = uint8_t(lineInRow_);
    out.vdgMode = uint8_t((vdgBits & 0xF8) | samVdgMode());
    out.bank = regs_[0xB] & 0x0F;   // record_scanline_res(): bank_512k
    out.cocoCompat = legacy_;
    out.border = zone_ != kBody;
    out.blink = blink_;
    memcpy(out.palette, palette_, sizeof out.palette);
}

EMU_HOT void Gime::advanceVideoLine(uint8_t vdgBits)
{
    if (zone_ == kBody && ++lineInRow_ >= linesPerRow(vdgBits)) {
        lineInRow_ = 0;
        videoPos_ += rowPitch(vdgBits);
    }
    zoneLine_++;
    // set_geometry() is live: FF99 applies from this line on. A top border of
    // the zero/infinite setting never ends (update_geometry), nor does its body.
    const uint8_t geometry = regs_[9] & 0x60;
    if (geometry == 0x40) return;
    const uint16_t top = geometry == 0x00 ? 25 : geometry == 0x20 ? 23 : 8;
    const uint16_t body = geometry == 0x00 ? 192 : geometry == 0x20 ? 200 : 225;
    if (zone_ == kTopBorder && zoneLine_ >= top) {
        zone_ = kBody;
        zoneLine_ = 0;
    } else if (zone_ == kBody && zoneLine_ >= body) {
        zone_ = kBottomBorder;
        zoneLine_ = 0;
    }
}

} // namespace emu
