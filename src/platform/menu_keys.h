// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/menu_keys.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The keys the F3 menu takes (input_ps2.cpp's toMenuKey makes them from FabGL's), shared by
//  menu_logic.h and the Debug screen (menu_debug.h). No Arduino or ESP headers.
// ============================================================================
#pragma once
#include <cstdint>

enum class MenuKey : uint8_t { None, Up, Down, PageUp, PageDown, Home, End, Left, Right, Enter, Esc, F3, F11, F12, CtrlF12,
                           Del, KeyT, KeyC,     // for the Key Mapper
                           KeyR,                // Rescan, on the WiFi network list
                           // The Debug screen's address (Task 54): with KeyC, the 16 hex digits.
                           Key0, Key1, Key2, Key3, Key4, Key5, Key6, Key7, Key8, Key9, KeyA, KeyB, KeyD, KeyE, KeyF };

// The hex digit a key is, 0-15, or -1.
inline int menuKeyHex(MenuKey k)
{
    if (k >= MenuKey::Key0 && k <= MenuKey::Key9) return int(k) - int(MenuKey::Key0);
    switch (k) {
    case MenuKey::KeyA: return 10;
    case MenuKey::KeyB: return 11;
    case MenuKey::KeyC: return 12;
    case MenuKey::KeyD: return 13;
    case MenuKey::KeyE: return 14;
    case MenuKey::KeyF: return 15;
    default:            return -1;
    }
}
