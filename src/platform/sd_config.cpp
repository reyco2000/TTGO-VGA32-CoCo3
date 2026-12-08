// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/sd_config.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The settings files in /sdcard/coco/ (keyboard.cfg, network.cfg): how they are read and
//  written, so a save cut short never leaves a half file and a failed one keeps the old copy.
// ============================================================================
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#include "platform/platform.h"

namespace {

char* cfgPath(char* out, size_t n, const char* name, const char* tail = "")
{
    snprintf(out, n, "%s/coco/%s%s", kSdMountPath, name, tail);
    return out;
}

// 0 if the file is missing, -1 if it can't be read whole within max, else the length.
int readFile(const char* path, char* buf, size_t max)
{
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    const size_t n = fread(buf, 1, max, f);
    const bool bad = ferror(f) || (n == max && fgetc(f) != EOF);
    fclose(f);
    if (bad) return -1;
    buf[n] = 0;
    return int(n);
}

} // namespace

int sdConfigRead(const char* name, char* buf, size_t max, bool* fromTmp)
{
    char path[48];
    if (fromTmp) *fromTmp = false;
    int n = readFile(cfgPath(path, sizeof path, name), buf, max);
    if (n != 0) return n;
    // A save cut short between its unlink and its rename leaves only the .tmp. Take it
    // only if it ends in a newline, so a write cut short is never parsed.
    n = readFile(cfgPath(path, sizeof path, name, ".tmp"), buf, max);
    if (n > 0 && buf[n - 1] != '\n') n = -1;
    if (n != 0 && fromTmp) *fromTmp = true;
    return n;
}

bool sdConfigWrite(const char* name, const char* text)
{
    char dir[40], tmp[48], path[48];
    snprintf(dir, sizeof dir, "%s/coco", kSdMountPath);
    if (mkdir(dir, 0777) != 0 && errno != EEXIST) return false;
    cfgPath(tmp, sizeof tmp, name, ".tmp");
    cfgPath(path, sizeof path, name);
    const size_t len = strlen(text);
    FILE* f = fopen(tmp, "wb");
    if (!f) return false;
    const bool wrote = fwrite(text, 1, len, f) == len;
    const bool closed = fclose(f) == 0;
    if (!wrote || !closed) {
        unlink(tmp);
        return false;
    }
    // FAT's rename does not overwrite. A power cut between the two leaves the .tmp, whole.
    unlink(path);
    // If this fails the .tmp is the only copy: keep it, sdConfigRead takes it when name is missing.
    return rename(tmp, path) == 0;
}
