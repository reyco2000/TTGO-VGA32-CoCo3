// license:BSD-3-Clause
// copyright-holders:reyco
#include <Arduino.h>
#include "esp_heap_caps.h"
#include "platform/platform.h"

using namespace emu;

namespace {

constexpr uint32_t kInternal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
constexpr uint32_t kPsram = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

} // namespace

// The ROM, cartridge and ROM-write scratch (56 KB, emu::RomBuffers) as one heap block: not
// static, so the static DRAM segment keeps room for WiFi (Task 40). Not malloc()/new: anything
// of 4096 bytes or more goes to PSRAM, and with the network off the ROM stays internal.
bool allocateRomBuffers(Coco3& m, bool network)
{
    void* p = heap_caps_malloc(sizeof(RomBuffers), network ? kPsram : kInternal);
    if (!p) return false;
    m.attachRomBuffers(static_cast<RomBuffers*>(p));
    return true;
}

// All 2 MB whatever the size in use, so the F3 menu's switch never allocates. With the network
// off blocks 0x38-0x3F come from internal RAM (as before Task 39); with it on all from PSRAM.
bool allocateCocoRam(Coco3& m, bool network, int* failedBlock)
{
    uint8_t* blocks[kMaxBlockCount] = {};
    for (uint32_t b = 0; b < kMaxBlockCount; b++) {
        const bool internal = !network && b >= 0x38 && b <= 0x3F;
        blocks[b] = static_cast<uint8_t*>(heap_caps_malloc(kBlockSize, internal ? kInternal : kPsram));
        if (!blocks[b]) {
            for (uint32_t i = 0; i < b; i++) heap_caps_free(blocks[i]);
            if (failedBlock) *failedBlock = int(b);
            return false;
        }
    }
    for (uint32_t b = 0; b < kMaxBlockCount; b++) m.attachRam(int(b), blocks[b]);
    return true;
}
