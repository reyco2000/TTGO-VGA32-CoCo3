// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/sector_cache.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The disk task's write-through sector cache. Host-tested.
// ============================================================================

// The disk task's write-through sector cache and how a request goes through it. No
// Arduino or FreeRTOS here, so test/test_disk_service runs it natively.
//
// The rule is that a hit always equals what the file holds. A successful write puts the
// new bytes in the cache. Any failure drops the whole drive and not just that sector: the
// card sees a sector when FATFS moves off it, so a failure may belong to an earlier write
// that was already answered as good, and the file may no longer hold what the cache does.
//
// Floppies and hard disks share the eight entries. An entry is a drive id and a 32-bit
// key: drives 0-3 are the floppies, keyed by track, side and sector packed; the hard disks
// are drives kVhdCacheDrive and up, keyed by the 24-bit LRN. Different ids, so no floppy
// key can meet an LRN, and one set of rules (write-through, drop the drive on a failure)
// covers both. One cache rather than two: the same 2 KB of internal RAM, and whichever
// disk is busy gets the entries.
#pragma once
#include <cstdint>
#include <cstring>
#include "emu/jvc.h"
#include "emu/vhd.h"
#include "emu/wd1793.h"

constexpr uint8_t kVhdCacheDrive = 4;    // hard disk unit n is cache drive 4 + n

class SectorCache {
public:
    static constexpr int kEntries = 8;

    static uint32_t floppyKey(uint8_t track, uint8_t side, uint8_t sector)
    {
        return uint32_t(track) << 16 | uint32_t(side) << 8 | sector;
    }

    // The sector's bytes and a refreshed age, or nullptr.
    const uint8_t* find(uint8_t drive, uint32_t key)
    {
        Entry* e = lookup(drive, key);
        if (!e) return nullptr;
        e->age = ++clock_;
        return e->data;
    }
    const uint8_t* find(uint8_t drive, uint8_t track, uint8_t side, uint8_t sector)
    {
        return find(drive, floppyKey(track, side, sector));
    }

    // Replaces the sector's copy, or takes the oldest entry for it.
    void put(uint8_t drive, uint32_t key, const uint8_t* data)
    {
        Entry* e = lookup(drive, key);
        if (!e) e = victim();
        e->valid = true;
        e->drive = drive;
        e->key = key;
        e->age = ++clock_;
        memcpy(e->data, data, sizeof e->data);
    }
    void put(uint8_t drive, uint8_t track, uint8_t side, uint8_t sector, const uint8_t* data)
    {
        put(drive, floppyKey(track, side, sector), data);
    }

    void invalidateDrive(uint8_t drive)
    {
        for (Entry& e : entries_)
            if (e.drive == drive) e.valid = false;
    }

private:
    struct Entry {
        bool valid = false;
        uint8_t drive = 0;
        uint32_t key = 0;
        uint32_t age = 0;
        uint8_t data[256];
    };

    Entry* lookup(uint8_t drive, uint32_t key)
    {
        for (Entry& e : entries_)
            if (e.valid && e.drive == drive && e.key == key) return &e;
        return nullptr;
    }

    Entry* victim()
    {
        Entry* oldest = &entries_[0];
        for (Entry& e : entries_) {
            if (!e.valid) return &e;
            if (int32_t(e.age - oldest->age) < 0) oldest = &e;
        }
        return oldest;
    }

    Entry entries_[kEntries];
    uint32_t clock_ = 0;
};

enum class SectorResult : uint8_t { Hit, Read, Written, Failed };

// One request against one drive's image. r.buf is read or filled.
inline SectorResult serveSector(SectorCache& cache, emu::DiskImage& image, const emu::DiskRequest& r)
{
    if (r.write) {
        if (image.writeSector(r.track, r.side, r.sector, r.buf)) {
            cache.put(r.drive, r.track, r.side, r.sector, r.buf);
            return SectorResult::Written;
        }
    } else {
        if (const uint8_t* hit = cache.find(r.drive, r.track, r.side, r.sector)) {
            memcpy(r.buf, hit, 256);
            return SectorResult::Hit;
        }
        if (image.readSector(r.track, r.side, r.sector, r.buf)) {
            cache.put(r.drive, r.track, r.side, r.sector, r.buf);
            return SectorResult::Read;
        }
    }
    cache.invalidateDrive(r.drive);
    return SectorResult::Failed;
}

// One hard disk read or write against unit r.unit's image, file null if none is open.
// Flush is the caller's: it is no sector.
inline SectorResult serveVhd(SectorCache& cache, emu::DiskBackend* file, const emu::VhdRequest& r)
{
    const uint8_t drive = uint8_t(kVhdCacheDrive + r.unit);
    if (file && r.cmd == emu::kVhdWrite) {
        if (emu::vhdWriteSector(*file, r.lrn, r.buf)) {
            cache.put(drive, r.lrn, r.buf);
            return SectorResult::Written;
        }
    } else if (file && r.cmd == emu::kVhdRead) {
        if (const uint8_t* hit = cache.find(drive, r.lrn)) {
            memcpy(r.buf, hit, 256);
            return SectorResult::Hit;
        }
        if (emu::vhdReadSector(*file, r.lrn, r.buf)) {
            cache.put(drive, r.lrn, r.buf);
            return SectorResult::Read;
        }
    }
    cache.invalidateDrive(drive);
    return SectorResult::Failed;
}
