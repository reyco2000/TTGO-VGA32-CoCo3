// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/menu_logic.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The part of the F3 menu that knows nothing of the board, so the native tests can run it:
//  listing a folder, what each key does, what the screen shows and how it is painted
//  (menu_draw.h, the supervisor of TTGO-VGA32-COCO). menu.cpp does the rest.
// ============================================================================
#pragma once
#include <dirent.h>
#include <strings.h>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cctype>
#include <cstring>
#include "emu/cart_pak.h"
#include "platform/cart_config.h"
#include "platform/input_logic.h"
#include "platform/menu_debug.h"
#include "platform/menu_draw.h"
#include "platform/menu_keys.h"
#include "platform/serial_logic.h"
#include "platform/build_target.h"
#include "platform/version.h"
#include "platform/wifi_logic.h"

constexpr int kMenuCols = 40;                   // a status message, in characters
constexpr int kMenuNameCols = 36;
constexpr int kMenuListRows = menudraw::UI_FL_ROWS;     // the file list's page (PgUp/PgDn), and what it shows
// The most names in one folder's list, folders and disks together. Past this, or past the
// block menu.cpp gave it, the list stops and the screen says so. See docs/perf.md.
constexpr size_t kMenuMaxDisks = 256;
// A path on the volume with its NUL: what sd_disk.cpp's 128 bytes leave after /sdcard.
constexpr size_t kMenuPathSize = 128 - 7;
// The menu's drives: 0 and 1 are the floppies, kMenuHardDisk0 and the next the hard disks.
constexpr int kMenuHardDisk0 = 2, kMenuDrives = 4;
// The file list's other use (Task 55): the Cartridge screen's browser, as a drive number.
constexpr int kMenuCartSlot = kMenuDrives;
static_assert(kCartPathMax == kMenuPathSize, "a cart= path is a menu path");

// 36 characters at most, the 36th then being ~.
inline void menuDisplayName(const char* name, char out[kMenuNameCols + 1])
{
    const size_t n = strlen(name);
    if (n <= size_t(kMenuNameCols)) {
        memcpy(out, name, n + 1);
        return;
    }
    memcpy(out, name, kMenuNameCols - 1);
    out[kMenuNameCols - 1] = '~';
    out[kMenuNameCols] = 0;
}

// Ends ext (4 characters with the dot) in any case. Starting with a dot is what a Mac
// leaves next to the real one.
inline bool menuHasExtension(const char* name, const char* ext)
{
    const size_t n = strlen(name);
    return n > 4 && name[0] != '.' && strcasecmp(name + n - 4, ext) == 0;
}
inline bool menuIsDiskName(const char* name) { return menuHasExtension(name, ".dsk"); }
inline bool menuIsVhdName(const char* name) { return menuHasExtension(name, ".vhd"); }
// A ROM pak, as TTGO-VGA32-COCO's sv_cart.cpp lists them.
inline bool menuIsCartName(const char* name) { return menuHasExtension(name, ".ccc") || menuHasExtension(name, ".rom"); }

// What a card or a Mac keeps for itself, and on the host . and .., which FATFS doesn't give.
inline bool menuIsHiddenName(const char* name)
{
    return name[0] == '.' || strcasecmp(name, "System Volume Information") == 0;
}

// folder, then name, then tail. False if that doesn't fit in size, NUL included.
inline bool menuJoinPath(const char* folder, const char* name, const char* tail, char* out, size_t size)
{
    return size_t(snprintf(out, size, "%s%s%s", folder, name, tail)) < size;
}

// A folder here always ends in /, and / is the root. Cuts the last one off folder and puts
// its name in left, which is as big. At the root left is empty.
inline void menuParentFolder(char* folder, char* left)
{
    left[0] = 0;
    const size_t n = strlen(folder);
    if (n < 2) return;
    folder[n - 1] = 0;
    char* slash = strrchr(folder, '/');
    strcpy(left, slash + 1);
    slash[1] = 0;
}

// One folder's rows: .. if asked for, the folders, the disks, each sorted ignoring case.
// Everything is in the one block it is given, names from the end and their offsets from the
// start, 2 bytes a name more than the name and its NUL, so where the caller got the block is
// where all of it is. No std::string or vector: past a size, those are malloc's choice of RAM.
class FolderList {
public:
    enum class Kind : uint8_t { Up, Folder, Disk };
    // The files it lists besides the folders: .dsk, .vhd or ROM paks (.ccc, .rom).
    enum class Files : uint8_t { Dsk, Vhd, Cart };

    // block aligned for a uint16_t. False if the folder can't be read, and then no rows.
    // Folders are read in a pass of their own first, so the limits can't hide them behind
    // disks, whatever the directory's order. files: which ones are listed as Disk rows.
    bool load(const char* dir, bool up, void* block, size_t size, size_t maxEntries = kMenuMaxDisks, Files files = Files::Dsk)
    {
        files_ = files;
        block_ = static_cast<uint8_t*>(block);
        top_ = std::min(size, size_t(UINT16_MAX));
        count_ = folders_ = 0;
        up_ = false;
        full_ = false;
        DIR* d = opendir(dir);
        if (!d) return false;
        up_ = up;
        readNames(d, true, maxEntries);
        folders_ = count_;
        if (!full_) {
            rewinddir(d);
            readNames(d, false, maxEntries);
        }
        closedir(d);
        const auto less = [this](uint16_t a, uint16_t b) {
            const char* x = at(a);
            const char* y = at(b);
            const int c = strcasecmp(x, y);
            return c != 0 ? c < 0 : strcmp(x, y) < 0;
        };
        if (count_) {
            std::sort(offsets(), offsets() + folders_, less);
            std::sort(offsets() + folders_, offsets() + count_, less);
        }
        return true;
    }

    // Forgets the list. Returns the block for the caller to free, null if it had none.
    void* clear()
    {
        void* block = block_;
        block_ = nullptr;
        count_ = folders_ = 0;
        up_ = full_ = false;
        return block;
    }

    int size() const { return int(count_) + (up_ ? 1 : 0); }
    bool full() const { return full_; }             // there was more than this holds
    Kind kind(int i) const
    {
        if (up_ && i == 0) return Kind::Up;
        return size_t(i - (up_ ? 1 : 0)) < folders_ ? Kind::Folder : Kind::Disk;
    }
    const char* name(int i) const
    {
        if (up_ && i == 0) return "..";
        return at(offsets()[i - (up_ ? 1 : 0)]);
    }
    // The row with this name, or -1.
    int find(const char* name_) const
    {
        for (int i = 0; i < size(); i++)
            if (strcmp(name(i), name_) == 0) return i;
        return -1;
    }

private:
    void readNames(DIR* d, bool folders, size_t maxEntries)
    {
        while (dirent* e = readdir(d)) {
            // FATFS says DT_DIR or DT_REG from the attribute, never DT_UNKNOWN: docs/perf.md.
            if ((e->d_type == DT_DIR) != folders || menuIsHiddenName(e->d_name)) continue;
            if (!folders && !wanted(e->d_name)) continue;
            const size_t len = strlen(e->d_name) + 1;
            if (count_ >= maxEntries || (count_ + 1) * sizeof(uint16_t) + len > top_) {
                full_ = true;
                return;
            }
            top_ -= len;
            memcpy(block_ + top_, e->d_name, len);
            offsets()[count_++] = uint16_t(top_);
        }
    }
    bool wanted(const char* name) const
    {
        switch (files_) {
        case Files::Vhd:  return menuIsVhdName(name);
        case Files::Cart: return menuIsCartName(name);
        default:          return menuIsDiskName(name);
        }
    }
    uint16_t* offsets() const { return reinterpret_cast<uint16_t*>(block_); }
    const char* at(uint16_t offset) const { return reinterpret_cast<const char*>(block_ + offset); }

    uint8_t* block_ = nullptr;
    size_t top_ = 0, count_ = 0, folders_ = 0;
    bool up_ = false, full_ = false;
    Files files_ = Files::Dsk;
};

// What a reset request asks for, in order: a request never lowers one already waiting.
enum : int { kResetNone = 0, kResetSoft = 1, kResetHard = 2 };

// Any core, for emuTask's next frame. A hard reset is what applies a new RAM size or CPU,
// so it wins over a soft one in the same frame (an F12 then can't drop the change), and a
// soft one never undoes it. Always a release read-modify-write, even when the request is
// already as high: what was stored before it (g_ramBlocks, g_cpuModel) is published by it.
inline void menuRequestReset(std::atomic<int>& request, int kind)
{
    int now = request.load(std::memory_order_relaxed);
    while (!request.compare_exchange_weak(now, std::max(now, kind), std::memory_order_release, std::memory_order_relaxed)) {}
}

// NEW000.dsk, NEW001.dsk... the first that exists(name) says isn't there yet.
template<class Exists>
bool menuBlankName(Exists exists, char name[16])
{
    for (int n = 0; n < 1000; n++) {
        snprintf(name, 16, "NEW%03d.dsk", n);
        if (!exists(name)) return true;
    }
    return false;
}

// What a key leaves for the caller to do. settings() already shows the new state.
// Memory and Cpu, from Yes in their picker's confirmation: give the machine
// settings().ram2M's size and settings().cpu6309's CPU with one hard reset (the other
// of the two is what the machine already has).
// The WiFi screen's: WifiScan (free the old list, start a scan; its end goes to
// wifiScanResult or wifiScanFailed), WifiScanCancel, WifiCloseNets (free the list: back on
// the actions), WifiConnectNew (free the list, takePick, save and connect), WifiConnectSaved
// (network.cfg's), WifiDisconnect, WifiForget (Yes in its popup) and DebugToggle (the Debug
// Server row on the Network screen: Enter, Left or Right).
// The DriveWire screen's: DwToggle (the DriveWire row) and DwSave (a host or port entered):
// save dwPending() to network.cfg, then dwSaveResult; DwRestart (Yes in Restart now's popup).
// The Debug screen's (menu_debug.h): DebugRead (give debug() what its page shows: setState,
// setWindow at debug().addr(), or setDump), DebugPrint (the page to Serial), DumpStart and
// DumpCancel (the dump to SD).
// The Cartridge screen's (Task 55): ListCarts (as ListDisks, for the browser of ROM paks),
// CartPick (Enter on a file there: give cartPicked() its size), CartSave (save cartTarget()
// as cart= in machine.cfg, then cartSaveResult) and CartRestart (the same, then restart the
// board if it was saved).
// The Network row's: Network (save settings().network, which is what this boot runs, then
// networkSaveResult) and NetworkRestart (Yes in its popup: the same for a value this boot does
// not run, then restart the board if it was saved).
enum class MenuAct : uint8_t { None, Close, ListDisks, ReadFolder, CloseList, Mount, Eject, NewBlank, Joystick, Keyboard, Monitor,
                               Artifact, Memory, Cpu, Perf, SoftReset, HardReset,
                               Language, KeymapChanged, Network,
                               WifiScan, WifiScanCancel, WifiCloseNets, WifiConnectNew, WifiConnectSaved,
                               WifiDisconnect, WifiForget, DebugToggle,
                               DwToggle, DwSave, DwRestart,
                               DebugRead, DebugPrint, DumpStart, DumpCancel,
                               ListCarts, CartPick, CartSave, CartRestart, KeyJoystick, Serial, NetworkRestart };

struct MenuSettings {
    bool joyLeft = false, positional = false, composite = false, perfOn = false;
    uint8_t artifact = 0;       // 0 off, 1 A, 2 B: as setArtifactMode
    bool ram2M = false;         // 2 MB, or 512K
    bool cpu6309 = false;       // HD6309, or MC6809
    uint8_t lang = 0;           // a KbdLang
    uint8_t keyJoy = 0;         // the keyboard stick: kKeyJoyOff, kKeyJoyRight, kKeyJoyLeft
    bool network = false;       // the Network setting saved for the next boot
    // The bitbanger port (Tasks 70 and 71, serial.cfg): port On (else Off), the output (a
    // SerialDest: Console, File, Both), mode Terminal (else Printer), the baud as an index
    // into kSerialBauds.
    bool serialOn = false, serialTerminal = false;
    uint8_t serialDest = 0;
    uint8_t serialBaud = kSerialBaudDefault;
};

// The screens, as the supervisor of TTGO-VGA32-COCO has them: a grid of tiles, icon
// lists in the wide green frame, the file list, About; and popups over a screen.
// Keyboard and Machine are list screens under Setup, as Disks is under Main; Network (Task 47)
// is the main menu's since Task 67.
// Debug (Task 54) is menu_debug.h's. Cartridge (Task 55) is a list screen, its browser the
// Disks one (Browser, with actDrive() kMenuCartSlot).
enum class MenuScreen : uint8_t { Main, Disks, Browser, Machine, Setup, About, KeyMapper, Wifi, DriveWire, Keyboard, Network,
                                  Debug, Cartridge, Serial };
// The WiFi screen (sv_wifi.cpp): the actions under the status panel, the scan, the network
// list, and the name and password entry over that list.
enum class WifiView : uint8_t { Main, Scanning, Nets, Ssid, Password };
enum class WifiRow : uint8_t { Config, Connect, Disconnect, Forget, Count };
// The DriveWire screen (Task 46): the WiFi screen's panel, then these rows; a text box over
// it for the host or the port, or the Restart now confirmation.
enum class DwRow : uint8_t { Enable, Server, Port, Restart, Count };
enum class DwEdit : uint8_t { None, Host, Port };
// A key of the text entry, as the platform resolves it (sv_wifi_on_text_key): Char comes
// with its ASCII from the keyboard's layout.
enum class TextKey : uint8_t { Char, Backspace, Enter, Esc };
// The Key Mapper's three states, and the popups over its list.
enum class KmState : uint8_t { List, Capture, Test };
enum class KmPopup : uint8_t { None, Choose, ConfirmMap, ConfirmClear };
// Cart: Restart now? (No: saved for the next boot, Yes: saved and the board restarts; Esc
// drops the change), for the cartridge picked or unloaded (TTGO-VGA32-COCO sv_cart.cpp).
// Network: the Network row's change (No and Esc drop it, Yes: saved and the board restarts).
enum class MenuPopup : uint8_t { None, Memory, Cpu, Reset, Cart, Network };
// The main menu's tiles, 4 a row, and each list screen's rows, in screen order. The tiles
// are sv_menu.cpp's order, Network where the source has WiFi (Task 67; Machine is under Setup).
enum class MenuTile : uint8_t { Disks, Cartridge, Setup, Network, Reset, Debug, About, Resume, Count };
enum class DisksRow : uint8_t { Drive0, Drive1, Hard0, Hard1, Eject, NewBlank, Count };
enum class MachineRow : uint8_t { Memory, Cpu, Monitor, Artifact, Count };
// The Cartridge screen: the pak saved for the next boot (with a note if that is not what
// runs), the browser, and Unload.
enum class CartRow : uint8_t { Name, Load, Unload, Count };
// Setup's Keyboard and Machine rows open those screens, and show a summary of them.
// Joystick is the mouse's stick ("Mouse stick"), KeyJoystick the keyboard's ("Key stick").
// Serial (Task 70) opens the Serial screen: the bitbanger port's Port, Output (Task 71),
// Mode and Baud.
enum class SetupRow : uint8_t { Joystick, KeyJoystick, Keyboard, Perf, Machine, Serial, Count };
enum class SerialRow : uint8_t { Port, Output, Mode, Baud, Count };
enum class KeyboardRow : uint8_t { Mode, Language, KeyMapper, Count };
// Network is the saved setting; a change restarts the board, asked first. Wifi shows the station's state
// (wifi_logic.h); Enter opens the WiFi screen. DriveWire shows network.cfg's drivewire= (On,
// Off, On (no host), On (Network Off)); Enter opens the DriveWire screen. Debug is the Debug
// Server row (On / Off, saved as debug= in network.cfg).
enum class NetworkRow : uint8_t { Network, Wifi, DriveWire, Debug, Count };
// Every list fits its window: none scrolls (the Setup scroll of Task 45c went with Task 47).
static_assert(int(SetupRow::Count) <= 16 && int(KeyboardRow::Count) <= 16 && int(NetworkRow::Count) <= 16 &&
              int(DisksRow::Count) <= 16 && int(MachineRow::Count) <= 16 && int(CartRow::Count) <= 16 &&
                  int(SerialRow::Count) <= 16,
              "dirtyRows_ is 16 bits");
static_assert(int(SetupRow::Count) <= menudraw::UI_LIST_ROWS_MAX && int(KeyboardRow::Count) <= menudraw::UI_LIST_ROWS_MAX &&
              int(NetworkRow::Count) <= menudraw::UI_LIST_ROWS_MAX && int(DisksRow::Count) <= menudraw::UI_LIST_ROWS_MAX &&
              int(MachineRow::Count) <= menudraw::UI_LIST_ROWS_MAX && int(CartRow::Count) <= menudraw::UI_LIST_ROWS_MAX &&
                  int(SerialRow::Count) <= menudraw::UI_LIST_ROWS_MAX,
              "every list and its help panel must fit the window");

class MenuModel {
public:
    MenuAct key(MenuKey k, bool first)
    {
        const bool nav = k == MenuKey::Up || k == MenuKey::Down || k == MenuKey::PageUp || k == MenuKey::PageDown;
        if (k == MenuKey::None || (!first && !nav)) return MenuAct::None;
        // The hex keys are the Debug screen's; elsewhere they did nothing, and left the status.
        if (menuKeyHex(k) >= 0 && k != MenuKey::KeyC && screen_ != MenuScreen::Debug) return MenuAct::None;
        status_[0] = 0;
        switch (k) {
        case MenuKey::F3:
            wipeText();         // a password half typed does not stay in RAM
            return MenuAct::Close;
        case MenuKey::F12:     return MenuAct::SoftReset;
        case MenuKey::CtrlF12: return MenuAct::HardReset;
        case MenuKey::F11:
            settings_.perfOn = !settings_.perfOn;
            markRow(MenuScreen::Setup, int(SetupRow::Perf));
            return MenuAct::Perf;
        default:
            break;
        }
        if (screen_ == MenuScreen::KeyMapper) return keymapKey(k);
        if (screen_ == MenuScreen::Wifi) return wifiKey(k);
        if (screen_ == MenuScreen::DriveWire) return dwKey(k);
        if (screen_ == MenuScreen::Debug) return debugKey(k);
        if (popup_ != MenuPopup::None) return popupKey(k);
        switch (screen_) {
        case MenuScreen::Main:    return mainKey(k);
        case MenuScreen::Browser: return listKey(k);
        case MenuScreen::About:
            if (k == MenuKey::Esc || k == MenuKey::Enter) goScreen(MenuScreen::Main);
            return MenuAct::None;
        default:                  return rowsKey(k);
        }
    }

    // On every open: the main menu, on the tile it was left on, painted whole.
    void reopen()
    {
        screen_ = MenuScreen::Main;
        popup_ = MenuPopup::None;
        status_[0] = 0;
        kmState_ = KmState::List;
        kmPop_ = KmPopup::None;
        wfView_ = WifiView::Main;
        wfForget_ = false;
        dwEdit_ = DwEdit::None;
        dwConfirm_ = false;
        wipeText();
        full_ = true;
        blackOutside_ = false;      // the buffer is not known: the first paint clears it
    }
    // The next render paints the whole screen.
    void invalidate() { full_ = true; }

    // A list loaded into list() first. kMenuCartSlot: the Cartridge screen's (ListCarts).
    void showList(int drive)
    {
        drive_ = drive;
        screen_ = MenuScreen::Browser;
        listCursor_ = listTop_ = 0;
        full_ = true;
    }
    // Back to Disks, on the drive's row; or to Cartridge, on Load.
    void hideList()
    {
        if (screen_ != MenuScreen::Browser) return;
        if (drive_ == kMenuCartSlot) {
            leaveCartFolder();
            backTo(MenuScreen::Cartridge, int(CartRow::Load));
            return;
        }
        screen_ = MenuScreen::Disks;
        full_ = true;
    }
    bool inList() const { return screen_ == MenuScreen::Browser; }

