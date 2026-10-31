// license:BSD-3-Clause
// copyright-holders:reyco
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
constexpr uint32_t kBlockCount          = 64;
constexpr uint32_t kAudioRingSize       = 1024;
// What the speaker rests at with nothing playing, about mid-scale. Between MAME's silence
// (0x80 on an unsigned scale) and where the ROM leaves the DAC (124), so a change between
// them is a couple of steps and no click.
constexpr uint8_t  kAudioIdle           = 0x7E;
} // namespace emu
