// license:BSD-3-Clause
// copyright-holders:reyco
// The part of the F3 menu that knows nothing of the board, so the native tests can run it:
// listing a folder, what each key does, what the screen shows and how it is painted
// (menu_draw.h, the supervisor of TTGO-VGA32-COCO). menu.cpp does the rest.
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
#include "platform/input_logic.h"
#include "platform/menu_draw.h"
#include "platform/version.h"

constexpr int kMenuCols = 40;                   // status line and folder line, in characters
constexpr int kMenuNameCols = 36;
constexpr int kMenuListRows = menudraw::FB_ROWS;    // the file list's page
// The most names in one folder's list, folders and disks together. Past this, or past the
// block menu.cpp gave it, the list stops and the screen says so. See docs/perf.md.
constexpr size_t kMenuMaxDisks = 256;
// A path on the volume with its NUL: what sd_disk.cpp's 128 bytes leave after /sdcard.
constexpr size_t kMenuPathSize = 128 - 7;
// The menu's drives: 0 and 1 are the floppies, kMenuHardDisk0 and the next the hard disks.
constexpr int kMenuHardDisk0 = 2, kMenuDrives = 4;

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

// The end of the path is the part that tells folders apart: ~ then the last 39 characters.
inline void menuShortFolder(const char* folder, char out[kMenuCols + 1])
{
    const size_t n = strlen(folder);
    if (n <= size_t(kMenuCols)) {
        memcpy(out, folder, n + 1);
        return;
    }
    out[0] = '~';
    memcpy(out + 1, folder + n - (kMenuCols - 1), kMenuCols);
}

// One folder's rows: .. if asked for, the folders, the disks, each sorted ignoring case.
// Everything is in the one block it is given, names from the end and their offsets from the
// start, 2 bytes a name more than the name and its NUL, so where the caller got the block is
// where all of it is. No std::string or vector: past a size, those are malloc's choice of RAM.
class FolderList {
public:
    enum class Kind : uint8_t { Up, Folder, Disk };

