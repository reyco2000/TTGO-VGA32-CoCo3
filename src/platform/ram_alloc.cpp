// license:BSD-3-Clause
// copyright-holders:reyco
#include <Arduino.h>
#include "esp_heap_caps.h"
#include "platform/platform.h"

using namespace emu;

// The ROM, cartridge and ROM-write scratch (56 KB, emu::RomBuffers) from internal RAM, as one
// heap block: not static, so the static DRAM segment keeps room for WiFi (Task 40). Not
// malloc()/new: anything of 4096 bytes or more goes to PSRAM, and the ROM has to stay internal.
bool allocateRomBuffers(Coco3& m)
{
    void* p = heap_caps_malloc(sizeof(RomBuffers), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) return false;
    m.attachRomBuffers(static_cast<RomBuffers*>(p));
    return true;
}

// All 2 MB, all from PSRAM (Task 39), whatever the size in use, so the F3 menu's switch never allocates.
bool allocateCocoRam(Coco3& m, int* failedBlock)
{
    uint8_t* blocks[kMaxBlockCount] = {};
    for (uint32_t b = 0; b < kMaxBlockCount; b++) {
        blocks[b] = static_cast<uint8_t*>(ps_malloc(kBlockSize));
        if (!blocks[b]) {
            for (uint32_t i = 0; i < b; i++) free(blocks[i]);
            if (failedBlock) *failedBlock = int(b);
            return false;
        }
    }
    for (uint32_t b = 0; b < kMaxBlockCount; b++) m.attachRam(int(b), blocks[b]);
    return true;
}