    // The Cartridge screen (Task 55). saved: cart= in machine.cfg now, "" for none; boot: the
    // one this boot tried; bootOk: it loaded (so it is what runs). The caller keeps the
    // strings (the board's own copies) and calls this again after a save changes saved.
    void setCart(const char* saved, const char* boot, bool bootOk)
    {
        cartSaved_ = saved ? saved : "";
        cartBoot_ = boot ? boot : "";
        cartBootOk_ = bootOk;
        markRow(MenuScreen::Cartridge, int(CartRow::Name));
        markMain(kMainCartBadge);
    }
    // What CartSave and CartRestart save: a path on the card, "" to unload.
    const char* cartTarget() const { return cartTarget_; }
    // After CartPick: the size of the file under the cursor (-1 if it can't be read). Over
    // 128 KB or empty is refused on the status line and the list stays; else back on the
    // Cartridge screen with Restart now? up, or CartSave at once when it is the pak that runs
    // (sv_cart.cpp choose_target). The caller frees the list once inList() is false.
    MenuAct cartPicked(long size)
    {
        if (size < 0) return setStatus("Cannot read the file"), MenuAct::None;
        if (emu::pakKindForSize(uint32_t(size > long(emu::kPakMaxFile) ? emu::kPakMaxFile + 1 : size)) ==
            emu::PakKind::None)
            return setStatus(size == 0 ? "Empty file: not a cartridge" : "Over 128 KB: not a cartridge"), MenuAct::None;
        if (!diskPath(cartTarget_, sizeof cartTarget_)) return setStatus("Path too long"), MenuAct::None;
        cartTargetSize_ = uint32_t(size);
        hideList();
        return chooseCart();
    }
    // After CartSave (and a CartRestart that did not restart): saved or not.
    void cartSaveResult(bool ok)
    {
        markRow(MenuScreen::Cartridge, int(CartRow::Name));
        if (!ok) setStatus("Cannot write machine.cfg");
        else if (strcmp(cartTarget_, cartRunning()) != 0) setStatus("Applies after restart");
    }

    // Lists the current folder of the volume mounted at volume, into block, for ListDisks and
    // ReadFolder. One that can't be read gives the nearest above it that can, said on the
    // status line if the user went there on the list: a folder gone from the start isn't news.
    void readFolder(const char* volume, void* block, size_t size)
    {
        status_[0] = 0;
        char dir[kMenuPathSize + 32];
        for (;;) {
            const bool root = strcmp(folder_, "/") == 0;
            snprintf(dir, sizeof dir, "%s%s", volume, folder_);
            if (!root) dir[strlen(dir) - 1] = 0;
            const FolderList::Files files = drive_ == kMenuCartSlot   ? FolderList::Files::Cart
                                            : drive_ >= kMenuHardDisk0 ? FolderList::Files::Vhd
                                                                       : FolderList::Files::Dsk;
            if (list_.load(dir, !root, block, size, kMenuMaxDisks, files)) break;
            if (root) {
                setStatus("Cannot read the card");
                break;
            }
            // The cartridge browser's first folder, /coco/carts/, or the card's root
            // (sv_cart.cpp: CART_DIR, else "/").
            if (drive_ == kMenuCartSlot && !cartVisited_) {
                setFolder("/");
                continue;
            }
            menuParentFolder(folder_, cameFrom_);
            if (inList() && !status_[0]) join(status_, "Cannot read ", cameFrom_);
        }
        if (drive_ == kMenuCartSlot) cartVisited_ = true;
        listCursor_ = listTop_ = 0;
        const int back = cameFrom_[0] ? list_.find(cameFrom_) : -1;
        if (back > 0) moveCursor(back);
        cameFrom_[0] = 0;
        listDirty_ = true;
    }
    void setFolder(const char* folder) { menuJoinPath(folder, "", "", folder_, sizeof folder_); }
    const char* folder() const { return folder_; }

    // After Mount: the path on the volume of the disk under the cursor.
    bool diskPath(char* out, size_t size) const
    {
        return menuJoinPath(folder_, list_.name(listCursor_), "", out, size);
    }

    FolderList& list() { return list_; }
    int listCursor() const { return listCursor_; }
    // Of the last ListDisks, Mount, Eject or NewBlank: 0-1 a floppy, kMenuHardDisk0 + n hard disk n.
    int actDrive() const { return drive_; }
    const MenuSettings& settings() const { return settings_; }
    // The keyboard language the input task has, and how many keys the Key Mapper has bound.
    void setLanguage(uint8_t lang)
    {
        settings_.lang = lang < uint8_t(emu::KbdLang::Count) ? lang : 0;
        markRow(MenuScreen::Keyboard, int(KeyboardRow::Language));
        markRow(MenuScreen::Setup, int(SetupRow::Keyboard));
    }
    // The keyboard stick the input task has (Off, Right, Left).
    void setKeyJoy(uint8_t mode)
    {
        settings_.keyJoy = mode < emu::kKeyJoyCount ? mode : emu::kKeyJoyOff;
        markRow(MenuScreen::Setup, int(SetupRow::KeyJoystick));
    }
    void setMappedCount(int n)
    {
        mapped_ = n < 0 ? 0 : n;
        markRow(MenuScreen::Keyboard, int(KeyboardRow::KeyMapper));
    }
    // The bindings the Key Mapper shows and changes (inputRemap() on the board), and the
    // name of a virtual key for the info lines (FabGL's, so the platform gives it).
    void setRemap(emu::KeyRemap* remap) { remap_ = remap; }
    void setKeyNamer(const char* (*namer)(uint16_t vk)) { namer_ = namer; }

    // Capture and Test take every key but Esc, Delete and F3 as it is, whatever the menu
    // would make of it: the platform gives those through key() (MenuKey::Esc, ::Del, ::F3)
    // and the rest here, once per press (not for a repeat). id is keyIdentity's, vk the
    // platform's number, bindable what inputBindable says, name the key's short name and
    // describe what it types on the CoCo (describeKey), both copied.
    bool wantsRawKey() const { return screen_ == MenuScreen::KeyMapper && kmState_ != KmState::List; }
    MenuAct rawKey(uint16_t id, uint16_t vk, bool bindable, const char* name, const char* describe)
    {
        if (!wantsRawKey()) return MenuAct::None;
        if (kmState_ == KmState::Capture) {
            // SHIFT and the host's own keys can't be bound: ignored.
            if (!bindable || !remap_) return MenuAct::None;
            kmPendingId_ = id;
            kmPendingVk_ = vk;
            snprintf(kmMsg_, sizeof kmMsg_, "Map  %s  to key  %s ?", emu::remapLabel(kmCapture_), name ? name : "");
            kmState_ = KmState::List;
            openKmPopup(KmPopup::ConfirmMap, 0);
            return MenuAct::None;
        }
        char desc[24];
        const int slot = remap_ ? remap_->find(id) : -1;
        if (slot >= 0) snprintf(desc, sizeof desc, "%s (custom)", emu::remapLabel(slot));
        else snprintf(desc, sizeof desc, "%s", describe ? describe : "");
        memcpy(kmTest_[0], kmTest_[1], sizeof kmTest_[0]);
        snprintf(kmTest_[1], sizeof kmTest_[1], "%s -> %s", name ? name : "", desc);
        kmTestDirty_ = true;
        return MenuAct::None;
    }
    // Where the user is in the Key Mapper, for the tests.
    KmState kmState() const { return kmState_; }
    KmPopup kmPopup() const { return kmPop_; }
    int kmPopupCursor() const { return kmPopSel_; }
    const menudraw::KbKey& kmKey() const { return menudraw::kKb.keys[kmSel_]; }
    int kmSelected() const { return kmSel_; }
    int kmCapturing() const { return kmCapture_; }
    // The two lines of the Test screen, the newest second.
    const char* kmTestLine(int i) const { return kmTest_[i]; }

    // The Network setting: saved, what the card has for the next boot (the row's value), and
    // running, the memory layout this boot has. The row marks a saved value that differs.
    void setNetwork(bool saved, bool running)
    {
        settings_.network = saved;
        netRunning_ = running;
        markNetworkRows();
    }
    // After MenuAct::Network or NetworkRestart: whether the caller saved the new value. If not, the row goes
    // back to the value still on the card (the one before the toggle) and the status says so.
    void networkSaveResult(bool ok)
    {
        if (ok) return;
        settings_.network = !settings_.network;
        markNetworkRows();
        setStatus("Cannot save network setting");
    }

    // The WiFi row's value, WifiLink::text's (Off, Connecting, the IP...), and the station's
    // state (wifiState()), which the header's glyph and the Network tile's badge go by. They
    // change on their own while the menu is open: the caller passes them now and then, and
    // only a change marks the row, so the next render repaints it alone. True if either changed.
    bool setWifi(const char* text, WifiState state)
    {
        if (strncmp(wifi_, text, sizeof wifi_ - 1) == 0 && state == wifiState_) return false;
        const bool wasOn = wifiConnected();
        strncpy(wifi_, text, sizeof wifi_ - 1);
        wifi_[sizeof wifi_ - 1] = 0;
        wifiState_ = state;
        if (wasOn != wifiConnected()) markMain(kMainWifi);
        markRow(MenuScreen::Network, int(NetworkRow::Wifi));
        return true;
    }

    // The Debug Server row's value (debugStatusText: Off, On (...), http://ip). Like setWifi:
    // only a new text marks the row. True if it changed.
    bool setDebugText(const char* text)
    {
        if (strncmp(debugText_, text, sizeof debugText_ - 1) == 0) return false;
        strncpy(debugText_, text, sizeof debugText_ - 1);
        debugText_[sizeof debugText_ - 1] = 0;
        markRow(MenuScreen::Network, int(NetworkRow::Debug));
        return true;
    }

    // --- the WiFi screen (sv_wifi.cpp) ---------------------------------------------
    // Name and password entry: every key but F3 comes through textKey, repeats too (first
    // false), so a held character types again. Enter and Esc act on a first press only.
    bool wantsText() const
    {
        if (screen_ == MenuScreen::DriveWire) return dwEdit_ != DwEdit::None;
        return screen_ == MenuScreen::Wifi && netRunning_ && (wfView_ == WifiView::Ssid || wfView_ == WifiView::Password);
    }
    MenuAct textKey(TextKey k, uint8_t ascii, bool first)
    {
        if (!wantsText()) return MenuAct::None;
        if (screen_ == MenuScreen::DriveWire) return dwTextKey(k, ascii, first);
        const bool pass = wfView_ == WifiView::Password;
        const size_t len = strlen(wfText_);
        switch (k) {
        case TextKey::Esc:
            // Back one step: the password to the typed name, otherwise the list.
            if (!first) return MenuAct::None;
            wipeText();
            if (pass && wfTyped_) {
                memcpy(wfText_, wfSsid_, sizeof wfSsid_);
                wfMsg_ = 0;
                wifiSetView(WifiView::Ssid);
            } else {
                wifiSetView(WifiView::Nets);
            }
            return MenuAct::None;
        case TextKey::Enter:
            if (!first) return MenuAct::None;
            if (!pass) {
                if (len == 0) return MenuAct::None;
                if (!netCfgValueKeeps(wfText_)) return textMsg(kMsgSpaces);
                memcpy(wfSsid_, wfText_, sizeof wfSsid_);
                beginText(WifiView::Password);
                return MenuAct::None;
            }
            // A typed-in network may be open (empty password); a secured one needs 8 or more.
            if ((len == 0 && !wfTyped_) || (len > 0 && len < kWifiPassMin)) return textMsg(kMsgShort);
            if (!netCfgValueKeeps(wfText_)) return textMsg(kMsgSpaces);
            wifiSetView(WifiView::Main);
            return MenuAct::WifiConnectNew;     // the text stays until takePick
        case TextKey::Backspace:
            if (len > 0) wfText_[len - 1] = 0;
            wfFieldDirty_ = true;
            return MenuAct::None;
        default:
            if (ascii >= 0x20 && ascii < 0x7F && len < (pass ? kWifiPassMax : kWifiSsidMax)) {
                wfText_[len] = char(ascii);
                wfText_[len + 1] = 0;
                wfFieldDirty_ = true;
            }
            return MenuAct::None;
        }
    }
    // After WifiConnectNew: the network picked and its password ("" for an open one), into
    // *out; the screen's copy of the password is wiped.
    void takePick(NetWifi* out)
    {
        memset(out, 0, sizeof *out);
        memcpy(out->ssid, wfSsid_, sizeof out->ssid);
        memcpy(out->password, wfText_, sizeof out->password);
        out->ssid[kWifiSsidMax] = out->password[kWifiPassMax] = 0;
        wipeText();
    }
    // The scan asked for by WifiScan is running: the caller polls it.
    bool wifiScanning() const { return screen_ == MenuScreen::Wifi && wfView_ == WifiView::Scanning; }
    // Its end: nets (count of them, strongest first, kWifiNetsMax at most) is shown until
    // the caller takes it back with takeNets. False, and nothing kept, if the screen is no
    // longer waiting for it.
    bool wifiScanResult(WifiNet* nets, int count)
    {
        if (!wifiScanning()) return false;
        nets_ = nets;
        netCount_ = nets ? count : 0;
        netSel_ = netTop_ = 0;
        wifiSetView(WifiView::Nets);
        return true;
    }
    // The scan could not start or end: back on the actions, why on the status line.
    void wifiScanFailed(const char* why)
    {
        if (screen_ == MenuScreen::Wifi) wifiSetView(WifiView::Main);
        setStatus(why);
    }
    // The list's block for the caller to free (null if none); the screen forgets it.
    void* takeNets()
    {
        void* p = nets_;
        nets_ = nullptr;
        netCount_ = netSel_ = netTop_ = 0;
        return p;
    }
    // The status panel's lines. True if they changed (the panel repaints at the next render).
    bool setWifiPanel(const WifiPanel& p)
    {
        if (panel_ == p) return false;
        panel_ = p;
        wfPanelDirty_ = true;
        return true;
    }
    // The SSID network.cfg has (networkSavedSsid), for the Connect row's value.
    void setWifiSaved(const char* ssid)
    {
        if (strncmp(wfSaved_, ssid, kWifiSsidMax) == 0) return;
        snprintf(wfSaved_, sizeof wfSaved_, "%s", ssid);
        wfRowsDirty_ = true;
    }
    // The panel's fourth line ("Not saved: <reason>"), "" for none.
    void setWifiNote(const char* note)
    {
        if (strncmp(wfNote_, note, sizeof wfNote_ - 1) == 0) return;
        snprintf(wfNote_, sizeof wfNote_, "%s", note);
        wfPanelDirty_ = true;
    }
    // Where the user is, for the tests.
    WifiView wifiView() const { return wfView_; }
    int wifiRow() const { return wfRow_; }
    bool wifiForgetAsked() const { return wfForget_; }
    int wifiPopupCursor() const { return wfPopSel_; }
    int netCursor() const { return netSel_; }
    int netTop() const { return netTop_; }
    int netCount() const { return netCount_; }
    const char* wifiText() const { return wfText_; }
    const char* wifiPickSsid() const { return wfSsid_; }

    // --- the DriveWire screen (Task 46) -----------------------------------------------
    // What network.cfg holds now (networkDwSaved: drivewire=, a good host or "", the port, the
    // ROM variant, and a bad host or port as the file has it): the Network screen's DriveWire
    // row and this screen's rows show it, and the saves start from it.
    void setDwSaved(const NetDwFile& f)
    {
        dwSaved_ = f;
        dwSaved_.dw.host[kDwHostMax] = 0;
        dwSaved_.badHost[kDwBadShown] = dwSaved_.badPort[kDwBadShown] = 0;
        markRow(MenuScreen::Network, int(NetworkRow::DriveWire));
        dwRowsDirty_ = dwPanelDirty_ = true;
    }
    // The same with good values only (for the tests).
    void setDwSaved(bool on, const NetDw& dw) { setDwSaved(dwFile(on, dw)); }
    // What this boot runs (networkDwBoot: the boot's text, read as the saved one is): the
    // panel says "Restart to apply" while the saved file would run otherwise.
    void setDwRunning(const NetDwFile& f)
    {
        dwRun_ = f;
        dwPanelDirty_ = true;
    }
    void setDwRunning(bool on, const NetDw& dw) { setDwRunning(dwFile(on, dw)); }
    // The panel's link line (dwStatusText) and the bytes to and from the server (dwStats).
    // True if the text changed (the panel repaints at the next render), as setWifiPanel.
    bool setDwPanel(const char* link, uint32_t toServer, uint32_t fromServer)
    {
        if (strncmp(dwLink_, link, sizeof dwLink_ - 1) == 0 && dwTo_ == toServer && dwFrom_ == fromServer) return false;
        snprintf(dwLink_, sizeof dwLink_, "%s", link);
        dwTo_ = toServer;
        dwFrom_ = fromServer;
        dwPanelDirty_ = true;
        return true;
    }
    // Both sides through the same check (netCfgDwSameRun): a file bad at boot and still bad
    // the same way runs the same, so no mark.
    bool dwNeedsRestart() const { return !netCfgDwSameRun(dwSaved_, dwRun_); }
    // After DwToggle or DwSave: what to write (networkConfigSaveDw), and which key: the one
    // the user changed (dwPendingFields), the other lines of the file stay as they are.
    void dwPending(bool* on, NetDw* dw) const
    {
        *on = dwPendOn_;
        *dw = dwPend_;
    }
    uint8_t dwPendingFields() const { return dwPendFields_; }
    // The save's end. Saved: the screen shows the new value, the others as the file has them.
    // Not: the old ones stay, and the status line says so.
    void dwSaveResult(bool ok)
    {
        if (!ok) {
            setStatus("cannot write the card");
            return;
        }
        NetDwFile f = dwSaved_;
        if (dwPendFields_ & kDwFieldOn) f.on = dwPendOn_;
        if (dwPendFields_ & kDwFieldHost) {
            memcpy(f.dw.host, dwPend_.host, sizeof f.dw.host);
            f.badHost[0] = 0;
        }
        if (dwPendFields_ & kDwFieldPort) {
            f.dw.port = dwPend_.port;
            f.badPort[0] = 0;
        }
        if (dwPendFields_ & kDwFieldRom) f.dw.romTimeout = dwPend_.romTimeout;
        setDwSaved(f);
    }
    // Where the user is, for the tests.
    int dwRow() const { return dwRow_; }
    DwEdit dwEditing() const { return dwEdit_; }
    bool dwConfirming() const { return dwConfirm_; }
    int dwPopupCursor() const { return dwPopSel_; }
    bool dwSavedOn() const { return dwSaved_.on; }

    void setPerfOn(bool on)
    {
        settings_.perfOn = on;
        markRow(MenuScreen::Setup, int(SetupRow::Perf));
    }
    // The RAM size the machine has, or will have from the reset already asked for: the
    // Memory picker marks it "(current)", and picking it changes nothing.
    void setRam2M(bool on)
    {
        settings_.ram2M = ram2MApplied_ = on;
        markMain(kMainHeader);
        markMachineRows();
    }
    // The same for the CPU picker: the model the machine has, or will have.
    void setCpu6309(bool on)
    {
        settings_.cpu6309 = cpu6309Applied_ = on;
        markMain(kMainHeader);
        markMachineRows();
    }
    // The bitbanger port's settings now (serial.cfg's, then the last change's): a baud not in
    // kSerialBauds shows as the default.
    void setSerial(bool on, bool terminal, uint32_t baud, SerialDest dest = SerialDest::Console)
    {
        const int b = serialBaudIndex(baud);
        settings_.serialOn = on;
        settings_.serialTerminal = terminal;
        settings_.serialDest = uint8_t(dest);
        settings_.serialBaud = uint8_t(b >= 0 ? b : kSerialBaudDefault);
        markRow(MenuScreen::Setup, int(SetupRow::Serial));
        for (int r = 0; r < int(SerialRow::Count); r++) markRow(MenuScreen::Serial, r);
    }
    // The print folder is full (999 files, print_logic.h): Setup's Serial row says so while
    // the output takes a file.
    void setSerialFileFull(bool full)
    {
        if (serialFileFull_ == full) return;
        serialFileFull_ = full;
        markRow(MenuScreen::Setup, int(SetupRow::Serial));
    }
    // The settings as serial.cfg has them.
    SerialCfg serialCfg() const
    {
        SerialCfg c;
        c.on = settings_.serialOn;
        c.terminal = settings_.serialTerminal;
        c.dest = SerialDest(settings_.serialDest % 3);
        c.baud = kSerialBauds[settings_.serialBaud % kSerialBaudCount];
        return c;
    }
    // The SD card is mounted: the main menu's header shows its glyph.
    void setSd(bool mounted)
    {
        if (sd_ == mounted) return;
        sd_ = mounted;
        markMain(kMainHeader);
    }
    // For About, in bytes: internal heap free and PSRAM free.
    void setAboutStats(size_t heap, size_t psram)
    {
        heapK_ = unsigned(heap / 1024);
        psramK_ = unsigned(psram / 1024);
    }
    // For About: the firmware's build date in __DATE__'s form (firmwareBuildDateRaw() on
    // the board). Kept as a pointer, so a string that lasts. Null: "??.??.????".
    void setBuildDate(const char* date) { buildDate_ = date; }

