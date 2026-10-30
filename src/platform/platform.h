// license:BSD-3-Clause
// copyright-holders:reyco
// What the platform files share. Only src/platform includes this: src/emu must
// stay free of Arduino and ESP-IDF.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include "emu/coco3.h"

extern emu::Coco3 g_machine;

// --- main.cpp ---------------------------------------------------------------
// Set g_pauseRequest, then wait for g_paused: emuTask stops between frames and
// stays stopped until the request is cleared. Time spent paused is not owed.
// After clearing the request, wait for !g_paused before requesting again:
// g_paused still reads true until emuTask has resumed, so it would not yet
// acknowledge the new request.
extern std::atomic<bool> g_pauseRequest, g_paused;
void emuTask(void*);

// --- ram_alloc.cpp ----------------------------------------------------------
// Blocks 0x38-0x3F from internal RAM, the others from PSRAM. All or nothing: on
// failure nothing stays allocated or attached and *failedBlock names the block.
bool allocateCocoRam(emu::Coco3&, int* failedBlock = nullptr);

// --- rom_loader.cpp ---------------------------------------------------------
constexpr const char* kSdMountPath = "/sdcard";     // FAT volume, for stdio paths
constexpr const char* kRomDir = "/coco/roms/";      // relative to the volume

struct RomSet { uint8_t* coco3; uint8_t* disk; };
enum class RomError { Ok, NoCard, Missing, BadSize, NoMemory };

// Mounts the card through FabGL on this board's pins. Call from core 0: the SPI
// interrupt lands on the calling core. Later calls return the first result, so
// the disk service can call this too.
bool sdMount();
// On failure *failedName and *expected describe the file (not for NoCard) and
// roms holds nothing. On success release the buffers with freeRoms().
RomError loadRoms(RomSet&, const char** failedName, size_t* expected);
void freeRoms(RomSet&);
// Shows msg on VGA and on Serial and never returns. Only safe before emuTask and
// before VGA output start: it brings up FabGL's text controller, which takes the
// I2S peripheral and would clash with a running VGA driver.
[[noreturn]] void fatalHalt(const char* msg);

// --- perf.cpp ---------------------------------------------------------------
struct PerfStats {
    uint32_t frameUs;           // wall time per frame, wait included
    uint32_t emuUsPerFrame;     // time inside runFrame()
    uint32_t idlePct;           // share of wall time spent waiting for the schedule
    float    emuMhz;            // emulated CPU cycles per microsecond of wall time
    uint32_t frames;            // since boot
};
extern PerfStats g_perf;        // written by core 1: read it through perfSnapshot()

// Core 1, once per frame. Averages over about a second, then publishes.
void perfFrame(uint32_t emuUs, uint32_t waitUs, uint32_t cpuCycles);
PerfStats perfSnapshot();
void perfPrint();               // one line to Serial; not from core 1
