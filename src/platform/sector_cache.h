// license:BSD-3-Clause
// copyright-holders:reyco
// The disk task's write-through sector cache and how a request goes through it. No
// Arduino or FreeRTOS here, so test/test_disk_service runs it natively.
//
// The rule is that a hit always equals what the file holds. A successful write puts the
// new bytes in the cache. Any failure drops the whole drive and not just that sector: the
// card sees a sector when FATFS moves off it, so a failure may belong to an earlier write
// that was already answered as good, and the file may no longer hold what the cache does.
#pragma once
#include <cstdint>
#include <cstring>
#include "emu/jvc.h"
#include "emu/wd1793.h"

class SectorCache {
public:
    static constexpr int kEntries = 8;

    // The sector's bytes and a refreshed age, or nullptr.
    const uint8_t* find(uint8_t drive, uint8_t track, uint8_t side, uint8_t sector)
    {
        Entry* e = lookup(drive, track, side, sector);
        if (!e) return nullptr;
        e->age = ++clock_;
        return e->data;
    }

    // Replaces the sector's copy, or takes the oldest entry for it.
    void put(uint8_t drive, uint8_t track, uint8_t side, uint8_t sector, const uint8_t* data)
    {
        Entry* e = lookup(drive, track, side, sector);
        if (!e) e = victim();
        e->valid = true;
        e->drive = drive;
        e->track = track;
        e->side = side;
        e->sector = sector;
        e->age = ++clock_;
        memcpy(e->data, data, sizeof e->data);
    }

    void invalidateDrive(uint8_t drive)
    {
        for (Entry& e : entries_)
            if (e.drive == drive) e.valid = false;
    }

private:
    struct Entry {
        bool valid = false;
        uint8_t drive = 0, track = 0, side = 0, sector = 0;
        uint32_t age = 0;
        uint8_t data[256];
    };

    Entry* lookup(uint8_t drive, uint8_t track, uint8_t side, uint8_t sector)
    {
        for (Entry& e : entries_)
            if (e.valid && e.drive == drive && e.track == track && e.side == side && e.sector == sector) return &e;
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