    // name null or empty: nothing in the drive. d as actDrive().
    void setDrive(int d, const char* name)
    {
        markFileRows(driveName_[d]);        // the Browser's rows with its badge, before and after
        if (name) menuDisplayName(name, driveName_[d]);
        else driveName_[d][0] = 0;
        markFileRows(driveName_[d]);
        markRow(MenuScreen::Disks, d);
        markMain(uint16_t(kMainDisksBadge | (kMainStrip0 << d)));
    }
    bool driveEmpty(int d) const { return driveName_[d][0] == 0; }

    void setStatus(const char* text)
    {
        strncpy(status_, text, kMenuCols);
        status_[kMenuCols] = 0;
    }

    // The Debug screen, for menu.cpp's reads and the dump (MenuAct::DebugRead and the rest).
    DebugScreen& debug() { return debug_; }
    const DebugScreen& debug() const { return debug_; }

    // The footprint of the last dialog painted (box and shadow), for the tests.
    menudraw::UiRect lastDialog() const { return dlgDrawn_; }

    // Where the user is, for the tests and the log.
    MenuScreen screen() const { return screen_; }
    MenuPopup popup() const { return popup_; }
    int tile() const { return tile_; }
    int row() const { return row_; }                 // on the list screens (Disks, Machine, Setup...)
    int popupCursor() const { return popSel_; }
    bool confirming() const { return confirming_; }  // a picker's No / Yes step
    // Top of row i of the list screen on show (STYLE_GUIDE 5.3: from y 30 at pitch 17); on
    // Disks the drives' cards (7.2), then its two rows under them.
    int rowY(int i) const
    {
        if (screen_ != MenuScreen::Disks) return menudraw::ui_row_y(i);
        return i < kMenuDrives ? menudraw::ui_drive_card_y(i) : menudraw::ui_row_y(i - kMenuDrives, menudraw::UI_DISKS_ROW_Y0);
    }
    // What row i may paint (its ring included): a card on Disks, else the row's footprint.
    menudraw::UiRect rowRect(int i) const
    {
        if (screen_ == MenuScreen::Disks && i < kMenuDrives) return menudraw::ui_drive_card_rect(i);
        return menudraw::ui_row_rect(rowY(i));
    }
    // What the status line shows: the last message, or on the file list its note.
    const char* statusText() const
    {
        if (status_[0]) return status_;
        // A pak in the slot has no FDC: the floppies mount but the CoCo cannot see them.
        if (screen_ == MenuScreen::Disks && cartBootOk_) return "Pak in slot: no FDC";
        if (screen_ != MenuScreen::Browser) return status_;
        const int n = list_.size();
        const bool empty = n == 0 || (n == 1 && list_.kind(0) == FolderList::Kind::Up);
        return list_.full() ? "List full: not every disk is shown"
               : empty ? (drive_ == kMenuCartSlot    ? "No .ccc or .rom files or folders here"
                          : drive_ >= kMenuHardDisk0 ? "No .vhd files or folders here"
                                                     : "No .dsk files or folders here")
                       : "";
    }

    // Paints what changed since the last call into c (MenuCanvas, or anything with its
    // methods): the whole screen after a change of screen, a popup closing or
    // invalidate(); otherwise only the tiles or rows a key changed and the status line.
    template<class C>
    void render(C& c)
    {
        if (screen_ == MenuScreen::KeyMapper) {
            renderKeymap(c);
            return;
        }
        if (screen_ == MenuScreen::Wifi) {
            renderWifi(c);
            return;
        }
        if (screen_ == MenuScreen::DriveWire) {
            renderDw(c);
            return;
        }
        if (screen_ == MenuScreen::Debug) {
            if (full_) {
                full_ = false;
                debug_.invalidate();
            }
            // A new page (or a dump's new phase): the window, the header with the page's name and
            // its keys, around the page that render() paints whole next.
            if (debug_.frameStale()) {
                menudraw::UiKey keys[DebugScreen::kKeysMax];
                const int n = debug_.keys(keys);
                const menudraw::UiRect holes[2] = {menudraw::ui_body_rect(), menudraw::ui_status_line_rect()};
                paintFrame(c, keys, n, holes, 2);
            }
            paintHeaderChanges(c);
            debug_.render(c);
            return;
        }
        if (full_) {
            paintScreen(c);
            full_ = false;
            dirtyRows_ = 0;
            mainDirty_ = 0;
            listDirty_ = false;
            fileDirty_ = 0;
            popFull_ = popup_ != MenuPopup::None;
            popDrawnH_ = 0;
            drawnCursor_ = cursorNow();
            drawnTop_ = listTop_;
            strcpy(drawnStatus_, statusText());
        } else if (popup_ == MenuPopup::None) {
            paintChanges(c);
        }
        if (popup_ != MenuPopup::None) paintPopup(c);
    }

private:
    static constexpr int kTiles = int(MenuTile::Count);

    // --- keys ---------------------------------------------------------------------

    void goScreen(MenuScreen s)
    {
        screen_ = s;
        if (s != MenuScreen::Main) row_ = 0;
        full_ = true;
    }
    // Back from a screen to the list row that opened it.
    void backTo(MenuScreen s, int row)
    {
        goScreen(s);
        row_ = row;
    }

    // sv_menu_on_key: the arrows don't wrap; Esc closes.
    MenuAct mainKey(MenuKey k)
    {
        constexpr int cols = menudraw::TILE_COLS;
        int sel = tile_;
        switch (k) {
        case MenuKey::Left:  if (sel % cols > 0) sel--; break;
        case MenuKey::Right: if (sel % cols < cols - 1 && sel < kTiles - 1) sel++; break;
        case MenuKey::Up:    if (sel >= cols) sel -= cols; break;
        case MenuKey::Down:  if (sel + cols < kTiles) sel += cols; break;
        case MenuKey::Esc:   return MenuAct::Close;
        case MenuKey::Enter:
            switch (MenuTile(sel)) {
            case MenuTile::Disks:     goScreen(MenuScreen::Disks); break;
            case MenuTile::Cartridge: goScreen(MenuScreen::Cartridge); break;
            case MenuTile::Setup:     goScreen(MenuScreen::Setup); break;
            case MenuTile::Network:   goScreen(MenuScreen::Network); break;
            case MenuTile::Reset:     openPopup(MenuPopup::Reset); break;
            case MenuTile::Debug:
                goScreen(MenuScreen::Debug);
                debug_.open();
                return MenuAct::DebugRead;
            case MenuTile::About:     goScreen(MenuScreen::About); break;
            default:                  return MenuAct::Close;   // Resume
            }
            return MenuAct::None;
        default: break;
        }
        tile_ = sel;
        return MenuAct::None;
    }

    MenuAct debugKey(MenuKey k)
    {
        switch (debug_.key(k)) {
        case DebugScreen::Act::Back:
            goScreen(MenuScreen::Main);     // on the Debug tile, which opened it
            return MenuAct::None;
        case DebugScreen::Act::Read:       return MenuAct::DebugRead;
        case DebugScreen::Act::Print:      return MenuAct::DebugPrint;
        case DebugScreen::Act::DumpStart:  return MenuAct::DumpStart;
        case DebugScreen::Act::DumpCancel: return MenuAct::DumpCancel;
        default:                           return MenuAct::None;
        }
    }

    int rowCount() const
    {
        switch (screen_) {
        case MenuScreen::Disks:   return int(DisksRow::Count);
        case MenuScreen::Machine: return int(MachineRow::Count);
        case MenuScreen::Cartridge: return int(CartRow::Count);
        case MenuScreen::Setup:   return int(SetupRow::Count);
        case MenuScreen::Keyboard: return int(KeyboardRow::Count);
        case MenuScreen::Serial:  return int(SerialRow::Count);
        case MenuScreen::Network: return int(NetworkRow::Count);
        default:                  return 0;
        }
    }

    // The list screens: Up/Down within the list (list_move_cursor), Esc back to the tile
    // or the Setup row that opened it, Enter and Left/Right by row.
    MenuAct rowsKey(MenuKey k)
    {
        switch (k) {
        case MenuKey::Up:
            if (row_ > 0) row_--;
            return MenuAct::None;
        case MenuKey::Down:
            if (row_ < rowCount() - 1) row_++;
            return MenuAct::None;
        case MenuKey::Esc:
            if (screen_ == MenuScreen::Keyboard) backTo(MenuScreen::Setup, int(SetupRow::Keyboard));
            else if (screen_ == MenuScreen::Machine) backTo(MenuScreen::Setup, int(SetupRow::Machine));
            else if (screen_ == MenuScreen::Serial) backTo(MenuScreen::Setup, int(SetupRow::Serial));
            else goScreen(MenuScreen::Main);
            return MenuAct::None;
        case MenuKey::Enter:
        case MenuKey::Left:
        case MenuKey::Right:
            break;
        default:
            return MenuAct::None;
        }
        const bool enter = k == MenuKey::Enter, forward = k != MenuKey::Left;
        if (screen_ == MenuScreen::Disks) return disksRow(DisksRow(row_), enter, forward);
        if (screen_ == MenuScreen::Machine) return machineRow(MachineRow(row_), enter, forward);
        if (screen_ == MenuScreen::Cartridge) return cartRow(CartRow(row_), enter);
        if (screen_ == MenuScreen::Keyboard) return keyboardRow(KeyboardRow(row_), enter, forward);
        if (screen_ == MenuScreen::Network) return networkRow(NetworkRow(row_), enter);
        if (screen_ == MenuScreen::Serial) return serialRow(SerialRow(row_), forward);
        return setupRow(SetupRow(row_), enter, forward);
    }

    MenuAct disksRow(DisksRow r, bool enter, bool forward)
    {
        switch (r) {
        case DisksRow::Eject:
            if (!enter) {
                ejectDrive_ = (ejectDrive_ + (forward ? 1 : kMenuDrives - 1)) % kMenuDrives;
                markRow(MenuScreen::Disks, row_);
                return MenuAct::None;
            }
            drive_ = ejectDrive_;
            if (driveEmpty(drive_)) {
                char t[kMenuCols + 1];
                driveLabel(drive_, t, sizeof t);
                strcat(t, " is empty");
                setStatus(t);
                return MenuAct::None;
            }
            return MenuAct::Eject;
        case DisksRow::NewBlank:
            if (!enter) {
                blankDrive_ ^= 1;
                markRow(MenuScreen::Disks, row_);
                return MenuAct::None;
            }
            drive_ = blankDrive_;
            return MenuAct::NewBlank;
        default:    // a drive
            if (!enter) return MenuAct::None;
            drive_ = int(r);
            return MenuAct::ListDisks;
        }
    }

    MenuAct machineRow(MachineRow r, bool enter, bool forward)
    {
        switch (r) {
        case MachineRow::Memory:
            if (enter) openPopup(MenuPopup::Memory);
            return MenuAct::None;
        case MachineRow::Cpu:
            if (enter) openPopup(MenuPopup::Cpu);
            return MenuAct::None;
        case MachineRow::Monitor:
            // The artifact mode each monitor would show. Still a free choice afterwards.
            settings_.composite = !settings_.composite;
            settings_.artifact = settings_.composite ? 1 : 0;
            markRow(MenuScreen::Machine, int(MachineRow::Monitor));
            markRow(MenuScreen::Machine, int(MachineRow::Artifact));
            markMachineRows();
            return MenuAct::Monitor;
        default:
            settings_.artifact = uint8_t((settings_.artifact + (forward ? 1 : 2)) % 3);
            markRow(MenuScreen::Machine, int(MachineRow::Artifact));
            markMachineRows();
            return MenuAct::Artifact;
        }
    }

    // The pak this boot runs: the one it tried, if that loaded.
    const char* cartRunning() const { return cartBootOk_ ? cartBoot_ : ""; }

    MenuAct cartRow(CartRow r, bool enter)
    {
        if (!enter) return MenuAct::None;
        switch (r) {
        case CartRow::Load:
            enterCartFolder();
            drive_ = kMenuCartSlot;
            return MenuAct::ListCarts;
        case CartRow::Unload:
            if (!cartSaved_[0] && !cartRunning()[0]) {
                setStatus("No cartridge loaded");
                return MenuAct::None;
            }
            cartTarget_[0] = 0;
            cartTargetSize_ = 0;
            return chooseCart();
        default:
            return MenuAct::None;
        }
    }
    // sv_cart.cpp choose_target: no question when the change is back to what runs.
    MenuAct chooseCart()
    {
        if (strcmp(cartTarget_, cartRunning()) == 0) return MenuAct::CartSave;
        openPopup(MenuPopup::Cart);
        return MenuAct::None;
    }
    // The browser keeps a folder of its own for each use: the cartridge one swaps in here
    // and out in leaveCartFolder (hideList).
    void enterCartFolder()
    {
        char t[kMenuPathSize];
        memcpy(t, folder_, sizeof t);
        memcpy(folder_, altFolder_, sizeof folder_);
        memcpy(altFolder_, t, sizeof altFolder_);
        if (!folder_[0]) setFolder("/coco/carts/");
    }
    void leaveCartFolder()
    {
        char t[kMenuPathSize];
        memcpy(t, folder_, sizeof t);
        memcpy(folder_, altFolder_, sizeof folder_);
        memcpy(altFolder_, t, sizeof altFolder_);
    }

    MenuAct setupRow(SetupRow r, bool enter, bool forward)
    {
        markRow(MenuScreen::Setup, int(r));
        switch (r) {
        case SetupRow::Joystick:
            settings_.joyLeft = !settings_.joyLeft;
            return MenuAct::Joystick;
        case SetupRow::KeyJoystick: {
            const unsigned n = emu::kKeyJoyCount;
            settings_.keyJoy = uint8_t((settings_.keyJoy + (forward ? 1 : n - 1)) % n);
            return MenuAct::KeyJoystick;
        }
        case SetupRow::Keyboard:
            if (enter) goScreen(MenuScreen::Keyboard);
            return MenuAct::None;
        case SetupRow::Machine:
            if (enter) goScreen(MenuScreen::Machine);
            return MenuAct::None;
        case SetupRow::Serial:
            if (enter) goScreen(MenuScreen::Serial);
            return MenuAct::None;
        default:
            settings_.perfOn = !settings_.perfOn;
            return MenuAct::Perf;
        }
    }

    // The Serial screen: Enter, Left or Right change the row's value; Port and Mode switch,
    // Output steps through Console, File and Both and Baud through kSerialBauds, both ways,
    // wrapping (Enter forward). Each change applies at once and is
    // saved (MenuAct::Serial; the platform calls setSerial back with what took).
    MenuAct serialRow(SerialRow r, bool forward)
    {
        markRow(MenuScreen::Serial, int(r));
        markRow(MenuScreen::Setup, int(SetupRow::Serial));
        switch (r) {
        case SerialRow::Port:
            settings_.serialOn = !settings_.serialOn;
            break;
        case SerialRow::Output:
            settings_.serialDest = uint8_t((settings_.serialDest % 3 + (forward ? 1 : 2)) % 3);
            break;
        case SerialRow::Mode:
            settings_.serialTerminal = !settings_.serialTerminal;
            break;
        default: {
            const unsigned n = kSerialBaudCount;
            settings_.serialBaud = uint8_t((settings_.serialBaud % n + (forward ? 1 : n - 1)) % n);
            break;
        }
        }
        return MenuAct::Serial;
    }

    MenuAct keyboardRow(KeyboardRow r, bool enter, bool forward)
    {
        markRow(MenuScreen::Keyboard, int(r));
        switch (r) {
        case KeyboardRow::Mode:
            settings_.positional = !settings_.positional;
            return MenuAct::Keyboard;
        case KeyboardRow::Language: {
            const unsigned n = unsigned(emu::KbdLang::Count);
            settings_.lang = uint8_t((settings_.lang + (forward ? 1 : n - 1)) % n);
            if (settings_.positional) setStatus("Language applies to Symbol mode");
            return MenuAct::Language;
        }
        default:
            if (enter) openKeymap();
            return MenuAct::None;
        }
    }

    MenuAct networkRow(NetworkRow r, bool enter)
    {
        markRow(MenuScreen::Network, int(r));
        switch (r) {
        case NetworkRow::Network:
            // The memory layout is fixed at boot and WiFi can't be stopped live, so a value
            // this boot does not run needs a restart: asked first, nothing changed until Yes.
            // Back to what runs (the card had the other value): saved at once.
            if (settings_.network == netRunning_) {
                openPopup(MenuPopup::Network);
                return MenuAct::None;
            }
            settings_.network = netRunning_;
            markNetworkRows();
            return MenuAct::Network;
        case NetworkRow::Wifi:
            if (enter) openWifi();
            return MenuAct::None;
        case NetworkRow::DriveWire:
            if (enter) openDw();
            return MenuAct::None;
        default:
            return MenuAct::DebugToggle;
        }
    }

    // Popups: sv_cpu_popup and sv_ram_select. The current value is preselected and
    // marked; Enter on it closes, on the other asks No / Yes in the same window, No
    // first. Esc steps back one. The reset popup: Soft, Hard, Cancel.
    void openPopup(MenuPopup p)
    {
        popup_ = p;
        confirming_ = false;
        popSel_ = p == MenuPopup::Memory ? int(ram2MApplied_) : p == MenuPopup::Cpu ? int(cpu6309Applied_) : 0;
        popFull_ = true;
    }
    void closePopup()
    {
        popup_ = MenuPopup::None;
        full_ = true;       // the screen underneath, whole
    }
    int popupCount() const { return popup_ == MenuPopup::Reset ? 3 : 2; }

    MenuAct popupKey(MenuKey k)
    {
        switch (k) {
        case MenuKey::Up:
            if (popSel_ > 0) popSel_--;
            return MenuAct::None;
        case MenuKey::Down:
            if (popSel_ < popupCount() - 1) popSel_++;
            return MenuAct::None;
        case MenuKey::Esc:
            if (confirming_) {
                // Back to the list, on the value that was picked.
                confirming_ = false;
                popSel_ = int(pending_);
                popFull_ = true;
            } else {
                closePopup();
            }
            return MenuAct::None;
        case MenuKey::Enter:
            break;
        default:
            return MenuAct::None;
        }
        if (popup_ == MenuPopup::Reset) {
            const int sel = popSel_;
            closePopup();
            return sel == 0 ? MenuAct::SoftReset : sel == 1 ? MenuAct::HardReset : MenuAct::None;
        }
        if (popup_ == MenuPopup::Cart) {
            const bool restart = popSel_ == 1;
            closePopup();
            return restart ? MenuAct::CartRestart : MenuAct::CartSave;
        }
        if (popup_ == MenuPopup::Network) {
            const bool yes = popSel_ == 1;
            closePopup();
            if (!yes) return MenuAct::None;
            settings_.network = !netRunning_;
            return MenuAct::NetworkRestart;
        }
        const bool memory = popup_ == MenuPopup::Memory;
        if (confirming_) {
            const bool yes = popSel_ == 1;
            closePopup();
            if (!yes) return MenuAct::None;
            if (memory) settings_.ram2M = ram2MApplied_ = pending_;
            else settings_.cpu6309 = cpu6309Applied_ = pending_;
            markMachineRows();
            return memory ? MenuAct::Memory : MenuAct::Cpu;
        }
        const bool picked = popSel_ == 1;
        if (picked == (memory ? ram2MApplied_ : cpu6309Applied_)) {
            closePopup();       // already the machine's
            return MenuAct::None;
        }
        pending_ = picked;
        confirming_ = true;
        popSel_ = 0;            // No
        popFull_ = true;
        return MenuAct::None;
    }

