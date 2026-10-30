// license:BSD-3-Clause
// copyright-holders:reyco
// Memory map after MAME trs/gime.cpp update_memory() (copyright-holders: Nathan Woods)
#include "emu/memory.h"
#include <cstring>

namespace emu {

void Memory::attachBlock(int block, uint8_t* p) { blocks_[block & 0x3F] = p; }

void Memory::loadRoms(const uint8_t* coco3_32k, const uint8_t* cart, size_t cartLen)
{
    if (coco3_32k) memcpy(rom_, coco3_32k, sizeof rom_);
    if (cart && cartLen) {
        for (size_t i = 0; i < sizeof cart_; i++) cart_[i] = cart[i % cartLen];
    } else {
        memset(cart_, 0xFF, sizeof cart_);
    }
}

void Memory::remap(const MapState& s)
{
    // As in MAME gime.cpp update_memory(): ROM is decided on the MMU-translated block.
    for (int p = 0; p < 8; p++) {
        const int blk = s.mmuEnable ? (s.mmu[(s.taskSelect ? 8 : 0) + p] & 0x3F) : (0x38 + p);
        const uint8_t* rom = nullptr;
        if (!s.allRam && blk >= 0x3C) {
            // ROM vs RAM and internal vs cart follow the translated block;
            // the ROM page is pinned to the CPU slot p (MAME gime.cpp).
            const int ioff = (p & 3) * 0x2000;
            const int coff = (p & 1) * 0x2000; // 16K cart_ mirrored
            switch (s.romMode & 3) {
            case 2:  rom = rom_ + ioff; break;
            case 3:  rom = cart_ + coff; break;
            default: rom = (blk < 0x3E) ? rom_ + ioff : cart_ + coff; break;
            }
        }
        if (rom) {
            rd_[p] = rom;
            wr_[p] = scratch_;
        } else {
            rd_[p] = wr_[p] = blocks_[blk];
        }
    }
}

} // namespace emu