    // block aligned for a uint16_t. False if the folder can't be read, and then no rows.
    // Folders are read in a pass of their own first, so the limits can't hide them behind
    // disks, whatever the directory's order. vhd: list .vhd files, not .dsk.
    bool load(const char* dir, bool up, void* block, size_t size, size_t maxEntries = kMenuMaxDisks, bool vhd = false)
    {
        vhd_ = vhd;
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
            if (!folders && !(vhd_ ? menuIsVhdName(e->d_name) : menuIsDiskName(e->d_name))) continue;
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
    uint16_t* offsets() const { return reinterpret_cast<uint16_t*>(block_); }
    const char* at(uint16_t offset) const { return reinterpret_cast<const char*>(block_ + offset); }

    uint8_t* block_ = nullptr;
    size_t top_ = 0, count_ = 0, folders_ = 0;
    bool up_ = false, full_ = false, vhd_ = false;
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

enum class MenuKey : uint8_t { None, Up, Down, PageUp, PageDown, Home, End, Left, Right, Enter, Esc, F3, F11, F12, CtrlF12,
                           Del, KeyT, KeyC };   // for the Key Mapper

// What a key leaves for the caller to do. settings() already shows the new state.
// Memory and Cpu, from Yes in their picker's confirmation: give the machine
// settings().ram2M's size and settings().cpu6309's CPU with one hard reset (the other
// of the two is what the machine already has).
enum class MenuAct : uint8_t { None, Close, ListDisks, ReadFolder, CloseList, Mount, Eject, NewBlank, Joystick, Keyboard, Monitor,
                               Artifact, Memory, Cpu, Perf, SoftReset, HardReset,
                               Language, KeymapChanged, Network };

struct MenuSettings {
    bool joyLeft = false, positional = false, composite = false, perfOn = false;
    uint8_t artifact = 0;       // 0 off, 1 A, 2 B: as setArtifactMode
    bool ram2M = false;         // 2 MB, or 512K
    bool cpu6309 = false;       // HD6309, or MC6809
    uint8_t lang = 0;           // a KbdLang
    bool network = false;       // the Network setting saved for the next boot
};

// The screens, as the supervisor of TTGO-VGA32-COCO has them: a grid of tiles, icon
// lists in the wide green frame, the file list, About; and popups over a screen.
enum class MenuScreen : uint8_t { Main, Disks, Browser, Machine, Setup, About, KeyMapper };
// The Key Mapper's three states, and the popups over its list.
enum class KmState : uint8_t { List, Capture, Test };
enum class KmPopup : uint8_t { None, Choose, ConfirmMap, ConfirmClear };
enum class MenuPopup : uint8_t { None, Memory, Cpu, Reset };
// The main menu's tiles, 3 a row, and each list screen's rows, in screen order.
enum class MenuTile : uint8_t { Disks, Machine, Setup, Reset, About, Resume, Count };
enum class DisksRow : uint8_t { Drive0, Drive1, Hard0, Hard1, Eject, NewBlank, Count };
enum class MachineRow : uint8_t { Memory, Cpu, Monitor, Artifact, Count };
// Wifi is read-only: the station's state this boot (wifi_logic.h), never a key's doing.
enum class SetupRow : uint8_t { Joystick, KeyboardMode, Language, KeyMapper, Perf, Network, Wifi, Count };
static_assert(int(SetupRow::Count) <= menudraw::SVW_LIST_ROWS, "the Setup list must fit");

class MenuModel {
public:
    MenuAct key(MenuKey k, bool first)
    {
        const bool nav = k == MenuKey::Up || k == MenuKey::Down || k == MenuKey::PageUp || k == MenuKey::PageDown;
        if (k == MenuKey::None || (!first && !nav)) return MenuAct::None;
        status_[0] = 0;
        switch (k) {
        case MenuKey::F3:      return MenuAct::Close;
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
        full_ = true;
    }
    // The next render paints the whole screen.
    void invalidate() { full_ = true; }

    // A list loaded into list() first.
    void showList(int drive)
    {
        drive_ = drive;
        screen_ = MenuScreen::Browser;
        listCursor_ = listTop_ = 0;
        full_ = true;
    }
    // Back to Disks, on the drive's row.
    void hideList()
    {
        if (screen_ != MenuScreen::Browser) return;
        screen_ = MenuScreen::Disks;
        full_ = true;
    }
    bool inList() const { return screen_ == MenuScreen::Browser; }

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
            if (list_.load(dir, !root, block, size, kMenuMaxDisks, drive_ >= kMenuHardDisk0)) break;
            if (root) {
                setStatus("Cannot read the card");
                break;
            }
            menuParentFolder(folder_, cameFrom_);
            if (inList() && !status_[0]) join(status_, "Cannot read ", cameFrom_);
        }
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
        markRow(MenuScreen::Setup, int(SetupRow::Language));
    }
    void setMappedCount(int n)
    {
        mapped_ = n < 0 ? 0 : n;
        markRow(MenuScreen::Setup, int(SetupRow::KeyMapper));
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
        markRow(MenuScreen::Setup, int(SetupRow::Network));
    }
    // After MenuAct::Network: whether the caller saved the new value. If not, the row goes
    // back to the value still on the card (the one before the toggle) and the status says so.
    void networkSaveResult(bool ok)
    {
        if (ok) return;
        settings_.network = !settings_.network;
        markRow(MenuScreen::Setup, int(SetupRow::Network));
        setStatus("Cannot save network setting");
    }

    // The WiFi row's value, WifiLink::text's (Off, Connecting, the IP...). It changes on its
    // own while the menu is open: the caller passes it now and then, and only a new text
    // marks the row, so the next render repaints that row alone. True if it changed.
    bool setWifi(const char* text)
    {
        if (strncmp(wifi_, text, sizeof wifi_ - 1) == 0) return false;
        strncpy(wifi_, text, sizeof wifi_ - 1);
        wifi_[sizeof wifi_ - 1] = 0;
        markRow(MenuScreen::Setup, int(SetupRow::Wifi));
        return true;
    }

    void setPerfOn(bool on)
    {
        settings_.perfOn = on;
        markRow(MenuScreen::Setup, int(SetupRow::Perf));
    }
    // The RAM size the machine has, or will have from the reset already asked for: the
    // Memory picker marks it "(current)", and picking it changes nothing.
    void setRam2M(bool on) { settings_.ram2M = ram2MApplied_ = on; }
    // The same for the CPU picker: the model the machine has, or will have.
    void setCpu6309(bool on) { settings_.cpu6309 = cpu6309Applied_ = on; }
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
        if (name) menuDisplayName(name, driveName_[d]);
        else driveName_[d][0] = 0;
        markRow(MenuScreen::Disks, d);
    }
    bool driveEmpty(int d) const { return driveName_[d][0] == 0; }

