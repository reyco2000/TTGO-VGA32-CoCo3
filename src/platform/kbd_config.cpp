// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/kbd_config.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  /coco/keyboard.cfg: keyboard language, keyboard stick and Key Mapper bindings.
// ============================================================================

// /sdcard/coco/keyboard.cfg: the keyboard language, the keyboard stick and the Key Mapper's
// bindings, in the text format of KeyRemap::serialize (input_logic.h), read and written by
// sd_config.cpp.
// Both functions run on inputTask, the only user of the one buffer; it is static to keep
// the task's 5 KB stack for the menu.
#include <Arduino.h>
#include <cstring>
#include "platform/platform.h"

using namespace emu;

namespace {

constexpr size_t kCfgMax = 2048;        // the file as parsed or written: 31 maps are about 600 bytes
char s_buf[kCfgMax + 1];

} // namespace

KbdLang keyboardConfigLoad()
{
    KeyRemap& remap = inputRemap();
    remap.clearAll();
    inputSetKeyJoystick(kKeyJoyOff);
    bool fromTmp;
    const int n = sdConfigRead("keyboard.cfg", s_buf, kCfgMax, &fromTmp);
    const char* used = fromTmp ? "keyboard.cfg.tmp" : "keyboard.cfg";
    if (n == 0) {
        Serial.println("keyboard.cfg: not found, US layout, key stick off, no key mappings");
        return KbdLang::US;
    }
    char code[16];
    uint8_t keyJoy = kKeyJoyOff;
    if (n < 0 || !remap.parse(s_buf, code, sizeof code, &keyJoy)) {
        remap.clearAll();
        Serial.printf("%s: unreadable or bad, ignored\n", used);
        return KbdLang::US;
    }
    // A stale file can't bind a key the platform keeps (the hotkeys, Shift, Esc, Delete).
    remap.dropUnbindable(inputBindable);
    const KbdLang lang = kbdLangFromCode(code);
    Serial.printf("%s: language %s, key stick %s, %d key mappings\n", used, kbdLangCode(lang), keyJoyCode(keyJoy),
                  remap.count());
    inputSetLanguage(lang);
    inputSetKeyJoystick(keyJoy);
    return lang;
}

bool keyboardConfigSave(KbdLang lang, uint8_t keyJoy)
{
    if (!inputRemap().serialize(s_buf, sizeof s_buf, kbdLangCode(lang), keyJoy)) return false;
    return sdConfigWrite("keyboard.cfg", s_buf);
}
