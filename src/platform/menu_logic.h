// license:BSD-3-Clause
// copyright-holders:reyco
// The part of the F3 menu that knows nothing of the board, so the native tests can run it:
// listing the disks, what each key does, what the screen says. menu.cpp does the rest.
#pragma once
#include <dirent.h>
#include <strings.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

constexpr int kMenuCols = 40, kMenuRows = 20;   // the overlay's, checked in menu.cpp
constexpr int kMenuNameCols = 36;
constexpr int kMenuListRows = kMenuRows - 3;    // title, then these, then a note and the help
// The list costs 24 bytes a name, and about 17 plus its length more for a name over 15
// characters, from an internal heap with under 30 KB free. See docs/perf.md. Past this the
// list stops and the screen says so; nothing else limits what is on the card.
constexpr size_t kMenuMaxDisks = 256;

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

// Ends .dsk in any case. Starting with a dot is what a Mac leaves next to the real one.
inline bool menuIsDiskName(const char* name)
{
    const size_t n = strlen(name);
    return n > 4 && name[0] != '.' && strcasecmp(name + n - 4, ".dsk") == 0;
}

inline bool menuNameLess(const std::string& a, const std::string& b)
{
    const int c = strcasecmp(a.c_str(), b.c_str());
    return c != 0 ? c < 0 : a < b;
}

// The heap a name costs beyond its place in the vector: none if it fits in the string
// itself, otherwise the block and the allocator's overhead.
inline size_t menuNameHeapCost(size_t len)
{
    return len < sizeof(std::string) - sizeof(char*) - sizeof(size_t) ? 0 : len + 1 + 16;
}

// The .dsk files directly in dir, no trailing slash wanted, sorted ignoring case. Stops once
// it holds maxEntries, or when the next name would overdraw *heapBudget, which it
// reduces. Returns false if it stopped with more to come.
inline bool listDisks(const char* dir, std::vector<std::string>& out, size_t maxEntries = kMenuMaxDisks,
                      size_t* heapBudget = nullptr)
{
    out.clear();
    DIR* d = opendir(dir);
    if (!d) return true;
    bool all = true;
    while (dirent* e = readdir(d)) {
        if (e->d_type == DT_DIR || !menuIsDiskName(e->d_name)) continue;
        const size_t cost = menuNameHeapCost(strlen(e->d_name));
        if (out.size() >= maxEntries || (heapBudget && cost > *heapBudget)) {
            all = false;
            break;
        }
        if (heapBudget) *heapBudget -= cost;
        out.emplace_back(e->d_name);
    }
    closedir(d);
    std::sort(out.begin(), out.end(), menuNameLess);
    return all;
}

// What two folders hold, in one order. The first folder is read first and so is the one
// that fits if the limit is reached.
class DiskList {
public:
    bool load(const char* first, const char* second, size_t maxEntries = kMenuMaxDisks, size_t heapBudget = SIZE_MAX)
    {
        clear();
        bool all = listDisks(first, names_[0], maxEntries, &heapBudget);
        all = listDisks(second, names_[1], maxEntries - names_[0].size(), &heapBudget) && all;
        order_.reserve(names_[0].size() + names_[1].size());
        size_t a = 0, b = 0;
        while (a < names_[0].size() || b < names_[1].size()) {
            const bool takeA = b == names_[1].size() ||
                               (a < names_[0].size() && !menuNameLess(names_[1][b], names_[0][a]));
            order_.push_back(takeA ? uint16_t(a++) : uint16_t(kSecond | b++));
        }
        full_ = !all;
        return all;
    }

    void clear()
    {
        std::vector<std::string>().swap(names_[0]);
        std::vector<std::string>().swap(names_[1]);
        std::vector<uint16_t>().swap(order_);
        full_ = false;
    }

    int size() const { return int(order_.size()); }
    bool full() const { return full_; }             // there was more than this holds
    int folder(int i) const { return (order_[i] & kSecond) ? 1 : 0; }
    const char* name(int i) const { return names_[folder(i)][order_[i] & ~kSecond].c_str(); }
    size_t capacity() const { return names_[0].capacity() + names_[1].capacity() + order_.capacity(); }

private:
    static constexpr uint16_t kSecond = 0x8000;
    std::vector<std::string> names_[2];
    std::vector<uint16_t> order_;
    bool full_ = false;
};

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
enum class MenuItem : uint8_t { Drive0, Drive1, Eject0, Eject1, NewBlank, Joystick, Keyboard, Monitor, Artifact,
                                SoftReset, HardReset, Perf, Count };

// What a key leaves for the caller to do. settings() already shows the new state.
enum class MenuAct : uint8_t { None, Close, ListDisks, CloseList, Mount, Eject, NewBlank, Joystick, Keyboard, Monitor,
                               Artifact, Perf, SoftReset, HardReset };

struct MenuSettings {
    bool joyLeft = false, positional = false, composite = false, perfOn = false;
    uint8_t artifact = 0;       // 0 off, 1 A, 2 B: as setArtifactMode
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

    DiskList& list() { return list_; }
    int listCursor() const { return listCursor_; }
    int actDrive() const { return drive_; }             // of the last ListDisks, Mount, Eject or NewBlank
    const MenuSettings& settings() const { return settings_; }
    void setPerfOn(bool on) { settings_.perfOn = on; }

