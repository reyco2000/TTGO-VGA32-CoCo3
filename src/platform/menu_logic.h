// license:BSD-3-Clause
// copyright-holders:reyco
// The part of the F3 menu that knows nothing of the board, so the native tests can run it:
// listing a folder, what each key does, what the screen says. menu.cpp does the rest.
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

constexpr int kMenuCols = 40, kMenuRows = 20;   // the overlay's, checked in menu.cpp
constexpr int kMenuNameCols = 36;
constexpr int kMenuListRows = kMenuRows - 4;    // title and folder, then these, then a note and the help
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

enum class MenuKey : uint8_t { None, Up, Down, PageUp, PageDown, Home, End, Left, Right, Enter, Esc, F3, F11, F12, CtrlF12 };

// In the order on the screen.
// Eject is one row for all four drives, <- -> choosing which: the two hard disk rows fit
// in the overlay's 20 that way.
enum class MenuItem : uint8_t { Drive0, Drive1, Hard0, Hard1, Eject, NewBlank, Joystick, Keyboard, Monitor, Artifact,
                                Memory, Cpu, SoftReset, HardReset, Perf, Count };

// What a key leaves for the caller to do. settings() already shows the new state.
// Memory and Cpu, from Enter on either row: give the machine settings().ram2M's size and
// settings().cpu6309's CPU, both, with one hard reset. Enter on a row with a change applies
// the other row's waiting change too, as the reset would otherwise drop it unseen.
enum class MenuAct : uint8_t { None, Close, ListDisks, ReadFolder, CloseList, Mount, Eject, NewBlank, Joystick, Keyboard, Monitor,
                               Artifact, Memory, Cpu, Perf, SoftReset, HardReset };

struct MenuSettings {
    bool joyLeft = false, positional = false, composite = false, perfOn = false;
    uint8_t artifact = 0;       // 0 off, 1 A, 2 B: as setArtifactMode
    bool ram2M = false;         // the Memory row: 2 MB, or 512K
    bool cpu6309 = false;       // the CPU row: HD6309, or MC6809
};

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
            return MenuAct::Perf;
        default:
            return inList_ ? listKey(k) : mainKey(k);
        }
    }

    // A list loaded into list() first.
    void showList(int drive)
    {
        drive_ = drive;
        inList_ = true;
        listCursor_ = listTop_ = 0;
    }
    void hideList() { inList_ = false; }
    bool inList() const { return inList_; }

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
            if (inList_ && !status_[0]) join(status_, "Cannot read ", cameFrom_);
        }
        listCursor_ = listTop_ = 0;
        const int back = cameFrom_[0] ? list_.find(cameFrom_) : -1;
        if (back > 0) moveCursor(back);
        cameFrom_[0] = 0;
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
    void setPerfOn(bool on) { settings_.perfOn = on; }
    // The RAM size the machine has, or will have from the reset already asked for. The
    // Memory row shows it until stepped; a step that isn't applied with Enter is
    // forgotten the next time this is called (menu.cpp: on every open).
    void setRam2M(bool on) { settings_.ram2M = ram2MApplied_ = on; }
    // The same for the CPU row: the model the machine has, or will have.
    void setCpu6309(bool on) { settings_.cpu6309 = cpu6309Applied_ = on; }

    // name null or empty: nothing in the drive. d as actDrive().
    void setDrive(int d, const char* name)
    {
        if (name) menuDisplayName(name, driveName_[d]);
        else driveName_[d][0] = 0;
    }
    bool driveEmpty(int d) const { return driveName_[d][0] == 0; }

    void setStatus(const char* text)
    {
        strncpy(status_, text, kMenuCols);
        status_[kMenuCols] = 0;
    }

    // Each cell written once, with its final value: no blank frame, and no cell left as 0,
    // which would let the picture through.
    void render(uint8_t* cells) const
    {
        if (inList_) renderList(cells);
        else renderMain(cells);
    }