    MenuAct listKey(MenuKey k)
    {
        const int last = list_.size() - 1;
        switch (k) {
        case MenuKey::Up:       moveCursor(listCursor_ - 1); break;
        case MenuKey::Down:     moveCursor(listCursor_ + 1); break;
        case MenuKey::PageUp:   moveCursor(listCursor_ - kMenuListRows); break;
        case MenuKey::PageDown: moveCursor(listCursor_ + kMenuListRows); break;
        case MenuKey::Home:     moveCursor(0); break;
        case MenuKey::End:      moveCursor(last); break;
        case MenuKey::Esc:      return MenuAct::CloseList;
        case MenuKey::Enter:    return last >= 0 ? enterRow() : MenuAct::None;
        default:                break;
        }
        return MenuAct::None;
    }

    void moveCursor(int c)
    {
        listCursor_ = std::max(0, std::min(c, list_.size() - 1));
        if (listCursor_ < listTop_) listTop_ = listCursor_;
        if (listCursor_ >= listTop_ + kMenuListRows) listTop_ = listCursor_ - kMenuListRows + 1;
    }

    MenuAct enterRow()
    {
        switch (list_.kind(listCursor_)) {
        case FolderList::Kind::Up:
            menuParentFolder(folder_, cameFrom_);
            return MenuAct::ReadFolder;
        case FolderList::Kind::Folder: {
            char next[kMenuPathSize];
            if (!menuJoinPath(folder_, list_.name(listCursor_), "/", next, sizeof next)) {
                setStatus("Folder path too long");
                return MenuAct::None;
            }
            strcpy(folder_, next);
            return MenuAct::ReadFolder;
        }
        default: {
            char path[kMenuPathSize];
            if (!diskPath(path, sizeof path)) {
                setStatus("Path too long");
                return MenuAct::None;
            }
            return drive_ == kMenuCartSlot ? MenuAct::CartPick : MenuAct::Mount;
        }
        }
    }

    void markRow(MenuScreen s, int r)
    {
        if (screen_ == s) dirtyRows_ |= uint16_t(1u << r);
    }
    // On the Browser of a drive: the rows on show with this name (as driveName_ has it), whose
    // mount badges a mount or an eject changes.
    void markFileRows(const char* name)
    {
        if (screen_ != MenuScreen::Browser || drive_ == kMenuCartSlot || !name[0]) return;
        char shown[kMenuNameCols + 1];
        for (int r = 0; r < kMenuListRows && listTop_ + r < list_.size(); r++) {
            if (list_.kind(listTop_ + r) != FolderList::Kind::Disk) continue;
            menuDisplayName(list_.name(listTop_ + r), shown);
            if (strcmp(shown, name) == 0) fileDirty_ |= uint16_t(1u << r);
        }
    }
    // The main menu's parts that a value changes on its own (menuPoll, a mount): each is
    // repainted alone. Elsewhere the main menu is painted whole on the way back.
    static constexpr uint16_t kMainHeader = 1, kMainWifi = 2, kMainDisksBadge = 4, kMainCartBadge = 8,
                              kMainStrip0 = 16;     // and the next three bits, a drive each
    // On the other Midnight screens the header shows the same chips and glyphs: those two
    // bits repaint it (or its WiFi glyph) alone there.
    void markMain(uint16_t bits)
    {
        if (screen_ == MenuScreen::Main) mainDirty_ |= bits;
        else hdrDirty_ |= bits & (kMainHeader | kMainWifi);
    }
    bool wifiConnected() const { return wifiState_ == WifiState::Connected; }
    // The rows that show the Network setting: its own and DriveWire's (On (Network Off)).
    void markNetworkRows()
    {
        markRow(MenuScreen::Network, int(NetworkRow::Network));
        markRow(MenuScreen::Network, int(NetworkRow::DriveWire));
    }
    // Setup's Machine row, whose summary shows the Machine screen's settings. A change made on
    // the Machine screen itself is painted whole on the way back (backTo); this one is for
    // setRam2M / setCpu6309 while Setup shows.
    void markMachineRows() { markRow(MenuScreen::Setup, int(SetupRow::Machine)); }

    // The two strings in one line of the status's width.
    static void join(char* out, const char* a, const char* b)
    {
        size_t n = strlen(a);
        if (n > size_t(kMenuCols)) n = kMenuCols;
        memcpy(out, a, n);
        size_t m = strlen(b);
        if (m > kMenuCols - n) m = kMenuCols - n;
        memcpy(out + n, b, m);
        out[n + m] = 0;
    }

    // "Drive 0" or "Hard disk 1".
    static void driveLabel(int d, char* out, size_t size)
    {
        if (d >= kMenuHardDisk0) snprintf(out, size, "Hard disk %d", d - kMenuHardDisk0);
        else snprintf(out, size, "Drive %d", d);
    }

    // --- the Key Mapper: sv_keymap.cpp -----------------------------------------------

    int mappedNow() const { return remap_ ? remap_->count() : mapped_; }

    // Everything on the Key Mapper screen is painted again.
    void kmInvalidate()
    {
        kmDrawn_ = -1;
        kmPopDrawn_ = -1;
        kmTestFrame_ = false;
        kmCapDrawn_ = false;
    }

    // sv_keymap_open: on the first remappable key. The Keyboard row stays where it was.
    void openKeymap()
    {
        kmSel_ = 0;
        for (int i = 0; i < menudraw::kKb.count; i++)
            if (menudraw::kKb.keys[i].km[0] >= 0) {
                kmSel_ = i;
                break;
            }
        kmState_ = KmState::List;
        kmPop_ = KmPopup::None;
        kmInvalidate();
        screen_ = MenuScreen::KeyMapper;
        full_ = true;
    }

    void keymapBack()
    {
        backTo(MenuScreen::Keyboard, int(KeyboardRow::KeyMapper));
    }

    void openKmPopup(KmPopup kind, int sel)
    {
        kmPop_ = kind;
        kmPopSel_ = sel;
        kmPopDrawn_ = -1;
    }
    // Closing a popup repaints the keyboard underneath.
    void closeKmPopup()
    {
        kmPop_ = KmPopup::None;
        kmInvalidate();
    }
    void startCapture(int idx)
    {
        kmCapture_ = idx;
        kmPop_ = KmPopup::None;
        kmState_ = KmState::Capture;
        kmInvalidate();
    }

    // kb_move: to the nearest key (by centre) in the row above or below, or the next one
    // along the row.
    void kmMove(int dx, int dy)
    {
        const menudraw::KbKey& cur = menudraw::kKb.keys[kmSel_];
        const int centre = cur.x + cur.w / 2;
        int best = -1, bestDist = 0;
        for (int i = 0; i < menudraw::kKb.count; i++) {
            const menudraw::KbKey& k = menudraw::kKb.keys[i];
            const int kc = k.x + k.w / 2;
            if (dy != 0) {
                if (int(k.row) != int(cur.row) + dy) continue;
            } else if (k.row != cur.row || (kc - centre) * dx <= 0) {
                continue;
            }
            const int dist = abs(kc - centre);
            if (best < 0 || dist < bestDist) {
                best = i;
                bestDist = dist;
            }
        }
        if (best >= 0) kmSel_ = best;
    }

    MenuAct keymapKey(MenuKey k)
    {
        if (kmState_ == KmState::Capture) {
            // The other keys come through rawKey.
            if (k == MenuKey::Esc) {
                kmState_ = KmState::List;
                kmInvalidate();
            } else if (k == MenuKey::Del) {
                if (remap_) remap_->clear(kmCapture_);
                kmState_ = KmState::List;
                kmInvalidate();
                return MenuAct::KeymapChanged;
            }
            return MenuAct::None;
        }
        if (kmState_ == KmState::Test) {
            if (k == MenuKey::Esc) {
                kmState_ = KmState::List;
                kmInvalidate();
            }
            return MenuAct::None;
        }
        if (kmPop_ != KmPopup::None) return kmPopupKey(k);
        switch (k) {
        case MenuKey::Up:    kmMove(0, -1); break;
        case MenuKey::Down:  kmMove(0, 1); break;
        case MenuKey::Left:  kmMove(-1, 0); break;
        case MenuKey::Right: kmMove(1, 0); break;
        case MenuKey::Enter: {
            const menudraw::KbKey& key = menudraw::kKb.keys[kmSel_];
            if (key.km[0] < 0) break;                   // not remappable
            if (key.km[1] < 0) startCapture(key.km[0]);
            else openKmPopup(KmPopup::Choose, 0);
            break;
        }
        case MenuKey::KeyT:
            kmTest_[0][0] = kmTest_[1][0] = 0;
            kmState_ = KmState::Test;
            kmInvalidate();
            break;
        case MenuKey::KeyC:
            snprintf(kmMsg_, sizeof kmMsg_, "Clear all custom key mappings?");
            openKmPopup(KmPopup::ConfirmClear, 0);
            break;
        case MenuKey::Esc:
            keymapBack();
            break;
        default:
            break;
        }
        return MenuAct::None;
    }

    // km_popup_on_key: Up/Down choose, Esc closes, Enter on Choose starts the capture and
    // on No / Yes does the thing (No first).
    MenuAct kmPopupKey(MenuKey k)
    {
        switch (k) {
        case MenuKey::Up:
            if (kmPopSel_ > 0) kmPopSel_--;
            return MenuAct::None;
        case MenuKey::Down:
            if (kmPopSel_ < 1) kmPopSel_++;
            return MenuAct::None;
        case MenuKey::Esc:
            closeKmPopup();
            return MenuAct::None;
        case MenuKey::Enter:
            break;
        default:
            return MenuAct::None;
        }
        if (kmPop_ == KmPopup::Choose) {
            startCapture(menudraw::kKb.keys[kmSel_].km[kmPopSel_]);
            return MenuAct::None;
        }
        const bool yes = kmPopSel_ == 1 && remap_;
        const bool map = kmPop_ == KmPopup::ConfirmMap;
        closeKmPopup();
        if (!yes) return MenuAct::None;
        // Applied live: no machine reset needed.
        if (map) remap_->set(kmCapture_, kmPendingId_, kmPendingVk_);
        else remap_->clearAll();
        return MenuAct::KeymapChanged;
    }

    // The name of the physical key bound to a remap-table entry, or "default".
    void bindingName(int idx, char* out, size_t n) const
    {
        const uint16_t vk = remap_ ? remap_->vk(idx) : 0;
        if (vk == 0 || remap_->id(idx) == 0) snprintf(out, n, "default");
        else if (namer_) snprintf(out, n, "%s", namer_(vk));
        else snprintf(out, n, "KEY %u", unsigned(vk));
    }

    // Has the key a binding on any of its characters (an orange cap).
    bool kmCustom(const menudraw::KbKey& k) const
    {
        for (int i = 0; i < 2; i++)
            if (k.km[i] >= 0 && remap_ && remap_->id(k.km[i]) != 0) return true;
        return false;
    }

    // kb_draw_info: what the selected key can be remapped to.
    template<class C>
    void paintKmInfo(C& c) const
    {
        const menudraw::KbKey& k = menudraw::kKb.keys[kmSel_];
        char line[2][52];
        line[1][0] = 0;
        if (k.km[0] < 0) {
            snprintf(line[0], sizeof line[0], "%s  cannot be remapped", k.label);
        } else {
            for (int i = 0; i < 2 && k.km[i] >= 0; i++) {
                char name[24];
                bindingName(k.km[i], name, sizeof name);
                snprintf(line[i], sizeof line[i], "%-11s -> %s", emu::remapLabel(k.km[i]), name);
            }
        }
        const char* const lines[2] = {line[0], line[1]};
        menudraw::kb_draw_info(c, lines, k.km[0] < 0);
    }

    template<class C>
    void paintKmKey(C& c, int i, bool selected) const
    {
        menudraw::kb_draw_key(c, i, selected, kmCustom(menudraw::kKb.keys[i]));
    }

    // The Key Mapper's keys (STYLE_GUIDE 5.5: today's hint keys as keycaps), and the test view's.
    static constexpr menudraw::UiKey kKmKeys[5] = {
        {"\x18\x19\x1b\x1a", "Select key"}, {"ENTER", "Remap"}, {"T", "Test"}, {"C", "Clear all"}, {"ESC", "Back"}};
    static constexpr menudraw::UiKey kKmTestKeys[1] = {{"ESC", "Back"}};

    // sv_keymap_render: the whole screen (the frame around the case, the info lines and the
    // status line, then those), or only the two keys that changed and the info.
    template<class C>
    void paintKmList(C& c)
    {
        using namespace menudraw;
        if (kmDrawn_ < 0) {
            const UiRect holes[4] = {kb_case_rect(), kb_info_rect(0), kb_info_rect(1), ui_status_line_rect()};
            paintFrame(c, kKmKeys, 5, holes, 4);
            kmHintDirty_ = true;
            kb_draw_case(c);
            for (int i = 0; i < kKb.count; i++) paintKmKey(c, i, i == kmSel_);
            paintKmInfo(c);
        } else if (kmPop_ == KmPopup::None && kmDrawn_ != kmSel_) {
            paintKmKey(c, kmDrawn_, false);
            paintKmKey(c, kmSel_, true);
            paintKmInfo(c);
        }
        kmDrawn_ = kmSel_;
    }

