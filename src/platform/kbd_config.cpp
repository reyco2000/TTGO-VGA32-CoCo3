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

KbdLang keyboardConfigLoad()
{
    char path[48];
    KeyRemap& remap = inputRemap();
    remap.clearAll();
    FILE* f = fopen(cfgPath(path, sizeof path, "keyboard.cfg"), "rb");
    if (!f) {
        Serial.println("keyboard.cfg: not found, US layout, no key mappings");
        return KbdLang::US;
    }
    const size_t n = fread(s_buf, 1, kCfgMax, f);
    const bool tooBig = n == kCfgMax && fgetc(f) != EOF;
    fclose(f);
    s_buf[n] = 0;
    char code[16];
    if (tooBig || !remap.parse(s_buf, code, sizeof code)) {
        remap.clearAll();
        Serial.println(tooBig ? "keyboard.cfg: too big, ignored" : "keyboard.cfg: bad header, ignored");
        return KbdLang::US;
    }
    // A stale file can't bind a key the platform keeps (the hotkeys, Shift, Esc, Delete).
    for (int i = 0; i < kRemapCount; i++)
        if (remap.id(i) != 0 && !inputBindable(remap.vk(i))) remap.clear(i);
    const KbdLang lang = kbdLangFromCode(code);
    Serial.printf("keyboard.cfg: language %s, %d key mappings\n", kbdLangCode(lang), remap.count());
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
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return false;
    }
    return true;
}
