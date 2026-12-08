// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/disk_backend.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Abstract byte-addressed storage behind a disk image (SD file on device, memory in tests).
// ============================================================================
#pragma once
#include <cstdint>

namespace emu {

class DiskBackend {
 public:
  virtual ~DiskBackend() = default;
  virtual uint32_t size() const = 0;
  virtual bool readAt(uint32_t off, uint8_t* buf, uint32_t len) = 0;
  virtual bool writeAt(uint32_t off, const uint8_t* buf, uint32_t len) = 0;
  virtual bool readOnly() const = 0;
};

}  // namespace emu
