// license:BSD-3-Clause
// copyright-holders:Dirk Best, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/jvc.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  JVC disk image geometry and sector access, derived from MAME lib/formats/jvc_dsk.cpp.
// ============================================================================
#pragma once
#include <cstdint>
#include "emu/disk_backend.h"

namespace emu {

struct JvcGeometry {
  uint8_t headerSize = 0, sectorsPerTrack = 18, sides = 1, firstSector = 1;
  uint16_t sectorSize = 256;
  uint8_t tracks = 0;
};

enum class JvcError : uint8_t { Ok, Empty, BadHeader, BadSize, TooLarge };

// header: the first min(fileSize % 256, 4) bytes of the file (may be null when headerSize is 0).
JvcError jvcParse(uint32_t fileSize, const uint8_t* header, JvcGeometry& out);

class DiskImage {
 public:
  bool mount(DiskBackend*);
  void unmount();
  bool mounted() const { return be_ != nullptr; }
  const JvcGeometry& geo() const { return geo_; }
  JvcError lastError() const { return err_; }
  bool readSector(uint8_t track, uint8_t side, uint8_t sector, uint8_t* buf256);   // false = RNF
  bool writeSector(uint8_t track, uint8_t side, uint8_t sector, const uint8_t* buf256);
  bool readOnly() const { return be_ == nullptr || be_->readOnly(); }

 private:
  bool locate(uint8_t track, uint8_t side, uint8_t sector, uint32_t& off) const;
  DiskBackend* be_ = nullptr;
  JvcGeometry geo_;
  JvcError err_ = JvcError::Ok;
};

// 0xFF-filled blank image. One-sided: no header. Two-sided: 2-byte header {18, 2} as MAME's save().
bool jvcCreateBlank(DiskBackend&, uint8_t tracks, uint8_t sides);

}  // namespace emu