    // km_draw_popup: Choose (each entry's label and binding) or the No / Yes questions.
    template<class C>
    void paintKmPopup(C& c)
    {
        using namespace menudraw;
        const bool choose = kmPop_ == KmPopup::Choose;
        const char* title = choose ? "Remap which character?" : kmPop_ == KmPopup::ConfirmMap ? "Remap key?" : "Clear mappings?";
        const char* labels[2] = {"No", "Yes"};
        char values[2][24] = {{0}, {0}};
        if (choose) {
            const KbKey& k = kKb.keys[kmSel_];
            for (int i = 0; i < 2; i++) {
                labels[i] = emu::remapLabel(k.km[i]);
                bindingName(k.km[i], values[i], sizeof values[i]);
            }
        }
        const bool all = kmPopDrawn_ < 0;
        if (!all && kmPopDrawn_ == kmPopSel_) return;
        char lines[4][UI_DLG_MSG_COLS + 1];
        const UiDialog d = popupDialog(title, choose ? "" : kmMsg_, nullptr, !choose, 2, lines);
        if (all) showDialog(c, d);
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < 2; i++) {
                if ((i == kmPopSel_) != (pass == 1)) continue;
                if (!all && i != kmPopSel_ && i != kmPopDrawn_) continue;
                ui_dialog_option(c, d, i, labels[i], values[i], i == kmPopSel_);
            }
        kmPopDrawn_ = kmPopSel_;
    }

    template<class C>
    void renderKeymap(C& c)
    {
        using namespace menudraw;
        if (full_) {
            full_ = false;
            kmInvalidate();
        }
        if (kmState_ == KmState::Test) {
            // The frame and the title once, then the two lines when a key changed them.
            if (!kmTestFrame_) {
                const UiRect holes[4] = {km_test_title_rect(), km_test_line_rect(0), km_test_line_rect(1),
                                         ui_status_line_rect()};
                paintFrame(c, kKmTestKeys, 1, holes, 4);
                ui_text_band(c, 2, "Press any key to test", km_test_title_rect(), theme().faint, theme().win);
                kmHintDirty_ = true;
                kmTestDirty_ = true;
            }
            if (kmTestDirty_)
                for (int i = 0; i < 2; i++) km_draw_test_line(c, i, kmTest_[i]);
            kmTestFrame_ = true;
            kmTestDirty_ = false;
        } else if (kmState_ == KmState::Capture) {
            // The keyboard first: this window is smaller than the "which character" popup.
            if (!kmCapDrawn_) {
                kmDrawn_ = -1;
                paintKmList(c);
                char name[24], msg[SVP_MSG_COLS + 1];
                bindingName(kmCapture_, name, sizeof name);
                snprintf(msg, sizeof msg, "CoCo key  %s   (now: %s)", emu::remapLabel(kmCapture_), name);
                char lines[4][UI_DLG_MSG_COLS + 1];
                UiDialog d = popupDialog("Press the new key", msg, nullptr, false, 0, lines);
                d.hint = "DEL clears the mapping, ESC cancels.";
                showDialog(c, d);
                kmCapDrawn_ = true;
            }
        } else {
            paintKmList(c);
            if (kmPop_ != KmPopup::None) paintKmPopup(c);
        }
        paintKmStatus(c);
        paintHeaderChanges(c);
    }

    // The status (a failed save, say) shows on the status line until the next key, which clears
    // it. Painted with each frame, then only when it changes.
    template<class C>
    void paintKmStatus(C& c)
    {
        if (!kmHintDirty_ && strcmp(kmHint_, status_) == 0) return;
        kmHintDirty_ = false;
        strcpy(kmHint_, status_);
        menudraw::ui_status_line(c, kmHint_);
    }

    // --- the WiFi screen: sv_wifi.cpp -------------------------------------------------

    static constexpr uint8_t kMsgShort = 1, kMsgSpaces = 2;
    // The entry field's text, at most: the field less 6 px a side (40 glyphs of 8).
    static constexpr int kFieldMaxW = menudraw::UI_FIELD_TEXT_W;

    void wipeText()
    {
        for (volatile char* p = wfText_; p < wfText_ + sizeof wfText_; p++) *p = 0;
    }
    // Everything on the WiFi screen is painted again.
    void wfInvalidate()
    {
        wfDrawn_ = -1;
        wfPopDrawn_ = -1;
        netDrawn_ = -1;
        wfTextDrawn_ = false;
    }
    void wifiSetView(WifiView v)
    {
        wfView_ = v;
        wfInvalidate();
    }
    void openWifi()
    {
        screen_ = MenuScreen::Wifi;
        wfView_ = WifiView::Main;
        wfRow_ = 0;
        wfForget_ = false;
        wfInvalidate();
        full_ = true;
    }
    void wifiBack()
    {
        backTo(MenuScreen::Network, int(NetworkRow::Wifi));
    }
    void beginText(WifiView v)
    {
        wipeText();
        wfMsg_ = 0;
        wifiSetView(v);
    }
    // The entry's message line changes: the popup is painted again.
    MenuAct textMsg(uint8_t m)
    {
        if (wfMsg_ != m) {
            wfMsg_ = m;
            wfTextDrawn_ = false;
        }
        return MenuAct::None;
    }

    MenuAct wifiKey(MenuKey k)
    {
        if (!netRunning_) {             // no WiFi this boot: one line, and Esc
            if (k == MenuKey::Esc) wifiBack();
            return MenuAct::None;
        }
        switch (wfView_) {
        case WifiView::Main:
            return wifiMainKey(k);
        case WifiView::Scanning:
            if (k != MenuKey::Esc) return MenuAct::None;
            wifiSetView(WifiView::Main);
            return MenuAct::WifiScanCancel;
        case WifiView::Nets:
            return wifiNetsKey(k);
        default:
            return MenuAct::None;       // the entry takes its keys through textKey
        }
    }

    MenuAct wifiMainKey(MenuKey k)
    {
        if (wfForget_) {
            // Forget confirmation: No / Yes, No first.
            switch (k) {
            case MenuKey::Up:   wfPopSel_ = 0; return MenuAct::None;
            case MenuKey::Down: wfPopSel_ = 1; return MenuAct::None;
            case MenuKey::Esc:
            case MenuKey::Enter: {
                const bool yes = k == MenuKey::Enter && wfPopSel_ == 1;
                wfForget_ = false;
                wfInvalidate();         // the screen underneath, whole
                return yes ? MenuAct::WifiForget : MenuAct::None;
            }
            default: return MenuAct::None;
            }
        }
        switch (k) {
        case MenuKey::Up:
            if (wfRow_ > 0) wfRow_--;
            return MenuAct::None;
        case MenuKey::Down:
            if (wfRow_ < int(WifiRow::Count) - 1) wfRow_++;
            return MenuAct::None;
        case MenuKey::Esc:
            wifiBack();
            return MenuAct::None;
        case MenuKey::Enter:
            break;
        default:
            return MenuAct::None;
        }
        switch (WifiRow(wfRow_)) {
        case WifiRow::Config:
            wifiSetView(WifiView::Scanning);
            return MenuAct::WifiScan;
        case WifiRow::Connect:    return MenuAct::WifiConnectSaved;
        case WifiRow::Disconnect: return MenuAct::WifiDisconnect;
        default:
            // Can't be undone: asked first, No preselected.
            wfForget_ = true;
            wfPopSel_ = 0;
            wfPopDrawn_ = -1;
            return MenuAct::None;
        }
    }

    // nets_on_key: the networks, then "Other network...".
    MenuAct wifiNetsKey(MenuKey k)
    {
        const int rows = netCount_ + 1;
        switch (k) {
        case MenuKey::Up:
            if (netSel_ > 0) netSel_--;
            break;
        case MenuKey::Down:
            if (netSel_ < rows - 1) netSel_++;
            break;
        case MenuKey::Enter:
            return wifiPick();
        case MenuKey::KeyR:
            wifiSetView(WifiView::Scanning);
            return MenuAct::WifiScan;
        case MenuKey::Esc:
            wifiSetView(WifiView::Main);
            return MenuAct::WifiCloseNets;
        default:
            break;
        }
        if (netSel_ < netTop_) netTop_ = netSel_;
        if (netSel_ >= netTop_ + menudraw::UI_NET_ROWS) netTop_ = netSel_ - menudraw::UI_NET_ROWS + 1;
        return MenuAct::None;
    }

    // net_select: a secured network asks for its password, an open one connects, "Other
    // network..." asks for the name first.
    MenuAct wifiPick()
    {
        if (netSel_ >= netCount_) {
            wfTyped_ = true;
            wfSsid_[0] = 0;
            beginText(WifiView::Ssid);
            return MenuAct::None;
        }
        const WifiNet& n = nets_[netSel_];
        memcpy(wfSsid_, n.ssid, sizeof wfSsid_);
        wfTyped_ = false;
        if (n.secure) {
            beginText(WifiView::Password);
            return MenuAct::None;
        }
        wipeText();
        wifiSetView(WifiView::Main);
        return MenuAct::WifiConnectNew;
    }

    template<class C>
    void renderWifi(C& c)
    {
        using namespace menudraw;
        if (full_) {
            full_ = false;
            wfInvalidate();
        }
        if (!netRunning_) {
            if (wfDrawn_ < 0) {
                static const UiKey kKeys[2] = {{"ESC", "Back"}, {"F3", "Exit"}};
                static const char kMsg[] = "Set Network On and restart";
                const UiRect cell = messageRect(kMsg);
                paintFrame(c, kKeys, 2, &cell, 1);
                paintMessage(c, kMsg);
                wfDrawn_ = 0;
            }
            paintHeaderChanges(c);
            return;
        }
        switch (wfView_) {
        case WifiView::Main:
            renderWifiMain(c);
            break;
        case WifiView::Scanning:
            if (wfDrawn_ < 0) {
                static const UiKey kKeys[2] = {{"ESC", "Cancel"}, {"F3", "Exit"}};
                static const char kMsg[] = "Scanning for WiFi networks...";
                const UiRect cell = messageRect(kMsg);
                paintFrame(c, kKeys, 2, &cell, 1);
                paintMessage(c, kMsg);
                wfDrawn_ = 0;
            }
            break;
        case WifiView::Nets:
            paintNets(c);
            break;
        default:
            if (!wfTextDrawn_) {
                netDrawn_ = -1;         // the list underneath, then the popup
                paintNets(c);
            }
            paintTextPopup(c);
            break;
        }
        paintHeaderChanges(c);
    }

    // A line of 8x14 text in the middle of the window, for the screens with no rows.
    static menudraw::UiRect messageRect(const char* text)
    {
        using namespace menudraw;
        const int w = ui_strlen(text) * 8;
        return {UI_WX + UI_WW / 2 - w / 2, UI_WY + 100, w, 14};
    }
    template<class C>
    static void paintMessage(C& c, const char* text)
    {
        using namespace menudraw;
        c.setTextFont(2);
        c.setTextDatum(TC_DATUM);
        c.setTextColor(theme().text, theme().win);
        c.drawString(text, UI_WX + UI_WW / 2, UI_WY + 100);
        c.setTextDatum(TL_DATUM);
    }

    template<class C>
    void paintWifiStatus(C& c, bool force)
    {
        if (!force && strcmp(wfDrawnStatus_, status_) == 0) return;
        strcpy(wfDrawnStatus_, status_);
        menudraw::ui_status_line(c, status_);
    }

    // render_main: the whole screen, or what changed (the panel, the rows, the status).
    template<class C>
    void renderWifiMain(C& c)
    {
        using namespace menudraw;
        if (wfDrawn_ < 0) {
            static const UiKey kKeys[4] = {{"\x18\x19", "Move"}, {"ENTER", "Select"}, {"ESC", "Back"}, {"F3", "Exit"}};
            const UiRect holes[3] = {kPanelRect, ui_rows_rect(int(WifiRow::Count), WIFI_LIST_Y), ui_status_line_rect()};
            paintFrame(c, kKeys, 4, holes, 3);
            paintWifiPanel(c, true);
            for (int i = 0; i < int(WifiRow::Count); i++) paintWifiRow(c, i, i == wfRow_);
            wfPanelDirty_ = wfRowsDirty_ = false;
            paintWifiStatus(c, true);
        } else if (!wfForget_) {
            if (wfPanelDirty_) {
                paintWifiPanel(c, false);
                wfPanelDirty_ = false;
            }
            if (wfRowsDirty_) {
                for (int i = 0; i < int(WifiRow::Count); i++) paintWifiRow(c, i, i == wfRow_);
                wfRowsDirty_ = false;
            } else if (wfDrawn_ != wfRow_) {
                paintWifiRow(c, wfDrawn_, false);
                paintWifiRow(c, wfRow_, true);
            }
            paintWifiStatus(c, false);
        }
        wfDrawn_ = wfRow_;
        if (wfForget_) paintForget(c);
    }

    // src copied to dst (size n), cut and ended with a ~ until it is no wider than maxW.
    template<class C>
    static void cutToWidth(C& c, char* dst, size_t n, const char* src, int maxW)
    {
        if (!n) return;     // snprintf writes nothing then, and dst is not a string
        snprintf(dst, n, "%s", src);
        for (size_t k = strlen(dst); k > 1 && c.textWidth(dst) > maxW; k--) {
            dst[k - 2] = '~';
            dst[k - 1] = 0;
        }
    }

    // The WiFi and DriveWire screens' status panel: a card (STYLE_GUIDE 7.5), its footprint.
    static constexpr menudraw::UiRect kPanelRect = {menudraw::UI_ROW_X - 2, menudraw::WIFI_PANEL_Y - 2,
                                                   menudraw::UI_ROW_W + 4, menudraw::WIFI_PANEL_H + 4};
    // A text of the panel, 8x8 at (x, y) in fg; live: a value, which a live update repaints.
    struct PanelText {
        const char* s;
        int x, y;
        uint16_t fg;
        bool live;
    };
    // full (the screen's first paint): the card on win, each pixel once, with the texts and the
    // rects (the signal bars) in holes, painted whole after it. Otherwise not the card: the rects,
    // the texts over the old ones (each with its cells), and the live ones' lines cleared past
    // their end out to the face's edge.
    template<class C>
    static void paintPanel(C& c, bool full, const PanelText* texts, int ntexts, const menudraw::UiRect* rects,
                           const uint16_t* rectCol, int nrects)
    {
        using namespace menudraw;
        const MenuTheme& t = theme();
        constexpr int kMax = 12;
        if (full) {
            UiRect holes[kMax];
            int n = 0;
            for (int i = 0; i < nrects && n < kMax; i++) holes[n++] = rects[i];
            for (int i = 0; i < ntexts && n < kMax; i++) holes[n++] = ui_text_rect(1, texts[i].s, texts[i].x, texts[i].y);
            ui_card_on(c, UI_ROW_X, WIFI_PANEL_Y, UI_ROW_W, WIFI_PANEL_H, false, t.win, holes, n);
        }
        for (int i = 0; i < nrects; i++) c.fillRect(rects[i].x, rects[i].y, rects[i].w, rects[i].h, rectCol[i]);
        const int right = UI_ROW_X + UI_ROW_W;          // the face's right edge (exclusive)
        for (int i = 0; i < ntexts; i++) {
            const PanelText& p = texts[i];
            const int w = ui_text_on(c, 1, p.s, p.x, p.y, p.fg, t.card);
            if (!full && p.live && p.x + w < right) c.fillRect(p.x + w, p.y, right - p.x - w, 8, t.card);
        }
    }

    static constexpr int kWifiPanelLabelCols = 9;      // "DriveWire", the longest label
    static constexpr int kDwPanelLabelCols = 5;        // "Bytes"

    // draw_status_panel: big signal bars (accent when connected, dim otherwise), the State,
    // SSID, IP and DriveWire lines (labels dim, values text), and a fifth for a note (an
    // error). Never the password.
    template<class C>
    void paintWifiPanel(C& c, bool full) const
    {
        using namespace menudraw;
        const MenuTheme& t = theme();
        const int x = UI_ROW_X, y = WIFI_PANEL_Y, w = UI_ROW_W;
        const bool up = panel_.ip[0] != 0;
        UiRect bars[4];
        uint16_t barCol[4];
        for (int b = 0; b < 4; b++) {           // 64x28 signal bars
            const int h = 7 + b * 7;
            bars[b] = {x + 16 + b * 16, y + 10 + 28 - h, 12, h};
            barCol[b] = up ? t.accent : t.dim;
        }
        const char* const labels[4] = {"State", "SSID", "IP", "DriveWire"};
        // The values' column: 8 px after the longest label. Every value is cut to the room
        // left before the card's edge, with a ~.
        const int lx = x + 104, vx = lx + kWifiPanelLabelCols * 8 + 8, room = x + w - 8 - vx;
        c.setTextFont(1);
        char state[sizeof panel_.state], ssid[sizeof panel_.ssid], ip[sizeof panel_.ip], dw[sizeof panel_.dw];
        cutToWidth(c, state, sizeof state, panel_.state, room);
        cutToWidth(c, ssid, sizeof ssid, panel_.ssid[0] ? panel_.ssid : "-", room);
        cutToWidth(c, ip, sizeof ip, panel_.ip, room);
        cutToWidth(c, dw, sizeof dw, panel_.dw[0] ? panel_.dw : "Off", room);
        const char* const values[4] = {state, ssid, ip, dw};
        PanelText texts[9];
        int n = 0;
        for (int i = 0; i < 4; i++) {
            const int ty = y + 2 + i * WIFI_PANEL_PITCH;
            texts[n++] = {labels[i], lx, ty, t.dim, false};
            texts[n++] = {values[i], vx, ty, t.text, true};
        }
        texts[n++] = {wfNote_, x + 104, y + 2 + 4 * WIFI_PANEL_PITCH, MC_ERROR, true};      // an error, or none
        paintPanel(c, full, texts, n, bars, barCol, 4);
    }

    template<class C>
    void paintWifiRow(C& c, int i, bool hl) const
    {
        using namespace menudraw;
        static const char* const kLabel[] = {"Config WiFi", "Connect (saved)", "Stop / Disconnect", "Forget Credentials"};
        static const uint8_t kIcon[] = {ROW_ICON_WIFI, ROW_ICON_CHECK, ROW_ICON_STOP, ROW_ICON_CROSS};
        const char* value = WifiRow(i) == WifiRow::Connect ? (wfSaved_[0] ? wfSaved_ : "none") : nullptr;
        const int y = ui_row_y(i, WIFI_LIST_Y);
        const UiRect cell = ui_row_value_rect(UI_ROW_RX, y, value, ui_row_value_cols(kLabel[i]));
        ui_row(c, y, row_icon(kIcon[i]), kLabel[i], i % 2 == 0, hl, &cell, value ? 1 : 0);
        if (value)
            ui_row_value(c, UI_ROW_RX, y, value, hl ? theme().label_sel : theme().dim, ui_row_value_cols(kLabel[i]),
                         ui_row_face(i % 2 == 0, hl));
    }

    template<class C>
    void paintForget(C& c)
    {
        using namespace menudraw;
        const bool all = wfPopDrawn_ < 0;
        if (!all && wfPopDrawn_ == wfPopSel_) return;
        char lines[4][UI_DLG_MSG_COLS + 1];
        const UiDialog d = popupDialog("Forget credentials?", "Forget the saved WiFi network?", nullptr, true, 2, lines);
        if (all) showDialog(c, d);
        paintNoYes(c, d, wfPopSel_, all ? -1 : wfPopDrawn_);
        wfPopDrawn_ = wfPopSel_;
    }

    // render_nets: the whole list after a scroll, else the two rows a move changed.
    template<class C>
    void paintNets(C& c)
    {
        using namespace menudraw;
        const MenuTheme& t = theme();
        const int total = netCount_ + 1;
        if (netDrawn_ < 0 || netDrawnTop_ != netTop_) {
            if (netDrawn_ < 0) {
                static const UiKey kKeys[5] = {
                    {"\x18\x19", "Move"}, {"ENTER", "Select"}, {"R", "Rescan"}, {"ESC", "Back"}, {"F3", "Exit"}};
                const int shown = total - netTop_ < UI_NET_ROWS ? total - netTop_ : UI_NET_ROWS;
                const UiRect holes[2] = {ui_rows_rect(shown), ui_status_line_rect()};
                paintFrame(c, kKeys, 5, holes, 2);
                if (netCount_ == 0) {
                    static const char kNone[] = "(no networks found - press R to scan again)";
                    ui_text(c, 1, kNone, UI_WX + (UI_WW - int(sizeof kNone - 1) * 8) / 2, ui_row_y(1) + 4, t.dim);
                }
                paintWifiStatus(c, true);
            }
            for (int r = 0; r < UI_NET_ROWS && netTop_ + r < total; r++) paintNetRow(c, netTop_ + r, netTop_ + r == netSel_);
            // Thin scrollbar right of the rows, only when the list is longer than the page:
            // track card, thumb accent (STYLE_GUIDE 7.2).
            if (total > UI_NET_ROWS) {
                const int x = UI_ROW_X + UI_ROW_W + 2, y0 = UI_ROW_Y0 - 1, h = UI_NET_ROWS * UI_ROW_PITCH;
                int len = h * UI_NET_ROWS / total;
                if (len < 8) len = 8;
                const int pos = (h - len) * netTop_ / (total - UI_NET_ROWS);
                c.fillRect(x, y0, 3, pos, t.card);
                c.fillRect(x, y0 + pos, 3, len, t.accent);
                c.fillRect(x, y0 + pos + len, 3, h - pos - len, t.card);
            }
        } else if (netDrawn_ != netSel_) {
            paintNetRow(c, netDrawn_, false);
            paintNetRow(c, netSel_, true);
        }
        netDrawn_ = netSel_;
        netDrawnTop_ = netTop_;
        paintWifiStatus(c, false);
    }

    // A network: the signal bars in the icon slot (accent), the SSID, and a lock (dim) when
    // it is secured, "open" when not.
    template<class C>
    void paintNetRow(C& c, int idx, bool hl) const
    {
        using namespace menudraw;
        const MenuTheme& t = theme();
        const int r = idx - netTop_, y = ui_row_y(r);
        const bool zebra = r % 2 == 0;
        if (idx >= netCount_) {
            ui_row(c, y, row_icon(ROW_ICON_KEYBOARD), "Other network...", zebra, hl);
            return;
        }
        const WifiNet& n = nets_[idx];
        const UiRect open = ui_row_value_rect(UI_ROW_RX, y, "open");
        ui_row(c, y, nullptr, n.ssid, zebra, hl, &open, n.secure ? 0 : 1);
        draw_signal(c, UI_ROW_X + 6, y + 2, n.rssi, t.accent);
        if (n.secure) draw_lock(c, UI_ROW_RX - 12, y + 2, t.dim, ui_row_face(zebra, hl));
        else ui_row_value(c, UI_ROW_RX, y, "open", hl ? t.label_sel : t.dim, 64, ui_row_face(zebra, hl));
    }

    // render_text_popup: one input field over the list, the text as typed with its tail
    // kept in view (the last 39 characters and a _ cursor). Only the field after a key.
    template<class C>
    void paintTextPopup(C& c)
    {
        using namespace menudraw;
        const bool pass = wfView_ == WifiView::Password;
        const bool all = !wfTextDrawn_;
        if (!all && !wfFieldDirty_) return;
        char msg1[SVP_MSG_COLS + 1];
        const char* msg2;
        if (pass) {
            snprintf(msg1, sizeof msg1, "Network: %.30s", wfSsid_);
            msg2 = wfMsg_ == kMsgShort ? "A password needs at least 8 characters."
                   : wfMsg_ == kMsgSpaces ? "No spaces at the start or the end."
                   : wfTyped_ ? "ENTER connects (empty = open network)."
                              : "ENTER connects, ESC goes back.";
        } else {
            snprintf(msg1, sizeof msg1, "Type the network name (SSID).");
            msg2 = wfMsg_ == kMsgSpaces ? "No spaces at the start or the end." : "ENTER continues, ESC goes back.";
        }
        char lines[4][UI_DLG_MSG_COLS + 1];
        const UiDialog d = popupDialog(pass ? "WiFi password" : "Network name", msg1, msg2, false, -1, lines);
        if (all) showDialog(c, d);
        wfTextDrawn_ = true;
        wfFieldDirty_ = false;
        paintEntryField(c, d);
    }

    // The entry field of the WiFi and DriveWire text popups (dialog d): wfText_ with its tail
    // in view (the last 39 characters, fewer if wide glyphs would run past the field in font
    // 2, as it draws it) and a _ cursor. The copy is wiped: it may hold a password.
    template<class C>
    void paintEntryField(C& c, const menudraw::UiDialog& d) const
    {
        using namespace menudraw;
        char field[sizeof wfText_ + 1];
        const size_t len = strlen(wfText_), keep = 39;
        snprintf(field, sizeof field, "%s_", len > keep ? wfText_ + len - keep : wfText_);
        c.setTextFont(2);
        const char* shown = field;
        while (shown[1] && c.textWidth(shown) > kFieldMaxW) shown++;
        ui_dialog_field(c, d, shown);
        for (volatile char* p = field; p < field + sizeof field; p++) *p = 0;
    }

    // --- the DriveWire screen (Task 46) -----------------------------------------------

    const char* keyModeName() const { return settings_.positional ? "Positional" : "Symbol"; }
    const char* dwSetupText() const
    {
        if (!dwSaved_.on) return "Off";
        if (!settings_.network) return "On (Network Off)";
        switch (netCfgDwCfg(dwSaved_)) {
        case DwCfg::BadHost: return "On (bad host)";
        case DwCfg::NoHost:  return "On (no host)";
        case DwCfg::BadPort: return "On (bad port)";
        default:             return "On";
        }
    }
    static NetDwFile dwFile(bool on, const NetDw& dw)
    {
        NetDwFile f = {};
        f.on = on;
        f.dw = dw;
        f.dw.host[kDwHostMax] = 0;
        return f;
    }
    void dwInvalidate()
    {
        dwDrawn_ = -1;
        dwPopDrawn_ = -1;
        dwTextDrawn_ = false;
    }
    void openDw()
    {
        screen_ = MenuScreen::DriveWire;
        dwRow_ = 0;
        dwEdit_ = DwEdit::None;
        dwConfirm_ = false;
        dwInvalidate();
        full_ = true;
    }
    void dwBack()
    {
        backTo(MenuScreen::Network, int(NetworkRow::DriveWire));
    }
    void dwBeginEdit(DwEdit e)
    {
        wipeText();
        // A bad value is not offered back: the box starts empty.
        if (e == DwEdit::Host) snprintf(wfText_, sizeof wfText_, "%s", dwSaved_.dw.host);
        else if (!dwSaved_.badPort[0]) snprintf(wfText_, sizeof wfText_, "%u", unsigned(dwSaved_.dw.port));
        dwEdit_ = e;
        dwTextDrawn_ = false;
    }
    // The box closes: the screen underneath, whole.
    void dwEndEdit()
    {
        wipeText();
        dwEdit_ = DwEdit::None;
        dwInvalidate();
    }

    MenuAct dwKey(MenuKey k)
    {
        if (dwEdit_ != DwEdit::None) return MenuAct::None;     // the box takes textKey's
        if (dwConfirm_) {
            // Restart the board? No / Yes, No first.
            switch (k) {
            case MenuKey::Up:   dwPopSel_ = 0; return MenuAct::None;
            case MenuKey::Down: dwPopSel_ = 1; return MenuAct::None;
            case MenuKey::Esc:
            case MenuKey::Enter: {
                const bool yes = k == MenuKey::Enter && dwPopSel_ == 1;
                dwConfirm_ = false;
                dwInvalidate();
                return yes ? MenuAct::DwRestart : MenuAct::None;
            }
            default: return MenuAct::None;
            }
        }
        switch (k) {
        case MenuKey::Up:
            if (dwRow_ > 0) dwRow_--;
            return MenuAct::None;
        case MenuKey::Down:
            if (dwRow_ < int(DwRow::Count) - 1) dwRow_++;
            return MenuAct::None;
        case MenuKey::Esc:
            dwBack();
            return MenuAct::None;
        case MenuKey::Enter:
        case MenuKey::Left:
        case MenuKey::Right:
            break;
        default:
            return MenuAct::None;
        }
        switch (DwRow(dwRow_)) {
        case DwRow::Enable:
            dwPendOn_ = !dwSaved_.on;
            dwPend_ = dwSaved_.dw;
            dwPendFields_ = kDwFieldOn;
            return MenuAct::DwToggle;
        case DwRow::Server:
            if (k == MenuKey::Enter) dwBeginEdit(DwEdit::Host);
            return MenuAct::None;
        case DwRow::Port:
            if (k == MenuKey::Enter) dwBeginEdit(DwEdit::Port);
            return MenuAct::None;
        default:
            if (k != MenuKey::Enter) return MenuAct::None;
            dwConfirm_ = true;
            dwPopSel_ = 0;
            dwPopDrawn_ = -1;
            return MenuAct::None;
        }
    }

    // The host or port box: Enter saves a good value (DwSave), or gives the reason on the
    // status line and stays; Esc closes it, saving nothing. Repeats type and delete.
    MenuAct dwTextKey(TextKey k, uint8_t ascii, bool first)
    {
        const bool host = dwEdit_ == DwEdit::Host;
        const size_t len = strlen(wfText_);
        switch (k) {
        case TextKey::Esc:
            if (!first) return MenuAct::None;
            status_[0] = 0;
            dwEndEdit();
            return MenuAct::None;
        case TextKey::Enter: {
            if (!first) return MenuAct::None;
            NetDw dw = dwSaved_.dw;
            if (host) {
                if (!netCfgDwHostOk(wfText_)) {
                    setStatus("Host: letters, digits, . and - only");
                    return MenuAct::None;
                }
                memset(dw.host, 0, sizeof dw.host);
                memcpy(dw.host, wfText_, len);
            } else if (!netCfgDwPortParse(wfText_, &dw.port)) {
                setStatus("Port: a number from 1 to 65535");
                return MenuAct::None;
            }
            status_[0] = 0;
            dwPendOn_ = dwSaved_.on;
            dwPend_ = dw;
            dwPendFields_ = host ? kDwFieldHost : kDwFieldPort;
            dwEndEdit();
            return MenuAct::DwSave;
        }
        case TextKey::Backspace:
            if (len > 0) wfText_[len - 1] = 0;
            dwFieldDirty_ = true;
            return MenuAct::None;
        default: {
            const bool ok = host ? ascii >= 0x20 && ascii < 0x7F && len < kDwHostMax
                                 : ascii >= '0' && ascii <= '9' && len < 5;
            if (ok) {
                wfText_[len] = char(ascii);
                wfText_[len + 1] = 0;
                dwFieldDirty_ = true;
            }
            return MenuAct::None;
        }
        }
    }

    // As renderWifiMain: the whole screen, or what changed (the panel, the rows, the status),
    // then the box or the popup over it.
    template<class C>
    void renderDw(C& c)
    {
        using namespace menudraw;
        if (full_) {
            full_ = false;
            dwInvalidate();
        }
        const bool over = dwConfirm_ || dwEdit_ != DwEdit::None;
        if (dwDrawn_ < 0) {
            static const UiKey kKeys[5] = {
                {"\x18\x19", "Move"}, {"\x1b\x1a", "Change"}, {"ENTER", "Select"}, {"ESC", "Back"}, {"F3", "Exit"}};
            const UiRect holes[3] = {kPanelRect, ui_rows_rect(int(DwRow::Count), WIFI_LIST_Y), ui_status_line_rect()};
            paintFrame(c, kKeys, 5, holes, 3);
            paintDwPanel(c, true);
            for (int i = 0; i < int(DwRow::Count); i++) paintDwRow(c, i, i == dwRow_);
            dwPanelDirty_ = dwRowsDirty_ = false;
            paintWifiStatus(c, true);
        } else {
            if (!over) {
                if (dwPanelDirty_) {
                    paintDwPanel(c, false);
                    dwPanelDirty_ = false;
                }
                if (dwRowsDirty_) {
                    for (int i = 0; i < int(DwRow::Count); i++) paintDwRow(c, i, i == dwRow_);
                    dwRowsDirty_ = false;
                } else if (dwDrawn_ != dwRow_) {
                    paintDwRow(c, dwDrawn_, false);
                    paintDwRow(c, dwRow_, true);
                }
            }
            paintWifiStatus(c, false);  // under the box: a reason shows with it
            paintHeaderChanges(c);
        }
        dwDrawn_ = dwRow_;
        if (dwConfirm_) paintDwConfirm(c);
        else if (dwEdit_ != DwEdit::None) paintDwText(c);
    }

    // The WiFi panel's card: the link, the bytes, and "Restart to apply" (warn) while the file
    // differs from what runs.
    template<class C>
    void paintDwPanel(C& c, bool full) const
    {
        using namespace menudraw;
        const MenuTheme& t = theme();
        const int x = UI_ROW_X, y = WIFI_PANEL_Y, w = UI_ROW_W;
        char bytes[48];
        snprintf(bytes, sizeof bytes, "%u to the server, %u from it", unsigned(dwTo_), unsigned(dwFrom_));
        const char* const labels[2] = {"Link", "Bytes"};
        // The values' column: 8 px after the longest label. A long host can make the link
        // line wider than the panel: every value is cut to the room left, with a ~.
        const int lx = x + 16, vx = lx + kDwPanelLabelCols * 8 + 8, room = x + w - 8 - vx;
        c.setTextFont(1);
        char link[sizeof dwLink_], cut[sizeof bytes];
        cutToWidth(c, link, sizeof link, dwLink_, room);
        cutToWidth(c, cut, sizeof cut, bytes, room);
        const char* const values[2] = {link, cut};
        PanelText texts[5];
        int n = 0;
        for (int i = 0; i < 2; i++) {
            const int ty = y + 6 + i * WIFI_PANEL_PITCH;
            texts[n++] = {labels[i], lx, ty, t.dim, false};
            texts[n++] = {values[i], vx, ty, t.text, true};
        }
        texts[n++] = {dwNeedsRestart() ? "Restart to apply" : "", vx, y + 6 + 3 * WIFI_PANEL_PITCH, t.warn, true};
        paintPanel(c, full, texts, n, nullptr, nullptr, 0);
    }

    template<class C>
    void paintDwRow(C& c, int i, bool hl) const
    {
        using namespace menudraw;
        static const char* const kLabel[] = {"DriveWire", "Server", "Port", "Restart now"};
        static const uint8_t kIcon[] = {ROW_ICON_CHECK, ROW_ICON_WIFI, ROW_ICON_PAGE, ROW_ICON_STOP};
        static_assert(sizeof kIcon == size_t(DwRow::Count), "an icon a row");
        char buf[8 + kDwBadShown];
        const char* value = nullptr;
        switch (DwRow(i)) {
        case DwRow::Enable: value = dwSaved_.on ? "On" : "Off"; break;
        case DwRow::Server:
            // A bad dw_host= as the file has it (its first 12 bytes), so the user sees why.
            if (dwSaved_.badHost[0]) snprintf(buf, sizeof buf, "bad: %s", dwSaved_.badHost);
            value = dwSaved_.badHost[0] ? buf : dwSaved_.dw.host[0] ? dwSaved_.dw.host : "none";
            break;
        case DwRow::Port:
            if (dwSaved_.badPort[0]) snprintf(buf, sizeof buf, "bad: %s", dwSaved_.badPort);
            else snprintf(buf, sizeof buf, "%u", unsigned(dwSaved_.dw.port));
            value = buf;
            break;
        default: break;
        }
        const int y = ui_row_y(i, WIFI_LIST_Y);
        // A 63-character host is cut to the room right of the label, with a ~.
        const UiRect cell = ui_row_value_rect(UI_ROW_RX, y, value, ui_row_value_cols(kLabel[i]));
        ui_row(c, y, row_icon(kIcon[i]), kLabel[i], i % 2 == 0, hl, &cell, value ? 1 : 0);
        if (value)
            ui_row_value(c, UI_ROW_RX, y, value, hl ? theme().label_sel : theme().dim, ui_row_value_cols(kLabel[i]),
                         ui_row_face(i % 2 == 0, hl));
    }

    template<class C>
    void paintDwConfirm(C& c)
    {
        using namespace menudraw;
        const bool all = dwPopDrawn_ < 0;
        if (!all && dwPopDrawn_ == dwPopSel_) return;
        char lines[4][UI_DLG_MSG_COLS + 1];
        const UiDialog d = popupDialog("Restart now", "Restart the board?", "The saved settings apply after it.", true, 2, lines);
        if (all) showDialog(c, d);
        paintNoYes(c, d, dwPopSel_, all ? -1 : dwPopDrawn_);
        dwPopDrawn_ = dwPopSel_;
    }

    // The No / Yes rows of a confirmation: both (drawn -1), or the two a move changed.
    template<class C>
    static void paintNoYes(C& c, const menudraw::UiDialog& d, int sel, int drawn)
    {
        static const char* const kLabel[2] = {"No", "Yes"};
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < 2; i++) {
                if ((i == sel) != (pass == 1)) continue;
                if (drawn >= 0 && i != sel && i != drawn) continue;
                menudraw::ui_dialog_option(c, d, i, kLabel[i], nullptr, i == sel);
            }
    }

    // The entry box, as the WiFi one (paintEntryField); only the field after a key.
    template<class C>
    void paintDwText(C& c)
    {
        using namespace menudraw;
        const bool host = dwEdit_ == DwEdit::Host;
        const bool all = !dwTextDrawn_;
        if (!all && !dwFieldDirty_) return;
        char lines[4][UI_DLG_MSG_COLS + 1];
        const UiDialog d = popupDialog(host ? "DriveWire server" : "DriveWire port",
                                       host ? "IPv4 address or name; empty for none." : "The server's TCP port, 1 to 65535.",
                                       "ENTER saves, ESC cancels.", false, -1, lines);
        if (all) showDialog(c, d);
        dwTextDrawn_ = true;
        dwFieldDirty_ = false;
        paintEntryField(c, d);
    }

    // --- painting -----------------------------------------------------------------

    int cursorNow() const
    {
        switch (screen_) {
        case MenuScreen::Main:    return tile_;
        case MenuScreen::Browser: return listCursor_;
        case MenuScreen::About:   return 0;
        default:                  return row_;
        }
    }

    // The Lists key bar (STYLE_GUIDE 5.5), with only the keys that work: Left/Right change a
    // value on every list but Cartridge, where they do nothing.
    static constexpr menudraw::UiKey kListKeys[4] = {
        {"\x18\x19", "Select"}, {"\x1b\x1a", "Change"}, {"ENTER", "Open"}, {"ESC", "Back"}};
    static constexpr menudraw::UiKey kListKeysNoChange[3] = {{"\x18\x19", "Select"}, {"ENTER", "Open"}, {"ESC", "Back"}};

    template<class C>
    void paintScreen(C& c)
    {
        using namespace menudraw;
        switch (screen_) {
        case MenuScreen::Main:
            paintMain(c);
            return;
        case MenuScreen::About: {
            char ver[48], date[11], stats[48];
            firmwareBuildDate(date, buildDate_);
            snprintf(ver, sizeof ver, "v" FIRMWARE_VERSION "  Build %s  " BUILD_TARGET_LABEL, date);
            snprintf(stats, sizeof stats, "Heap:%uK  PSRAM:%uK", heapK_, psramK_);
            static constexpr UiKey kKeys[2] = {{"ESC", "Back"}, {"F3", "Exit"}};
            const UiRect body = ui_body_rect();
            paintFrame(c, kKeys, 2, &body, 1);
            ui_about(c, ver, stats);
            return;
        }
        case MenuScreen::Browser:
            paintBrowser(c);
            return;
        case MenuScreen::Disks: {
            // STYLE_GUIDE 7.2: the frame, the four drive cards, the Eject and New blank disk rows,
            // the status line. No help panel: there is no room for it.
            const UiRect holes[3] = {ui_drive_cards_rect(), ui_rows_rect(rowCount() - kMenuDrives, UI_DISKS_ROW_Y0),
                                     ui_status_line_rect()};
            paintFrame(c, kListKeys, 4, holes, 3);
            for (int i = 0; i < rowCount(); i++) paintRow(c, i, i == row_);
            ui_status_line(c, statusText());
            return;
        }
        default: {
            // The list screens (STYLE_GUIDE 5.3, 7.3): the frame, the help panel of the row
            // under the cursor, the rows, the status line.
            const bool change = screen_ != MenuScreen::Cartridge;
            const UiRect holes[3] = {ui_rows_rect(rowCount()), ui_help_rect(rowCount()), ui_status_line_rect()};
            paintFrame(c, change ? kListKeys : kListKeysNoChange, change ? 4 : 3, holes, 3);
            paintHelp(c);
            for (int i = 0; i < rowCount(); i++) paintRow(c, i, i == row_);
            ui_status_line(c, statusText());
            return;
        }
        }
    }

    template<class C>
    void paintChanges(C& c)
    {
        using namespace menudraw;
        const int cursor = cursorNow();
        switch (screen_) {
        case MenuScreen::Main: {
            const uint16_t parts = mainDirty_;
            if (drawnCursor_ != cursor) {
                paintTile(c, drawnCursor_, false);
                paintTile(c, cursor, true);
                ui_desc(c, kTileDesc[cursor]);
            }
            if (parts & kMainHeader) paintHeader(c);
            else if (parts & kMainWifi) ui_header_wifi(c, wifiConnected());
            if (parts & kMainDisksBadge) paintBadge(c, int(MenuTile::Disks));
            if (parts & kMainCartBadge) paintBadge(c, int(MenuTile::Cartridge));
            if (parts & kMainWifi) paintBadge(c, int(MenuTile::Network));
            for (int d = 0; d < kMenuDrives; d++)
                if (parts & (kMainStrip0 << d)) paintStripDrive(c, d);
            mainDirty_ = 0;
            break;
        }
        case MenuScreen::About:
            paintHeaderChanges(c);
            break;
        case MenuScreen::Browser: {
            // Another folder: the path chip, the rows, the scrollbar, the position. A page: the
            // rows, the scrollbar, the position. A move: the two rows and the position. A mount
            // or an eject: the rows with its badges (fileDirty_). The header has no chips or
            // glyphs here, so hdrDirty_ asks nothing of it.
            uint16_t rows = fileDirty_;
            const bool page = listDirty_ || drawnTop_ != listTop_;
            if (listDirty_) paintBrowserHeader(c);
            if (page) rows = uint16_t((1u << kMenuListRows) - 1);
            else if (drawnCursor_ != cursor) rows |= uint16_t((1u << (drawnCursor_ - listTop_)) | (1u << (cursor - listTop_)));
            for (int r = 0; r < kMenuListRows; r++)
                if (rows & (1u << r)) paintFileRow(c, r);
            if (page) ui_fl_scrollbar(c, list_.size(), listTop_);
            if (page || drawnCursor_ != cursor) paintPosition(c);
            fileDirty_ = 0;
            hdrDirty_ = 0;
            break;
        }
        default: {
            // A move: the two rows (each row's footprint holds its ring) and the help panel (a
            // card's footprint holds its ring too; Disks has no help panel).
            uint16_t rows = dirtyRows_;
            if (drawnCursor_ != cursor) {
                rows |= uint16_t((1u << drawnCursor_) | (1u << cursor));
                if (screen_ != MenuScreen::Disks) paintHelp(c, drawnCursor_);
            }
            for (int i = 0; i < rowCount(); i++)
                if (rows & (1u << i)) paintRow(c, i, i == cursor);
            paintHeaderChanges(c);
            break;
        }
        }
        dirtyRows_ = 0;
        listDirty_ = false;
        drawnCursor_ = cursor;
        drawnTop_ = listTop_;
        if (screen_ != MenuScreen::Main && screen_ != MenuScreen::About && strcmp(drawnStatus_, statusText()) != 0) {
            strcpy(drawnStatus_, statusText());
            ui_status_line(c, drawnStatus_);
        }
    }

    // --- the Midnight frame and header (STYLE_GUIDE 2, 2.1), on every screen ----------------------

    // The header's title: today's screen titles; MENU on the main menu.
    const char* screenTitle() const
    {
        switch (screen_) {
        case MenuScreen::Main:      return "MENU";
        case MenuScreen::Disks:     return "Disk Manager";
        case MenuScreen::Machine:   return "Machine";
        case MenuScreen::Cartridge: return "Cartridge";
        case MenuScreen::Keyboard:  return "Keyboard";
        case MenuScreen::Serial:    return "Serial port";
        case MenuScreen::Network:   return "Network";
        case MenuScreen::Wifi:      return !netRunning_ || wfView_ == WifiView::Main ? "WiFi" : "Config WiFi";
        case MenuScreen::DriveWire: return "DriveWire setup";
        case MenuScreen::About:     return "About";
        case MenuScreen::KeyMapper: return kmState_ == KmState::Test ? "Key Mapper Test" : "Key Mapper";
        case MenuScreen::Debug:     return debug_.title();
        default:                    return "Settings";
        }
    }

    // The header: the title, the chips CoCo 3, the CPU and the RAM the machine has (or will
    // after the reset asked for), the SD glyph, the WiFi glyph.
    template<class C>
    void paintHeader(C& c) const
    {
        const char* const chips[3] = {"CoCo 3", cpu6309Applied_ ? "6309" : "6809", ram2MApplied_ ? "2048K" : "512K"};
        menudraw::ui_header(c, screenTitle(), chips, 3, sd_, wifiConnected());
    }

    // What markMain asked of the header on a screen other than the main menu.
    template<class C>
    void paintHeaderChanges(C& c)
    {
        if (hdrDirty_ & kMainHeader) paintHeader(c);
        else if (hdrDirty_ & kMainWifi) menudraw::ui_header_wifi(c, wifiConnected());
        hdrDirty_ = 0;
    }

    // A screen's frame: the window (black around it the first time, or after the
    // buffer was unknown), the header, the footer's separator and these keys.
    // holes: what the caller paints whole right after, left out of the window's fill.
    template<class C>
    void paintFrame(C& c, const menudraw::UiKey* keys, int nkeys, const menudraw::UiRect* holes = nullptr, int nholes = 0)
    {
        const char* const chips[3] = {"CoCo 3", cpu6309Applied_ ? "6309" : "6809", ram2MApplied_ ? "2048K" : "512K"};
        menudraw::ui_frame(c, !blackOutside_, screenTitle(), chips, 3, sd_, wifiConnected(), keys, nkeys, holes, nholes);
        blackOutside_ = true;
        hdrDirty_ = 0;
    }

    // The main menu (STYLE_GUIDE 7.1): the window and header, the 4x2 cards, the description
    // of the selected one, the status bar with the drive strip, and the key bar.
    static constexpr const char* kTileDesc[kTiles] = {
        "Mount and eject .DSK and .VHD images",
        "Load or unload a .CCC or .ROM program pak",
        "Joysticks, keyboard, perf overlay and machine",
        "Network, WiFi, DriveWire and the debug server",
        "Soft or hard reset of the CoCo",
        "CPU and GIME state, memory view and RAM dump",
        "Version, credits and free memory",
        "Back to the CoCo",
    };

    template<class C>
    void paintMain(C& c)
    {
        using namespace menudraw;
        // The window with the status bar in its fill (the separator at y 200, foot under it),
        // and holes for everything painted whole next: each pixel written once.
        UiRect holes[UI_HEADER_HOLES + kTiles + 2 + kMenuDrives];
        ui_header_holes(holes);
        int n = UI_HEADER_HOLES;
        for (int i = 0; i < kTiles; i++) holes[n++] = ui_tile_rect(i);
        holes[n++] = ui_desc_rect();
        holes[n++] = ui_keybar_rect();
        for (int d = 0; d < kMenuDrives; d++) holes[n++] = ui_strip_rect(d);
        ui_window(c, !blackOutside_, holes, n, UI_FOOT_SEP_Y_MAIN, theme().foot);
        blackOutside_ = true;
        hdrDirty_ = 0;
        paintHeader(c);
        for (int i = 0; i < kTiles; i++) paintTile(c, i, i == tile_);
        ui_desc(c, kTileDesc[tile_]);
        for (int d = 0; d < kMenuDrives; d++) paintStripDrive(c, d);
        static const UiKey kKeys[4] = {{"\x18\x19\x1b\x1a", "Move"}, {"ENTER", "Open"}, {"ESC", "Close"}, {"F3", "Resume"}};
        ui_keybar(c, kKeys, 4, UI_KEYBAR_Y, theme().foot);
    }

    // The badge a tile shows: the mounted drives on Disks, ON on Cartridge with a pak in, ON
    // on Network with the WiFi connected.
    menudraw::UiBadge tileBadge(int i, char text[4]) const
    {
        text[0] = 0;
        if (i == int(MenuTile::Disks)) {
            int n = 0;
            for (int d = 0; d < kMenuDrives; d++) n += driveName_[d][0] != 0;
            if (n > 0) snprintf(text, 4, "%d", n);
            return menudraw::UI_BADGE_COUNT;
        }
        if ((i == int(MenuTile::Cartridge) && cartRunning()[0]) || (i == int(MenuTile::Network) && wifiConnected()))
            strcpy(text, "ON");
        return menudraw::UI_BADGE_ON;
    }

    template<class C>
    void paintTile(C& c, int i, bool selected) const
    {
        using namespace menudraw;
        static const char* const kLabel[kTiles] = {"Disks", "Cartridge", "Setup", "Network",
                                                   "Reset", "Debug",     "About", "Resume"};
        static const MenuIcon* const kIcon[kTiles] = {&ICON_DISKS, &ICON_CART,  &ICON_SETUP, &ICON_NETWORK,
                                                      &ICON_RESET, &ICON_DEBUG, &ICON_ABOUT, &ICON_RESUME};
        char badge[4];
        const UiBadge kind = tileBadge(i, badge);
        ui_tile(c, i, kLabel[i], kIcon[i], selected, kind, badge);
    }

    template<class C>
    void paintBadge(C& c, int i) const
    {
        char badge[4];
        const menudraw::UiBadge kind = tileBadge(i, badge);
        menudraw::ui_tile_badge(c, i, i == tile_, kind, badge);
    }

    template<class C>
    void paintStripDrive(C& c, int d) const
    {
        static const char* const kId[kMenuDrives] = {"D0", "D1", "HD0", "HD1"};
        menudraw::ui_strip_drive(c, d, kId[d], driveName_[d]);
    }

    // --- the list rows (STYLE_GUIDE 5.3, 5.4, 7.3) -----------------------------------------

    // What a row shows on its right (STYLE_GUIDE 7.3): nothing, a plain value, a pill (it opens
    // a screen or a popup, or steps through names), a toggle, a segmented choice, a status.
    enum class Ctl : uint8_t { None, Text, Pill, Toggle, Seg, Status };
    struct RowView {
        const char* label = "";
        int icon = menudraw::ROW_ICON_PAGE;
        Ctl ctl = Ctl::None;
        const char* value = nullptr;            // Text, Pill, Status
        bool dim = false;                       // Text: in dim, not text
        const char* const* opts = nullptr;      // Seg: the options, and the current one
        int nopts = 0, cur = 0;
        bool on = false;                        // Toggle
        const char* note = nullptr;             // Toggle: in warn on its left
        menudraw::UiStatus status = menudraw::UI_STATUS_OFF;
        const char* help[2] = {"", ""};         // the help panel's two lines
    };

    // Row i of the list on show: its label, icon, control and help, from the same fields as
    // today's values. buf (n bytes, 48 do) holds a value made up here.
    RowView rowView(int i, char* buf, size_t n) const
    {
        using namespace menudraw;
        RowView v;
        if (screen_ == MenuScreen::Disks) {
            // The drives are cards (ui_drive_card, these ids); no help panel on this screen.
            static const char* const kLabel[] = {"DRIVE 0", "DRIVE 1", "HARD DISK 0", "HARD DISK 1", "Eject", "New blank disk"};
            static_assert(sizeof kLabel / sizeof kLabel[0] == size_t(DisksRow::Count), "a label a row");
            v.label = kLabel[i];
            switch (DisksRow(i)) {
            case DisksRow::Eject:
                driveLabel(ejectDrive_, buf, n);
                v.ctl = Ctl::Pill;
                v.value = buf;
                v.icon = ROW_ICON_CROSS;
                break;
            case DisksRow::NewBlank:
                driveLabel(blankDrive_, buf, n);
                v.ctl = Ctl::Pill;
                v.value = buf;
                v.icon = ROW_ICON_PAGE;
                break;
            default: {
                const bool hd = i >= kMenuHardDisk0, empty = driveEmpty(i);
                v.ctl = Ctl::Text;
                v.value = empty ? "- empty -" : driveName_[i];
                v.dim = empty;
                v.icon = hd ? (empty ? ROW_ICON_HARDDISK_EMPTY : ROW_ICON_HARDDISK)
                            : (empty ? ROW_ICON_FLOPPY_EMPTY : ROW_ICON_FLOPPY);
                break;
            }
            }
        } else if (screen_ == MenuScreen::Machine) {
            static const char* const kLabel[] = {"Memory", "CPU", "Monitor", "COMPOSITE-RGB Artifact"};
            static const uint8_t kIcon[] = {ROW_ICON_PAGE, ROW_ICON_CHIP, ROW_ICON_MACHINE, ROW_ICON_CHECK};
            static const char* const kHelp[][2] = {
                {"The CoCo 3's memory: 512K, or 2048K (2 MB).", "ENTER to choose. A change hard-resets the CoCo."},
                {"The CPU: the Motorola MC6809, or the Hitachi HD6309.", "ENTER to choose. A change hard-resets the CoCo."},
                {"The colours of an RGB or a composite monitor, at once.", "ENTER, LEFT or RIGHT switch it; the artifact colours follow."},
                {"Artifact colours on a composite monitor: Off, A or B.", "LEFT and RIGHT step through them. Applies at once."},
            };
            static const char* const kMemory[2] = {"512K", "2048K"};
            static const char* const kCpu[2] = {"6809", "6309"};
            static const char* const kMonitor[2] = {"RGB", "Composite"};
            static const char* const kArtifact[3] = {"Off", "A", "B"};
            static_assert(sizeof kHelp / sizeof kHelp[0] == size_t(MachineRow::Count), "a help a row");
            v.label = kLabel[i];
            v.icon = kIcon[i];
            v.help[0] = kHelp[i][0];
            v.help[1] = kHelp[i][1];
            v.ctl = Ctl::Seg;
            switch (MachineRow(i)) {
            case MachineRow::Memory:  v.opts = kMemory, v.nopts = 2, v.cur = settings_.ram2M; break;
            case MachineRow::Cpu:     v.opts = kCpu, v.nopts = 2, v.cur = settings_.cpu6309; break;
            case MachineRow::Monitor: v.opts = kMonitor, v.nopts = 2, v.cur = settings_.composite; break;
            default:                  v.opts = kArtifact, v.nopts = 3, v.cur = settings_.artifact % 3; break;
            }
        } else if (screen_ == MenuScreen::Cartridge) {
            static const char* const kLabel[] = {"Cartridge", "Load cartridge...", "Unload cartridge"};
            static const uint8_t kIcon[] = {ROW_ICON_CART, ROW_ICON_FOLDER, ROW_ICON_CROSS};
            static const char* const kHelp[][2] = {
                {"The program pak saved for the next boot.", "(restart): not the one running. (not loaded): it failed."},
                {"Lists the .ccc and .rom files on the card.", "Pick one, then restart now or at the next boot."},
                {"Empties the cartridge slot.", "Restart now, or the slot is empty from the next boot."},
            };
            static_assert(sizeof kLabel / sizeof kLabel[0] == size_t(CartRow::Count), "a label a row");
            static_assert(sizeof kIcon == size_t(CartRow::Count), "an icon a row");
            static_assert(sizeof kHelp / sizeof kHelp[0] == size_t(CartRow::Count), "a help a row");
            v.label = kLabel[i];
            v.icon = kIcon[i];
            v.help[0] = kHelp[i][0];
            v.help[1] = kHelp[i][1];
            if (CartRow(i) == CartRow::Name) {
                cartNameText(buf, n);
                v.ctl = Ctl::Text;
                v.value = buf;
            }
        } else if (screen_ == MenuScreen::Keyboard) {
            static const char* const kLabel[] = {"Keyboard Mode", "Keyboard Language", "Key Mapper"};
            static const uint8_t kIcon[] = {ROW_ICON_KEYBOARD, ROW_ICON_LANGUAGE, ROW_ICON_KEYCAP};
            static const char* const kHelp[][2] = {
                {"Symbol: a PC key types its symbol. Positional: the CoCo key there.", "ENTER, LEFT or RIGHT switch the mode."},
                {"The PC keyboard's layout, for Symbol mode.", "LEFT and RIGHT step through them. Saved on the card."},
                {"Binds PC keys to CoCo keys, and tests them.", "ENTER opens it. The bindings are saved on the card."},
            };
            static_assert(sizeof kLabel / sizeof kLabel[0] == size_t(KeyboardRow::Count), "a label a row");
            static_assert(sizeof kIcon == size_t(KeyboardRow::Count), "an icon a row");
            static_assert(sizeof kHelp / sizeof kHelp[0] == size_t(KeyboardRow::Count), "a help a row");
            v.label = kLabel[i];
            v.icon = kIcon[i];
            v.help[0] = kHelp[i][0];
            v.help[1] = kHelp[i][1];
            v.ctl = Ctl::Pill;
            switch (KeyboardRow(i)) {
            case KeyboardRow::Mode:     v.value = keyModeName(); break;
            case KeyboardRow::Language: v.value = emu::kbdLangName(emu::KbdLang(settings_.lang)); break;
            default:
                if (const int k = mappedNow()) snprintf(buf, n, "%d mapped", k);
                else buf[0] = 0;
                v.value = buf;
                break;
            }
        } else if (screen_ == MenuScreen::Serial) {
            static const char* const kLabel[] = {"Port", "Output", "Mode", "Baud"};
            static const uint8_t kIcon[] = {ROW_ICON_CHIP, ROW_ICON_SD, ROW_ICON_PAGE, ROW_ICON_SPEEDO};
            static const char* const kHelp[][2] = {
                {"The CoCo's serial port (bitbanger): off or on.", "ENTER, LEFT or RIGHT switch it. Applies at once."},
                {"Console: USB console. File: /coco/print/PRINTnnn.TXT.", "One file per job, closed 5 s after the last byte."},
                {"Printer: LLIST and PRINT#-2 out. Terminal: input as well.", "ENTER, LEFT or RIGHT switch it. Applies at once."},
                {"The CoCo side's speed, 8N1. The console is 115200.", "LEFT and RIGHT step through them. Saved on the card."},
            };
            static const char* const kPort[2] = {"Off", "On"};
            static const char* const kOutput[3] = {"Console", "File", "Both"};
            static const char* const kMode[2] = {"Printer", "Terminal"};
            static_assert(sizeof kLabel / sizeof kLabel[0] == size_t(SerialRow::Count), "a label a row");
            static_assert(sizeof kIcon == size_t(SerialRow::Count), "an icon a row");
            static_assert(sizeof kHelp / sizeof kHelp[0] == size_t(SerialRow::Count), "a help a row");
            v.label = kLabel[i];
            v.icon = kIcon[i];
            v.help[0] = kHelp[i][0];
            v.help[1] = kHelp[i][1];
            switch (SerialRow(i)) {
            case SerialRow::Port: v.ctl = Ctl::Seg, v.opts = kPort, v.nopts = 2, v.cur = settings_.serialOn; break;
            case SerialRow::Output:
                v.ctl = Ctl::Seg, v.opts = kOutput, v.nopts = 3, v.cur = settings_.serialDest % 3;
                break;
            case SerialRow::Mode: v.ctl = Ctl::Seg, v.opts = kMode, v.nopts = 2, v.cur = settings_.serialTerminal; break;
            default:
                snprintf(buf, n, "%u", unsigned(kSerialBauds[settings_.serialBaud % kSerialBaudCount]));
                v.ctl = Ctl::Pill;
                v.value = buf;
                break;
            }
        } else if (screen_ == MenuScreen::Network) {
            static const char* const kLabel[] = {"Network", "WiFi", "DriveWire", "Debug Server"};
            static const uint8_t kIcon[] = {ROW_ICON_WIFI, ROW_ICON_WIFI, ROW_ICON_HARDDISK, ROW_ICON_CHECK};
            static const char* const kHelp[][2] = {
                {"WiFi and the network services. Off turns the debug server off too.", "ENTER, LEFT or RIGHT switch it. Asks first: the board restarts."},
                {"The WiFi station: its state, or its IP when connected.", "ENTER opens the WiFi screen: scan, connect, forget."},
                {"DriveWire disks from a server on the network.", "ENTER opens the DriveWire screen: on, server, port."},
                {"The HTTP debug API: its address while it runs.", "ENTER, LEFT or RIGHT switch it. Saved in network.cfg."},
            };
            static_assert(sizeof kLabel / sizeof kLabel[0] == size_t(NetworkRow::Count), "a label a row");
            static_assert(sizeof kIcon == size_t(NetworkRow::Count), "an icon a row");
            static_assert(sizeof kHelp / sizeof kHelp[0] == size_t(NetworkRow::Count), "a help a row");
            v.label = kLabel[i];
            v.icon = kIcon[i];
            v.help[0] = kHelp[i][0];
            v.help[1] = kHelp[i][1];
            switch (NetworkRow(i)) {
            case NetworkRow::Network:
                // "(restart)": saved for the next boot, not what this boot has.
                v.ctl = Ctl::Toggle;
                v.on = settings_.network;
                v.note = settings_.network != netRunning_ ? "(restart)" : nullptr;
                break;
            case NetworkRow::Wifi:
                v.ctl = Ctl::Status;
                v.value = wifi_;
                v.status = wifiState_ == WifiState::Connected                                        ? UI_STATUS_CONNECTED
                           : wifiState_ == WifiState::Connecting || wifiState_ == WifiState::Failed ? UI_STATUS_CONNECTING
                                                                                                     : UI_STATUS_OFF;
                break;
            case NetworkRow::DriveWire:
                v.ctl = Ctl::Pill;
                v.value = dwSetupText();
                break;
            default:
                // Off, On (...) on its way or failed, or its address when it runs.
                v.ctl = Ctl::Status;
                v.value = debugText_[0] ? debugText_ : "Off";
                v.status = strncmp(v.value, "http", 4) == 0 ? UI_STATUS_CONNECTED
                           : strcmp(v.value, "Off") == 0    ? UI_STATUS_OFF
                                                            : UI_STATUS_CONNECTING;
                break;
            }
        } else {
            static const char* const kLabel[] = {"Mouse stick", "Key stick", "Keyboard", "Perf overlay", "Machine",
                                                 "Serial port"};
            static const uint8_t kIcon[] = {ROW_ICON_JOYSTICK, ROW_ICON_JOYSTICK, ROW_ICON_KEYBOARD, ROW_ICON_SPEEDO,
                                            ROW_ICON_MACHINE, ROW_ICON_CHIP};
            static const char* const kHelp[][2] = {
                {"The mouse moves the CoCo's right or left joystick.", "ENTER, LEFT or RIGHT switch the side."},
                {"Arrows move a CoCo joystick; Right Ctrl and Right Alt fire.", "ENTER, LEFT or RIGHT: Off, Right or Left."},
                {"Keyboard mode, keyboard language and the Key Mapper.", "ENTER opens the Keyboard screen."},
                {"The performance overlay over the CoCo's picture, as F11.", "ENTER, LEFT or RIGHT turn it on or off."},
                {"Memory, CPU, monitor and artifact colours.", "ENTER opens the Machine screen."},
                {"The CoCo's serial port (bitbanger): LLIST, PRINT#-2, terminals.", "ENTER opens the Serial screen."},
            };
            static const char* const kSide[2] = {"Right", "Left"};
            static const char* const kKeySide[3] = {"Off", "Right", "Left"};
            static_assert(sizeof kLabel / sizeof kLabel[0] == size_t(SetupRow::Count), "a label a row");
            static_assert(sizeof kIcon == size_t(SetupRow::Count), "an icon a row");
            static_assert(sizeof kHelp / sizeof kHelp[0] == size_t(SetupRow::Count), "a help a row");
            v.label = kLabel[i];
            v.icon = kIcon[i];
            v.help[0] = kHelp[i][0];
            v.help[1] = kHelp[i][1];
            switch (SetupRow(i)) {
            case SetupRow::Joystick:
                v.ctl = Ctl::Seg;
                v.opts = kSide;
                v.nopts = 2;
                v.cur = settings_.joyLeft;
                break;
            case SetupRow::KeyJoystick:
                v.ctl = Ctl::Seg;
                v.opts = kKeySide;
                v.nopts = 3;
                v.cur = settings_.keyJoy;
                break;
            case SetupRow::Keyboard:
                // A summary of the Keyboard screen: "Symbol, English (US)".
                snprintf(buf, n, "%s, %s", keyModeName(), emu::kbdLangName(emu::KbdLang(settings_.lang)));
                v.ctl = Ctl::Pill;
                v.value = buf;
                break;
            case SetupRow::Machine:
                // A summary of the Machine screen: "512K 6809 RGB". The widest, "2048K 6309
                // Composite", fits right of the label: test_keyboard_and_machine_rows_show_a_summary.
                snprintf(buf, n, "%s %s %s", settings_.ram2M ? "2048K" : "512K", settings_.cpu6309 ? "6309" : "6809",
                         settings_.composite ? "Composite" : "RGB");
                v.ctl = Ctl::Pill;
                v.value = buf;
                break;
            case SetupRow::Serial:
                // A summary of the Serial screen: "Off", "Console 600 Prn", "File 600 Prn",
                // "Both 9600 Term", "File full 600 Prn" (the print folder has 999 files).
                serialSummary(serialCfg(), buf, n, serialFileFull_);
                v.ctl = Ctl::Pill;
                v.value = buf;
                break;
            default:
                v.ctl = Ctl::Toggle;
                v.on = settings_.perfOn;
                break;
            }
        }
        return v;
    }

    // One row of a list screen: the row (zebra on even rows), then its control. On Disks a drive
    // is its card (STYLE_GUIDE 7.2).
    template<class C>
    void paintRow(C& c, int i, bool hl) const
    {
        using namespace menudraw;
        const MenuTheme& t = theme();
        char buf[48];           // a value: up to kMenuNameCols, or Setup's summaries
        const RowView v = rowView(i, buf, sizeof buf);
        if (screen_ == MenuScreen::Disks && i < kMenuDrives) {
            ui_drive_card(c, i, v.label, driveName_[i], i >= kMenuHardDisk0, hl);
            return;
        }
        const int y = rowY(i);
        const bool zebra = i % 2 == 0;
        const int rx = UI_ROW_RX, face = ui_row_face(zebra, hl);
        // The control's rects are holes in the row, which it then paints whole on the face.
        UiRect holes[UI_ROW_HOLES_MAX];
        int n = 0;
        switch (v.ctl) {
        case Ctl::Text:   holes[n++] = ui_row_value_rect(rx, y, v.value, ui_row_value_cols(v.label)); break;
        case Ctl::Pill:   holes[n++] = ui_pill_rect(rx, y, v.value); break;
        case Ctl::Seg:    holes[n++] = ui_segmented_rect(rx, y, v.opts, v.nopts); break;
        case Ctl::Status: n = ui_status_holes(holes, rx, y, v.value); break;
        case Ctl::Toggle:
            holes[n++] = ui_toggle_rect(rx, y);
            if (v.note) holes[n++] = ui_row_value_rect(holes[0].x - 8, y, v.note);
            break;
        default: break;
        }
        ui_row(c, y, row_icon(v.icon), v.label, zebra, hl, holes, n);
        switch (v.ctl) {
        case Ctl::Text: {
            // Right-aligned, cut to the room right of the label (16 px apart).
            ui_row_value(c, rx, y, v.value, hl ? t.label_sel : v.dim ? t.dim : t.text, ui_row_value_cols(v.label), face);
            break;
        }
        case Ctl::Pill:   ui_pill(c, rx, y, v.value, face); break;
        case Ctl::Seg:    ui_segmented(c, rx, y, v.opts, v.nopts, v.cur, hl, face); break;
        case Ctl::Status: ui_status(c, rx, y, v.status, v.value, face); break;
        case Ctl::Toggle: {
            const UiRect r = ui_toggle(c, rx, y, v.on, face);
            if (v.note) ui_row_value(c, r.x - 8, y, v.note, t.warn, 64, face);
            break;
        }
        default: break;
        }
    }

    // The help panel (STYLE_GUIDE 5.3) of the row under the cursor, under the list: whole, or
    // after a move from row was, only its lines (the panel and its "i" stay).
    template<class C>
    void paintHelp(C& c, int was = -1) const
    {
        using namespace menudraw;
        char buf[48];
        const RowView v = rowView(row_, buf, sizeof buf);
        const UiRect r = ui_help_rect(rowCount());
        if (was < 0) {
            ui_help_panel(c, r.x, r.y, r.w, v.help[0], v.help[1], theme().win);
            return;
        }
        char oldBuf[48];
        const RowView o = rowView(was, oldBuf, sizeof oldBuf);
        ui_help_lines(c, r.x, r.y, r.w, v.help[0], v.help[1], o.help[0], o.help[1]);
    }

    // The Name row's value: the pak saved for the next boot ("None"), at most 32 characters
    // of its name, then " (restart)" when that is not what runs, or " (not loaded)" when it
    // is the one this boot tried and could not load (the boot's Serial line says why).
    void cartNameText(char* out, size_t n) const
    {
        char name[33];
        const char* base = cartSaved_[0] ? cartBaseName(cartSaved_) : "None";
        const size_t len = strlen(base);
        if (len < sizeof name) {
            memcpy(name, base, len + 1);
        } else {
            memcpy(name, base, sizeof name - 2);
            name[sizeof name - 2] = '~';
            name[sizeof name - 1] = 0;
        }
        const char* note = strcmp(cartSaved_, cartRunning()) != 0 ? (strcmp(cartSaved_, cartBoot_) == 0 ? " (not loaded)" : " (restart)")
                                                                   : "";
        snprintf(out, n, "%s%s", name, note);
    }

    // --- the file browser (STYLE_GUIDE 7.2) ----------------------------------------------------

    // The header's title: the drive (or the cartridge slot) the list is for.
    const char* browserTitle() const
    {
        static const char* const kTitle[kMenuDrives + 1] = {"Drive 0", "Drive 1", "Hard disk 0", "Hard disk 1", "Cartridge"};
        return kTitle[drive_ >= 0 && drive_ <= kMenuCartSlot ? drive_ : 0];
    }

    // The Browser whole: the frame with the path chip in the header (no chips, no glyphs), the
    // file list's panel, its rows, scrollbar and position, the status line; each pixel once.
    template<class C>
    void paintBrowser(C& c)
    {
        using namespace menudraw;
        // The Browser key bar (STYLE_GUIDE 5.5) with the keys that work: Home and End too.
        static constexpr UiKey kKeys[5] = {
            {"\x18\x19", "Select"}, {"PgUp/PgDn", "Page"}, {"Home/End", "Ends"}, {"ENTER", "Mount"}, {"ESC", "Back"}};
        static constexpr UiKey kCartKeys[5] = {
            {"\x18\x19", "Select"}, {"PgUp/PgDn", "Page"}, {"Home/End", "Ends"}, {"ENTER", "Load"}, {"ESC", "Back"}};
        UiRect h[UI_HEADER_HOLES + 3];
        ui_header_holes(h);
        h[UI_HEADER_HOLES] = ui_keybar_rect();
        h[UI_HEADER_HOLES + 1] = ui_fl_rect();
        h[UI_HEADER_HOLES + 2] = ui_status_line_rect();
        ui_window(c, !blackOutside_, h, UI_HEADER_HOLES + 3, UI_FOOT_SEP_Y);
        blackOutside_ = true;
        hdrDirty_ = 0;
        paintBrowserHeader(c);
        ui_keybar(c, drive_ == kMenuCartSlot ? kCartKeys : kKeys, 5);
        ui_fl_panel(c);
        for (int r = 0; r < kMenuListRows; r++) paintFileRow(c, r);
        ui_fl_scrollbar(c, list_.size(), listTop_);
        paintPosition(c);
        ui_status_line(c, statusText());
    }

    template<class C>
    void paintBrowserHeader(C& c) const
    {
        menudraw::ui_header_path(c, browserTitle(), folder_);
    }

    // "cursor/count" at the right of the header row.
    template<class C>
    void paintPosition(C& c) const
    {
        char pos[16];
        const int n = list_.size();
        snprintf(pos, sizeof pos, "%d/%d", n ? listCursor_ + 1 : 0, n);
        menudraw::ui_fl_position(c, pos);
    }

    // The row icon of a list entry: up, folder, or by the file's extension (.dsk the floppy,
    // .vhd the hard disk, .ccc and .rom the cartridge; anything else the page).
    static const MenuIcon* fileIcon(FolderList::Kind kind, const char* name)
    {
        if (kind == FolderList::Kind::Up) return &RICON_UP;
        if (kind == FolderList::Kind::Folder) return &RICON_FOLDER;
        if (menuIsDiskName(name)) return &RICON_FLOPPY;
        if (menuIsVhdName(name)) return &RICON_HARDDISK;
        if (menuIsCartName(name)) return &RICON_CART;
        return &RICON_PAGE;
    }

    // Row r of the page: the icon, the name (folders YELLOW), <DIR> for a folder, and after a
    // mounted image its badges (D0, D1 GREEN; HD0, HD1 ORANGE), one for each drive whose name
    // (driveName_) is this one's. Past the list's end, an empty row.
    template<class C>
    void paintFileRow(C& c, int r) const
    {
        using namespace menudraw;
        const int idx = listTop_ + r;
        const bool hl = idx == listCursor_;
        if (idx >= list_.size()) {
            ui_fl_row(c, r, nullptr, nullptr, theme().text, nullptr, 0, nullptr, false);
            return;
        }
        static const char* const kId[kMenuDrives] = {"D0", "D1", "HD0", "HD1"};
        const FolderList::Kind kind = list_.kind(idx);
        char name[kMenuNameCols + 1];
        menuDisplayName(list_.name(idx), name);
        UiFileBadge badges[kMenuDrives];
        int nb = 0;
        if (kind == FolderList::Kind::Disk && drive_ != kMenuCartSlot)
            for (int d = 0; d < kMenuDrives; d++)
                if (driveName_[d][0] && strcmp(driveName_[d], name) == 0)
                    badges[nb++] = {kId[d], d >= kMenuHardDisk0 ? UI_BADGE_HD : UI_BADGE_FLOPPY};
        const bool folder = kind != FolderList::Kind::Disk;
        ui_fl_row(c, r, fileIcon(kind, list_.name(idx)), name, folder ? MC_FOLDER : theme().text, badges, nb,
                  folder ? "<DIR>" : nullptr, hl);
    }

    template<class C>
    void paintPopup(C& c)
    {
        using namespace menudraw;
        const char* title;
        const char* msg;
        const char* msg2 = nullptr;
        char line[SVP_MSG_COLS + 1];
        const char* labels[3];
        const char* values[3] = {};
        const char* current = "(current)";
        int now = -1;
        const int count = popupCount();
        if (popup_ == MenuPopup::Cart) {
            // sv_cart.cpp draw_popup, with the pak's size and kind.
            if (cartTarget_[0]) {
                title = "Load cartridge";
                const emu::PakKind kind = emu::pakKindForSize(cartTargetSize_);
                snprintf(line, sizeof line, "%.*s, %u KB%s", int(SVP_MSG_COLS - 20), cartBaseName(cartTarget_),
                         unsigned((cartTargetSize_ + 1023) / 1024), kind == emu::PakKind::Banked ? " banked" : "");
                msg = line;
                msg2 = "Restart the CoCo now to start it?";
            } else {
                title = "Unload cartridge";
                msg = "The cartridge is removed after a restart.";
                msg2 = "Restart the CoCo now?";
            }
            labels[0] = "No";
            labels[1] = "Yes";
            values[0] = "on next restart";
            values[1] = "restart now";
        } else if (popup_ == MenuPopup::Network) {
            title = netRunning_ ? "Turn Network off?" : "Turn Network on?";
            msg = netRunning_ ? "WiFi and debug server go off." : nullptr;
            msg2 = "The board restarts to apply it.";
            labels[0] = "No";
            labels[1] = "Yes";
            values[0] = "no change";
            values[1] = "restart now";
        } else if (popup_ == MenuPopup::Reset) {
            title = "Reset machine?";
            msg = "A hard reset is a power cycle.";
            labels[0] = "Soft reset";
            labels[1] = "Hard reset";
            labels[2] = "Cancel";
        } else if (confirming_) {
            title = "Hard reset?";
            if (popup_ == MenuPopup::Memory)
                snprintf(line, sizeof line, "Set CoCo 3 memory to %s and reset?", pending_ ? "2048K" : "512K");
            else snprintf(line, sizeof line, "Switch to the %s and reset?", pending_ ? "HD6309" : "MC6809");
            msg = line;
            labels[0] = "No";
            labels[1] = "Yes";
        } else if (popup_ == MenuPopup::Memory) {
            title = "CoCo 3 Memory";
            msg = "Changing memory hard-resets the CoCo.";
            labels[0] = "512K";
            labels[1] = "2048K (2 MB)";
            now = int(ram2MApplied_);
        } else {
            title = "Choose CPU";
            msg = "Changing the CPU hard-resets the CoCo.";
            labels[0] = "6809  (Motorola MC6809)";
            labels[1] = "6309  (Hitachi HD6309)";
            now = int(cpu6309Applied_);
        }
        // Warning: Reset, Cart, Network and the No / Yes steps; info: the Memory and CPU choices.
        const bool warn = popup_ == MenuPopup::Reset || popup_ == MenuPopup::Cart || popup_ == MenuPopup::Network ||
                          confirming_;
        char lines[4][UI_DLG_MSG_COLS + 1];
        const UiDialog d = popupDialog(title, msg, msg2, warn, count, lines);
        const bool all = popFull_;
        if (all) {
            // A smaller box than the one on show (none today: the box is never under 112, and
            // only Cart, which never changes kind, is over): the screen underneath first, so no
            // edge of the old one stays.
            if (ui_dialog_box(d).h < popDrawnH_) paintScreen(c);
            UiRect rows[3];
            for (int i = 0; i < count && i < 3; i++) rows[i] = ui_dialog_option_rect(d, i);
            showDialog(c, d, rows, count < 3 ? count : 3);      // the option rows are painted whole next
            popDrawnH_ = ui_dialog_box(d).h;
        }
        for (int pass = 0; pass < 2; pass++)       // the selected row last: rows share a gap row
            for (int i = 0; i < count; i++) {
                if ((i == popSel_) != (pass == 1)) continue;
                if (!all && (drawnPopSel_ == popSel_ || (i != popSel_ && i != drawnPopSel_))) continue;
                ui_dialog_option(c, d, i, labels[i], values[i] ? values[i] : i == now ? current : nullptr, i == popSel_);
            }
        popFull_ = false;
        drawnPopSel_ = popSel_;
    }

    // ui_dialog, keeping a note of where it went (lastDialog, for the tests).
    template<class C>
    void showDialog(C& c, const menudraw::UiDialog& d, const menudraw::UiRect* rows = nullptr, int nrows = 0)
    {
        menudraw::ui_dialog(c, d, rows, nrows);
        dlgDrawn_ = menudraw::ui_dialog_rect(d);
    }

    // A dialog for the model's popups (STYLE_GUIDE 5.6): title, the messages wrapped into
    // lines (the caller's, which must outlive it), the warning or info glyph, and options
    // option rows (0 for none, -1 for a text field: one row's room).
    static menudraw::UiDialog popupDialog(const char* title, const char* msg, const char* msg2, bool warn, int options,
                                          char (*lines)[menudraw::UI_DLG_MSG_COLS + 1])
    {
        using namespace menudraw;
        UiDialog d;
        d.title = title;
        const char* const msgs[2] = {msg, msg2};
        const int n = ui_wrap(msgs, 2, lines, 4);
        for (int i = 0; i < n; i++) d.lines[i] = lines[i];
        d.glyph = warn ? &ICON_WARNING : &ICON_ABOUT;
        d.focus = -1;
        d.options = options < 0 ? 1 : options;
        if (options < 0) d.hint = "ENTER confirm  ESC cancel";
        return d;
    }

    FolderList list_;
    DebugScreen debug_;
    MenuSettings settings_;
    int mapped_ = 0;            // keys bound in the Key Mapper, when there is no remap_ to ask
    emu::KeyRemap* remap_ = nullptr;
    const char* (*namer_)(uint16_t vk) = nullptr;
    KmState kmState_ = KmState::List;
    KmPopup kmPop_ = KmPopup::None;
    int kmSel_ = 0, kmCapture_ = 0, kmPopSel_ = 0;
    uint16_t kmPendingId_ = 0, kmPendingVk_ = 0;
    char kmHint_[kMenuCols + 1] = {};      // what the status line shows
    bool kmHintDirty_ = false;             // a frame was painted: its status line is not yet
    char kmMsg_[menudraw::SVP_MSG_COLS + 1] = {};
    char kmTest_[2][36] = {};
    // What is on the screen: the key drawn as selected (-1 = all of it), the popup row,
    // the Test screen's frame, the Capture window.
    int kmDrawn_ = -1, kmPopDrawn_ = -1;
    bool kmTestFrame_ = false, kmCapDrawn_ = false;
    bool kmTestDirty_ = false;             // a key was pressed on the test view: its lines changed
    MenuScreen screen_ = MenuScreen::Main;
    MenuPopup popup_ = MenuPopup::None;
    int tile_ = 0, row_ = 0, popSel_ = 0;
    int drive_ = 0, blankDrive_ = 0, ejectDrive_ = 0;
    bool confirming_ = false, pending_ = false;
    bool ram2MApplied_ = false;            // what the machine has, or will have after the reset
    bool cpu6309Applied_ = false;          // and the same for the CPU
    bool netRunning_ = false;              // the memory layout of this boot: network on
    char wifi_[kMenuNameCols + 1] = "Off"; // the WiFi row's value
    WifiState wifiState_ = WifiState::Off; // the station's, for the WiFi glyph and badge
    char debugText_[24] = {};              // the Debug Server row's value
    // The WiFi screen: where the user is, the scan's list (the caller's block), the entry.
    WifiView wfView_ = WifiView::Main;
    int wfRow_ = 0, wfPopSel_ = 0;
    bool wfForget_ = false;
    WifiNet* nets_ = nullptr;
    int netCount_ = 0, netSel_ = 0, netTop_ = 0;
    char wfSsid_[kWifiSsidMax + 1] = {};   // the network picked or typed
    char wfText_[kWifiPassMax + 1] = {};   // what is being typed: the name or the password
    bool wfTyped_ = false;                 // the name came from "Other network..."
    uint8_t wfMsg_ = 0;                    // kMsgShort, kMsgSpaces or none
    WifiPanel panel_ = {"Off", "", ""};
    char wfSaved_[kWifiSsidMax + 1] = {};
    char wfNote_[kMenuCols + 1] = {};
    // What is on the WiFi screen: the row drawn as selected (-1 = all of it), the popup
    // row, the list's cursor and top, the entry popup, the status.
    int wfDrawn_ = -1, wfPopDrawn_ = -1, netDrawn_ = -1, netDrawnTop_ = 0;
    bool wfTextDrawn_ = false, wfFieldDirty_ = false, wfPanelDirty_ = false, wfRowsDirty_ = false;
    char wfDrawnStatus_[kMenuCols + 1] = {};
    // The DriveWire screen: the file's values and this boot's, the save asked for, the panel,
    // where the user is, and what is painted (dwDrawn_ -1 = all of it).
    NetDwFile dwSaved_ = {false, {"", kDwDefaultPort, false}, "", ""}, dwRun_ = dwSaved_;
    bool dwPendOn_ = false;
    NetDw dwPend_ = {};
    uint8_t dwPendFields_ = 0;
    char dwLink_[64] = "Off";
    uint32_t dwTo_ = 0, dwFrom_ = 0;
    int dwRow_ = 0, dwPopSel_ = 0, dwDrawn_ = -1, dwPopDrawn_ = -1;
    DwEdit dwEdit_ = DwEdit::None;
    bool dwConfirm_ = false, dwTextDrawn_ = false, dwFieldDirty_ = false, dwPanelDirty_ = false, dwRowsDirty_ = false;
    int listCursor_ = 0, listTop_ = 0;
    unsigned heapK_ = 0, psramK_ = 0;
    const char* buildDate_ = nullptr;
    char folder_[kMenuPathSize] = "/coco/";
    char altFolder_[kMenuPathSize] = {};   // the other browser's folder (enterCartFolder), "" before the first
    bool cartVisited_ = false;             // the cartridge browser has listed a folder
    const char* cartSaved_ = "";           // setCart's
    const char* cartBoot_ = "";
    bool cartBootOk_ = false;
    char cartTarget_[kMenuPathSize] = {};  // what Restart now? is about, "" to unload
    uint32_t cartTargetSize_ = 0;
    char cameFrom_[kMenuPathSize] = {};    // a name in the new folder to put the cursor on
    char driveName_[kMenuDrives][kMenuNameCols + 1] = {};
    char status_[kMenuCols + 1] = {};

    // What is on the screen, so a key repaints only what it changed (s_tile_drawn).
    bool full_ = true, popFull_ = false, listDirty_ = false;
    uint16_t dirtyRows_ = 0, mainDirty_ = 0;
    uint16_t fileDirty_ = 0;               // the Browser's rows on show whose badges a mount or eject changed
    int drawnCursor_ = 0, drawnTop_ = 0, drawnPopSel_ = 0;
    int popDrawnH_ = 0;                    // the height of the popup box on show, 0 for none
    menudraw::UiRect dlgDrawn_ = {0, 0, 0, 0};
    bool sd_ = false;                      // the card is mounted (the header's SD glyph)
    bool serialFileFull_ = false;          // the print folder has 999 files (setSerialFileFull)
    bool blackOutside_ = false;            // outside the window is black (the buffer is not unknown)
    uint16_t hdrDirty_ = 0;                // kMainHeader / kMainWifi on the other Midnight screens
    char drawnStatus_[kMenuCols + 1] = {};
};
