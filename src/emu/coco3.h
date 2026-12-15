// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/coco3.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  CoCo 3 machine: bus decode and device wiring, after MAME mame/trs/coco3.cpp,
//  coco3_m.cpp and coco.cpp.
// ============================================================================
#pragma once
#include <cstdint>
#include "emu/audio_ring.h"
#include "emu/becker.h"
#include "emu/bitbanger.h"
#include "emu/config.h"
#include "emu/cpu6809.h"
#include "emu/gime.h"
#include "emu/joystick.h"
#include "emu/keyboard.h"
#include "emu/memory.h"
#include "emu/pia6821.h"
#include "emu/video_state.h"
#ifdef GIME_TRACE
#include "emu/video_trace.h"
#endif

namespace emu {

class Wd1793;
class Vhd;

class Coco3 {
public:
    Coco3();
    Coco3(const Coco3&) = delete;
    Coco3& operator=(const Coco3&) = delete;

    // Every block has to be attached before reset(): Memory holds null
    // pointers until the first remap. All kMaxBlockCount of them, for 2 MB.
    void attachRam(int block, uint8_t* p);
    // The 56 KB of ROM, cartridge and ROM-write scratch (Memory, memory.h). Before loadRoms().
    void attachRomBuffers(RomBuffers* b) { mem.attachRomBuffers(b); }
    // kBlockCount (512K, the power-on size) or kMaxBlockCount (2 MB). Taken at the
    // next hard reset, as a real upgrade is seen only from power-on; a soft reset
    // keeps the size the machine has. mem.blockCount() is that size.
    void setRamBlocks(uint32_t blocks) { ramBlocks_ = blocks; }
    // MC6809 (power-on) or HD6309, the same way: taken at the next hard reset, which
    // a CPU swap needs; a soft reset keeps the model. cpu.model() is the one running.
    void setCpuModel(CpuModel m) { cpuModel_ = m; }
    // coco3: 0x8000 bytes. disk: 0x2000 bytes, or null for an empty slot.
    void loadRoms(const uint8_t* coco3, const uint8_t* disk);
    // A ROM pak in the cartridge slot (Task 55, emu/cart_pak.h): image is pakImageSize bytes,
    // mirrored, kept by pointer. Before reset(). It is the one slot (MAME's coco3 has one): no
    // FD-502 then, fdc is let go here and at every reset. Its CART line is tied to Q (MAME
    // coco_pak device_reset, "Cart Auto-Start" on), so BASIC starts it; a banked pak takes
    // its 16K bank from writes to $FF40. Null or PakKind::None: the slot is the disk ROM's.
    void attachPak(const uint8_t* image, uint32_t size, PakKind kind);
    PakKind pakKind() const { return mem.pakKind(); }
    // How a hard reset clears the RAM. Now: one memset, fine before the display runs.
    // Spread: the caller clears it with clearStep(), paced in real time (ClearPacer,
    // emu/clear_pacer.h), and the CPU is held (time, video and sound going on) until all
    // of it is clear, so 2 MB of PSRAM never starves the VGA interrupt. A soft reset
    // keeps a clear that is under way.
    enum class ClearMode : uint8_t { Now, Spread };
    // hard: takes setRamBlocks' size and setCpuModel's CPU, clears that RAM to 0x00
    void reset(bool hard, ClearMode clear = ClearMode::Now);
    uint32_t clearRemaining() const { return clearEnd_ - clearPos_; }
    // Clears the next maxBytes at most of a Spread clear; the CPU runs once it's all done.
    void clearStep(uint32_t maxBytes);
    // The two virtual hard disks at $FF80-$FF86 (MAME coco3: always fitted), or null
    // for none, when $FF80-$FF86 float. Before reset().
    void attachVhd(Vhd* v);
    // The Becker port at $FF41/$FF42 (emu/becker.h, MAME coco.cpp ff40_read/ff40_write):
    // on, those two take the place of the cartridge's (FDC latch mirror) there; off,
    // nothing changes. A machine setting, made once before the emulation task starts.
    void setBeckerEnabled(bool on) { beckerOn_ = on; }
    bool beckerEnabled() const { return beckerOn_; }
    // The bitbanger port (emu/bitbanger.h, MAME coco.cpp pia1_pa_w / pia1_pb_r): mode and baud,
    // on core 1 between frames or before the emulation task starts. Off is today's machine:
    // TXD ignored, PB0 reads 0. Switching drops a frame under way either way; the rings stay.
    void setSerial(SerialMode mode, uint32_t baud);
    SerialMode serialMode() const { return serial.mode(); }
    // The Becker trace's stamp (becker.h setTrace): (frameCount << 16) | the scanline (0-261)
    // the CPU is running, set as each line starts; between frames, the last line's. It wraps
    // after 65536 frames (about 18 minutes at 60 Hz).
    const uint32_t* traceStamp() const { return &traceStamp_; }
    EMU_HOT void runFrame();

