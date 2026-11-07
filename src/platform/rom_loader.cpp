// license:BSD-3-Clause
// copyright-holders:reyco
#include <Arduino.h>
#include <cstdio>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "fabgl.h"
#include "platform/platform.h"

namespace {

constexpr int kSdMiso = 2, kSdMosi = 12, kSdClk = 14, kSdCs = 13;
// FabGL's default of 19000 is under the lowest speed sdmmc_init_host_frequency picks,
// SDMMC_FREQ_DEFAULT, which leaves the card at the 400 kHz it was probed at: 12 ms for a
// sector. See docs/perf.md.
constexpr int kSdMaxKHz = 20000;
// Each costs about 4.1 KB of internal RAM, as FATFS is built for 4096-byte sectors and
// its buffers stay internal (sd_disk.cpp). Four: the menu's two drives and two hard disks,
// or fewer of those and one to make a disk with. Not five: 4.1 KB more of a heap the
// menu's list also needs (docs/perf.md). menu.cpp says so when all four are in use.
constexpr int kSdMaxFiles = 4;

// What the machine's ROMs have to be; see Coco3::loadRoms().
constexpr size_t kCoco3RomSize = 0x8000, kDiskRomSize = 0x2000;

// nullptr out on any failure, the caller's error says why.
RomError loadOne(const char* name, size_t size, uint8_t** out)
{
    *out = nullptr;
    char path[64];
    snprintf(path, sizeof path, "%s%s%s", kSdMountPath, kRomDir, name);
    FILE* f = fopen(path, "rb");
    if (!f) return RomError::Missing;

    auto* buf = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM));
    if (!buf) {
        fclose(f);
        return RomError::NoMemory;
    }
    // One byte past the size tells a long file from an exact one.
    const size_t got = fread(buf, 1, size, f);
    const bool atEnd = fgetc(f) == EOF;
    fclose(f);
    if (got != size || !atEnd) {
        heap_caps_free(buf);
        return RomError::BadSize;
    }
    *out = buf;
    return RomError::Ok;
}

const char* s_cartLoaded = "";       // this boot's cartridge ROM, set once by loadRoms
char s_pakName[kMenuNameCols + 1];   // a pak's name for s_cartLoaded

// A ROM pak (Task 55): the file whole into a PSRAM image of pakImageSize bytes, mirrored as
// MAME's cococart call_load. Null and why on Serial's line otherwise.
const char* loadPak(const char* volumePath, RomSet& roms)
{
    char path[160];
    snprintf(path, sizeof path, "%s%s", kSdMountPath, volumePath);
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return "missing";
    if (st.st_size <= 0) return "empty";
    if (uint64_t(st.st_size) > emu::kPakMaxFile) return "over 128 KB";
    const uint32_t n = uint32_t(st.st_size);
    const uint32_t size = emu::pakImageSize(n);
    FILE* f = fopen(path, "rb");
    if (!f) return "cannot open";
    auto* buf = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM));
    if (!buf) {
        fclose(f);
        return "no memory";
    }
    const size_t got = fread(buf, 1, n, f);
    const bool atEnd = fgetc(f) == EOF;
    fclose(f);
    if (got != n || !atEnd) {
        heap_caps_free(buf);
        return "read error";
    }
    emu::pakMirror(buf, n, size);
    roms.pak = buf;
    roms.pakSize = size;
    roms.pakFile = n;
    roms.pakKind = emu::pakKindForSize(n);
    return nullptr;
}

const char* romErrorText(RomError e)
{
    switch (e) {
    case RomError::Missing: return "missing";
    case RomError::BadSize: return "not 8192 bytes";
    case RomError::NoMemory: return "no memory";
    default: return "error";
    }
}

} // namespace

bool sdMount()
{
    fabgl::FileBrowser::setSDCardMaxFreqKHz(kSdMaxKHz);
    static const bool mounted = fabgl::FileBrowser::mountSDCard(
        false, kSdMountPath, kSdMaxFiles, 16 * 1024, kSdMiso, kSdMosi, kSdClk, kSdCs);
    return mounted;
}

long romFileSize(const char* name)
{
    if (!sdMount()) return -1;
    char path[64];
    snprintf(path, sizeof path, "%s%s%s", kSdMountPath, kRomDir, name);
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    return long(st.st_size);
}

bool dwRomPresent(bool timeout) { return romFileSize(dwRomFile(timeout)) == long(kDiskRomSize); }

const char* cartRomLoaded() { return s_cartLoaded; }

RomError loadRoms(RomSet& roms, const char** failedName, size_t* expected, const char* cartRom, const char* pakPath)
{
    roms = RomSet{};
    if (!sdMount()) return RomError::NoCard;

    // A ROM pak first: it is the slot, with no Disk BASIC or HDB-DOS. Anything wrong with it
    // is a line, and the slot as it would be without it.
    if (pakPath && pakPath[0]) {
        if (const char* why = loadPak(pakPath, roms)) {
            Serial.printf("rom: cartridge %s %s, using %s\n", pakPath, why, cartRom ? cartRom : "disk11.rom");
        } else {
            menuDisplayName(cartBaseName(pakPath), s_pakName);
            roms.cartName = s_pakName;
            cartRom = nullptr;
        }
    }

    // The DriveWire boot's HDB-DOS next; anything wrong with it is a line and Disk BASIC.
    if (cartRom) {
        const RomError e = loadOne(cartRom, kDiskRomSize, &roms.disk);
        if (e == RomError::Ok) roms.cartName = cartRom;
        else Serial.printf("rom: %s%s %s, using disk11.rom (Disk BASIC)\n", kRomDir, cartRom, romErrorText(e));
    }

    static const struct { const char* name; size_t size; } kFiles[] = {
        {"coco3.rom", kCoco3RomSize},
        {"disk11.rom", kDiskRomSize},
    };
    uint8_t** const slots[] = {&roms.coco3, &roms.disk};
    for (size_t i = 0; i < 2; i++) {
        if (i == 1 && (roms.disk || roms.pak)) break;
        const RomError e = loadOne(kFiles[i].name, kFiles[i].size, slots[i]);
        if (e != RomError::Ok) {
            freeRoms(roms);
            heap_caps_free(roms.pak);
            roms = RomSet{};
            *failedName = kFiles[i].name;
            *expected = kFiles[i].size;
            return e;
        }
        if (i == 1) roms.cartName = kFiles[i].name;
    }
    s_cartLoaded = roms.cartName;
    return RomError::Ok;
}

void freeRoms(RomSet& roms)
{
    heap_caps_free(roms.coco3);
    heap_caps_free(roms.disk);
    roms.coco3 = roms.disk = nullptr;
}

void fatalHalt(const char* msg)
{
    Serial.println(msg);

    // Built here and not before: the working path must not hold I2S1, its DMA
    // memory or the CPU time this controller takes.
    auto* vga = new fabgl::VGATextController;
    vga->begin();
    vga->setResolution();
    auto* term = new fabgl::Terminal;
    term->begin(vga);
    term->enableCursor(false);
    term->write(msg);

    // Repeated for whoever opens the port late.
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        Serial.println(msg);
    }
}
