// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/config.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Build-wide constants: frame timing, RAM blocks and the EMU_HOT attribute.
// ============================================================================
#pragma once
#include <cstdint>

#if defined(ARDUINO_ARCH_ESP32) || defined(ESP_PLATFORM)
#include "esp_attr.h"
#define EMU_HOT IRAM_ATTR
#else
#define EMU_HOT
#endif

namespace emu {
constexpr int      kLinesPerFrame       = 262;
constexpr uint32_t kCyclesPerLineNormal = 0x0038E000; // 16.16 fixed, 56.875
constexpr uint32_t kCyclesPerLineFast   = 0x0071C000; // 16.16 fixed, 113.75
constexpr uint32_t kFramePeriodUs       = 16683;
constexpr uint32_t kBlockSize           = 0x2000;
// 8K blocks of RAM. Power-on is 512K, MAME's default; the F3 menu can make it 2 MB,
// whose 256 blocks are all allocated at boot so the switch never allocates.
constexpr uint32_t kBlockCount          = 64;
constexpr uint32_t kMaxBlockCount       = 256;
constexpr uint32_t kAudioRingSize       = 1024;
// What the speaker rests at with nothing playing, about mid-scale. Between MAME's silence
// (0x80 on an unsigned scale) and where the ROM leaves the DAC (124), so a change between
// them is a couple of steps and no click.
constexpr uint8_t  kAudioIdle           = 0x7E;
} // namespace emu