    EMU_HOT uint8_t read(uint16_t a) { return a < 0xFE00 ? mem.read(a) : readHigh(a); }
    EMU_HOT void write(uint16_t a, uint8_t v)
    {
        if (a < 0xFE00) mem.write(a, v);
        else writeHigh(a, v);
    }
    // A debugger's read (the F3 menu's Debug screen, Task 54): what read(a) gives, with no
    // side effects. False, *v untouched, for $FF00-$FFDF, where a read acts on the chips (the
    // PIAs, the FDC, the Becker port, the GIME's interrupt flags). In flash: core 0 asks for
    // it through the debug slot, never the CPU.
    bool peek(uint16_t a, uint8_t* v) const
    {
        if (a < 0xFE00) *v = mem.read(a);
        else if (a < 0xFF00) *v = gime.constPage() ? mem.blockPtr(0x3F)[0x1E00 | (a & 0xFF)] : mem.read(a);
        else if (a >= 0xFFE0) *v = mem.romVector(a);
        else return false;
        return true;
    }

    // keys and joy are the only fields written from another core. Everything
    // else, the CPU input lines above all, belongs to the emulation core.
    KeyMatrix keys;
    JoystickState joy{};
    AudioRing<kAudioRingSize> audio;
    Memory mem;
    Gime gime;
    Pia6821 pia0, pia1;
    FrameVideo video;                   // read from the video core
    Wd1793* fdc = nullptr;              // the FD-502: set before reset(), null for an empty slot
    Cpu6809<Coco3> cpu;
    uint64_t frameCount = 0;
    uint32_t cpuCyclesLastFrame = 0;
#ifdef GIME_TRACE
    VideoTrace trace;                   // drained by core 0
#endif

private:
    enum : uint8_t { kHoldClear = 1, kHoldVhd = 2 };

    EMU_HOT uint8_t readHigh(uint16_t a);
    EMU_HOT void writeHigh(uint16_t a, uint8_t v);
    EMU_HOT void syncIrqLines();
    EMU_HOT uint8_t readScs(uint16_t a);
    EMU_HOT void writeScs(uint16_t a, uint8_t v);
    EMU_HOT void syncFdcLines();
    uint8_t beckerRead(unsigned off);   // $FF41/$FF42 with the Becker port on, in flash
    void beckerWrite(unsigned off, uint8_t v);
    void twiddleCart();                 // the CART line's Q, in flash: only with a pak
    uint8_t readOther(uint16_t a);      // $FF30-$FF3F, $FF60-$FF8F: the VHD or floating
    void writeOther(uint16_t a, uint8_t v);
    int holdLine(int budget);           // a line with the CPU held: clear, VHD
    void collectVhd();                  // between frames: a dropped command's answer
    static uint8_t vhdRead(void* self, uint16_t a);
    static void vhdWrite(void* self, uint16_t a, uint8_t v);
    EMU_HOT void updateComparator();
    EMU_HOT void refreshPia0Inputs();
    EMU_HOT void refreshComparator();
    EMU_HOT uint8_t soundLevel();
    EMU_HOT void pushSample(int lineCycles);
    EMU_HOT void noteSound(int cycle);
    // The bitbanger's paths, in flash (Becker's way, IRAM is tight): with the port off, all the
    // IRAM code does is test serialOn_ once a line and txMask_ once a PA write.
    static void onSerialNote(void* self, int cycle);
    int serialLine(int budget);
    int rxPieces(int budget);
    void setRxLevel(bool level) { rxLevel_ = level ? 1 : 0; pia1.setPbInput(uint8_t((pia1.pbInput() & 0xFE) | rxLevel_)); }
    static EMU_HOT void onSoundNote(void* self, int cycle);

