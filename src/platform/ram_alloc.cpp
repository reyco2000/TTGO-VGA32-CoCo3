// license:BSD-3-Clause
// copyright-holders:reyco
#include <Arduino.h>
#include "esp_heap_caps.h"
#include "platform/platform.h"

using namespace emu;

// All 2 MB whatever the size in use, so the F3 menu's switch never allocates.
bool allocateCocoRam(Coco3& m, int* failedBlock)
{
    uint8_t* blocks[kMaxBlockCount] = {};
    for (uint32_t b = 0; b < kMaxBlockCount; b++) {
        const bool internal = b >= 0x38 && b <= 0x3F;
        blocks[b] = static_cast<uint8_t*>(internal
            ? heap_caps_malloc(kBlockSize, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
            : ps_malloc(kBlockSize));
        if (!blocks[b]) {
            for (uint32_t i = 0; i < b; i++) heap_caps_free(blocks[i]);
            if (failedBlock) *failedBlock = int(b);
            return false;
        }
    }
    for (uint32_t b = 0; b < kMaxBlockCount; b++) m.attachRam(int(b), blocks[b]);
    return true;
}
