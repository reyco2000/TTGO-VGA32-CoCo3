// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/vhd.cpp
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  After MAME mame/trs/coco_vhd.cpp. Cold code: a command is rare next to an instruction.
// ============================================================================
#include "emu/vhd.h"
#include <cstring>

namespace emu {

// coco_vhd_readwrite, VHDCMD_READ: zeros, then what the file has of the sector.
bool vhdReadSector(DiskBackend& file, uint32_t lrn, uint8_t* buf)
{
    memset(buf, 0, 256);
    const uint64_t pos = uint64_t(lrn) * 256, size = file.size();
    if (size <= pos) return true;
    const uint32_t n = uint32_t(size - pos < 256 ? size - pos : 256);
    return file.readAt(uint32_t(pos), buf, n);
}

// VHDCMD_WRITE: the backend grows the file to the sector with zeros, as MAME's loop does.
bool vhdWriteSector(DiskBackend& file, uint32_t lrn, const uint8_t* buf)
{
    const uint64_t pos = uint64_t(lrn) * 256;
    if (pos + 256 > UINT32_MAX) return false;   // past what a FAT file can hold
    if (pos > uint64_t(file.size()) + kVhdMaxGrowth) return false;
    return file.writeAt(uint32_t(pos), buf, 256);
}

void Vhd::reset()
{
    if (busy_ && submitted_) ioDiscard_ = true;
    busy_ = submitted_ = false;
    select_ = 0;
}

void Vhd::setMounted(int unit, bool on)
{
    Unit& u = units_[unit];
    if (busy_ && cmdUnit_ == unit) {
        if (submitted_) ioDiscard_ = true;
        busy_ = submitted_ = false;
    }
    u.mounts++;
    u.mounted = on;
    if (!on) return;
    u.status = kVhdPowerOn;
    u.lrn = 0;
    u.buffer = 0;
}

void Vhd::write(uint8_t reg, uint8_t v)
{
    if (busy_) return;
    if (reg == 6) {                         // coco.cpp ff60_write, offset 38
        select_ = v;
        return;
    }
    if (!selected()) return;
    Unit& u = units_[select_];
    switch (reg) {
    case 0: case 1: case 2: {
        const int pos = (2 - reg) * 8;
        u.lrn = (u.lrn & ~(0xFFu << pos)) | (uint32_t(v) << pos);
        break;
    }
    case 3:
        command(v);
        break;
    case 4:
        u.buffer = uint16_t((u.buffer & 0x00FF) | (v << 8));
        break;
    case 5:
        u.buffer = uint16_t((u.buffer & 0xFF00) | v);
        break;
    default:
        break;
    }
}

// coco_vhd_readwrite up to the file: what needs no file is answered at once.
void Vhd::command(uint8_t v)
{
    Unit& u = units_[select_];
    if (!u.mounted) {
        u.status = kVhdNoImage;
        return;
    }
    if (v > kVhdFlush) {
        u.status = kVhdBadCommand;
        return;
    }
    busy_ = true;
    submitted_ = staged_ = false;
    cmdUnit_ = select_;
    cmd_ = v;
    cmdLrn_ = u.lrn;
    cmdBuffer_ = u.buffer;
    trySubmit();
}

void Vhd::trySubmit()
{
    if (ioBusy_) return;                    // a dropped command's answer still owns buf_
    // The CPU is held from the command on, so memory is as it was then. Read once: over
    // I/O a read has effects, and a refused submit is tried again on every line.
    if (cmd_ == kVhdWrite && !staged_) {
        for (int i = 0; i < 256; i++) buf_[i] = rd_(ctx_, uint16_t(cmdBuffer_ + i));
        staged_ = true;
    }
    if (!port_.submit(VhdRequest{cmdUnit_, cmd_, cmdLrn_, buf_})) return;
    ioBusy_ = submitted_ = true;
    ioUnit_ = cmdUnit_;
    ioCmd_ = cmd_;
    ioMounts_ = units_[cmdUnit_].mounts;
}

void Vhd::tick()
{
    bool ok = false;
    if (ioBusy_ && port_.poll(ok)) {
        ioBusy_ = false;
        if (ioDiscard_) {
            // Dropped by a reset: the status MAME would show. Not after a remount, whose
            // $FF or $02 stands.
            ioDiscard_ = false;
            if (units_[ioUnit_].mounts == ioMounts_)
                units_[ioUnit_].status = ok || ioCmd_ == kVhdFlush ? kVhdOk : kVhdDenied;
        } else {
            finish(ok);
        }
    }
    if (busy_ && !submitted_) trySubmit();
}

void Vhd::finish(bool ok)
{
    Unit& u = units_[cmdUnit_];
    if (cmd_ == kVhdFlush) {
        u.status = kVhdOk;                  // MAME: always
    } else if (!ok) {
        u.status = kVhdDenied;
    } else {
        // Before the status, as in MAME; busy_ keeps a buffer over $FF80-$FF86 off them.
        if (cmd_ == kVhdRead)
            for (int i = 0; i < 256; i++) wr_(ctx_, uint16_t(cmdBuffer_ + i), buf_[i]);
        u.status = kVhdOk;
    }
    busy_ = submitted_ = false;
}

} // namespace emu
