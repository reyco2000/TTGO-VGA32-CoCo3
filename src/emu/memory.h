// license:BSD-3-Clause
// copyright-holders:reyco
// Memory map after MAME trs/gime.cpp update_memory() (copyright-holders: Nathan Woods)
#pragma once
#include <cstddef>
#include <cstdint>
#include "emu/config.h"

namespace emu {

struct MapState {
    bool    mmuEnable;   // FF90 bit6
    bool    taskSelect;  // FF91 bit0
    uint8_t mmu[16];     // FFA0-FFAF (6 bits used)
    uint8_t romMode;     // FF90 bits1-0
    bool    allRam;      // SAM TY ($FFDF set / $FFDE clear)
};

class Memory {
public:
    void attachBlock(int block, uint8_t* p);
    // coco3_32k: 32K internal ROM; cart is mirrored to fill 16K. Both are copied.
    void loadRoms(const uint8_t* coco3_32k, const uint8_t* cart, size_t cartLen);
    void remap(const MapState&);

    EMU_HOT uint8_t read(uint16_t a) const { return rd_[a >> 13][a & 0x1FFF]; }
    EMU_HOT void write(uint16_t a, uint8_t v) { wr_[a >> 13][a & 0x1FFF] = v; }
    // $FFE0-$FFFF always come from internal ROM, whatever TY, the MMU and the
    // ROM mode say (MAME coco3.cpp). The bus decodes this; rd_ does not cover it.
    EMU_HOT uint8_t romVector(uint16_t a) const { return rom_[0x7FE0 | (a & 0x1F)]; }
    uint8_t* blockPtr(int block) const { return blocks_[block & 0x3F]; }
    EMU_HOT uint8_t readPhys(uint32_t addr) const { return blocks_[(addr >> 13) & 0x3F][addr & 0x1FFF]; }

private:
    const uint8_t* rd_[8] = {};
    uint8_t*       wr_[8] = {};
    uint8_t*       blocks_[64] = {};
    uint8_t        scratch_[0x2000] = {};
    uint8_t        rom_[0x8000] = {};
    uint8_t        cart_[0x4000] = {};
};

} // namespace emu
