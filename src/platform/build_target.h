// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/build_target.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Which flavour this firmware is: standalone (flashed over USB) or an app that
//  ESP32_Bootloader launches from the SD card. No Arduino or ESP headers: the host
//  tests build it. The design follows TTGO-VGA32-COCO's config.h.
// ============================================================================
#pragma once

// BUILD_TARGET_STANDALONE  Flashed over USB; the emulator owns the device and boots from
//                          the esp32dev table's app0 (env:ttgo).
// BUILD_TARGET_BOOTLOADER  Flashed into ota_0 and launched by ESP32_Bootloader
//                          (https://github.com/ESP-WORKS/ESP32_Bootloader). setup() erases
//                          otadata first thing, so the next power-up goes back to its menu
//                          (env:ttgo_bootloader).
//
// Standalone is the default. Do NOT edit the default to switch: env:ttgo_bootloader passes
// -DBUILD_TARGET=1 on the command line (tools/build_firmware.sh builds both), so both
// flavours come from the same sources and the standalone build stays what it always was.
#define BUILD_TARGET_STANDALONE 0
#define BUILD_TARGET_BOOTLOADER 1

#ifndef BUILD_TARGET
#define BUILD_TARGET BUILD_TARGET_STANDALONE
#endif

#if BUILD_TARGET == BUILD_TARGET_BOOTLOADER
#define BUILD_TARGET_NAME "bootloader"      // /api/status's build
#define BUILD_TARGET_LABEL "Bootloader"     // About
#elif BUILD_TARGET == BUILD_TARGET_STANDALONE
#define BUILD_TARGET_NAME "standalone"
#define BUILD_TARGET_LABEL "Standalone"
#else
#error "BUILD_TARGET must be 0 (standalone) or 1 (bootloader)"
#endif

// The size of ota_0 in ESP32_Bootloader's partition table (2816 KB). The bare app image must
// fit: tools/build_firmware.sh checks it.
#define BOOTLOADER_OTA0_MAX_BYTES 0x2C0000

// The SD-card folder that holds firmware.bin and version.txt; ESP32_Bootloader lists it as the
// menu entry. "CoCo3", so it can sit beside TTGO-VGA32-COCO's "CoCo" on the same card.
#define BOOTLOADER_MENU_NAME "CoCo3"
