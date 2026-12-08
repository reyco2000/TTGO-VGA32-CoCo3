// license:BSD-3-Clause
// copyright-holders:Dirk Best, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/jvc.cpp
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  JVC disk image geometry and sector access, derived from MAME
//  lib/formats/jvc_dsk.cpp.
// ============================================================================
#include "emu/jvc.h"

namespace emu {

static constexpr uint32_t kMaxTracks = 80;
static constexpr uint32_t kMaxSectorsPerTrack = 39;  // MAME load(): spt * size must be <= 10000

JvcError jvcParse(uint32_t fileSize, const uint8_t* header, JvcGeometry& out) {
  if (fileSize == 0) return JvcError::Empty;
  uint32_t hs = fileSize % 256;
  if (hs >= 5) return JvcError::BadHeader;  // MAME rejects >= 5 (5 = attribute flag, unsupported)
  if (hs > 0 && header == nullptr) return JvcError::BadHeader;

  uint32_t spt = 18, sides = 1, code = 1, first = 1;
  // MAME's fallthrough switch: fields beyond the header length keep their defaults.
  if (hs >= 1) spt = header[0];
  if (hs >= 2) sides = header[1];
  if (hs >= 3) code = header[2];
  if (hs >= 4) first = header[3];

  if (spt == 0 || sides == 0) return JvcError::BadHeader;
  if (code != 1) return JvcError::BadHeader;          // only 256-byte sectors supported
  if (sides > 2) return JvcError::BadHeader;
  if (spt > kMaxSectorsPerTrack) return JvcError::BadHeader;
  if (first + spt - 1 > 255) return JvcError::BadHeader;  // sector ids are 8 bit

  uint32_t data = fileSize - hs;
  uint32_t perTrack = spt * sides * 256;
  uint32_t tracks = data / perTrack;
  if (tracks > kMaxTracks) return JvcError::TooLarge;
  if (tracks * perTrack != data) return JvcError::BadSize;
  if (tracks == 0) return JvcError::Empty;  // header only, no sector data

  out.headerSize = (uint8_t)hs;
  out.sectorsPerTrack = (uint8_t)spt;
  out.sides = (uint8_t)sides;
  out.firstSector = (uint8_t)first;
  out.sectorSize = 256;
  out.tracks = (uint8_t)tracks;
  return JvcError::Ok;
}

bool DiskImage::mount(DiskBackend* b) {
  unmount();
  if (!b) { err_ = JvcError::Empty; return false; }
  uint32_t sz = b->size();
  uint8_t hdr[4] = {0, 0, 0, 0};
  uint32_t hs = sz % 256;
  if (hs > 0 && hs < 5 && !b->readAt(0, hdr, hs)) { err_ = JvcError::BadHeader; return false; }
  JvcGeometry g;
  err_ = jvcParse(sz, hdr, g);
  if (err_ != JvcError::Ok) return false;
  geo_ = g;
  be_ = b;
  return true;
}

void DiskImage::unmount() { be_ = nullptr; geo_ = JvcGeometry(); err_ = JvcError::Ok; }

bool DiskImage::locate(uint8_t track, uint8_t side, uint8_t sector, uint32_t& off) const {
  if (!be_) return false;
  if (track >= geo_.tracks || side >= geo_.sides) return false;
  if (sector < geo_.firstSector) return false;
  uint32_t idx = (uint32_t)sector - geo_.firstSector;
  if (idx >= geo_.sectorsPerTrack) return false;
  uint32_t lin = ((uint32_t)track * geo_.sides + side) * geo_.sectorsPerTrack + idx;
  off = lin * 256u + geo_.headerSize;
  return off + 256u <= be_->size();  // backend may have shrunk since mount
}

bool DiskImage::readSector(uint8_t track, uint8_t side, uint8_t sector, uint8_t* buf) {
  uint32_t off;
  if (!buf || !locate(track, side, sector, off)) return false;
  return be_->readAt(off, buf, 256);
}

bool DiskImage::writeSector(uint8_t track, uint8_t side, uint8_t sector, const uint8_t* buf) {
  uint32_t off;
  if (!buf || be_ == nullptr || be_->readOnly() || !locate(track, side, sector, off)) return false;
  return be_->writeAt(off, buf, 256);
}

bool jvcCreateBlank(DiskBackend& b, uint8_t tracks, uint8_t sides) {
  if (tracks == 0 || tracks > kMaxTracks || sides < 1 || sides > 2 || b.readOnly()) return false;
  uint32_t off = 0;
  if (sides == 2) {
    const uint8_t hdr[2] = {18, 2};
    if (!b.writeAt(0, hdr, 2)) return false;
    off = 2;
  }
  uint8_t sec[256];
  for (int i = 0; i < 256; i++) sec[i] = 0xFF;
  uint32_t n = (uint32_t)tracks * sides * 18;
  for (uint32_t i = 0; i < n; i++, off += 256)
    if (!b.writeAt(off, sec, 256)) return false;
  return true;
}

}  // namespace emu