    static void onPia0Port(void* self, uint8_t);
    static void onPia0Ca2(void* self, bool level);
    static void onPia0Cb2(void* self, bool level);
    static void onPia1Pa(void* self, uint8_t v);
    static void onPia1Pb(void* self, uint8_t v);
    static void onPia1Cb2(void* self, bool level);

    uint32_t ramBlocks_ = kBlockCount;  // for the next hard reset
    CpuModel cpuModel_ = CpuModel::MC6809;  // likewise
    int32_t accum_ = 0;                 // 16.16 cycles owed to the CPU
    uint8_t dac_ = 0;                   // 6 bits
    uint8_t muxAddr_ = 0;               // bit0 SEL1 (PIA0 CA2), bit1 SEL2 (PIA0 CB2)
    uint8_t muxOut_ = kAudioIdle;       // what the mux's sound selector last passed
    bool    soundEnable_ = true;        // PIA1 CB2; low inhibits the sound selector
    bool    singleBit_ = false;         // PIA1 PB1
    bool    prevAnyPressed_ = false;
    uint8_t comparatorBit_ = 0;
    uint8_t pia0PaScan_ = 0x7F;         // PA as of the last matrix scan, bit7 clear
    uint8_t soundNow_ = kAudioIdle;     // the speaker's level since soundAt_
    int     soundAt_ = 0;               // cycle of this line it took that level, 0 if none yet
    uint32_t soundSum_ = 0;             // level x cycles, up to soundAt_
    bool    fdcNmi_ = false;            // last levels of the cartridge lines
    bool    fdcHalt_ = false;
    uint8_t hold_ = 0;                  // kHold*: the CPU doesn't run while any is set
    uint32_t clearPos_ = 0, clearEnd_ = 0;  // bytes of RAM, the spread clear's progress
    Vhd*    vhd_ = nullptr;
    bool    beckerOn_ = false;
    bool    pakIn_ = false;             // a ROM pak in the slot: its CART line is Q
    bool    cartLine_ = false;          // the CART line's level, MAME coco_cartridge_line::line
    uint32_t traceStamp_ = 0;           // traceStamp()
    // The bitbanger (setSerial). Off leaves them all 0/false, so onPia1Pa's one compare never
    // differs and runFrame's one test (serialOn_) is never taken.
    uint8_t txMask_ = 0;                // 0x02 with the port on: the PA bit that is TXD
    uint8_t txBits_ = 0;                // PA & txMask_ as last seen
    bool    txEdge_ = false;            // a TXD edge waits for its cycle note
    bool    serialOn_ = false;
    bool    rxOn_ = false;              // Terminal: RXD carries the rx ring
    bool    rxBusy_ = false;            // an rx frame is in flight: rxPieces splits the line
    uint8_t rxLevel_ = 0;               // PB0
    uint8_t lineShift_ = 16;            // a CPU cycle in 16.16 E clocks: 1 << 16 normal, 1 << 15 fast
    int     pieceBase_ = 0;             // cycles of this line run before the current run() call (rxPieces)
    uint32_t lineT_ = 0;                // E-clock time (16.16, wrapping) at this line's start
#ifdef GIME_TRACE
    uint16_t traceLine_ = 0;            // line of the frame the CPU is running
    void traceWrite(uint16_t a, uint8_t v);
    void traceFrame();
#endif

public:
    // Its rings are shared with core 0's DriveWire client. Last, so its 2.5 KB don't push
    // the other members' offsets past the short load/store forms in the IRAM code.
    Becker becker;
    // Its rings are shared with core 0's serial pump (Task 70). Last too, for the same reason.
    Bitbanger serial;
};

// The interpreter's IRAM entry points (see the notes in cpu6809.h).
int runCoco3Cpu(Cpu6809<Coco3>& cpu, int cycles);
int runCoco3Cpu6309(Cpu6809<Coco3>& cpu, int kind, int op, int c, uint16_t ea, int left);

} // namespace emu
