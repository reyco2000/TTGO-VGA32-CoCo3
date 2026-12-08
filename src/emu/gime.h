// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/gime.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  GIME registers, MMU, SAM bits, timer and interrupts, derived from MAME trs/gime.cpp.
// ============================================================================
#pragma once
#include <cstdint>
#include "emu/config.h"
#include "emu/memory.h"
#include "emu/video_state.h"

namespace emu {

enum GimeInt : uint8_t {
    GI_TMR = 0x20, GI_HBORD = 0x10, GI_VBORD = 0x08, GI_EI2 = 0x04, GI_EI1 = 0x02, GI_EI0 = 0x01
};

class Gime {
public:
    explicit Gime(Memory& mem) : mem_(mem) {}
    void reset();

    // $FF90-$FFDF; see setFloatingBus(). $FFE0-$FFFF are not the GIME's: the bus
    // reads them from internal ROM (Memory::romVector) and ignores writes.
    uint8_t read(uint16_t addr);
    void write(uint16_t addr, uint8_t v);

    // Called once per scanline. Both flags are single edges: the source pulses.
    EMU_HOT void lineTick(bool hsyncEdge, bool vsyncEdge);
    void keyboardEdge() { risingEdge(GI_EI1); }
    // The CART line rising (MAME coco3_state::cart_w -> set_il0).
    void cartEdge() { risingEdge(GI_EI0); }

    // Lines as seen by the CPU, gated by FF90 bit5/bit4. Sources latch regardless.
    bool irq() const { return (regs_[0] & 0x20) && irq_; }
    bool firq() const { return (regs_[0] & 0x10) && firq_; }

    // As MAME update_cpu_clock(): either SAM rate bit selects 1.78 MHz.
    bool fastClock() const { return sam_ & (kSamR1 | kSamR0); }
    // FF90 bit3. $FE00-$FEFF then reads block 0x3F; decoded by the bus, not Memory.
    bool constPage() const { return regs_[0] & 0x08; }
    // MAME gime.h spare_chip_select_enabled: turns $FF40-$FF5F on and off.
    bool spareChipSelect() const { return regs_[0] & 0x04; }
    bool blink() const { return blink_; }                 // toggles on each timer expiry

    const uint8_t* regs() const { return regs_; }         // FF90-FF9F
    const uint8_t* palette() const { return palette_; }   // 16 x 6-bit
    const uint8_t* mmu() const { return mmu_; }           // FFA0-FFAF as written
    uint8_t samVdgMode() const { return sam_ & 0x07; }    // V0-V2
    // F0-F6 as a byte offset, as MAME display_offset().
    uint16_t samVideoOffset() const { return uint16_t(((sam_ >> 3) & 0x7F) << 9); }

    // Scanline where the bottom border starts and VBORD fires, or -1 when FF99
    // selects the zero/infinite setting, which never reaches a bottom border.
    int vblankStartLine() const;

    // Video position. MAME gime.cpp new_frame(), record_full_body_scanline() and
    // mc6847.cpp next_scanline(), with line 0 the first top border line. vdgBits
    // is what the machine last latched at $FF22 (MAME pia_write). The machine
    // calls, per visible line, recordLine then advanceVideoLine, then newFrame
    // once at the end of the frame.
    void newFrame();
    EMU_HOT void recordLine(int line, LineState& out, uint8_t vdgBits) const;
    EMU_HOT void advanceVideoLine(uint8_t vdgBits);

    // What undriven bits read as. MAME derives it from the CPU's opcode fetch
    // (coco_state::floating_bus_read), so the machine supplies it.
    void setFloatingBus(uint8_t v) { floating_ = v; }

    // FF90 bit 7 as latched for this frame: the video trace and /api/video (on core 1).
    bool legacyLatched() const { return legacy_; }

#ifdef GIME_TRACE
    // For the video trace (emu/video_trace.h) only.
    uint16_t samBits() const { return sam_; }
    uint32_t traceVideoBase() const { return videoBase(); }
#endif

private:
    static constexpr uint16_t kSamTy = 0x8000, kSamR1 = 0x1000, kSamR0 = 0x0800;

    void remap();
    void writeRegister(int reg, uint8_t v);
    void risingEdge(uint8_t source);
    void reloadTimer();
    void timerExpired();
    uint32_t videoBase() const;
    EMU_HOT uint16_t linesPerRow(uint8_t vdgBits) const;
    EMU_HOT uint32_t rowPitch(uint8_t vdgBits) const;
    EMU_HOT uint8_t borderColor(uint8_t vdgBits) const;

    Memory&  mem_;
    uint8_t  regs_[16] = {};
    uint8_t  mmu_[16] = {};
    uint8_t  palette_[16] = {};
    uint16_t sam_ = 0;
    uint8_t  irq_ = 0;
    uint8_t  firq_ = 0;
    uint8_t  floating_ = 0xFF;
    bool     blink_ = false;
    uint16_t timerValue_ = 0;   // count latched by the last reload; 0 = stopped
    int32_t  timerLeft_ = 0;    // half-ticks until expiry

    enum VideoZone : uint8_t { kTopBorder, kBody, kBottomBorder };
    uint32_t videoPos_ = 0;     // start of the current row
    uint16_t lineInRow_ = 0;
    uint16_t zoneLine_ = 0;     // lines since the zone began
    VideoZone zone_ = kTopBorder;
    bool     legacy_ = false;   // FF90 bit7 set: VDG compatible. Latched per frame.
};

} // namespace emu