    // name null or empty: nothing in the drive. folder as DiskList's.
    void setDrive(int d, const char* name, int folder)
    {
        if (name) menuDisplayName(name, driveName_[d]);
        else driveName_[d][0] = 0;
        driveFolder_[d] = folder;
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
    static constexpr int kFirstItemRow = 2, kStatusRow = 17, kHelpRow = 19;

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
            drive_ = item == MenuItem::Drive1 ? 1 : 0;
            return MenuAct::ListDisks;
        case MenuItem::Eject0:
        case MenuItem::Eject1:
            drive_ = item == MenuItem::Eject1 ? 1 : 0;
            if (driveEmpty(drive_)) {
                setStatus(drive_ ? "Drive 1 is empty" : "Drive 0 is empty");
                return MenuAct::None;
            }
            return MenuAct::Eject;
        case MenuItem::NewBlank:
            drive_ = blankDrive_;
            return MenuAct::NewBlank;
        case MenuItem::SoftReset: return MenuAct::SoftReset;
        case MenuItem::HardReset: return MenuAct::HardReset;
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
        case MenuItem::Perf:
            settings_.perfOn = !settings_.perfOn;
            return MenuAct::Perf;
        default:
            return MenuAct::None;
        }
    }

    MenuAct listKey(MenuKey k)
    {
        const int last = list_.size() - 1;
        int c = listCursor_;
        switch (k) {
        case MenuKey::Up:       c--; break;
        case MenuKey::Down:     c++; break;
        case MenuKey::PageUp:   c -= kMenuListRows; break;
        case MenuKey::PageDown: c += kMenuListRows; break;
        case MenuKey::Home:     c = 0; break;
        case MenuKey::End:      c = last; break;
        case MenuKey::Esc:      return MenuAct::CloseList;
        case MenuKey::Enter:    return last >= 0 ? MenuAct::Mount : MenuAct::None;
        default:                return MenuAct::None;
        }
        listCursor_ = std::max(0, std::min(c, last));
        if (listCursor_ < listTop_) listTop_ = listCursor_;
        if (listCursor_ >= listTop_ + kMenuListRows) listTop_ = listCursor_ - kMenuListRows + 1;
        return MenuAct::None;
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

    // Right-hand column, for a name from the second folder.
    static void tagRow(char* out, int folder)
    {
        size_t n = strlen(out);
        while (n < size_t(kMenuCols)) out[n++] = ' ';
        out[kMenuCols - 1] = folder ? 'D' : ' ';
        out[kMenuCols] = 0;
    }

    void itemText(MenuItem item, char* t) const
    {
        static const char* const kArtifact[3] = {"Off", "A", "B"};
        switch (item) {
        case MenuItem::Drive0:
        case MenuItem::Drive1: {
            const int d = item == MenuItem::Drive1 ? 1 : 0;
            join(t, d ? "1: " : "0: ", driveEmpty(d) ? "(empty)" : driveName_[d]);
            if (!driveEmpty(d)) tagRow(t, driveFolder_[d]);
            break;
        }
        case MenuItem::Eject0:   strcpy(t, "Eject drive 0"); break;
        case MenuItem::Eject1:   strcpy(t, "Eject drive 1"); break;
        case MenuItem::NewBlank: strcpy(t, blankDrive_ ? "New blank disk in drive 1  (<- ->)" : "New blank disk in drive 0  (<- ->)"); break;
        case MenuItem::Joystick: join(t, "Joystick: ", settings_.joyLeft ? "Left" : "Right"); break;
        case MenuItem::Keyboard: join(t, "Keyboard: ", settings_.positional ? "Positional" : "Symbol"); break;
        case MenuItem::Monitor:  join(t, "Monitor: ", settings_.composite ? "Composite" : "RGB"); break;
        case MenuItem::Artifact: join(t, "Artifact: ", kArtifact[settings_.artifact]); break;
        case MenuItem::SoftReset: strcpy(t, "Soft reset"); break;
        case MenuItem::HardReset: strcpy(t, "Hard reset"); break;
        case MenuItem::Perf:     join(t, "Perf overlay: ", settings_.perfOn ? "On" : "Off"); break;
        default:                 t[0] = 0; break;
        }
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
        putRow(cells, kStatusRow + 1, driveFolder_[0] || driveFolder_[1] ? "D = /coco/disks/, others /coco/" : "");
        putRow(cells, kHelpRow, "Up Down Enter <- ->   Esc or F3 close");
    }

    void renderList(uint8_t* cells) const
    {
        char t[kMenuCols + 1];
        const int n = list_.size();
        snprintf(t, sizeof t, "Drive %d: pick a disk", drive_);
        char pos[16];
        snprintf(pos, sizeof pos, "%d/%d", n ? listCursor_ + 1 : 0, n);
        size_t len = strlen(t);
        while (len < kMenuCols - strlen(pos)) t[len++] = ' ';
        strcpy(t + len, pos);
        putRow(cells, 0, t);
        for (int r = 0; r < kMenuListRows; r++) {
            const int i = listTop_ + r;
            if (i < n) {
                menuDisplayName(list_.name(i), t);
                tagRow(t, list_.folder(i));
                putRow(cells, 1 + r, t, i == listCursor_);
            } else {
                putRow(cells, 1 + r, !n && r == 0 ? "No .dsk files in /coco/ or /coco/disks/" : "");
            }
        }
        putRow(cells, kMenuListRows + 1, list_.full() ? "List full: not every disk is shown" : "D = /coco/disks/, others /coco/");
        putRow(cells, kHelpRow, "Up Down PgUp PgDn Enter   Esc back");
    }

    DiskList list_;
    MenuSettings settings_;
    int cursor_ = 0, drive_ = 0, blankDrive_ = 0;
    bool inList_ = false;
    int listCursor_ = 0, listTop_ = 0;
    char driveName_[2][kMenuNameCols + 1] = {};
    int driveFolder_[2] = {};
    char status_[kMenuCols + 1] = {};
};
