// license:BSD-3-Clause
// copyright-holders:reyco
// The F3 menu's effects on the machine. Runs on inputTask (platform.h says why), at low
// priority on core 0: VGA and audio, in their interrupt and higher-priority task, go on
// through whatever the card is doing here. All the VGA interrupt sees of it is the cells.
#include <Arduino.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include "esp_heap_caps.h"
#include "emu/jvc.h"
#include "emu/render.h"
#include "platform/platform.h"
#include "platform/sd_backend.h"

using namespace emu;

namespace {

static_assert(kMenuCols == kVgaOverlayCols && kMenuRows == kVgaOverlayRows, "the menu is drawn on the overlay");

// What the list leaves of the internal heap while it exists. A mount asks for no more:
// FATFS allocates its file buffers for kSdMaxFiles at card mount.
constexpr size_t kHeapFloor = 6 * 1024;
constexpr size_t kMaxPath = 128;
constexpr int kBlankTracks = 35, kBlankSides = 1;

// Internal RAM, as vgaSetOverlay wants.
uint8_t s_cells[kVgaOverlayCols * kVgaOverlayRows];
MenuModel s_model;
bool s_active;
uint32_t s_openedAt;

void show() { s_model.render(s_cells); }

void logHeap(const char* what)
{
    Serial.printf("menu: %s, internal free=%u low-water=%u largest=%u\n", what,
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                  unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
                  unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
}

void close()
{
    s_model.list().clear();
    s_model.hideList();
    vgaSetOverlay(s_cells, false);
    perfOverlaySuspend(false);
    s_active = false;
    g_pauseRequest.store(false, std::memory_order_release);
    while (g_paused.load(std::memory_order_acquire)) vTaskDelay(1);     // or the next open could see a stale ack
    audioMute(false);
    Serial.printf("menu: closed after %u ms\n", unsigned(millis() - s_openedAt));
}

void reset(int kind)
{
    // Takes effect on the machine's next frame, which is the resume.
    g_resetRequest.store(kind, std::memory_order_release);
    close();
}

void openList(int drive)
{
    s_model.setStatus("Reading the card...");
    show();
    char coco[32], disks[32];
    snprintf(coco, sizeof coco, "%s/coco", kSdMountPath);
    snprintf(disks, sizeof disks, "%s/coco/disks", kSdMountPath);
    const size_t heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const uint32_t t0 = millis();
    s_model.list().load(coco, disks, kMenuMaxDisks, heap > kHeapFloor ? heap - kHeapFloor : 0);
    s_model.setStatus("");
    s_model.showList(drive);

    char what[48];
    snprintf(what, sizeof what, "%d disks%s in %u ms", s_model.list().size(), s_model.list().full() ? " (list full)" : "",
             unsigned(millis() - t0));
    logHeap(what);
}

// Whatever happens, the drive ends up showing what it holds.
void mountPath(int drive, const char* path, const char* name, int folder)
{
    s_model.setStatus("Mounting...");
    show();
    char err[kMenuCols + 1];
    if (diskMount(drive, path, err, sizeof err)) {
        s_model.setDrive(drive, name, folder);
        s_model.setStatus("");
    } else {
        s_model.setDrive(drive, nullptr, 0);
        s_model.setStatus(err);
        Serial.printf("menu: %s: %s\n", path, err);
    }
}

void mountFromList()
{
    const int i = s_model.listCursor();
    const int folder = s_model.list().folder(i);
    const int drive = s_model.actDrive();
    char path[kMaxPath], name[kMenuNameCols + 1];
    const int n = snprintf(path, sizeof path, "%s%s", folder ? kDiskDir : kCocoDir, s_model.list().name(i));
    menuDisplayName(s_model.list().name(i), name);
    s_model.list().clear();
    s_model.hideList();
    if (n >= int(sizeof path)) {
        s_model.setStatus("Path too long");
        return;
    }
    mountPath(drive, path, name, folder);
}

bool exists(const char* volumePath)
{
    struct stat st;
    return stat(volumePath, &st) == 0;
}

bool blankExists(const char* name)
{
    char full[64];
    snprintf(full, sizeof full, "%s%s%s", kSdMountPath, kDiskDir, name);
    return exists(full);
}

// Two mounted drives and this use all of kSdMaxFiles (rom_loader.cpp), one file at a time
// here. Anything wrong removes what was made: a half-written image must not look like a disk.
bool createBlank(const char* full, char* err, size_t errLen)
{
    FILE* f = fopen(full, "wb");
    if (!f) {
        snprintf(err, errLen, "Cannot create the file");
        return false;
    }
    fclose(f);

    bool ok;
    {
        SdDiskBackend backend;
        ok = backend.open(full) && jvcCreateBlank(backend, kBlankTracks, kBlankSides);
        backend.flush();
        ok = ok && !backend.flushFailed();  // before close, which clears it
    }
    if (!ok) {
        unlink(full);
        snprintf(err, errLen, "Cannot write the disk: card full?");
    }
    return ok;
}

void newBlank(int drive)
{
    s_model.setStatus("Making a blank disk...");
    show();
    char dir[32], name[16], full[64], path[32], err[kMenuCols + 1];
    snprintf(dir, sizeof dir, "%s%s", kSdMountPath, "/coco/disks");
    if (!exists(dir) && mkdir(dir, 0777) != 0 && errno != EEXIST) {
        s_model.setStatus("Cannot make /coco/disks/");
        return;
    }
    if (!menuBlankName(blankExists, name)) {
        s_model.setStatus("NEW000-NEW999 are all taken");
        return;
    }
    snprintf(full, sizeof full, "%s%s%s", kSdMountPath, kDiskDir, name);
    snprintf(path, sizeof path, "%s%s", kDiskDir, name);
    const uint32_t t0 = millis();
    if (!createBlank(full, err, sizeof err)) {
        s_model.setStatus(err);
        Serial.printf("menu: %s: %s\n", path, err);
        return;
    }
    Serial.printf("menu: made %s in %u ms\n", path, unsigned(millis() - t0));
    mountPath(drive, path, name, 1);
    if (!s_model.driveEmpty(drive)) {
        char msg[kMenuCols + 1];
        snprintf(msg, sizeof msg, "Made %s: DSKINI it to format", name);
        s_model.setStatus(msg);
    }
}

} // namespace

bool menuActive() { return s_active; }

void menuOpen()
{
    if (s_active) return;
    s_openedAt = millis();
    g_pauseRequest.store(true, std::memory_order_release);
    while (!g_paused.load(std::memory_order_acquire)) vTaskDelay(1);
    audioMute(true);
    diskFlushAll();
    perfOverlaySuspend(true);
    s_model.setPerfOn(perfOverlayOn());
    s_model.setStatus("");
    show();
    vgaSetOverlay(s_cells, true);
    s_active = true;
    Serial.printf("menu: open in %u ms\n", unsigned(millis() - s_openedAt));
}

void menuKey(MenuKey key, bool first)
{
    if (!s_active) return;
    const MenuAct act = s_model.key(key, first);
    const MenuSettings& set = s_model.settings();
    switch (act) {
    case MenuAct::None:
        break;
    case MenuAct::Close:
        close();
        return;
    case MenuAct::ListDisks:
        openList(s_model.actDrive());
        break;
    case MenuAct::CloseList:
        s_model.list().clear();
        s_model.hideList();
        break;
    case MenuAct::Mount:
        mountFromList();
        break;
    case MenuAct::Eject:
        s_model.setStatus("Ejecting...");
        show();
        diskUnmount(s_model.actDrive());
        s_model.setDrive(s_model.actDrive(), nullptr, 0);
        s_model.setStatus("");
        break;
    case MenuAct::NewBlank:
        newBlank(s_model.actDrive());
        break;
    case MenuAct::Joystick:
        inputSetMouseLeftJoystick(set.joyLeft);
        break;
    case MenuAct::Keyboard:
        inputSetKeyMapMode(set.positional ? KeyMapMode::Positional : KeyMapMode::Symbol);
        break;
    case MenuAct::Monitor:
        // Colours first: the artifact mixer works from the monitor's. Both only rewrite
        // tables the interrupt reads, so at worst a frame shows a mix, and it is safe to run
        // under it. Never renderInit here, which would put the RGB monitor's back.
        vgaSetMonitor(set.composite ? MonitorType::Composite : MonitorType::RGB);
        setArtifactMode(set.artifact);
        break;
    case MenuAct::Artifact:
        setArtifactMode(set.artifact);
        break;
    case MenuAct::Perf:
        perfToggleOverlay();
        break;
    case MenuAct::SoftReset:
        reset(kResetSoft);
        return;
    case MenuAct::HardReset:
        reset(kResetHard);
        return;
    }
    show();
}
