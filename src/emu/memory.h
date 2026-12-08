// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/memory.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Memory map after MAME trs/gime.cpp update_memory() (copyright-holders: Nathan Woods)
// ============================================================================
#pragma once
#include <cstddef>
#include <cstdint>
#include "emu/cart_pak.h"
#include "emu/config.h"

namespace emu {

struct MapState {
    bool    mmuEnable;   // FF90 bit6
    bool    taskSelect;  // FF91 bit0
    uint8_t mmu[16];     // FFA0-FFAF, all 8 bits: the RAM size masks them
    uint8_t romMode;     // FF90 bits1-0
    bool    allRam;      // SAM TY ($FFDF set / $FFDE clear)
    uint8_t ff9b;        // bits 5-4 are block bits 9-8 (MAME), past what 2 MB keeps
};

// The three buffers Memory needs besides the RAM blocks: the write sink for ROM pages, the
// 32K internal ROM and the 16K cartridge (a ROM pak has its own, attachPak). 56 KB, so the platform keeps them off the static
// segment (the ESP32 allocates one in internal RAM, ram_alloc.cpp) and hands them over with
// Memory::attachRomBuffers(). Host tests declare one and attach it in setUp().
struct RomBuffers {
    uint8_t scratch[0x2000];
    uint8_t rom[0x8000];
    uint8_t cart[0x4000];
};

// RAM is 512K (64 blocks) or 2 MB (256), as MAME's coco3 RAM option. Every address is
// taken mod the RAM size, as MAME memory_pointer(): a block number is masked with
// blockMask(), so 512K folds blocks 0x40-0xFF onto 0x00-0x3F.
class Memory {
public:
    // Before loadRoms() and remap(); both assert that it was done. Clears scratch.
    // The buffer has to outlive the Memory.
    void attachRomBuffers(RomBuffers* b);
    void attachBlock(int block, uint8_t* p);     // block 0 .. kMaxBlockCount-1
    // 64 or 256. The blocks have to be attached already; remap() after this. Not
    // synchronised with the video core, which may see one line with either mask:
    // every block is attached, so either is safe to read.
    void setBlockCount(uint32_t n);
    uint32_t blockCount() const { return mask_ + 1; }
    uint32_t blockMask() const { return mask_; }
    // coco3_32k: 32K internal ROM; cart is mirrored to fill 16K. Both are copied.
    void loadRoms(const uint8_t* coco3_32k, const uint8_t* cart, size_t cartLen);
    // A ROM pak (cart_pak.h) in the slot in place of the 16K cartridge buffer: image is
    // pakImageSize bytes, mirrored, and must outlive the Memory. Plain shows a 32K window,
    // banked the 16K bank setPakBank picked (0 here). Not copied. Null or PakKind::None:
    // back to the buffer. remap() after it.
    void attachPak(const uint8_t* image, uint32_t size, PakKind kind);
    PakKind pakKind() const { return pakKind_; }
    // coco_pak_banked scs_write offset 0 (the bank at $FF40): a new bank remaps at once with
    // the last MapState, as MAME's cart_base_changed -> gime update_cart_rom. Nothing for
    // any other pak.
    void setPakBank(uint8_t pos);
    uint8_t pakBank() const { return pakBank_; }
    void remap(const MapState&);

    EMU_HOT uint8_t read(uint16_t a) const { return rd_[a >> 13][a & 0x1FFF]; }
    EMU_HOT void write(uint16_t a, uint8_t v) { wr_[a >> 13][a & 0x1FFF] = v; }
    // $FFE0-$FFFF always come from internal ROM, whatever TY, the MMU and the
    // ROM mode say (MAME coco3.cpp). The bus decodes this; rd_ does not cover it.
    EMU_HOT uint8_t romVector(uint16_t a) const { return rom_[0x7FE0 | (a & 0x1F)]; }
    // Any block number or physical address, mod the RAM size.
    uint8_t* blockPtr(uint32_t block) const { return blocks_[block & mask_]; }
    EMU_HOT uint8_t readPhys(uint32_t addr) const { return blocks_[(addr >> 13) & mask_][addr & 0x1FFF]; }

private:
    const uint8_t* rd_[8] = {};
    uint8_t*       wr_[8] = {};
    uint8_t*       blocks_[kMaxBlockCount] = {};
    uint32_t       mask_ = kBlockCount - 1;
    // Point into the RomBuffers; null until attachRomBuffers().
    uint8_t*       scratch_ = nullptr;
    uint8_t*       rom_ = nullptr;
    uint8_t*       cart_ = nullptr;
    // The slot as remap() sees it, MAME's m_cart_rom and m_cart_size: the 16K buffer (mask
    // 0x3FFF), a plain pak (0x7FFF) or a banked pak's bank (0x3FFF).
    const uint8_t* cartRd_ = nullptr;
    uint32_t       cartMask_ = kPakBankSize - 1;
    const uint8_t* pak_ = nullptr;
    uint32_t       pakSize_ = 0;
    PakKind        pakKind_ = PakKind::None;
    uint8_t        pakBank_ = 0;
    bool           mapped_ = false;     // last_ holds a remap's state
    MapState       last_ = {};
    void pointCart();
};

} // namespace emu
