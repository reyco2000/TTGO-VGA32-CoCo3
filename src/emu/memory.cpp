// license:BSD-3-Clause
// copyright-holders:reyco
// Memory map after MAME trs/gime.cpp update_memory() (copyright-holders: Nathan Woods)
#include "emu/memory.h"
#include <cassert>
#include <cstring>

namespace emu {

void Memory::attachRomBuffers(RomBuffers* b)
{
    scratch_ = b->scratch;
    rom_ = b->rom;
    cart_ = b->cart;
    memset(scratch_, 0, sizeof b->scratch);
    memset(rom_, 0, sizeof b->rom);
    memset(cart_, 0xFF, sizeof b->cart);
}

void Memory::attachBlock(int block, uint8_t* p) { blocks_[uint32_t(block) % kMaxBlockCount] = p; }

void Memory::setBlockCount(uint32_t n)
{
    mask_ = (n == kMaxBlockCount ? kMaxBlockCount : kBlockCount) - 1;
}

void Memory::loadRoms(const uint8_t* coco3_32k, const uint8_t* cart, size_t cartLen)
{
    assert(rom_ && "Memory::attachRomBuffers() not called");
    if (coco3_32k) memcpy(rom_, coco3_32k, 0x8000);
    if (cart && cartLen) {
        for (size_t i = 0; i < 0x4000; i++) cart_[i] = cart[i % cartLen];
    } else {
        memset(cart_, 0xFF, 0x4000);
    }
}

void Memory::remap(const MapState& s)
{
    assert(rom_ && "Memory::attachRomBuffers() not called");
    // As in MAME gime.cpp update_memory(): ROM is decided on the MMU-translated block,
    // by its low 6 bits whatever the RAM size, so it shows in every 512K bank. The
    // block is the MMU's 8 bits, then FF9B bits 5-4 as bits 9-8, mod the RAM size.
    const uint32_t high = uint32_t((s.ff9b >> 4) & 3) << 8;
    for (int p = 0; p < 8; p++) {
        const uint32_t blk = (s.mmuEnable ? (s.mmu[(s.taskSelect ? 8 : 0) + p] | high) : uint32_t(0x38 + p)) & mask_;
        const uint32_t low = blk & 0x3F;
        const uint8_t* rom = nullptr;
        if (!s.allRam && low >= 0x3C) {
            // ROM vs RAM and internal vs cart follow the translated block;
            // the ROM page is pinned to the CPU slot p (MAME gime.cpp).
            const int ioff = (p & 3) * 0x2000;
            const int coff = (p & 1) * 0x2000; // 16K cart_ mirrored
            switch (s.romMode & 3) {
            case 2:  rom = rom_ + ioff; break;
            case 3:  rom = cart_ + coff; break;
            default: rom = (low < 0x3E) ? rom_ + ioff : cart_ + coff; break;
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
