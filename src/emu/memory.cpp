// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/memory.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Memory map after MAME trs/gime.cpp update_memory() (copyright-holders: Nathan Woods)
// ============================================================================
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
    pointCart();
}

// MAME gime.cpp update_cart_rom: m_cart_rom = get_cart_base(), m_cart_size = get_cart_size().
void Memory::pointCart()
{
    switch (pakKind_) {
    case PakKind::Plain:
        cartRd_ = pak_;
        cartMask_ = kPakPlainSize - 1;
        break;
    case PakKind::Banked:
        cartRd_ = pak_ + pakBankOffset(pakBank_, pakSize_);
        cartMask_ = kPakBankSize - 1;
        break;
    default:
        cartRd_ = cart_;
        cartMask_ = 0x3FFF;     // the 16K buffer, mirrored
        break;
    }
}

void Memory::attachPak(const uint8_t* image, uint32_t size, PakKind kind)
{
    const bool ok = image && kind != PakKind::None && size >= (kind == PakKind::Plain ? kPakPlainSize : kPakBankSize);
    pak_ = ok ? image : nullptr;
    pakSize_ = ok ? size : 0;
    pakKind_ = ok ? kind : PakKind::None;
    pakBank_ = 0;
    pointCart();
}

void Memory::setPakBank(uint8_t pos)
{
    if (pakKind_ != PakKind::Banked || pos == pakBank_) return;     // coco_pak_banked: if (m_pos != data)
    pakBank_ = pos;
    pointCart();
    if (mapped_) remap(last_);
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
    last_ = s;
    mapped_ = true;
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
            // The cartridge's: m_cart_rom[(((bank & 3) ^ 2) * 0x2000) % m_cart_size], so a
            // 32K pak shows its second half at $8000 and its first at $C000; a 16K slot
            // shows the same 16K at both.
            const int ioff = (p & 3) * 0x2000;
            const uint32_t coff = (uint32_t((p & 3) ^ 2) * 0x2000) & cartMask_;
            switch (s.romMode & 3) {
            case 2:  rom = rom_ + ioff; break;
            case 3:  rom = cartRd_ + coff; break;
            default: rom = (low < 0x3E) ? rom_ + ioff : cartRd_ + coff; break;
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
