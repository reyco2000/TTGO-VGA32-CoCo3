// license:BSD-3-Clause
// copyright-holders:Olivier Galibert, Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/wd1793.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Floppy controller at sector level plus the CoCo FD-502 latch, after MAME
//  devices/machine/wd_fdc.cpp (wd1773_device, the part MAME fits) and
//  devices/bus/coco/coco_fdc.cpp. Runs on the emulation core and never blocks:
//  disk I/O goes through DiskPort and the command stays BUSY until it answers.
// ============================================================================
#pragma once
#include <cstdint>
#include "emu/config.h"
#include "emu/jvc.h"

namespace emu {

struct DiskRequest {
    uint8_t drive, track, side, sector;
    bool write;
    uint8_t* buf;                       // 256 bytes, owned by the port until poll() returns true
};

// Implemented by the platform (FreeRTOS queues) or by tests. One request at a
// time: submit() is only called with none in flight. Neither call may block.
class DiskPort {
public:
    virtual ~DiskPort() = default;
    virtual bool submit(const DiskRequest&) = 0;    // false: not taken, submit again later
    virtual bool poll(bool& ok) = 0;                // true once, when the request has finished
};

class Wd1793 {
public:
    explicit Wd1793(DiskPort& port);
    Wd1793(const Wd1793&) = delete;
    Wd1793& operator=(const Wd1793&) = delete;

    void reset();
    EMU_HOT uint8_t read(uint8_t reg);          // 0-3 = $FF48-$FF4B
    EMU_HOT void write(uint8_t reg, uint8_t v);
    EMU_HOT void writeLatch(uint8_t v);         // $FF40
    // cycles: E clocks at the 0.895 MHz rate whatever the GIME's speed, since
    // the drive's clock does not follow it.
    EMU_HOT void tick(int cycles);
    bool nmi() const { return nmi_; }
    bool halt() const { return halt_; }
    // geo() and readOnly() of the image are read from this core: they must not touch the card.
    void setDrive(int n, DiskImage* img);

    bool busy() const { return status_ & kBusy; }
    bool drq() const { return drq_; }
    bool intrq() const { return intrq_; }
    uint8_t latch() const { return latch_; }
    int selectedDrive() const { return sel_; }
    int selectedSide() const { return side_; }
    uint8_t headCylinder(int drive) const { return head_[drive]; }

private:
    enum : uint8_t { kBusy = 0x01 };
    enum class Phase : uint8_t {
        Idle,
        Type1,          // short delay, the head has already moved
        Verify,         // Type I `V`: looking for an ID
        Search,         // Type II/III: looking for the sector
        NotFound,       // five revolutions, then RNF
        Protected,      // Write Protect is about to be reported
        ReadIo,         // sector on its way from the port
        ReadData,       // bytes through DRQ
        WriteData,
        WriteIo,        // sector on its way to the port
        WriteTrack,     // stream through DRQ
        TrackIo,        // a parsed sector on its way to the port
        ReadTrack,      // waiting out a revolution
        Crc,            // the bytes after the last data byte
    };
    enum class TrackParse : uint8_t { Scan, IdField, Data };

    EMU_HOT void step(int cycles);
    EMU_HOT uint8_t readStatus();
    EMU_HOT void updateLines();
    EMU_HOT void raiseDrq(int bytesLeft);
    void pollIo();
    void ioDone(bool ok);
    void startIo(bool write, uint8_t sector);
    void command(uint8_t v);
    void forceInterrupt(uint8_t v);
    void execute(uint8_t v);
    void moveHead(int steps, bool towardZero);
    void searchDone();
    void lostData();
    void finish();
    void trackByte(uint8_t v);
    DiskImage* disk() const
    {
        DiskImage* d = drives_[sel_];
        return d && d->mounted() ? d : nullptr;
    }
    bool drivePresent() const;
    bool spinning() const { return motor_ && disk(); }
    bool idFieldsReadable() const;
    bool sectorFound() const;

    DiskPort& port_;
    DiskImage* drives_[4] = {nullptr, nullptr, nullptr, nullptr};
    uint8_t head_[4] = {0, 0, 0, 0};

    uint8_t status_ = 0, track_ = 0, sector_ = 1, data_ = 0, command_ = 0x03;
    uint8_t latch_ = 0, intrqCond_ = 0;
    uint8_t sel_ = 0, side_ = 0;
    bool motor_ = false, singleDensity_ = false;
    bool statusType1_ = true, stepTowardZero_ = true;
    bool drq_ = false, intrq_ = false, nmi_ = false, halt_ = false;
    bool ioBusy_ = false, ioDiscard_ = false;   // ioDiscard_: the command that asked was aborted
    Phase phase_ = Phase::Idle;
    int16_t deferred_ = -1;                     // command written while another was live
    int32_t delay_ = 0, lost_ = 0;
    uint32_t revPos_ = 0;
    uint16_t pos_ = 0, len_ = 0;
    uint8_t nextId_ = 0;

    TrackParse twState_ = TrackParse::Scan;
    bool twSync_ = false, twHaveId_ = false;
    uint8_t twSector_ = 0, twSize_ = 0, twIdPos_ = 0;
    uint16_t twBytes_ = 0, twDataLeft_ = 0;

    uint8_t buf_[256];                          // the port's while ioBusy_
};

} // namespace emu