    void setStatus(const char* text)
    {
        strncpy(status_, text, kMenuCols);
        status_[kMenuCols] = 0;
    }

    // Where the user is, for the tests and the log.
    MenuScreen screen() const { return screen_; }
    MenuPopup popup() const { return popup_; }
    int tile() const { return tile_; }
    int row() const { return row_; }                 // on Disks, Machine and Setup
    int popupCursor() const { return popSel_; }
    bool confirming() const { return confirming_; }  // a picker's No / Yes step
    // Top of row i of the list screen on show, centred as render_icon_list does.
    int rowY(int i) const
    {
        using namespace menudraw;
        return SVW_LIST_Y + (SVW_LIST_ROWS - rowCount()) / 2 * SVW_ROW_H + i * SVW_ROW_H;
    }
    // What the status line shows: the last message, or on the file list its note.
    const char* statusText() const
    {
        if (status_[0] || screen_ != MenuScreen::Browser) return status_;
        const int n = list_.size();
        const bool empty = n == 0 || (n == 1 && list_.kind(0) == FolderList::Kind::Up);
        return list_.full() ? "List full: not every disk is shown"
               : empty ? (drive_ >= kMenuHardDisk0 ? "No .vhd files or folders here" : "No .dsk files or folders here")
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
        if (full_) {
            paintScreen(c);
            full_ = false;
            dirtyRows_ = 0;
            listDirty_ = false;
            popFull_ = popup_ != MenuPopup::None;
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
            case MenuTile::Disks:   goScreen(MenuScreen::Disks); break;
            case MenuTile::Machine: goScreen(MenuScreen::Machine); break;
            case MenuTile::Setup:   goScreen(MenuScreen::Setup); break;
            case MenuTile::Reset:   openPopup(MenuPopup::Reset); break;
            case MenuTile::About:   goScreen(MenuScreen::About); break;
            default:                return MenuAct::Close;   // Resume
            }
            return MenuAct::None;
        default: break;
        }
        tile_ = sel;
        return MenuAct::None;
    }

    int rowCount() const
    {
        switch (screen_) {
        case MenuScreen::Disks:   return int(DisksRow::Count);
        case MenuScreen::Machine: return int(MachineRow::Count);
        case MenuScreen::Setup:   return int(SetupRow::Count);
        default:                  return 0;
        }
    }

    // Disks, Machine and Setup: Up/Down within the list (list_move_cursor), Esc back to
    // the tile that opened it, Enter and Left/Right by row.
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
            goScreen(MenuScreen::Main);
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
            return MenuAct::Monitor;
        default:
            settings_.artifact = uint8_t((settings_.artifact + (forward ? 1 : 2)) % 3);
            markRow(MenuScreen::Machine, int(MachineRow::Artifact));
            return MenuAct::Artifact;
        }
    }

    MenuAct setupRow(SetupRow r, bool enter, bool forward)
    {
        markRow(MenuScreen::Setup, int(r));
        switch (r) {
        case SetupRow::Joystick:
            settings_.joyLeft = !settings_.joyLeft;
            return MenuAct::Joystick;
        case SetupRow::KeyboardMode:
            settings_.positional = !settings_.positional;
            return MenuAct::Keyboard;
        case SetupRow::Language: {
            const unsigned n = unsigned(emu::KbdLang::Count);
            settings_.lang = uint8_t((settings_.lang + (forward ? 1 : n - 1)) % n);
            if (settings_.positional) setStatus("Language applies to Symbol mode");
            return MenuAct::Language;
        }
        case SetupRow::KeyMapper:
            if (enter) openKeymap();
            return MenuAct::None;
        case SetupRow::Network:
            // Saved for the next boot: the memory layout is fixed at boot. The caller saves it,
            // and on a failure puts back the saved value and says so.
            settings_.network = !settings_.network;
            if (settings_.network != netRunning_) setStatus("Applies after restart");
            return MenuAct::Network;
        case SetupRow::Wifi:
            return MenuAct::None;
        default:
            settings_.perfOn = !settings_.perfOn;
            return MenuAct::Perf;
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
        const bool memory = popup_ == MenuPopup::Memory;
        if (confirming_) {
            const bool yes = popSel_ == 1;
            closePopup();
            if (!yes) return MenuAct::None;
            if (memory) settings_.ram2M = ram2MApplied_ = pending_;
            else settings_.cpu6309 = cpu6309Applied_ = pending_;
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
            return MenuAct::Mount;
        }
        }
    }

    void markRow(MenuScreen s, int r)
    {
        if (screen_ == s) dirtyRows_ |= uint8_t(1u << r);
    }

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

    // sv_keymap_open: on the first remappable key. The Setup row stays where it was.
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
        goScreen(MenuScreen::Setup);
        row_ = int(SetupRow::KeyMapper);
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

    // sv_keymap_render: the whole screen, or only the two keys that changed and the info.
    template<class C>
    void paintKmList(C& c)
    {
        using namespace menudraw;
        if (kmDrawn_ < 0) {
            sv_render_wide_frame(c, "Key Mapper", kKeymapHint);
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
        const int ry = sv_render_popup(c, title, choose ? "" : kmMsg_, nullptr, 2, all);
        for (int i = 0; i < 2; i++) {
            if (!all && i != kmPopSel_ && i != kmPopDrawn_) continue;
            sv_render_popup_row(c, ry + i * SVP_ROW_H, labels[i], values[i], i == kmPopSel_);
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
            const char* const lines[2] = {kmTest_[0], kmTest_[1]};
            if (!kmTestFrame_) kmHintDirty_ = true;
            km_draw_test(c, !kmTestFrame_, lines);
            kmTestFrame_ = true;
        } else if (kmState_ == KmState::Capture) {
            // The keyboard first: this window is smaller than the "which character" popup.
            if (!kmCapDrawn_) {
                kmDrawn_ = -1;
                paintKmList(c);
                char name[24], msg[SVP_MSG_COLS + 1];
                bindingName(kmCapture_, name, sizeof name);
                snprintf(msg, sizeof msg, "CoCo key  %s   (now: %s)", emu::remapLabel(kmCapture_), name);
                sv_render_popup(c, "Press the new key", msg, "DEL clears the mapping, ESC cancels.", 0, true);
                kmCapDrawn_ = true;
            }
        } else {
            paintKmList(c);
            if (kmPop_ != KmPopup::None) paintKmPopup(c);
        }
        paintKmStatus(c);
    }

    // The status (a failed save, say) takes the place of the hint line until the next key,
    // which clears it; the hint comes back then. Repainted only when it changes.
    template<class C>
    void paintKmStatus(C& c)
    {
        using namespace menudraw;
        const char* want = status_;
        if (!kmHintDirty_ && strcmp(kmHint_, want) == 0) return;
        if (!want[0] && kmHintDirty_) {          // the frame's own hint is on show
            kmHint_[0] = 0;
            kmHintDirty_ = false;
            return;
        }
        kmHintDirty_ = false;
        strcpy(kmHint_, want);
        c.fillRect(SVW_BOX_X + 4, SVW_HINT_Y - 1, SVW_BOX_W - 8, 10, SVW_GREEN);
        c.setTextFont(0);
        c.setTextDatum(TC_DATUM);
        c.setTextColor(SVW_BLACK, SVW_GREEN);
        c.drawString(want[0] ? want : (kmState_ == KmState::Test ? "Press keys   ESC Back" : kKeymapHint),
                     SVW_BOX_X + SVW_BOX_W / 2, SVW_HINT_Y);
        c.setTextDatum(TL_DATUM);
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

    static constexpr const char* kListHint = "Up/Dn   <- -> Change   ENTER Select   ESC Back   F3 Exit";

    template<class C>
    void paintScreen(C& c)
    {
        using namespace menudraw;
        switch (screen_) {
        case MenuScreen::Main:
            sv_render_wide_frame(c, "COCO SUPERVISOR", "Arrows   ENTER Select   ESC/F3 Exit");
            for (int i = 0; i < kTiles; i++) paintTile(c, i, i == tile_);
            return;
        case MenuScreen::About: {
            char ver[48], date[11], stats[48];
            firmwareBuildDate(date, buildDate_);
            snprintf(ver, sizeof ver, "v" FIRMWARE_VERSION "  Build %s", date);
            snprintf(stats, sizeof stats, "Heap:%uK  PSRAM:%uK", heapK_, psramK_);
            about_render(c, ver, stats);
            return;
        }
        case MenuScreen::Browser: {
            char title[48];
            if (drive_ >= kMenuHardDisk0) snprintf(title, sizeof title, "Hard disk %d: pick a .vhd", drive_ - kMenuHardDisk0);
            else snprintf(title, sizeof title, "Drive %d: pick a disk", drive_);
            sv_render_wide_frame(c, title, "Up/Dn  PgUp/PgDn  Home/End   ENTER Open   ESC Back   F3 Exit");
            paintFolderLine(c);
            paintList(c);
            draw_status(c, statusText());
            return;
        }
        default: {
            static const char* const kTitle[3] = {"Disk Manager", "Machine", "Settings"};
            sv_render_wide_frame(c, kTitle[screen_ == MenuScreen::Disks ? 0 : screen_ == MenuScreen::Machine ? 1 : 2], kListHint);
            for (int i = 0; i < rowCount(); i++) paintRow(c, i, i == row_);
            draw_status(c, statusText());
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
        case MenuScreen::Main:
            if (drawnCursor_ != cursor) {
                paintTile(c, drawnCursor_, false);
                paintTile(c, cursor, true);
            }
            break;
        case MenuScreen::About:
            break;
        case MenuScreen::Browser:
            if (listDirty_) {
                paintFolderLine(c);
                paintList(c);
            } else if (drawnTop_ != listTop_) {
                paintList(c);
                paintPosition(c);
            } else if (drawnCursor_ != cursor) {
                paintFileRow(c, drawnCursor_ - listTop_);
                paintFileRow(c, cursor - listTop_);
                paintPosition(c);
            }
            break;
        default: {
            uint8_t rows = dirtyRows_;
            if (drawnCursor_ != cursor) rows |= uint8_t((1u << drawnCursor_) | (1u << cursor));
            for (int i = 0; i < rowCount(); i++)
                if (rows & (1u << i)) paintRow(c, i, i == cursor);
            break;
        }
        }
        dirtyRows_ = 0;
        listDirty_ = false;
        drawnCursor_ = cursor;
        drawnTop_ = listTop_;
        if (screen_ != MenuScreen::Main && screen_ != MenuScreen::About && strcmp(drawnStatus_, statusText()) != 0) {
            strcpy(drawnStatus_, statusText());
            draw_status(c, drawnStatus_);
        }
    }

    template<class C>
    void paintTile(C& c, int i, bool selected) const
    {
        static const char* const kLabel[kTiles] = {"Disks", "Machine", "Setup", "Reset", "About", "Resume"};
        menudraw::draw_tile(c, i, kLabel[i], i, selected);  // the icons are in tile order
    }

    // One row of Disks, Machine or Setup: its label, value and icon.
    template<class C>
    void paintRow(C& c, int i, bool hl) const
    {
        using namespace menudraw;
        static const char* const kArtifact[3] = {"Off", "A", "B"};
        const char* label = "";
        const char* value = nullptr;
        char buf[kMenuNameCols + 1];
        int icon = ROW_ICON_PAGE;
        if (screen_ == MenuScreen::Disks) {
            static const char* const kLabel[] = {"Drive 0", "Drive 1", "Hard disk 0", "Hard disk 1", "Eject", "New blank disk"};
            label = kLabel[i];
            switch (DisksRow(i)) {
            case DisksRow::Eject:
                driveLabel(ejectDrive_, buf, sizeof buf);
                value = buf;
                icon = ROW_ICON_CROSS;
                break;
            case DisksRow::NewBlank:
                driveLabel(blankDrive_, buf, sizeof buf);
                value = buf;
                icon = ROW_ICON_PAGE;
                break;
            default:
                value = driveEmpty(i) ? "(empty)" : driveName_[i];
                icon = i >= kMenuHardDisk0 ? ROW_ICON_HARDDISK : ROW_ICON_SD;
                break;
            }
        } else if (screen_ == MenuScreen::Machine) {
            static const char* const kLabel[] = {"Memory", "CPU", "Monitor", "Artifact"};
            static const uint8_t kIcon[] = {ROW_ICON_PAGE, ROW_ICON_CHIP, ROW_ICON_MACHINE, ROW_ICON_CHECK};
            label = kLabel[i];
            icon = kIcon[i];
            switch (MachineRow(i)) {
            case MachineRow::Memory:  value = settings_.ram2M ? "2048K" : "512K"; break;
            case MachineRow::Cpu:     value = settings_.cpu6309 ? "HD6309" : "MC6809"; break;
            case MachineRow::Monitor: value = settings_.composite ? "Composite" : "RGB"; break;
            default:                  value = kArtifact[settings_.artifact % 3]; break;
            }
        } else {
            static const char* const kLabel[] = {"Joystick", "Keyboard Mode", "Keyboard Language", "Key Mapper",
                                                 "Perf overlay", "Network", "WiFi"};
            static const uint8_t kIcon[] = {ROW_ICON_JOYSTICK, ROW_ICON_KEYBOARD, ROW_ICON_LANGUAGE, ROW_ICON_KEYCAP,
                                            ROW_ICON_WIFI, ROW_ICON_WIFI, ROW_ICON_WIFI};
            label = kLabel[i];
            icon = kIcon[i];
            switch (SetupRow(i)) {
            case SetupRow::Joystick: value = settings_.joyLeft ? "Left" : "Right"; break;
            case SetupRow::KeyboardMode: value = settings_.positional ? "Positional" : "Symbol"; break;
            case SetupRow::Language: value = emu::kbdLangName(emu::KbdLang(settings_.lang)); break;
            case SetupRow::KeyMapper:
                if (const int n = mappedNow()) snprintf(buf, sizeof buf, "%d mapped", n);
                else buf[0] = 0;
                value = buf;
                break;
            case SetupRow::Network:
                // "(restart)": saved for the next boot, not what this boot has.
                snprintf(buf, sizeof buf, "%s%s", settings_.network ? "On" : "Off",
                         settings_.network != netRunning_ ? " (restart)" : "");
                value = buf;
                break;
            case SetupRow::Wifi:     value = wifi_; break;
            default:                 value = settings_.perfOn ? "On" : "Off"; break;
            }
        }
        const int y = rowY(i);
        sv_render_wide_row(c, y, label, value, hl);
        draw_row_icon(c, icon, SVW_ICON_X, y + 2, hl ? SVW_DKBLUE : SVW_GREEN, hl ? SVW_WHITE : SVW_BLACK);
    }

    template<class C>
    void paintFolderLine(C& c) const
    {
        using namespace menudraw;
        char t[kMenuCols + 1];
        menuShortFolder(folder_, t);
        c.fillRect(FB_LIST_X, FB_FOLDER_Y - 1, FB_LIST_W, 10, SVW_GREEN);
        c.setTextFont(1);
        c.setTextDatum(TL_DATUM);
        c.setTextColor(SVW_BLACK, SVW_GREEN);
        c.drawString(t, FB_LIST_X + 8, FB_FOLDER_Y);
        paintPosition(c);
    }

    // "cursor/count" at the right of the folder line.
    template<class C>
    void paintPosition(C& c) const
    {
        using namespace menudraw;
        constexpr int x = FB_LIST_X + 8 + kMenuCols * 8 + 8;
        char pos[16];
        const int n = list_.size();
        snprintf(pos, sizeof pos, "%d/%d", n ? listCursor_ + 1 : 0, n);
        c.fillRect(x, FB_FOLDER_Y - 1, FB_LIST_X + FB_LIST_W - x, 10, SVW_GREEN);
        c.setTextFont(1);
        c.setTextColor(SVW_DKBLUE, SVW_GREEN);
        c.setTextDatum(TR_DATUM);
        c.drawString(pos, FB_LIST_X + FB_LIST_W - 8, FB_FOLDER_Y);
        c.setTextDatum(TL_DATUM);
    }

    template<class C>
    void paintList(C& c) const
    {
        for (int r = 0; r < menudraw::FB_ROWS; r++) paintFileRow(c, r);
        menudraw::draw_list_scrollbar(c, list_.size(), listTop_);
    }

    // draw_file_row: an icon, the name, <DIR> right-aligned for a folder. The selected row
    // is a full-width accent bar with white text.
    template<class C>
    void paintFileRow(C& c, int r) const
    {
        using namespace menudraw;
        const int idx = listTop_ + r;
        const int y = FB_LIST_Y + r * FB_ROW_H;
        const bool hl = idx == listCursor_;
        const uint16_t bg = hl ? SVW_DKBLUE : SVW_GREEN;
        c.fillRect(FB_LIST_X, y, FB_LIST_W, FB_ROW_H, bg);
        if (idx >= list_.size()) return;
        const FolderList::Kind kind = list_.kind(idx);
        if (kind != FolderList::Kind::Disk) draw_tiny_folder(c, FB_LIST_X + 4, y + 1);
        else if (drive_ >= kMenuHardDisk0) draw_tiny_hd(c, FB_LIST_X + 4, y + 1);
        else draw_tiny_disk(c, FB_LIST_X + 4, y + 1);
        char name[kMenuNameCols + 1];
        menuDisplayName(list_.name(idx), name);
        c.setTextFont(1);
        c.setTextDatum(TL_DATUM);
        c.setTextColor(hl ? SVW_WHITE : SVW_BLACK, bg);
        c.drawString(name, FB_LIST_X + 24, y + 1);
        if (kind != FolderList::Kind::Disk) {
            c.setTextColor(hl ? SVW_WHITE : SVW_DKBLUE, bg);
            c.setTextDatum(TR_DATUM);
            c.drawString("<DIR>", FB_LIST_X + FB_LIST_W - 8, y + 1);
            c.setTextDatum(TL_DATUM);
        }
    }

    template<class C>
    void paintPopup(C& c)
    {
        using namespace menudraw;
        const char* title;
        const char* msg;
        char line[SVP_MSG_COLS + 1];
        const char* labels[3];
        const char* current = "(current)";
        int now = -1;
        const int count = popupCount();
        if (popup_ == MenuPopup::Reset) {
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
        const bool all = popFull_;
        const int ry = sv_render_popup(c, title, msg, nullptr, count, all);
        for (int i = 0; i < count; i++) {
            if (!all && (drawnPopSel_ == popSel_ || (i != popSel_ && i != drawnPopSel_))) continue;
            sv_render_popup_row(c, ry + i * SVP_ROW_H, labels[i], i == now ? current : nullptr, i == popSel_);
        }
        popFull_ = false;
        drawnPopSel_ = popSel_;
    }

    FolderList list_;
    MenuSettings settings_;
    int mapped_ = 0;            // keys bound in the Key Mapper, when there is no remap_ to ask
    emu::KeyRemap* remap_ = nullptr;
    const char* (*namer_)(uint16_t vk) = nullptr;
    KmState kmState_ = KmState::List;
    KmPopup kmPop_ = KmPopup::None;
    int kmSel_ = 0, kmCapture_ = 0, kmPopSel_ = 0;
    uint16_t kmPendingId_ = 0, kmPendingVk_ = 0;
    char kmHint_[kMenuCols + 1] = {};      // what the hint line shows: the hint, or the status
    bool kmHintDirty_ = false;             // a frame was painted: its hint is the default
    char kmMsg_[menudraw::SVP_MSG_COLS + 1] = {};
    char kmTest_[2][36] = {};
    // What is on the screen: the key drawn as selected (-1 = all of it), the popup row,
    // the Test screen's frame, the Capture window.
    int kmDrawn_ = -1, kmPopDrawn_ = -1;
    bool kmTestFrame_ = false, kmCapDrawn_ = false;
    MenuScreen screen_ = MenuScreen::Main;
    MenuPopup popup_ = MenuPopup::None;
    int tile_ = 0, row_ = 0, popSel_ = 0;
    int drive_ = 0, blankDrive_ = 0, ejectDrive_ = 0;
    bool confirming_ = false, pending_ = false;
    bool ram2MApplied_ = false;            // what the machine has, or will have after the reset
    bool cpu6309Applied_ = false;          // and the same for the CPU
    bool netRunning_ = false;              // the memory layout of this boot: network on
    char wifi_[kMenuNameCols + 1] = "Off"; // the WiFi row's value
    int listCursor_ = 0, listTop_ = 0;
    unsigned heapK_ = 0, psramK_ = 0;
    const char* buildDate_ = nullptr;
    char folder_[kMenuPathSize] = "/coco/";
    char cameFrom_[kMenuPathSize] = {};    // a name in the new folder to put the cursor on
    char driveName_[kMenuDrives][kMenuNameCols + 1] = {};
    char status_[kMenuCols + 1] = {};

    // What is on the screen, so a key repaints only what it changed (s_tile_drawn).
    bool full_ = true, popFull_ = false, listDirty_ = false;
    uint8_t dirtyRows_ = 0;
    int drawnCursor_ = 0, drawnTop_ = 0, drawnPopSel_ = 0;
    char drawnStatus_[kMenuCols + 1] = {};
};
