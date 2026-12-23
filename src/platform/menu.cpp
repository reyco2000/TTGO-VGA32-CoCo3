// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/menu.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The F3 menu's effects on the machine. Runs on inputTask (platform.h says why), at low
//  priority on core 0: VGA and audio, in their interrupt and higher-priority task, go on
//  through whatever the card is doing here. All the VGA interrupt sees of it is the pixel
//  overlay, painted here through MenuCanvas (menu_logic.h decides what, menu_draw.h how).
// ============================================================================
#include <Arduino.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <string>
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "emu/jvc.h"
#include "emu/render.h"
#include "platform/menu_canvas.h"
#include "platform/platform.h"
#include "platform/sd_backend.h"

using namespace emu;

namespace {

static_assert(kVgaPixelWidth == menudraw::DISPLAY_WIDTH && kVgaPixelHeight == menudraw::DISPLAY_HEIGHT,
              "the menu is drawn on the pixel overlay");
static_assert(std::char_traits<char>::length(kSdMountPath) + kMenuPathSize == 128, "sd_disk.cpp's kMaxPath");

// The list's block: 256 names of 37 characters. It lives in PSRAM: it is held for as long as
// the browser is on screen, and 10 KB of internal RAM taken for that took the WiFi and the
// server's headroom (Task 55). RAM a byte can be stored to: plain MALLOC_CAP_INTERNAL also
// means the IRAM left over, which takes 32-bit accesses only.
constexpr size_t kListBlock = 10 * 1024;
constexpr uint32_t kListCaps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
// Internal RAM, for the heap log and as the fallback when PSRAM has no block.
constexpr uint32_t kIntCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
// What the fallback list leaves of internal RAM while it exists: the owner's 20 KB floor with
// the server on. A mount asks for no more (FATFS allocates its file buffers at card mount).
constexpr size_t kIntHeapFloor = 20 * 1024;
constexpr int kBlankTracks = 35, kBlankSides = 1;

// The pixel overlay's buffer (PSRAM, vgaPixelBuffer) and the canvas on it, set up at the
// first open. Painted while it is on screen: a change can only tear for a frame.
uint8_t* s_pixels;
MenuCanvas s_canvas{nullptr, nullptr};
MenuModel s_model;
bool s_active;
uint32_t s_openedAt;
uint32_t s_polledAt;
bool s_prnFull;              // what Setup's Serial row last showed of printFileStatus().full
// How often an open menu looks at the WiFi state, which changes on its own.
constexpr uint32_t kPollWifiMs = 250;
constexpr uint32_t kSyncWaitMs = 200;       // menuOpen's wait for the disk layer (syncDrives)
constexpr uint32_t kFlushWaitMs = 3000;     // menuOpen's wait for a mount in progress (diskFlushAll)

void show() { s_model.render(s_canvas); }

void logHeap(const char* what)
{
    logPrintf("menu: %s, internal free=%u low-water=%u largest=%u\n", what,
                  unsigned(heap_caps_get_free_size(kIntCaps)),
                  unsigned(heap_caps_get_minimum_free_size(kIntCaps)),
                  unsigned(heap_caps_get_largest_free_block(kIntCaps)));
}

// A binding changed in the Key Mapper: kept on the card.
void keymapChanged()
{
    if (!keyboardConfigSave(KbdLang(s_model.settings().lang), s_model.settings().keyJoy))
        s_model.setStatus("Cannot save keyboard settings");
}

void freeList() { heap_caps_free(s_model.list().clear()); }

// The WiFi screen's network list: PSRAM, from a scan's end until the screen is done with it.
void freeNets() { heap_caps_free(s_model.takeNets()); }

void dumpCancel(const char* why);

// The Serial screen's changes apply at each key but are saved once: kSerialSaveMs after the
// last, on leaving the screen, or as the menu closes (now). Stepping through the bauds is then
// one card write, not one a step.
constexpr uint32_t kSerialSaveMs = 1000;
bool s_serialDirty;
uint32_t s_serialChangedAt;

void serialSaveIfSettled(bool now)
{
    if (!s_serialDirty) return;
    if (!now && s_model.screen() == MenuScreen::Serial && millis() - s_serialChangedAt < kSerialSaveMs) return;
    s_serialDirty = false;
    if (!serialConfigSave()) s_model.setStatus("Cannot save serial.cfg");
}

void close()
{
    serialSaveIfSettled(true);
    dumpCancel(nullptr);    // F3 mid-dump: the files of the dump go
    freeList();
    if (s_model.wifiScanning()) wifiScanCancel();
    freeNets();
    s_model.hideList();
    vgaSetPixelOverlay(s_pixels, false);
    perfOverlaySuspend(false);
    s_active = false;
    // An API pause (debug server) outlives the menu: the machine stays paused, and silent.
    pauseHold(PauseOwner::Menu, false);
    while (!g_pauseRequest.load(std::memory_order_acquire) && g_paused.load(std::memory_order_acquire))
        vTaskDelay(1);
    if (!pauseHeld(PauseOwner::Api)) audioMute(false);
    logPrintf("menu: closed after %u ms\n", unsigned(millis() - s_openedAt));
}

void reset(int kind)
{
    // emuTask takes it at its next pause tick, the menu's pause still held, or else at its
    // next frame; a hard reset's RAM clear then goes on paced, paused or running, with the
    // CPU held until it is done (main.cpp).
    menuRequestReset(g_resetRequest, kind);
    dumpCancel("machine reset");       // a dump of two machine states is no dump
    close();
}

// The list on the screen stays there until this has the next one: the old one is freed
// first, but the pixels keep what they showed.
void readFolder()
{
    s_model.setStatus("Reading the card...");
    show();
    freeList();
    size_t size = kListBlock;
    void* block = heap_caps_malloc(size, kListCaps);        // PSRAM first
    if (!block) {
        const size_t heap = heap_caps_get_free_size(kIntCaps);
        size = std::min({kListBlock, heap_caps_get_largest_free_block(kIntCaps),
                         heap > kIntHeapFloor ? heap - kIntHeapFloor : size_t(0)});
        block = size ? heap_caps_malloc(size, kIntCaps) : nullptr;
    }
    if (!block) size = 0;       // the list says it is full, and .. still works
    const uint32_t t0 = millis();
    s_model.readFolder(kSdMountPath, block, size);

    char what[48];
    snprintf(what, sizeof what, "%d rows%s in %u ms", s_model.list().size(), s_model.list().full() ? " (list full)" : "",
             unsigned(millis() - t0));
    logHeap(what);
}

// Whatever happens, the drive ends up showing what it holds. drive as MenuModel::actDrive().
void mountPath(int drive, const char* path, const char* name)
{
    s_model.setStatus("Mounting...");
    show();
    char err[kMenuCols + 1];
    const bool ok = drive >= kMenuHardDisk0 ? vhdMount(drive - kMenuHardDisk0, path, err, sizeof err)
                                            : diskMount(drive, path, err, sizeof err);
    if (ok) {
        s_model.setDrive(drive, name);
        s_model.setStatus("");
    } else {
        s_model.setDrive(drive, nullptr);
        s_model.setStatus(err);
        logPrintf("menu: %s: %s\n", path, err);
    }
}

// What the drives hold now, mounts made elsewhere (the debug API) included. A mount or flush
// still running past waitMs in all (a big image mounted from the API, say) leaves those
// names as they were and s_syncPending set: menuPoll tries again, so PS/2 keeps draining.
bool s_syncPending;

void syncDrives(uint32_t waitMs)
{
    const uint32_t t0 = millis();
    char path[kMenuPathSize];
    uint32_t bytes;
    bool ro, dirty;
    s_syncPending = false;
    for (int d = 0; d < kMenuDrives; d++) {
        const uint32_t spent = millis() - t0;
        const uint32_t left = spent < waitMs ? waitMs - spent : 0;
        const DiskQuery q = d >= kMenuHardDisk0
                                ? vhdInfo(d - kMenuHardDisk0, path, sizeof path, &bytes, &ro, &dirty, left)
                                : diskInfo(d, path, sizeof path, &bytes, &ro, &dirty, left);
        if (q == DiskQuery::Busy) {
            s_syncPending = true;
            continue;
        }
        const char* slash = q == DiskQuery::Mounted ? strrchr(path, '/') : nullptr;
        s_model.setDrive(d, q == DiskQuery::Mounted ? (slash ? slash + 1 : path) : nullptr);
    }
}

void mountFromList()
{
    const int drive = s_model.actDrive();
    char path[kMenuPathSize], name[kMenuNameCols + 1];
    s_model.diskPath(path, sizeof path);    // it asked for the mount, having seen that it fits
    menuDisplayName(s_model.list().name(s_model.listCursor()), name);
    freeList();
    s_model.hideList();
    mountPath(drive, path, name);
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

// Three mounted drives and this use all of kSdMaxFiles (rom_loader.cpp), one file at a time
// here. Anything wrong removes what was made: a half-written image must not look like a disk.
// O_EXCL as blankExists only knows what stat said: a stat that failed must not cost an image.
bool createBlank(const char* full, char* err, size_t errLen)
{
    const int fd = open(full, O_CREAT | O_EXCL | O_WRONLY, 0666);
    if (fd < 0) {
        snprintf(err, errLen, "Cannot create the file");
        return false;
    }
    ::close(fd);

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
    bool allOpen = true;
    for (int d = 0; d < kMenuDrives; d++) allOpen = allOpen && !s_model.driveEmpty(d);
    if (allOpen) {
        s_model.setStatus("4 images open at most: eject one first");
        return;
    }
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
        logPrintf("menu: %s: %s\n", path, err);
        return;
    }
    logPrintf("menu: made %s in %u ms\n", path, unsigned(millis() - t0));
    mountPath(drive, path, name);
    if (!s_model.driveEmpty(drive)) {
        char msg[kMenuCols + 1];
        snprintf(msg, sizeof msg, "Made %s: DSKINI it to format", name);
        s_model.setStatus(msg);
    }
}

// --- the WiFi screen ---------------------------------------------------------------

// The panel and the WiFi row's value (the Network screen), as the station has them now. True if either changed.
bool pollWifiState()
{
    char wifi[kMenuNameCols + 1];
    wifiStatusText(wifi, sizeof wifi);
    WifiPanel panel;
    wifiPanel(&panel);
    dwStatusText(panel.dw, sizeof panel.dw);
    const bool row = s_model.setWifi(wifi, wifiDriverUp() ? wifiState() : WifiState::Stopped);
    return s_model.setWifiPanel(panel) || row;
}

bool pollDebugText()
{
    char text[24];
    debugStatusText(text, sizeof text);
    return s_model.setDebugText(text);
}

// --- the DriveWire screen ----------------------------------------------------------

// The panel's link line and byte counts. True if they changed.
bool pollDw()
{
    char link[64];
    dwStatusText(link, sizeof link);
    DwStats st;
    dwStats(&st);
    return s_model.setDwPanel(link, st.toServer, st.fromServer);
}

// DwToggle and DwSave: the one shared save, under network.cfg's lock. Blocks inputTask on the
// card as the WiFi screen's saves do.
void dwSave()
{
    bool on;
    NetDw dw;
    s_model.dwPending(&on, &dw);
    char why[48];
    const bool ok = networkConfigSaveDw(s_model.dwPendingFields(), on, dw, why, sizeof why);
    s_model.dwSaveResult(ok);
    if (ok) {
        // The file as written (its other keys as they were): the same as the model's own
        // update, unless /api/bus wrote in between.
        NetDwFile f;
        networkDwSaved(&f);
        s_model.setDwSaved(f);
    }
}

// Restart the board, from a screen's Yes: as /api/bus, the disks flushed and the DriveWire
// server's connection closed with a FIN first (single-connection servers, README). screen is
// for the log.
void restartBoard(const char* screen)
{
    s_model.setStatus("Restarting...");
    show();
    diskFlushAll();
    dwShutdown(1000);
    logPrintf("menu: %s screen, restarting\n", screen);
    logFlush();
    esp_restart();
}

// --- the Cartridge screen (Task 55) -------------------------------------------------

// Enter on a file of the cartridge browser: its size decides (cartPicked), the list goes once
// the model has left it.
MenuAct cartPick()
{
    char path[kMenuPathSize], full[kMenuPathSize + 8];
    s_model.diskPath(path, sizeof path);
    snprintf(full, sizeof full, "%s%s", kSdMountPath, path);
    struct stat st;
    const long size = stat(full, &st) == 0 && S_ISREG(st.st_mode) ? long(st.st_size) : -1;
    const MenuAct act = s_model.cartPicked(size);
    if (!s_model.inList()) freeList();
    return act;
}

// CartSave, and CartRestart's save: machine.cfg's cart=, for the next boot.
bool cartSaveTarget()
{
    s_model.setStatus("Saving...");
    show();
    const bool ok = cartSave(s_model.cartTarget());
    s_model.setCart(cartSaved(), cartBoot(), cartBootOk());
    s_model.cartSaveResult(ok);
    return ok;
}

// --- the Network row ----------------------------------------------------------------

// Network and NetworkRestart: network.cfg's network= (with Off, debug=off too).
bool networkSave()
{
    const bool ok = networkConfigSave(s_model.settings().network);
    s_model.networkSaveResult(ok);
    return ok;
}

void wifiScan()
{
    freeNets();
    if (!wifiDriverUp()) s_model.wifiScanFailed("WiFi is not running");
    else if (!wifiScanStart()) s_model.wifiScanFailed("Cannot scan now");
}

// The scan has ended: its networks into a PSRAM block the list keeps.
void wifiScanEnded()
{
    auto* nets = static_cast<WifiNet*>(heap_caps_malloc(kWifiNetsMax * sizeof(WifiNet), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    const int n = nets ? wifiScanTake(nets, kWifiNetsMax) : -1;
    if (!nets) wifiScanCancel();
    if (n < 0) {
        heap_caps_free(nets);
        s_model.wifiScanFailed("Scan failed");
    } else if (!s_model.wifiScanResult(nets, n)) {
        heap_caps_free(nets);
    }
}

// Saved first, then joined: a save that fails still connects, for this boot only.
void wifiConnectNew()
{
    freeNets();
    NetWifi w;
    s_model.takePick(&w);
    char why[32], note[kMenuCols + 1] = "";
    if (!networkConfigSaveWifi(w.ssid, w.password, why, sizeof why)) snprintf(note, sizeof note, "Not saved: %s", why);
    s_model.setWifiNote(note);
    s_model.setWifiSaved(networkSavedSsid());
    if (!wifiDriverUp()) s_model.setStatus("WiFi is not running");
    else if (!wifiConnectTo(w)) s_model.setStatus("Cannot connect: see Serial");
    for (volatile char* p = reinterpret_cast<char*>(&w); p < reinterpret_cast<char*>(&w) + sizeof w; p++) *p = 0;
}

void wifiConnectSaved()
{
    if (!wifiDriverUp()) {
        s_model.setStatus("WiFi is not running");
        return;
    }
    NetWifi w;
    const WifiCfg cfg = networkConfigReadWifi(&w);
    if (cfg == WifiCfg::Ok) {
        if (!wifiConnectTo(w)) s_model.setStatus("Cannot connect: see Serial");
    } else {
        s_model.setStatus(cfg == WifiCfg::None ? "No saved network" : "Bad network.cfg");
    }
    for (volatile char* p = reinterpret_cast<char*>(&w); p < reinterpret_cast<char*>(&w) + sizeof w; p++) *p = 0;
}

void wifiForget()
{
    char why[32], msg[kMenuCols + 1];
    const bool ok = networkConfigSaveWifi(nullptr, nullptr, why, sizeof why);
    wifiForgetDriver();
    s_model.setWifiSaved(networkSavedSsid());
    if (ok) s_model.setWifiNote("");
    snprintf(msg, sizeof msg, ok ? "WiFi network forgotten" : "Not forgotten: %s", why);
    s_model.setStatus(msg);
}

// --- the Debug screen (Task 54) -----------------------------------------------------

// The machine is read on core 1 through the debug slot, as /api/registers and /api/mem read
// it (debugRunOnCore1), the menu's pause holding it between frames. kCore1Ms in all, for a
// request of the server's in the slot first and then this one.
constexpr uint32_t kCore1Ms = 500;

bool onCore1(DbgSlot::Fn fn, void* ctx)
{
    const uint32_t t0 = millis();
    for (;;) {
        if (debugRunOnCore1(fn, ctx, kCore1Ms)) return true;
        if (millis() - t0 >= kCore1Ms) return false;
        vTaskDelay(1);
    }
}

// n bytes (a multiple of 16) of the CPU's view from addr, with no side effects (Coco3::peek):
// the I/O page $FF00-$FFDF is left unread, its bits set in unread (zeroed by the caller).
struct PeekCtx {
    uint16_t addr;
    uint32_t n;
    uint8_t* out;
    uint16_t* unread;
};
void peekOnCore1(void* p)
{
    PeekCtx& c = *static_cast<PeekCtx*>(p);
    for (uint32_t i = 0; i < c.n; i++) {
        uint8_t v = 0;
        if (!g_machine.peek(uint16_t(c.addr + i), &v)) c.unread[i / 16] = uint16_t(c.unread[i / 16] | (1u << (i % 16)));
        c.out[i] = v;
    }
}

// One 8K block of RAM, if the machine still has the size the dump started with and no hard
// reset's clear is under way.
struct BlockCtx {
    uint32_t block, blocks;
    uint8_t* out;
    bool ok;
};
void blockOnCore1(void* p)
{
    BlockCtx& c = *static_cast<BlockCtx*>(p);
    c.ok = g_machine.mem.blockCount() == c.blocks && !g_machine.clearRemaining();
    if (c.ok) memcpy(c.out, g_machine.mem.blockPtr(c.block), 0x2000);
}

bool readState(DebugState* s)
{
    if (onCore1(menuStateOnCore1, s)) return true;
    s_model.debug().setNote("The machine did not answer", true);
    return false;
}

bool readWindow(DebugWindow* w)
{
    *w = DebugWindow{};
    w->addr = s_model.debug().addr();
    PeekCtx c{w->addr, kDbgDumpBytes, w->bytes, w->unread};
    if (onCore1(peekOnCore1, &c)) return true;
    s_model.debug().setNote("The machine did not answer", true);
    return false;
}

bool dumpFileExists(const char* name)
{
    char full[64];
    snprintf(full, sizeof full, "%s%s%s", kSdMountPath, kDbgDumpDir, name);
    return exists(full);
}

// stat() on the mount root is not reliable; opendir() is what the Disks browser uses.
bool cardPresent()
{
    DIR* d = opendir(kSdMountPath);
    if (!d) return false;
    closedir(d);
    return true;
}

// The dump page at rest: the name the next dump takes and the RAM it writes.
DumpView dumpIdleView()
{
    DumpView v;
    uint32_t blocks;
    bool hd6309;
    emuMachineNow(&blocks, &hd6309);
    v.ramKB = blocks * 8;
    v.card = cardPresent();
    if (v.card) dbgDumpName(dumpFileExists, v.name);
    return v;
}

// A power loss mid-dump leaves DUMPnnn-*.tmp: removed when the Dump page is opened (once a
// visit, core 0). Never while a dump runs: its own tmp is in use.
bool s_tmpSwept = false;
void sweepDumpTmp()
{
    char dir[40];
    snprintf(dir, sizeof dir, "%s%s", kSdMountPath, kDbgDumpDir);
    DIR* d = opendir(dir);
    if (!d) return;
    char path[96];
    while (const dirent* e = readdir(d)) {
        const size_t n = strlen(e->d_name);
        if (n < 4 || strncmp(e->d_name, "DUMP", 4) != 0 || strcmp(e->d_name + n - 4, ".tmp") != 0) continue;
        if (snprintf(path, sizeof path, "%s%s", dir, e->d_name) < int(sizeof path)) remove(path);
    }
    closedir(d);
}

// DebugRead: what the page on show needs.
void pollDebug()
{
    DebugScreen& d = s_model.debug();
    switch (d.page()) {
    case DebugPage::Status: {
        s_tmpSwept = false;
        DebugState st;
        if (readState(&st)) d.setState(st);
        break;
    }
    case DebugPage::Memory: {
        s_tmpSwept = false;
        DebugWindow w;
        if (readWindow(&w)) d.setWindow(w);
        break;
    }
    default:
        if (d.dump().phase != DumpPhase::Running) {
            if (!s_tmpSwept) sweepDumpTmp();
            s_tmpSwept = true;
            d.setDump(dumpIdleView());
        }
        break;
    }
}

// DebugPrint: the page, read again, to Serial (sv_debug.cpp's status_dump_to_serial and
// dump_to_serial, in the same lines as the screen and the dump files). To the console only
// (logConsolePrintf): a page is up to 1.2 KB, and in the log ring it would push out a third of
// the real log lines. With the serial port on the console (Task 70) nothing is sent, and the
// note says so: the page is the CoCo's line then, and the RAM dump to the card is the way out.
void debugPrint()
{
    DebugScreen& d = s_model.debug();
    char line[kDbgLineMax];
    const bool muted = logMuted();
    if (d.page() == DebugPage::Status) {
        DebugState st;
        if (!readState(&st)) return;
        d.setState(st);
        if (!muted) {
            logConsolePrintf("\n=== DEBUG STATUS ===\r\n");
            for (int i = 0; i < kDbgStatusLines; i++) {
                dbgStatusLine(st, i, line, sizeof line);
                logConsolePrintf("%s\r\n", line);
            }
            logConsolePrintf("Palette:");
            for (int i = 0; i < 16; i++) logConsolePrintf(" %02X", st.palette[i]);
            logConsolePrintf("\n====================\r\n");
        }
    } else {
        DebugWindow w;
        if (!readWindow(&w)) return;
        d.setWindow(w);
        if (!muted) {
            logConsolePrintf("\n=== HEX DUMP $%04X-$%04X ===\n", unsigned(w.addr), unsigned(uint16_t(w.addr + kDbgDumpBytes - 1)));
            for (int r = 0; r < kDbgDumpRows; r++) {
                dbgHexLine(line, uint16_t(w.addr + r * kDbgDumpCols), w.bytes + r * kDbgDumpCols, w.unread[r], 4);
                logConsolePrintf("%s", line);
            }
            logConsolePrintf("============================\r\n");
        }
    }
    d.setNote(muted ? "Not sent: the serial port has the console" : "Sent to Serial");
}

// Dump RAM to SD: the CPU's 64K, then the RAM, as hex text (perform_dump), a step of 8K of
// memory a pass of inputTask (menuPoll), so the keys go on between steps and Esc cancels.
// The machine stays paused under the menu throughout.
constexpr uint32_t kDumpStep = 0x2000;
constexpr size_t kDumpBufSize = 4096;            // perform_dump's batch
// The write batch is internal RAM, for whole multi-sector writes, when that leaves the
// owner's floor free; else PSRAM, which the SD driver copies a sector at a time.
constexpr size_t kDumpHeapFloor = 20 * 1024;

struct DumpJob {
    bool active = false;
    uint32_t pos = 0, size = 0, blocks = 0;
    uint8_t* raw = nullptr;         // kDumpStep bytes, then kDumpStep / 16 unread words: PSRAM
    char* buf = nullptr;
    HexDumpFile out;
    DbgResetWatch watch;            // the hard-reset count at the start
    char tmp[64] = "", path[64] = "";
    DumpView view;
};
DumpJob s_dump;

void dumpFree()
{
    heap_caps_free(s_dump.raw);
    heap_caps_free(s_dump.buf);
    s_dump.raw = nullptr;
    s_dump.buf = nullptr;
    s_dump.active = false;
}

// The end of a dump: what the page shows, and one line on Serial.
void dumpEnd(DumpPhase phase, const char* why)
{
    s_dump.view.phase = phase;
    snprintf(s_dump.view.error, sizeof s_dump.view.error, "%s", why ? why : "");
    s_model.debug().setDump(s_dump.view);
    logPrintf("menu: dump %s %s%s%s\n", s_dump.view.name,
                  phase == DumpPhase::Done ? "saved" : phase == DumpPhase::Cancelled ? "cancelled" : "failed",
                  why ? ": " : "", why ? why : "");
}

void dumpFail(const char* why)
{
    if (s_dump.out.isOpen()) s_dump.out.abandon(s_dump.tmp);
    dumpFree();
    dumpEnd(DumpPhase::Failed, why);
}

// File f (0 the CPU's, 1 the RAM) of the dump, under its temporary name.
bool dumpOpen(int f)
{
    const char* const what = f ? "RAM" : "CPU";
    snprintf(s_dump.path, sizeof s_dump.path, "%s%s%s-%s.txt", kSdMountPath, kDbgDumpDir, s_dump.view.name, what);
    snprintf(s_dump.tmp, sizeof s_dump.tmp, "%s%s%s-%s.tmp", kSdMountPath, kDbgDumpDir, s_dump.view.name, what);
    s_dump.view.file = uint8_t(f);
    s_dump.pos = 0;
    s_dump.size = f ? s_dump.blocks * 0x2000 : 0x10000;
    if (s_dump.out.open(s_dump.tmp, s_dump.buf, kDumpBufSize)) return true;
    dumpFail("Cannot create the file");
    return false;
}

void dumpStart()
{
    if (s_dump.active) return;
    s_dump.view = dumpIdleView();
    if (emuResetPending()) return dumpFail("A reset is under way: try again");
    s_dump.watch.start = emuResetCount();
    bool hd6309;
    emuMachineNow(&s_dump.blocks, &hd6309);
    bool allOpen = true;
    for (int d = 0; d < kMenuDrives; d++) allOpen = allOpen && !s_model.driveEmpty(d);
    if (allOpen) return dumpFail("4 images open at most: eject one");
    char dir[48];
    snprintf(dir, sizeof dir, "%s/coco/dumps", kSdMountPath);
    if (!exists(dir)) {
        // The settings files do the same for /coco; mkdir is not recursive.
        char coco[40];
        snprintf(coco, sizeof coco, "%s/coco", kSdMountPath);
        if (!exists(coco) && mkdir(coco, 0777) != 0 && errno != EEXIST) return dumpFail("Cannot make /coco/");
        if (mkdir(dir, 0777) != 0 && errno != EEXIST) return dumpFail("Cannot make /coco/dumps/");
    }
    if (!s_dump.view.name[0]) return dumpFail("DUMP001-DUMP999 are all taken");
    s_dump.raw = static_cast<uint8_t*>(heap_caps_malloc(kDumpStep + kDumpStep / 8, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    constexpr uint32_t k8 = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    if (heap_caps_get_free_size(k8) >= kDumpBufSize + kDumpHeapFloor)
        s_dump.buf = static_cast<char*>(heap_caps_malloc(kDumpBufSize, k8 | MALLOC_CAP_DMA));
    const bool internal = s_dump.buf != nullptr;
    if (!s_dump.buf) s_dump.buf = static_cast<char*>(heap_caps_malloc(kDumpBufSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!s_dump.raw || !s_dump.buf) return dumpFail("Out of memory");
    s_dump.view.phase = DumpPhase::Running;
    s_dump.view.done = 0;
    s_dump.view.total = 0x10000 + s_dump.blocks * 0x2000;
    s_dump.active = true;
    logPrintf("menu: dump %s to %s, %u KB of RAM, write buffer in %s\n", s_dump.view.name, kDbgDumpDir,
                  unsigned(s_dump.blocks * 8), internal ? "internal RAM" : "PSRAM");
    if (dumpOpen(0)) s_model.debug().setDump(s_dump.view);
}

// The one cancel (Esc, F3, a menu or API reset, soft or hard): the file being written goes and
// a finished CPU file with it, so the card never keeps half a dump. why is null for "Cancelled."
void dumpCancel(const char* why)
{
    if (!s_dump.active) return;
    char cpu[sizeof s_dump.path];
    snprintf(cpu, sizeof cpu, "%s%s%s-CPU.txt", kSdMountPath, kDbgDumpDir, s_dump.view.name);
    dbgDumpDiscard(s_dump.out, s_dump.tmp, s_dump.view.file ? cpu : nullptr);
    s_dump.view.kb[0] = s_dump.view.kb[1] = -1;
    dumpFree();
    dumpEnd(DumpPhase::Cancelled, why);
}

// One step: kDumpStep bytes of memory read on core 1 and written as text.
void dumpStep()
{
    DumpJob& j = s_dump;
    uint16_t* const unread = reinterpret_cast<uint16_t*>(j.raw + kDumpStep);
    bool ok;
    if (j.view.file == 0) {
        memset(unread, 0, kDumpStep / 8);
        PeekCtx c{uint16_t(j.pos), kDumpStep, j.raw, unread};
        if (!onCore1(peekOnCore1, &c)) return dumpFail("The machine did not answer");
        if (j.watch.hit(emuResetCount(), emuResetPending())) return dumpCancel("machine reset");
        ok = j.out.lines(j.pos, j.raw, unread, kDumpStep, 4);
    } else {
        BlockCtx c{j.pos >> 13, j.blocks, j.raw, false};
        if (!onCore1(blockOnCore1, &c)) return dumpFail("The machine did not answer");
        if (j.watch.hit(emuResetCount(), emuResetPending()) || !c.ok) return dumpCancel("machine reset");
        ok = j.out.lines(j.pos, j.raw, nullptr, kDumpStep, dbgRamDigits(j.size));
    }
    if (!ok) return dumpFail("Cannot write the card: card full?");
    j.pos += kDumpStep;
    j.view.done += kDumpStep;
    if (j.pos < j.size) {
        s_model.debug().setDump(j.view);
        return;
    }
    const long kb = long((j.out.size() + 1023) / 1024);
    if (j.watch.hit(emuResetCount(), emuResetPending())) return dumpCancel("machine reset");
    if (!j.out.commit(j.tmp, j.path))
        return dumpFail(j.out.renameFailed() ? "Rename failed" : "Cannot write the card: card full?");
    j.view.kb[j.view.file] = kb;
    if (j.view.file == 0) {
        if (dumpOpen(1)) s_model.debug().setDump(j.view);
        return;
    }
    dumpFree();
    dumpEnd(DumpPhase::Done, nullptr);
}

} // namespace

// The Status page's snapshot; /api/video takes its GIME registers and palette from it too.
void menuStateOnCore1(void* p)
{
    DebugState& s = *static_cast<DebugState*>(p);
    s.r = g_machine.cpu.r;
    s.hd6309 = g_machine.cpu.model() == CpuModel::HD6309;
    memcpy(s.gime, g_machine.gime.regs(), sizeof s.gime);
    memcpy(s.mmu, g_machine.gime.mmu(), sizeof s.mmu);
    memcpy(s.palette, g_machine.gime.palette(), sizeof s.palette);
    s.cycles = emuCpuCycles();
}

// What a key left to do, and the repaint.
static void apply(MenuAct act);

bool menuActive() { return s_active; }

void menuOpen()
{
    if (s_active) return;
    if (!s_pixels) {
        s_pixels = vgaPixelBuffer();
        if (!s_pixels) {
            logPrintln("menu: no pixel overlay buffer (PSRAM allocation failed), menu not opened");
            return;
        }
        s_canvas = MenuCanvas(s_pixels, vgaRawMap());
        const MenuFont* fonts = menuBoardFonts();
        s_canvas.setFonts(&fonts[0], &fonts[1], &fonts[2]);
    }
    s_openedAt = millis();
    pauseHold(PauseOwner::Menu, true);
    while (!g_paused.load(std::memory_order_acquire)) vTaskDelay(1);
    audioMute(true);
    // A mount from the debug API may hold the disk layer: the menu does not wait for it past
    // kFlushWaitMs. The mount goes on by itself, the writes still flush 500 ms after the
    // first, and syncDrives shows the drives once the layer is free (s_syncPending).
    if (!diskFlushAll(kFlushWaitMs))
        logPrintf("menu: disk layer busy for %u ms (a mount in progress?), opened without the flush\n",
                      unsigned(kFlushWaitMs));
    syncDrives(kSyncWaitMs);
    perfOverlaySuspend(true);
    s_model.setPerfOn(perfOverlayOn());
    s_model.setSd(sdMount());           // the header's SD glyph (the result of the boot's mount)
    s_model.setRam2M(g_ramBlocks.load(std::memory_order_relaxed) == kMaxBlockCount);
    s_model.setCpu6309(g_cpuModel.load(std::memory_order_relaxed) == CpuModel::HD6309);
    s_model.setLanguage(uint8_t(inputLanguage()));
    s_model.setKeyJoy(inputKeyJoystick());
    {
        const SerialCfg sc = serialConfig();
        s_model.setSerial(sc.on, sc.terminal, sc.baud, sc.dest);
        s_prnFull = printFileStatus().full;
        s_model.setSerialFileFull(s_prnFull);
    }
    s_model.setNetwork(networkSaved(), networkRunning());
    s_model.setCart(cartSaved(), cartBoot(), cartBootOk());
    {
        NetDwFile f;
        networkDwSaved(&f);
        s_model.setDwSaved(f);
        s_model.setDwRunning(networkDwBoot());     // the link: apply() and menuPoll, on its screen
    }
    pollWifiState();
    s_model.setWifiSaved(networkSavedSsid());
    pollDebugText();
    s_polledAt = millis();
    s_model.setRemap(&inputRemap());
    s_model.setKeyNamer(inputKeyName);
    s_model.setAboutStats(heap_caps_get_free_size(kIntCaps), ESP.getFreePsram());
    s_model.setBuildDate(firmwareBuildDateRaw());
    s_model.reopen();
    show();     // the whole screen, before it goes up
    vgaSetPixelOverlay(s_pixels, true);
    s_active = true;
    logPrintf("menu: open in %u ms\n", unsigned(millis() - s_openedAt));
}

void menuKey(MenuKey key, bool first)
{
    if (!s_active) return;
    apply(s_model.key(key, first));
}

void menuTextKey(TextKey key, uint8_t ascii, bool first)
{
    if (!s_active) return;
    apply(s_model.textKey(key, ascii, first));
}

bool menuWantsText() { return s_active && s_model.wantsText(); }

static void apply(MenuAct act)
{
    const MenuSettings& set = s_model.settings();
    switch (act) {
    case MenuAct::None:
        break;
    case MenuAct::Close:
        close();
        return;
    case MenuAct::ListDisks:
    case MenuAct::ListCarts:
        readFolder();
        s_model.showList(s_model.actDrive());
        break;
    case MenuAct::CartPick: {
        const MenuAct next = cartPick();
        if (next != MenuAct::None) {
            apply(next);
            return;
        }
        break;
    }
    case MenuAct::CartSave:
        cartSaveTarget();
        break;
    case MenuAct::CartRestart:
        // The boot loads the new slot (loadRoms).
        if (cartSaveTarget()) restartBoard("Cartridge");
        break;
    case MenuAct::ReadFolder:
        readFolder();
        break;
    case MenuAct::CloseList:
        freeList();
        s_model.hideList();
        break;
    case MenuAct::Mount:
        mountFromList();
        break;
    case MenuAct::Eject:
        s_model.setStatus("Ejecting...");
        show();
        if (s_model.actDrive() >= kMenuHardDisk0) vhdUnmount(s_model.actDrive() - kMenuHardDisk0);
        else diskUnmount(s_model.actDrive());
        s_model.setDrive(s_model.actDrive(), nullptr);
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
    case MenuAct::Language:
        // The task applies it within a few ms, and in Positional mode keeps the US layout.
        inputSetLanguage(KbdLang(set.lang));
        if (!keyboardConfigSave(KbdLang(set.lang), set.keyJoy)) s_model.setStatus("Cannot save keyboard settings");
        break;
    case MenuAct::KeyJoystick:
        // The task takes it within a few ms; kept in keyboard.cfg with the language.
        inputSetKeyJoystick(set.keyJoy);
        if (!keyboardConfigSave(KbdLang(set.lang), set.keyJoy)) s_model.setStatus("Cannot save keyboard settings");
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
    case MenuAct::Memory:
    case MenuAct::Cpu:
        // The one picked and the other as the machine has it: emuTask, on core 1, gives them
        // to the machine at the hard reset, and the reset request's release store publishes them.
        g_ramBlocks.store(set.ram2M ? kMaxBlockCount : kBlockCount, std::memory_order_relaxed);
        g_cpuModel.store(set.cpu6309 ? CpuModel::HD6309 : CpuModel::MC6809, std::memory_order_relaxed);
        logPrintf("menu: memory %s, CPU %s, hard reset\n", set.ram2M ? "2M" : "512K", set.cpu6309 ? "6309" : "6809");
        reset(kResetHard);
        return;
    case MenuAct::KeymapChanged:
        keymapChanged();
        break;
    case MenuAct::Serial: {
        // Core 1 takes it at its next pause tick (the menu holds the pause) at once; the save
        // waits for the value to settle (serialSaveIfSettled).
        const SerialCfg c = s_model.serialCfg();
        if (serialConfigApply(c)) {
            s_serialDirty = true;
            s_serialChangedAt = millis();
        } else {
            s_model.setStatus("Cannot change the serial port now");
        }
        const SerialCfg now = serialConfig();
        s_model.setSerial(now.on, now.terminal, now.baud, now.dest);
        break;
    }
    case MenuAct::Network:
        // Back to what this boot runs: nothing to restart for. Off saved debug=off too.
        if (networkSave()) {
            debugFollowSaved();
            pollDebugText();
        }
        break;
    case MenuAct::NetworkRestart:
        // The memory layout is fixed at boot, and WiFi cannot be stopped live (wifi_sta.cpp).
        if (networkSave()) restartBoard("Network");
        break;
    case MenuAct::Perf:
        perfToggleOverlay();
        break;
    case MenuAct::WifiScan:
        wifiScan();
        break;
    case MenuAct::WifiScanCancel:
        wifiScanCancel();
        break;
    case MenuAct::WifiCloseNets:
        freeNets();
        break;
    case MenuAct::WifiConnectNew:
        wifiConnectNew();
        pollWifiState();
        break;
    case MenuAct::WifiConnectSaved:
        wifiConnectSaved();
        pollWifiState();
        break;
    case MenuAct::WifiDisconnect:
        wifiDisconnect();
        pollWifiState();
        break;
    case MenuAct::WifiForget:
        wifiForget();
        pollWifiState();
        break;
    case MenuAct::DebugToggle:
        if (!debugSetEnabled(!debugEnabled())) s_model.setStatus("cannot write the card");
        pollDebugText();
        break;
    case MenuAct::DwToggle:
    case MenuAct::DwSave:
        dwSave();
        break;
    case MenuAct::DwRestart:
        restartBoard("DriveWire");
        return;
    case MenuAct::SoftReset:
        reset(kResetSoft);
        return;
    case MenuAct::HardReset:
        reset(kResetHard);
        return;
    case MenuAct::DebugRead:
        pollDebug();
        break;
    case MenuAct::DebugPrint:
        debugPrint();
        break;
    case MenuAct::DumpStart:
        dumpStart();
        break;
    case MenuAct::DumpCancel:
        dumpCancel(nullptr);
        break;
    }
    // Fresh numbers when the key opened the DriveWire screen (menuPoll keeps them so there).
    if (s_model.screen() == MenuScreen::DriveWire) pollDw();
    show();
}

void menuPoll()
{
    if (!s_active) return;
    if (s_serialDirty) {
        serialSaveIfSettled(false);
        if (!s_serialDirty) show();        // a failure's status line, if any
    }
    if (s_dump.active) {
        dumpStep();     // a step a pass of inputTask: the keys go on between steps
        show();
    }
    if (millis() - s_polledAt < kPollWifiMs) return;
    s_polledAt = millis();
    if (s_model.wifiScanning() && wifiScanDone()) {
        wifiScanEnded();
        pollWifiState();
        show();
        return;
    }
    const bool wifi = pollWifiState();
    const bool dbg = pollDebugText();
    // The link and byte counts show on the DriveWire screen only (the Network screen shows the
    // saved setting, not the link): no polling elsewhere.
    const bool dw = s_model.screen() == MenuScreen::DriveWire && pollDw();
    const bool drives = s_syncPending;
    if (drives) syncDrives(0);      // a try only: the poll never waits on the disks
    // The print folder filling up (999 files) while the menu is open: Setup's Serial row.
    const bool prnFull = printFileStatus().full;
    const bool prn = prnFull != s_prnFull;
    if (prn) {
        s_prnFull = prnFull;
        s_model.setSerialFileFull(prnFull);
    }
    if (wifi || dbg || dw || drives || prn) show();    // a row or a panel alone, if on show
}

bool menuWantsRawKey() { return s_active && s_model.wantsRawKey(); }

void menuRawKey(uint16_t id, uint16_t vk, bool bindable, const char* name, const char* describe)
{
    if (!s_active) return;
    if (s_model.rawKey(id, vk, bindable, name, describe) == MenuAct::KeymapChanged) keymapChanged();
    show();
}
