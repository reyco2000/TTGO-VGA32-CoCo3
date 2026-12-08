// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/vhd.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  CoCo virtual hard disks at $FF80-$FF86, after MAME mame/trs/coco_vhd.cpp.
// ============================================================================

// CoCo virtual hard disks, after MAME mame/trs/coco_vhd.cpp (the device) and coco.cpp
// ff60_read/ff60_write, current_vhd() (the wiring: $FF80-$FF85 to the selected drive,
// $FF86 selects drive 0 or 1). MAME's coco3 fits two.
//
//   $FF80-$FF82  logical record number (LRN), high byte first: 256-byte sectors
//   $FF83        write: command, 0 read, 1 write, 2 flush. read: status
//   $FF84-$FF85  buffer address, high byte first: a CPU address, through the MMU
//   $FF86        write: drive select. 0 or 1; any other value leaves $FF80-$FF85 floating
//
// MAME finishes a command inside the $FF83 write. Here the sector goes through a
// VhdPort to the disk task on the other core, and the machine holds the CPU (emulated
// time, video and sound go on) until the sector is done and copied: busy() is that hold.
// Like Wd1793, nothing here waits and buf_ is the port's while a request is in flight.
#pragma once
#include <cstdint>
#include "emu/disk_backend.h"

namespace emu {

enum : uint8_t {
    kVhdOk = 0x00, kVhdNoImage = 0x02, kVhdDenied = 0x05, kVhdBadCommand = 0xFE, kVhdPowerOn = 0xFF,
};
enum : uint8_t { kVhdRead = 0, kVhdWrite = 1, kVhdFlush = 2 };

struct VhdRequest {
    uint8_t unit;                       // 0 or 1
    uint8_t cmd;                        // kVhdRead, kVhdWrite or kVhdFlush
    uint32_t lrn;                       // 24 bits
    uint8_t* buf;                       // 256 bytes, the port's until poll() returns true
};

// As DiskPort: one request at a time, neither call may block.
class VhdPort {
public:
    virtual ~VhdPort() = default;
    virtual bool submit(const VhdRequest&) = 0;     // false: not taken, submit again later
    virtual bool poll(bool& ok) = 0;                // true once, when the request has finished
};

// The file side of coco_vhd_readwrite, for whoever serves the port. A read past the end
// gives zeros, a last sector cut short is padded with them. A write past the end grows
// the image, which needs a backend whose writeAt fills a gap with zeros (SdDiskBackend),
// but by kVhdMaxGrowth at most: a wild LRN would have the disk task writing zeros toward
// 4 GB, minutes with every other disk request waiting. MAME has no limit.
constexpr uint32_t kVhdMaxGrowth = 64u << 20;
bool vhdReadSector(DiskBackend& file, uint32_t lrn, uint8_t* buf);
bool vhdWriteSector(DiskBackend& file, uint32_t lrn, const uint8_t* buf);

class Vhd {
public:
    static constexpr int kUnits = 2;
    using ReadFn = uint8_t (*)(void* ctx, uint16_t addr);
    using WriteFn = void (*)(void* ctx, uint16_t addr, uint8_t v);

    explicit Vhd(VhdPort& port) : port_(port) {}
    Vhd(const Vhd&) = delete;
    Vhd& operator=(const Vhd&) = delete;

    // The CPU's view of memory, I/O included (MAME: write_byte on the CPU's space).
    void setBus(ReadFn rd, WriteFn wr, void* ctx) { rd_ = rd; wr_ = wr; ctx_ = ctx; }

    // Machine reset (MAME coco_state::machine_reset): drive 0 selected. The drives keep
    // their registers, as MAME's device has no reset. A command in flight loses its hold;
    // its answer, when it lands, sets the status but copies nothing (the map it was given
    // is gone). A new command waits for that answer.
    void reset();
    // MAME call_load: status $FF, LRN and buffer address 0. Unmounting changes no
    // register: the next command finds nothing and says $02. Either way a command of this
    // unit still held is dropped as reset() drops one, and its answer changes nothing.
    void setMounted(int unit, bool on);
    bool mounted(int unit) const { return units_[unit].mounted; }

    // Whether $FF80-$FF85 reach a drive (current_vhd() not null).
    bool selected() const { return select_ < kUnits; }
    // reg 0-5 = $FF80-$FF85 of the selected drive; only $FF83 reads as anything but 0.
    uint8_t read(uint8_t reg) const { return reg == 3 ? units_[select_].status : 0; }
    // reg 0-5 to the selected drive (only when selected()), 6 = $FF86. Ignored while busy():
    // only the copy can write then, into a buffer over these registers.
    void write(uint8_t reg, uint8_t v);

    bool busy() const { return busy_; }
    // A request is in flight: tick() takes its answer, held or not.
    bool ioBusy() const { return ioBusy_; }
    // Once an emulated line while busy(): takes the port's answer and finishes the command.
    void tick();

    uint8_t select() const { return select_; }
    uint8_t status(int unit) const { return units_[unit].status; }
    uint32_t lrn(int unit) const { return units_[unit].lrn; }
    uint16_t bufferAddress(int unit) const { return units_[unit].buffer; }

private:
    struct Unit {
        uint32_t lrn = 0;
        uint16_t buffer = 0;
        uint8_t status = kVhdNoImage;   // device_start
        bool mounted = false;
        uint8_t mounts = 0;             // counts setMounted: an answer from before one is stale
    };

    void command(uint8_t v);
    void trySubmit();
    void finish(bool ok);

    VhdPort& port_;
    ReadFn rd_ = nullptr;
    WriteFn wr_ = nullptr;
    void* ctx_ = nullptr;
    Unit units_[kUnits];
    uint8_t select_ = 0;
    bool busy_ = false;                 // a command holds the CPU
    bool submitted_ = false;            // and its request has gone to the port
    bool ioBusy_ = false;               // a request is in flight, buf_ is the port's
    bool ioDiscard_ = false;            // that request's command was dropped by a reset
    bool staged_ = false;               // a write's sector is in buf_
    // The command holding the CPU, as it was written: a remount can't change it.
    uint8_t cmdUnit_ = 0, cmd_ = 0;
    uint32_t cmdLrn_ = 0;
    uint16_t cmdBuffer_ = 0;
    uint8_t ioUnit_ = 0, ioCmd_ = 0, ioMounts_ = 0;   // the request in flight
    uint8_t buf_[256];
};

} // namespace emu
