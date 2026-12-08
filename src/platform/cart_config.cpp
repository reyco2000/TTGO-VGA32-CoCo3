// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/cart_config.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  /sdcard/coco/machine.cfg's cart= (Task 55; the format is cart_config.h's): read at boot,
//  written from the F3 menu's Cartridge screen through sd_config.cpp's atomic save.
// ============================================================================
#include <Arduino.h>
#include <cstring>
#include "esp_heap_caps.h"
#include "platform/platform.h"

namespace {

constexpr const char* kFile = "machine.cfg";

char s_saved[kCartPathMax];         // cart= now
char s_boot[kCartPathMax];          // cart= at boot
bool s_bootOk = false;

// The file's text, in PSRAM: internal RAM is the scarce one (the owner's 20 KB floor).
char* textBuffer(size_t n) { return static_cast<char*>(heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)); }

} // namespace

void cartConfigLoad()
{
    s_saved[0] = s_boot[0] = 0;
    if (!sdMount()) return;
    char* const buf = textBuffer(kMachineCfgMax + 1);
    if (!buf) {
        Serial.println("machine.cfg: no memory to read it, no cartridge");
        return;
    }
    bool fromTmp;
    const int n = sdConfigRead(kFile, buf, kMachineCfgMax, &fromTmp);
    const char* used = fromTmp ? "machine.cfg.tmp" : kFile;
    if (n < 0) {
        Serial.printf("%s: unreadable, no cartridge\n", used);
    } else if (n > 0) {
        cartCfgParse(buf, s_saved, sizeof s_saved);
        Serial.printf("%s: cart %s\n", used, s_saved[0] ? s_saved : "none");
    }
    heap_caps_free(buf);
    memcpy(s_boot, s_saved, sizeof s_boot);
}

const char* cartSaved() { return s_saved; }
const char* cartBoot() { return s_boot; }
bool cartBootOk() { return s_bootOk; }
void cartSetBootOk(bool ok) { s_bootOk = ok; }

bool cartSave(const char* path)
{
    char* const old = textBuffer(kMachineCfgMax + 1);
    char* const out = textBuffer(kMachineCfgMax + kMachineCfgSlack);
    bool ok = old && out;
    if (ok) {
        // The file's other lines are kept; one that can't be read is left alone, and the save
        // fails rather than lose them (as network.cfg's saves).
        const int n = sdConfigRead(kFile, old, kMachineCfgMax, nullptr);
        ok = n >= 0 && cartCfgSerialize(path, n > 0 ? old : nullptr, out, kMachineCfgMax + kMachineCfgSlack) &&
             sdConfigWrite(kFile, out);
    }
    heap_caps_free(old);
    heap_caps_free(out);
    if (ok) snprintf(s_saved, sizeof s_saved, "%s", path);
    Serial.printf("machine.cfg: cart %s for the next boot%s\n", path[0] ? path : "none", ok ? "" : ": save FAILED");
    return ok;
}