private:
    static constexpr int kItems = int(MenuItem::Count);
    static constexpr int kFirstItemRow = 2, kStatusRow = 17, kFolderRow = 1, kFirstListRow = 2, kNoteRow = 18, kHelpRow = 19;
    static_assert(kFirstItemRow + kItems <= kStatusRow, "the items fit above the status line");

    MenuAct mainKey(MenuKey k)
    {
        const MenuItem item = MenuItem(cursor_);
        switch (k) {
        case MenuKey::Up:
            cursor_ = (cursor_ + kItems - 1) % kItems;
            return MenuAct::None;
        case MenuKey::Down:
            cursor_ = (cursor_ + 1) % kItems;
            return MenuAct::None;
        case MenuKey::Home:
            cursor_ = 0;
            return MenuAct::None;
        case MenuKey::End:
            cursor_ = kItems - 1;
            return MenuAct::None;
        case MenuKey::Esc:
            return MenuAct::Close;
        case MenuKey::Enter:
            return activate(item, true);
        case MenuKey::Left:
        case MenuKey::Right:
            return step(item, k == MenuKey::Right);
        default:
            return MenuAct::None;
        }
    }

    MenuAct activate(MenuItem item, bool forward)
    {
        switch (item) {
        case MenuItem::Drive0:
        case MenuItem::Drive1:
        case MenuItem::Hard0:
        case MenuItem::Hard1:
            drive_ = int(item) - int(MenuItem::Drive0);
            return MenuAct::ListDisks;
        case MenuItem::Eject: {
            drive_ = ejectDrive_;
            if (driveEmpty(drive_)) {
                char t[kMenuCols + 1];
                driveLabel(drive_, t, sizeof t);
                strcat(t, " is empty");
                t[0] = char(toupper(t[0]));
                setStatus(t);
                return MenuAct::None;
            }
            return MenuAct::Eject;
        }
        case MenuItem::NewBlank:
            drive_ = blankDrive_;
            return MenuAct::NewBlank;
        case MenuItem::SoftReset: return MenuAct::SoftReset;
        case MenuItem::HardReset: return MenuAct::HardReset;
        case MenuItem::Memory:
            // Enter applies; the arrows only choose. Nothing to apply, nothing reset: say how.
            if (settings_.ram2M == ram2MApplied_) {
                setStatus(ram2MApplied_ ? "Memory is already 2M: <- -> then Enter" : "Memory is already 512K: <- -> then Enter");
                return MenuAct::None;
            }
            applyMachine();
            return MenuAct::Memory;
        case MenuItem::Cpu:
            if (settings_.cpu6309 == cpu6309Applied_) {
                setStatus(cpu6309Applied_ ? "CPU is already 6309: <- -> then Enter" : "CPU is already 6809: <- -> then Enter");
                return MenuAct::None;
            }
            applyMachine();
            return MenuAct::Cpu;
        default:
            return step(item, forward);
        }
    }

    // Left and Right: only what has values to step through.
    MenuAct step(MenuItem item, bool forward)
    {
        switch (item) {
        case MenuItem::NewBlank:
            blankDrive_ ^= 1;
            return MenuAct::None;
        case MenuItem::Eject:
            ejectDrive_ = (ejectDrive_ + (forward ? 1 : kMenuDrives - 1)) % kMenuDrives;
            return MenuAct::None;
        case MenuItem::Joystick:
            settings_.joyLeft = !settings_.joyLeft;
            return MenuAct::Joystick;
        case MenuItem::Keyboard:
            settings_.positional = !settings_.positional;
            return MenuAct::Keyboard;
        case MenuItem::Monitor:
            // The artifact mode each monitor would show. Still a free choice afterwards.
            settings_.composite = !settings_.composite;
            settings_.artifact = settings_.composite ? 1 : 0;
            return MenuAct::Monitor;
        case MenuItem::Artifact:
            settings_.artifact = uint8_t((settings_.artifact + (forward ? 1 : 2)) % 3);
            return MenuAct::Artifact;
        case MenuItem::Memory:
            settings_.ram2M = !settings_.ram2M;
            machineStatus();
            return MenuAct::None;
        case MenuItem::Cpu:
            settings_.cpu6309 = !settings_.cpu6309;
            machineStatus();
            return MenuAct::None;
        case MenuItem::Perf:
            settings_.perfOn = !settings_.perfOn;
            return MenuAct::Perf;
        default:
            return MenuAct::None;
        }
    }

    // Memory and CPU: what Enter would give the machine, every change waiting on either row.
    void machineStatus()
    {
        const bool ram = settings_.ram2M != ram2MApplied_, cpu = settings_.cpu6309 != cpu6309Applied_;
        if (!ram && !cpu) return;
        char t[kMenuCols + 1];
        snprintf(t, sizeof t, "Enter resets the CoCo with %s%s%s", ram ? (settings_.ram2M ? "2M" : "512K") : "",
                 ram && cpu ? " and " : "", cpu ? (settings_.cpu6309 ? "6309" : "6809") : "");
        setStatus(t);
    }
    void applyMachine()
    {
        ram2MApplied_ = settings_.ram2M;
        cpu6309Applied_ = settings_.cpu6309;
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

    // Up to the width, and bytes the font hasn't got as ?. Spaces the rest.
    static void putRow(uint8_t* cells, int row, const char* text, bool inverse = false)
    {
        uint8_t* p = cells + row * kMenuCols;
        const uint8_t mask = inverse ? 0x80 : 0;
        int c = 0;
        for (; c < kMenuCols && text[c]; c++) {
            const uint8_t ch = uint8_t(text[c]);
            p[c] = uint8_t((ch < 0x20 || ch >= 0x7F ? '?' : ch) | mask);
        }
        for (; c < kMenuCols; c++) p[c] = uint8_t(' ' | mask);
    }

    // Row text: the two strings in one line.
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

    void itemText(MenuItem item, char* t) const
    {
        static const char* const kArtifact[3] = {"Off", "A", "B"};
        switch (item) {
        case MenuItem::Drive0:
        case MenuItem::Drive1:
        case MenuItem::Hard0:
        case MenuItem::Hard1: {
            static const char* const kLabel[kMenuDrives] = {"0: ", "1: ", "Hard disk 0: ", "Hard disk 1: "};
            const int d = int(item) - int(MenuItem::Drive0);
            join(t, kLabel[d], driveEmpty(d) ? "(empty)" : driveName_[d]);
            break;
        }
        case MenuItem::Eject: {
            char what[16];
            driveLabel(ejectDrive_, what, sizeof what);
            snprintf(t, kMenuCols + 1, "Eject %s  (<- ->)", what);
            break;
        }
        case MenuItem::NewBlank: strcpy(t, blankDrive_ ? "New blank disk in drive 1  (<- ->)" : "New blank disk in drive 0  (<- ->)"); break;
        case MenuItem::Joystick: join(t, "Joystick: ", settings_.joyLeft ? "Left" : "Right"); break;
        case MenuItem::Keyboard: join(t, "Keyboard: ", settings_.positional ? "Positional" : "Symbol"); break;
        case MenuItem::Monitor:  join(t, "Monitor: ", settings_.composite ? "Composite" : "RGB"); break;
        case MenuItem::Artifact: join(t, "Artifact: ", kArtifact[settings_.artifact]); break;
        case MenuItem::Memory:
            join(t, "Memory: ", settings_.ram2M == ram2MApplied_ ? (settings_.ram2M ? "2M" : "512K")
                                : settings_.ram2M ? "2M  (Enter: hard reset)" : "512K  (Enter: hard reset)");
            break;
        case MenuItem::Cpu:
            join(t, "CPU: ", settings_.cpu6309 == cpu6309Applied_ ? (settings_.cpu6309 ? "6309" : "6809")
                             : settings_.cpu6309 ? "6309  (Enter: hard reset)" : "6809  (Enter: hard reset)");
            break;
        case MenuItem::SoftReset: strcpy(t, "Soft reset"); break;
        case MenuItem::HardReset: strcpy(t, "Hard reset"); break;
        case MenuItem::Perf:     join(t, "Perf overlay: ", settings_.perfOn ? "On" : "Off"); break;
        default:                 t[0] = 0; break;
        }
    }

    // "drive 0" or "hard disk 1".
    static void driveLabel(int d, char* out, size_t size)
    {
        if (d >= kMenuHardDisk0) snprintf(out, size, "hard disk %d", d - kMenuHardDisk0);
        else snprintf(out, size, "drive %d", d);
    }

    void renderMain(uint8_t* cells) const
    {
        char t[kMenuCols + 1];
        putRow(cells, 0, "CoCo 3 menu");
        putRow(cells, 1, "");
        for (int i = 0; i < kItems; i++) {
            itemText(MenuItem(i), t);
            putRow(cells, kFirstItemRow + i, t, i == cursor_);
        }
        for (int r = kFirstItemRow + kItems; r < kStatusRow; r++) putRow(cells, r, "");
        putRow(cells, kStatusRow, status_);
        putRow(cells, kNoteRow, "");
        putRow(cells, kHelpRow, "Up Down Enter <- ->   Esc or F3 close");
    }

    void renderList(uint8_t* cells) const
    {
        char t[kMenuCols + 1];
        const int n = list_.size();
        if (drive_ >= kMenuHardDisk0) snprintf(t, sizeof t, "Hard disk %d: pick a .vhd", drive_ - kMenuHardDisk0);
        else snprintf(t, sizeof t, "Drive %d: pick a disk", drive_);
        char pos[16];
        snprintf(pos, sizeof pos, "%d/%d", n ? listCursor_ + 1 : 0, n);
        size_t len = strlen(t);
        while (len < kMenuCols - strlen(pos)) t[len++] = ' ';
        strcpy(t + len, pos);
        putRow(cells, 0, t);
        menuShortFolder(folder_, t);
        putRow(cells, kFolderRow, t);
        for (int r = 0; r < kMenuListRows; r++) {
            const int i = listTop_ + r;
            if (i < n) {
                menuDisplayName(list_.name(i), t);
                if (list_.kind(i) == FolderList::Kind::Folder) strcat(t, "/");
                putRow(cells, kFirstListRow + r, t, i == listCursor_);
            } else {
                putRow(cells, kFirstListRow + r, "");
            }
        }
        const bool empty = n == 0 || (n == 1 && list_.kind(0) == FolderList::Kind::Up);
        putRow(cells, kNoteRow, status_[0] ? status_ : list_.full() ? "List full: not every disk is shown"
                                         : empty ? (drive_ >= kMenuHardDisk0 ? "No .vhd files or folders here"
                                                                             : "No .dsk files or folders here") : "");
        putRow(cells, kHelpRow, "Up Down PgUp PgDn Enter   Esc back");
    }

    FolderList list_;
    MenuSettings settings_;
    int cursor_ = 0, drive_ = 0, blankDrive_ = 0, ejectDrive_ = 0;
    bool inList_ = false;
    bool ram2MApplied_ = false;            // what the machine has: settings_.ram2M is the row's choice
    bool cpu6309Applied_ = false;          // and the same for settings_.cpu6309
    int listCursor_ = 0, listTop_ = 0;
    char folder_[kMenuPathSize] = "/coco/";
    char cameFrom_[kMenuPathSize] = {};    // a name in the new folder to put the cursor on
    char driveName_[kMenuDrives][kMenuNameCols + 1] = {};
    char status_[kMenuCols + 1] = {};
};
