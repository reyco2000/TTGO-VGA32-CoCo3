// license:BSD-3-Clause
// copyright-holders:Olivier Galibert, Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/wd1793.cpp
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Floppy controller at sector level plus the CoCo FD-502 latch, after MAME
//  devices/machine/wd_fdc.cpp and devices/bus/coco/coco_fdc.cpp.
// ============================================================================
#include "emu/wd1793.h"
#include <cstring>

namespace emu {

namespace {

// wd_fdc.h. Bits 1, 2 and 5 mean different things for Type I and Type II/III.
enum : uint8_t {
    S_BUSY = 0x01, S_DRQ = 0x02, S_IP = 0x02, S_TR00 = 0x04, S_LOST = 0x04, S_CRC = 0x08,
    S_RNF = 0x10, S_SPIN = 0x20, S_DDM = 0x20, S_WF = 0x20, S_WP = 0x40, S_NRDY = 0x80,
};
enum : uint8_t { I_IDX = 0x04, I_IMM = 0x08 };
enum : uint8_t { L_MOTOR = 0x08, L_DDEN_NMI = 0x20, L_DS3_SIDE = 0x40, L_HALT_EN = 0x80 };

// E clocks at 894886 Hz.
constexpr int32_t kRevCycles   = 178977;    // 300 rpm
constexpr int32_t kIndexCycles = 1790;      // floppy.cpp: stays high for ~2 ms
constexpr int32_t kByteCycles  = 29;        // 32 us per MFM byte
constexpr int32_t kNotFoundCycles = 5 * kRevCycles;     // wd_fdc.cpp index_callback: counter == 5
constexpr int32_t kProtectCycles  = 86;     // wd_fdc.cpp: command commit + 145 clocks
constexpr int32_t kCrcCycles   = 2 * kByteCycles;
// Sector level: shorter than the drive (a step is at least 6 ms, half a
// revolution is 100 ms), still long enough for the instructions after a
// command write to run.
constexpr int32_t kType1Cycles  = 512;
constexpr int32_t kSearchCycles = 256;
constexpr int32_t kNextSectorCycles = 64;
// An unserviced DRQ ends the transfer when the rest of the bytes would have gone
// by. The slack is what the once a line tick() can be late by.
constexpr int32_t kLostSlack = 2 * 57;
constexpr int kWriteFirstByteBytes = 8;     // wd_fdc.cpp WRITE_SECTOR_PRE_BYTE: DRQ at 2, checked at 10
constexpr int kTrackBytes = 6250;           // one revolution at 250 kbit/s MFM
constexpr int kDriveCylinders = 42;         // FLOPPY_525_DD

uint16_t crcAdd(uint16_t crc, uint8_t b)
{
    crc ^= uint16_t(b) << 8;
    for (int i = 0; i < 8; i++) crc = uint16_t(crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1);
    return crc;
}

} // namespace

Wd1793::Wd1793(DiskPort& port) : port_(port) { reset(); }

// wd_fdc.cpp mr_w, coco_fdc.cpp device_reset. The heads stay where they are.
void Wd1793::reset()
{
    ioDiscard_ = ioBusy_;
    status_ = 0;
    sector_ = 1;
    deferred_ = -1;
    intrqCond_ = 0;
    drq_ = intrq_ = false;
    stepTowardZero_ = true;
    latch_ = 0;
    sel_ = side_ = 0;
    motor_ = false;
    singleDensity_ = false;
    phase_ = Phase::Idle;
    updateLines();
    // wd_fdc.cpp mr_w: without motor control the chip restores out of reset.
    status_ |= S_BUSY;
    execute(0x03);
}

void Wd1793::setDrive(int n, DiskImage* img)
{
    if (n >= 0 && n < 4) drives_[n] = img;
}

// coco_fdc.cpp device_add_mconfig: drives 0 and 1 are fitted, 2 and 3 are not.
bool Wd1793::drivePresent() const { return sel_ < 2 || disk(); }

// --------------------------------------------------------------------------
//  FD-502 latch and lines: coco_fdc.cpp dskreg_w, update_lines
// --------------------------------------------------------------------------

EMU_HOT void Wd1793::updateLines()
{
    if (intrq_) latch_ &= uint8_t(~L_HALT_EN);
    nmi_ = intrq_ && (latch_ & L_DDEN_NMI);
    halt_ = !drq_ && (latch_ & L_HALT_EN);
}

EMU_HOT void Wd1793::writeLatch(uint8_t v)
{
    latch_ = v;
    uint8_t d = 0;
    if (v & 0x04) d = 2;
    else if (v & 0x02) d = 1;
    else if (v & 0x01) d = 0;
    else if (v & L_DS3_SIDE) d = 3;
    sel_ = d;
    side_ = (v & L_DS3_SIDE) && d != 3;
    motor_ = v & L_MOTOR;
    singleDensity_ = !(v & L_DDEN_NMI);
    updateLines();
}

// --------------------------------------------------------------------------
//  Registers: wd_fdc.cpp status_r, data_r, data_w, cmd_w
// --------------------------------------------------------------------------

EMU_HOT uint8_t Wd1793::readStatus()
{
    if (intrq_ && !(intrqCond_ & I_IMM)) {
        intrq_ = false;
        updateLines();
    }
    if (statusType1_) {
        status_ &= uint8_t(~(S_IP | S_TR00 | S_WP));
        if (spinning() && revPos_ < uint32_t(kIndexCycles)) status_ |= S_IP;
        if (drivePresent() && head_[sel_] == 0) status_ |= S_TR00;
        DiskImage* d = disk();
        if (d && d->readOnly()) status_ |= S_WP;
    } else {
        status_ = drq_ ? uint8_t(status_ | S_DRQ) : uint8_t(status_ & ~S_DRQ);
    }
    // coco_fdc.cpp set_force_ready(true): S_NRDY never shows.
    return status_;
}

EMU_HOT uint8_t Wd1793::read(uint8_t reg)
{
    switch (reg) {
    case 0: return readStatus();
    case 1: return track_;
    case 2: return sector_;
    case 3: break;
    default: return 0xFF;
    }
    const uint8_t v = data_;
    if (drq_) {
        drq_ = false;
        if (phase_ == Phase::ReadData) {
            // The next byte is there at once, not 32 us later: the CPU never
            // waits inside a sector, and DRQ only stays low past the last byte.
            if (pos_ < len_) {
                data_ = buf_[pos_++];
                raiseDrq(len_ - pos_);
            } else {
                phase_ = Phase::Crc;
                delay_ = kCrcCycles;
            }
        }
        updateLines();
    }
    return v;
}

EMU_HOT void Wd1793::raiseDrq(int bytesLeft)
{
    drq_ = true;
    lost_ = bytesLeft * kByteCycles + kLostSlack;
}

EMU_HOT void Wd1793::write(uint8_t reg, uint8_t v)
{
    switch (reg) {
    case 0: command(v); return;
    case 1: track_ = v; return;
    case 2: sector_ = v; return;
    case 3: break;
    default: return;
    }
    data_ = v;
    if (!drq_) return;
    drq_ = false;
    if (phase_ == Phase::WriteData) {
        buf_[pos_++] = v;
        if (pos_ < len_) {
            raiseDrq(len_ - pos_);
        } else {
            phase_ = Phase::WriteIo;
            startIo(true, sector_);
        }
    } else if (phase_ == Phase::WriteTrack) {
        trackByte(v);
    }
    updateLines();
}

void Wd1793::command(uint8_t v)
{
    // wd_fdc.cpp cmd_w: the flip-flop falls on any command write.
    intrq_ = false;
    if ((v & 0xF0) == 0xD0) {
        forceInterrupt(v);
    } else if ((status_ & S_BUSY) && phase_ != Phase::Type1) {
        // wd_fdc.cpp do_cmd_w: waits for the live command, which here gives up
        // the bytes still to transfer. An I/O in flight still gets its answer.
        drq_ = false;
        if (deferred_ < 0) deferred_ = v;
        if (phase_ == Phase::ReadData || phase_ == Phase::WriteData || phase_ == Phase::WriteTrack) {
            phase_ = Phase::Crc;
            delay_ = kCrcCycles;
        }
    } else {
        intrqCond_ = 0;
        status_ |= S_BUSY;
        drq_ = false;
        execute(v);
    }
    updateLines();
}

// wd_fdc.cpp interrupt_start. An I/O in flight cannot be recalled: its answer is
// dropped when it lands and the next command that needs the buffer waits for it.
void Wd1793::forceInterrupt(uint8_t v)
{
    if (status_ & S_BUSY) {
        phase_ = Phase::Idle;
        status_ &= uint8_t(~S_BUSY);
        deferred_ = -1;
        ioDiscard_ = ioBusy_;
    } else {
        statusType1_ = true;
    }
    drq_ = false;
    intrqCond_ = v & 0x0F;
    if (v & I_IMM) intrq_ = true;
}

void Wd1793::moveHead(int steps, bool towardZero)
{
    if (!drivePresent()) return;            // no drive on that select line
    DiskImage* d = disk();
    int maxCyl = kDriveCylinders - 1;
    if (d && d->geo().tracks > kDriveCylinders) maxCyl = d->geo().tracks - 1;
    int c = head_[sel_] + (towardZero ? -steps : steps);
    head_[sel_] = uint8_t(c < 0 ? 0 : c > maxCyl ? maxCyl : c);
}

// wd_fdc.cpp do_cmd_w and the *_start functions.
void Wd1793::execute(uint8_t v)
{
    command_ = v;
    const uint8_t type = v & 0xF0;
    if (type < 0x80) {                      // seek_start
        status_ &= uint8_t(~(S_CRC | S_RNF | S_SPIN));
        statusType1_ = true;
        if (type == 0x00) {
            stepTowardZero_ = true;
            moveHead(255, true);
            track_ = 0;
        } else if (type == 0x10) {
            stepTowardZero_ = data_ <= track_;
            moveHead(stepTowardZero_ ? track_ - data_ : data_ - track_, stepTowardZero_);
            track_ = data_;
        } else {
            if (type >= 0x40) stepTowardZero_ = type >= 0x60;
            moveHead(1, stepTowardZero_);
            if (v & 0x10) track_ = uint8_t(track_ + (stepTowardZero_ ? -1 : 1));
        }
        phase_ = Phase::Type1;
        delay_ = kType1Cycles;
        return;
    }

    statusType1_ = false;
    switch (type) {
    case 0xE0:
        status_ &= uint8_t(~(S_LOST | S_RNF));
        phase_ = Phase::ReadTrack;
        delay_ = kRevCycles;
        return;
    case 0xC0:
        status_ &= uint8_t(~(S_WP | S_DDM | S_LOST | S_RNF));
        break;
    case 0xF0:
        status_ &= uint8_t(~(S_WP | S_DDM | S_LOST | S_RNF));
        break;
    default:
        status_ &= uint8_t(~(S_CRC | S_LOST | S_RNF | S_WP | S_DDM));
        break;
    }
    phase_ = Phase::Search;
    delay_ = kSearchCycles;
    if (type == 0xA0 || type == 0xF0) {     // SETTLE_DONE: the sensor comes first
        DiskImage* d = disk();
        if (d && d->readOnly()) {
            phase_ = Phase::Protected;
            delay_ = kProtectCycles;
        }
    }
}

// --------------------------------------------------------------------------
//  Time
// --------------------------------------------------------------------------

EMU_HOT void Wd1793::tick(int cycles)
{
    if (spinning()) {
        revPos_ += uint32_t(cycles);
        if (revPos_ >= uint32_t(kRevCycles)) {
            revPos_ -= uint32_t(kRevCycles);
            // wd_fdc.cpp index_callback, sub state IDLE.
            if (phase_ == Phase::Idle && (intrqCond_ & I_IDX) && !intrq_) {
                intrq_ = true;
                updateLines();
            }
        }
    }
    if (ioBusy_) pollIo();
    if (phase_ != Phase::Idle) step(cycles);
}

void Wd1793::pollIo()
{
    bool ok = false;
    if (!port_.poll(ok)) return;
    ioBusy_ = false;
    if (ioDiscard_) ioDiscard_ = false;
    else ioDone(ok);
}

void Wd1793::startIo(bool write, uint8_t sector)
{
    const DiskRequest r{sel_, head_[sel_], side_, sector, write, buf_};
    if (!ioBusy_ && port_.submit(r)) ioBusy_ = true;
}

EMU_HOT void Wd1793::step(int cycles)
{
    switch (phase_) {
    case Phase::ReadData:
    case Phase::WriteData:
    case Phase::WriteTrack:
        if (drq_) {
            lost_ -= cycles;
            if (lost_ <= 0) lostData();
        }
        break;

    case Phase::ReadIo:
        if (!ioBusy_) startIo(false, sector_);  // refused last time
        break;
    case Phase::WriteIo:
        if (!ioBusy_) startIo(true, sector_);
        break;
    case Phase::TrackIo:
        if (!ioBusy_) startIo(true, twSector_);
        break;

    case Phase::Type1:
        delay_ -= cycles;
        if (delay_ > 0) break;
        if (command_ & 0x04) {
            phase_ = Phase::Verify;
            delay_ = kSearchCycles;
        } else {
            finish();
        }
        break;

    case Phase::Protected:
        delay_ -= cycles;
        if (delay_ > 0) break;
        status_ |= S_WP;
        finish();
        break;

    case Phase::Crc:
        delay_ -= cycles;
        if (delay_ > 0) break;
        if ((command_ & 0xD0) == 0x90 && deferred_ < 0) {   // $9x and $Bx: `m`
            sector_++;
            phase_ = Phase::Search;
            delay_ = kNextSectorCycles;
        } else {
            finish();
        }
        break;

    // Nothing passes under the head unless a disk turns (floppy.cpp mon_w).
    case Phase::Verify:
        if (!spinning()) break;
        delay_ -= cycles;
        if (delay_ > 0) break;
        // wd_fdc.cpp SEEK_DONE, SCAN_ID: an ID with the track register's number.
        if (idFieldsReadable() && head_[sel_] == track_) {
            finish();
        } else {
            phase_ = Phase::NotFound;
            delay_ = kNotFoundCycles;
        }
        break;

    case Phase::Search:
        if (!spinning()) break;
        if (delay_ > 0) delay_ -= cycles;
        if (delay_ <= 0 && !ioBusy_) searchDone();  // an aborted request may still own buf_
        break;

    case Phase::NotFound:
        if (!spinning()) break;
        delay_ -= cycles;
        if (delay_ > 0) break;
        status_ |= S_RNF;
        finish();
        break;

    case Phase::ReadTrack:
        if (!spinning()) break;
        delay_ -= cycles;
        if (delay_ > 0) break;
        status_ |= S_LOST;                  // no raw track at sector level: no data came
        finish();
        break;

    default:
        break;
    }
}

bool Wd1793::idFieldsReadable() const
{
    const DiskImage* d = disk();
    return d && !singleDensity_ && head_[sel_] < d->geo().tracks && side_ < d->geo().sides;
}

// wd_fdc.cpp sector_matches. An ID carries the head's cylinder and side.
bool Wd1793::sectorFound() const
{
    if (!idFieldsReadable() || head_[sel_] != track_) return false;
    const JvcGeometry& g = disk()->geo();
    if (sector_ < g.firstSector || unsigned(sector_) >= unsigned(g.firstSector) + g.sectorsPerTrack) return false;
    return !(command_ & 0x02) || bool(command_ & 0x08) == bool(side_);
}

void Wd1793::searchDone()
{
    const uint8_t type = command_ & 0xF0;
    bool found = false;
    switch (type) {
    case 0x80: case 0x90:
        found = sectorFound();
        if (found) {
            phase_ = Phase::ReadIo;
            startIo(false, sector_);
        }
        break;
    case 0xA0: case 0xB0:
        found = sectorFound();
        if (found) {
            pos_ = 0;
            len_ = 256;
            phase_ = Phase::WriteData;
            raiseDrq(kWriteFirstByteBytes);
        }
        break;
    case 0xC0:
        found = idFieldsReadable();
        if (found) {
            const JvcGeometry& g = disk()->geo();
            buf_[0] = head_[sel_];
            buf_[1] = side_;
            buf_[2] = uint8_t(g.firstSector + nextId_);
            buf_[3] = 1;                    // 256 bytes
            nextId_ = uint8_t((nextId_ + 1) % g.sectorsPerTrack);
            uint16_t crc = crcAdd(0xCDB4, 0xFE);   // wd_fdc.cpp: $CDB4 after the three A1s
            for (int i = 0; i < 4; i++) crc = crcAdd(crc, buf_[i]);
            buf_[4] = uint8_t(crc >> 8);
            buf_[5] = uint8_t(crc);
            sector_ = buf_[0];              // wd_fdc.cpp READ_ID_BLOCK_TO_DMA_BYTE
            pos_ = 1;
            len_ = 6;
            data_ = buf_[0];
            phase_ = Phase::ReadData;
            raiseDrq(len_ - pos_);
        }
        break;
    default:                                // $Fx: drive and disk are enough
        found = true;
        twState_ = TrackParse::Scan;
        twSync_ = twHaveId_ = false;
        twBytes_ = 0;
        phase_ = Phase::WriteTrack;
        raiseDrq(kTrackBytes);
        break;
    }
    if (!found) {
        phase_ = Phase::NotFound;
        delay_ = kNotFoundCycles;
    }
    updateLines();
}

void Wd1793::ioDone(bool ok)
{
    switch (phase_) {
    case Phase::ReadIo:
        if (!ok) {
            status_ |= S_RNF;
            finish();
            return;
        }
        pos_ = 1;
        len_ = 256;
        data_ = buf_[0];
        phase_ = Phase::ReadData;
        raiseDrq(len_ - pos_);
        updateLines();
        return;
    case Phase::WriteIo:
        if (!ok) {
            status_ |= S_WF;
            finish();
        } else if (status_ & S_LOST) {
            finish();
        } else {
            phase_ = Phase::Crc;
            delay_ = kCrcCycles;
        }
        return;
    case Phase::TrackIo:
        if (!ok) {
            status_ |= S_WF;
            finish();
        } else if (twBytes_ >= kTrackBytes) {
            phase_ = Phase::Crc;
            delay_ = kCrcCycles;
        } else {
            phase_ = Phase::WriteTrack;
            raiseDrq(kTrackBytes - twBytes_);
            updateLines();
        }
        return;
    default:
        return;
    }
}

// wd_fdc.cpp set_drq and the `if(drq)` checks while writing: the rest of a sector
// being written is zeros. An unserviced first byte writes nothing.
void Wd1793::lostData()
{
    status_ |= S_LOST;
    drq_ = false;
    if (phase_ == Phase::WriteData && pos_ > 0) {
        memset(buf_ + pos_, 0, size_t(len_ - pos_));
        phase_ = Phase::WriteIo;
        startIo(true, sector_);
        updateLines();
    } else {
        finish();
    }
}

// wd_fdc.cpp command_end.
void Wd1793::finish()
{
    phase_ = Phase::Idle;
    status_ &= uint8_t(~S_BUSY);
    drq_ = false;
    intrq_ = true;
    updateLines();
    if (deferred_ >= 0) {
        const uint8_t v = uint8_t(deferred_);
        deferred_ = -1;
        status_ |= S_BUSY;
        execute(v);
        updateLines();
    }
}

// Write Track at sector level: wd_fdc.cpp WRITE_TRACK_DATA's control bytes pick
// out the marks, and each sector goes to the port as its data completes, DRQ
// low meanwhile. buf_ is the only buffer needed. The image keeps sectors only,
// so the ID's track and side are not stored: a sector lands where the head is.
void Wd1793::trackByte(uint8_t v)
{
    twBytes_++;
    bool commit = false;
    if (!singleDensity_) {                  // an FM track has no place in an MFM image
        switch (twState_) {
        case TrackParse::Scan:
            if ((v == 0xFE || v == 0xFB || v == 0xF8) && twSync_) {
                if (v == 0xFE) {
                    twState_ = TrackParse::IdField;
                    twIdPos_ = 0;
                } else if (twHaveId_) {
                    twHaveId_ = false;
                    twState_ = TrackParse::Data;
                    twDataLeft_ = uint16_t(128u << (twSize_ & 3));
                    pos_ = 0;
                }
            }
            twSync_ = v == 0xF5;
            break;
        case TrackParse::IdField:
            if (twIdPos_ == 2) twSector_ = v;
            else if (twIdPos_ == 3) twSize_ = v;
            if (++twIdPos_ == 4) {
                twHaveId_ = true;
                twState_ = TrackParse::Scan;
                twSync_ = false;
            }
            break;
        case TrackParse::Data:
            if (pos_ < sizeof buf_) buf_[pos_++] = v;
            if (--twDataLeft_ == 0) {
                twState_ = TrackParse::Scan;
                twSync_ = false;
                commit = pos_ == sizeof buf_ && (twSize_ & 3) == 1;   // JVC here is 256 bytes a sector
            }
            break;
        }
    }
    if (commit) {
        phase_ = Phase::TrackIo;
        startIo(true, twSector_);
    } else if (twBytes_ >= kTrackBytes) {
        phase_ = Phase::Crc;
        delay_ = kCrcCycles;
    } else {
        raiseDrq(kTrackBytes - twBytes_);
    }
}

} // namespace emu
