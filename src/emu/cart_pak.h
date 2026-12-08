// license:BSD-3-Clause
// copyright-holders:Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/cart_pak.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  ROM paks in the cartridge slot (Task 55), after MAME bus/coco/coco_pak.cpp (coco_pak,
//  coco_pak_banked) and cococart.cpp call_load. Header-only: the board loads the file
//  (rom_loader.cpp), Memory maps it (memory.h), Coco3 wires $FF40 and the CART line.
// ============================================================================
#pragma once
#include <cstdint>

namespace emu {

// None: no pak (Disk BASIC, HDB-DOS or an empty slot, the 16K cartridge buffer).
// Plain: coco_pak, a 32K region (get_cart_size 0x8000). Banked: coco_pak_banked, a 128K
// region seen 16K at a time (get_cart_size 0x4000), the bank written at $FF40.
enum class PakKind : uint8_t { None, Plain, Banked };

constexpr uint32_t kPakPlainSize  = 0x8000;    // ROM_REGION(0x8000) of coco_pak
constexpr uint32_t kPakBankSize   = 0x4000;    // coco_pak_banked::get_cart_size
constexpr uint32_t kPakBankRegion = 0x20000;   // ROM_REGION(0x20000) of coco_pak_banked
constexpr uint32_t kPakMaxFile    = kPakBankRegion;

// The pak a file of n bytes makes. MAME picks the type from the softlist or the RPK, and
// loads a loose file as a plain pak; here (Ruling, Task 55) it goes by size: up to 32K plain,
// up to 128K banked, nothing for an empty file or one past 128K.
inline PakKind pakKindForSize(uint32_t n)
{
    if (n == 0 || n > kPakMaxFile) return PakKind::None;
    return n <= kPakPlainSize ? PakKind::Plain : PakKind::Banked;
}

// The bytes the image of an n-byte file takes once mirrored (pakMirror), 0 for none.
// Plain: the whole 32K region. Banked: n itself when it is whole 16K banks, as a bank's
// window then never runs past the end; any other size the whole 128K region.
inline uint32_t pakImageSize(uint32_t n)
{
    switch (pakKindForSize(n)) {
    case PakKind::Plain:  return kPakPlainSize;
    case PakKind::Banked: return n % kPakBankSize == 0 ? n : kPakBankRegion;
    default:              return 0;
    }
}

// cococart.cpp call_load: the file, at buf[0..n), copied after itself until the region is
// full, so byte i is file[i % n]. size is pakImageSize(n).
inline void pakMirror(uint8_t* buf, uint32_t n, uint32_t size)
{
    for (uint32_t i = n; i < size; i++) buf[i] = buf[i - n];
}

// coco_pak_banked::get_cart_base: (pos * 0x4000) % the 128K region, here in an image of
// size bytes (pakImageSize). The same 16K: MAME's region holds file[i % n], and an image of
// whole banks is that file, so a bank at offset o there is the one at o % size here.
inline uint32_t pakBankOffset(uint8_t pos, uint32_t size)
{
    return ((uint32_t(pos) * kPakBankSize) % kPakBankRegion) % size;
}

} // namespace emu
