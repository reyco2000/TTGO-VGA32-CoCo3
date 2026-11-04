// license:BSD-3-Clause
// copyright-holders:reyco
// /sdcard/coco/keyboard.cfg: the keyboard language and the Key Mapper's bindings, in the
// text format of KeyRemap::serialize (input_logic.h). Both functions run on inputTask, the
// only user of the one buffer; it is static to keep the task's 5 KB stack for the menu.
#include <Arduino.h>
#include <cerrno>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>
#include "platform/platform.h"

using namespace emu;

namespace {

constexpr size_t kCfgMax = 2048;        // the file as parsed or written: 31 maps are about 600 bytes
char s_buf[kCfgMax + 1];

char* cfgPath(char* out, size_t n, const char* name)
{
    snprintf(out, n, "%s/coco/%s", kSdMountPath, name);
    return out;
}

} // namespace

// Reads name into s_buf. 0 if it is missing, -1 if it can't be read whole, else the length.
static int readCfg(const char* name)
{
    char path[48];
    FILE* f = fopen(cfgPath(path, sizeof path, name), "rb");
    if (!f) return 0;
    const size_t n = fread(s_buf, 1, kCfgMax, f);
    const bool bad = ferror(f) || (n == kCfgMax && fgetc(f) != EOF);
    fclose(f);
    if (bad) return -1;
    s_buf[n] = 0;
    return int(n);
}

KbdLang keyboardConfigLoad()
{
    KeyRemap& remap = inputRemap();
    remap.clearAll();
    const char* used = "keyboard.cfg";
    int n = readCfg(used);
    if (n == 0) {
        // A save cut short between its unlink and its rename leaves only the .tmp. Take it
        // only if it ends in a newline, so a write cut short is never parsed.
        used = "keyboard.cfg.tmp";
        n = readCfg(used);
        if (n > 0 && s_buf[n - 1] != '\n') n = -1;
    }
    if (n == 0) {
        Serial.println("keyboard.cfg: not found, US layout, no key mappings");
        return KbdLang::US;
    }
    char code[16];
    if (n < 0 || !remap.parse(s_buf, code, sizeof code)) {
        remap.clearAll();
        Serial.printf("%s: unreadable or bad, ignored\n", used);
        return KbdLang::US;
    }
    // A stale file can't bind a key the platform keeps (the hotkeys, Shift, Esc, Delete).
    remap.dropUnbindable(inputBindable);
    const KbdLang lang = kbdLangFromCode(code);
    Serial.printf("%s: language %s, %d key mappings\n", used, kbdLangCode(lang), remap.count());
    inputSetLanguage(lang);
    return lang;
}

bool keyboardConfigSave(KbdLang lang)
{
    char dir[40], tmp[48], path[48];
    snprintf(dir, sizeof dir, "%s/coco", kSdMountPath);
    if (mkdir(dir, 0777) != 0 && errno != EEXIST) return false;
    cfgPath(tmp, sizeof tmp, "keyboard.cfg.tmp");
    cfgPath(path, sizeof path, "keyboard.cfg");
    if (!inputRemap().serialize(s_buf, sizeof s_buf, kbdLangCode(lang))) return false;
    const size_t len = strlen(s_buf);
    FILE* f = fopen(tmp, "wb");
    if (!f) return false;
    const bool wrote = fwrite(s_buf, 1, len, f) == len;
    const bool closed = fclose(f) == 0;
    if (!wrote || !closed) {
        unlink(tmp);
        return false;
    }
    // FAT's rename does not overwrite. A power cut between the two leaves the .tmp, whole.
    unlink(path);
    // If this fails the .tmp is the only copy: keep it, load takes it when keyboard.cfg is missing.
    return rename(tmp, path) == 0;
}
