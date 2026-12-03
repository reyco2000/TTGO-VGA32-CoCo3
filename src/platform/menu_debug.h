// license:BSD-3-Clause
// copyright-holders:reyco
// The F3 menu's Debug screen (Task 54): a port of src/supervisor/sv_debug.cpp of
// TTGO-VGA32-COCO (same author, relicensed BSD-3-Clause here). Three pages, Left/Right
// between them as there: Status (the CPU and the GIME), Memory (128 bytes as the CPU sees
// them) and Dump RAM to SD (two hex-text files). The source's RS-232 page is not here: this
// machine has no ACIA. As the source, each page's frame is painted once and only its text
// is written again after that (sv_debug_invalidate), so typing an address does not flicker;
// now only the lines that changed, on the Midnight window (STYLE_GUIDE 7.5): the page's name
// in the header, its keys in the key bar, labels dim, values text, changed values accent; the
// Memory page as a table of outlined cells, of which a new read repaints only those that change.
//
// What it knows nothing of: the machine and the card. menu.cpp reads the machine on core 1
// (the same request slot as /api/registers and /api/mem) into DebugState and DebugWindow,
// writes the files with HexDumpFile, and tells this what it did with DumpView.
//
// No Arduino or ESP headers: the host tests build it.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "emu/cpu6809.h"
#include "platform/menu_draw.h"
#include "platform/menu_keys.h"

enum class DebugPage : uint8_t { Status, Memory, DumpRam, Count };

// The Memory page's window: 8 rows of 16 bytes.
constexpr int kDbgDumpCols = 16, kDbgDumpRows = 8, kDbgDumpBytes = kDbgDumpCols * kDbgDumpRows;

// The Status page's snapshot, taken on core 1.
struct DebugState {
    emu::Regs6809 r{};
    bool hd6309 = false;
    uint8_t gime[16] = {};      // $FF90-$FF9F
    uint8_t mmu[16] = {};       // $FFA0-$FFAF: task 0's 8, then task 1's
    uint8_t palette[16] = {};   // $FFB0-$FFBF
    uint64_t cycles = 0;        // as /api/registers
};

// The Memory page's 128 bytes from addr, as the CPU sees them (the MMU applied). unread has
// a bit a byte (bit i of row r: byte r * 16 + i) for those not read: the I/O page
// $FF00-$FFDF, whose reads act on the chips (Coco3::peek).
struct DebugWindow {
    uint16_t addr = 0;
    uint8_t bytes[kDbgDumpBytes] = {};
    uint16_t unread[kDbgDumpRows] = {};
};

// --- pure formatting (sv_debug.cpp) -----------------------------------------------

// A key's hex digit, typed into the address: shifted in from the right, the top one out
// (sv_debug_on_key's rolling entry).
inline uint16_t dbgRollAddr(uint16_t addr, int nibble) { return uint16_t(addr << 4 | (nibble & 15)); }

// dump_render's row: "AAAA: " then 8 bytes, a gap, 8 bytes; "--" for a byte not read.
// out holds 56 characters and the NUL. (The screen draws the bytes in a table since Task 65c;
// this stays the source's row as text.)
constexpr int kDbgRowChars = 55;
inline int dbgScreenRow(char* out, size_t cap, uint16_t addr, const uint8_t* b, uint16_t unread)
{
    int n = snprintf(out, cap, "%04X: ", unsigned(addr));
    for (int i = 0; i < 16 && n + 4 < int(cap); i++) {
        if (unread & (1u << i)) n += snprintf(out + n, cap - n, "-- ");
        else n += snprintf(out + n, cap - n, "%02X ", unsigned(b[i]));
        if (i == 7) out[n++] = ' ';
    }
    while (n > 0 && out[n - 1] == ' ') n--;     // no trailing blank
    out[n] = 0;
    return n;
}

// fmt_hex_line: one 16-byte line of the dump files and of the serial dump, a digits-wide
// address (4 for the CPU's 64K, 5 up to 1 MB, 6 for 2 MB), the bytes, the ASCII between
// bars, a newline. A byte not read is "--" and a '.' there. out holds kDbgLineMax.
constexpr int kDbgLineMax = 80;
inline int dbgHexLine(char* out, uint32_t addr, const uint8_t* b, uint16_t unread, int digits)
{
    int p = snprintf(out, kDbgLineMax, "%0*X: ", digits, unsigned(addr));
    char ascii[17];
    for (int i = 0; i < 16; i++) {
        if (unread & (1u << i)) {
            memcpy(out + p, "-- ", 3);
            ascii[i] = '.';
        } else {
            static const char kHex[] = "0123456789ABCDEF";
            out[p] = kHex[b[i] >> 4];
            out[p + 1] = kHex[b[i] & 15];
            out[p + 2] = ' ';
            ascii[i] = b[i] >= 0x20 && b[i] < 0x7F ? char(b[i]) : '.';
        }
        p += 3;
    }
    ascii[16] = 0;
    p += snprintf(out + p, kDbgLineMax - p, "|%s|\n", ascii);
    return p;
}

// perform_dump's address width for a RAM of size bytes.
inline int dbgRamDigits(uint32_t size) { return size > 0x100000 ? 6 : size > 0x10000 ? 5 : 4; }

// The Status page's lines, for the screen and for Serial: kDbgStatusHeadCpu and
// kDbgStatusHeadGime are headings, the rest data. Up to 60 characters each.
enum : int {
    kDbgStatusHeadCpu, kDbgStatusPc, kDbgStatusX, kDbgStatusCc, kDbgStatusCycles,
    kDbgStatusHeadGime, kDbgStatusFf90, kDbgStatusMode, kDbgStatusTask0, kDbgStatusTask1,
    kDbgStatusLines
};
constexpr int kDbgCols = 60;
inline void dbgStatusLine(const DebugState& s, int i, char* out, size_t cap)
{
    const emu::Regs6809& r = s.r;
    char ext[16] = "";
    out[0] = 0;
    switch (i) {
    case kDbgStatusHeadCpu:
        snprintf(out, cap, "%s", s.hd6309 ? "CPU Registers (HD6309)" : "CPU Registers (MC6809)");
        break;
    case kDbgStatusPc:
        // An HD6309 adds W, V and MD at the end of the three register lines.
        if (s.hd6309) snprintf(ext, sizeof ext, "  W=%04X", unsigned(r.w));
        snprintf(out, cap, "PC=%04X  S=%04X  U=%04X%s", unsigned(r.pc), unsigned(r.s), unsigned(r.u), ext);
        break;
    case kDbgStatusX:
        if (s.hd6309) snprintf(ext, sizeof ext, "  V=%04X", unsigned(r.v));
        snprintf(out, cap, " X=%04X  Y=%04X  A=%02X  B=%02X%s", unsigned(r.x), unsigned(r.y), unsigned(r.a),
                 unsigned(r.b), ext);
        break;
    case kDbgStatusCc: {
        if (s.hd6309) snprintf(ext, sizeof ext, "  MD=%02X %s", unsigned(r.md), (r.md & 1) ? "native" : "emulation");
        char f[9];
        static const char kFlags[] = "EFHINZVC";
        for (int b = 0; b < 8; b++) f[b] = (r.cc & (0x80 >> b)) ? kFlags[b] : '-';
        f[8] = 0;
        snprintf(out, cap, "DP=%02X  CC=%02X [%s]%s", unsigned(r.dp), unsigned(r.cc), f, ext);
        break;
    }
    case kDbgStatusCycles:
        snprintf(out, cap, "Cycles=%llu", (unsigned long long)s.cycles);
        break;
    case kDbgStatusHeadGime:
        snprintf(out, cap, "GIME State");
        break;
    case kDbgStatusFf90: {
        int n = snprintf(out, cap, "FF90:");
        for (int b = 0; b < 16 && n + 4 < int(cap); b++) n += snprintf(out + n, cap - n, b == 8 ? "  %02X" : " %02X", s.gime[b]);
        break;
    }
    case kDbgStatusMode: {
        // FF90 bit 6 MMU on, FF91 bit 0 the task; FF98 the video mode, FF99 the resolution,
        // FF9D:FF9E the vertical offset (x8, a physical address).
        const uint32_t voff = (uint32_t(s.gime[13]) << 8 | s.gime[14]) << 3;
        snprintf(out, cap, "MMU %s  Task %d  VMODE=%02X  VRES=%02X  VOFF=%05X", (s.gime[0] & 0x40) ? "On" : "Off",
                 s.gime[1] & 1, s.gime[8], s.gime[9], unsigned(voff));
        break;
    }
    case kDbgStatusTask0:
    case kDbgStatusTask1: {
        const int t = i - kDbgStatusTask0;
        int n = snprintf(out, cap, "Task %d FF%02X:", t, 0xA0 + t * 8);
        for (int b = 0; b < 8 && n + 4 < int(cap); b++) n += snprintf(out + n, cap - n, " %02X", s.mmu[t * 8 + b]);
        if ((s.gime[1] & 1) == t && n + 4 < int(cap)) snprintf(out + n, cap - n, "  <");
        break;
    }
    default:
        break;
    }
}

// --- Dump RAM to SD ---------------------------------------------------------------

// dump_default_name: DUMP001 to DUMP999, the first with neither of its files on the card
// (exists(name) with "-CPU.txt" or "-RAM.txt" appended), so a dump never overwrites one.
// False when they are all taken.
constexpr size_t kDbgDumpNameSize = 8;      // DUMPnnn and the NUL
template<class Exists>
bool dbgDumpName(Exists exists, char name[kDbgDumpNameSize])
{
    char file[24];
    for (int n = 1; n <= 999; n++) {
        snprintf(name, kDbgDumpNameSize, "DUMP%03d", n);
        snprintf(file, sizeof file, "%s-CPU.txt", name);
        if (exists(file)) continue;
        snprintf(file, sizeof file, "%s-RAM.txt", name);
        if (!exists(file)) return true;
    }
    name[0] = 0;
    return false;
}

// One dump file, written through a buffer (perform_dump's 4 KB batches), under a temporary
// name: commit renames it into place once it is whole, abandon removes it. So a write that
// fails or a dump cancelled leaves no half file (as sd_config.cpp's saves).
class HexDumpFile {
public:
    ~HexDumpFile() { close(); }
    bool open(const char* tmpPath, char* buf, size_t cap)
    {
        close();
        buf_ = buf;
        cap_ = cap;
        len_ = 0;
        written_ = 0;
        failed_ = false;
        f_ = fopen(tmpPath, "wb");
        if (f_) setvbuf(f_, nullptr, _IONBF, 0);    // buf is the buffer: no second one from the heap
        return f_ != nullptr;
    }
    bool isOpen() const { return f_ != nullptr; }
    // n bytes (a multiple of 16) from addr, a line each 16; unread as DebugWindow's, a word a
    // line, or null for none. False once a write has failed.
    bool lines(uint32_t addr, const uint8_t* b, const uint16_t* unread, uint32_t n, int digits)
    {
        if (!f_ || failed_) return false;
        char line[kDbgLineMax];
        for (uint32_t off = 0; off + 16 <= n; off += 16) {
            const int ll = dbgHexLine(line, addr + off, b + off, unread ? unread[off / 16] : 0, digits);
            if (len_ + size_t(ll) > cap_ && !flush()) return false;
            memcpy(buf_ + len_, line, size_t(ll));
            len_ += size_t(ll);
        }
        return true;
    }
    // The bytes the file has, buffered ones included.
    uint64_t size() const { return written_ + len_; }
    // The rest written, the file closed and renamed to finalPath. False, and the temporary
    // file removed, on any failure.
    bool commit(const char* tmpPath, const char* finalPath)
    {
        bool ok = f_ && !failed_ && flush();
        if (f_) ok = fclose(f_) == 0 && ok;
        f_ = nullptr;
        // FAT's rename does not overwrite: dbgDumpName picked a name with no file.
        renameFailed_ = false;
        if (ok) {
            ok = rename(tmpPath, finalPath) == 0;
            renameFailed_ = !ok;
        }
        if (!ok) remove(tmpPath);
        return ok;
    }
    // After a false commit: the file was whole and closed, and only the rename failed.
    bool renameFailed() const { return renameFailed_; }
    void abandon(const char* tmpPath)
    {
        close();
        remove(tmpPath);
    }

private:
    bool flush()
    {
        if (len_ && fwrite(buf_, 1, len_, f_) != len_) failed_ = true;
        written_ += len_;
        len_ = 0;
        return !failed_;
    }
    void close()
    {
        if (f_) fclose(f_);
        f_ = nullptr;
    }

    FILE* f_ = nullptr;
    char* buf_ = nullptr;
    size_t cap_ = 0, len_ = 0;
    uint64_t written_ = 0;
    bool failed_ = false;
    bool renameFailed_ = false;
};

// A reset during a dump (soft or hard, from the menu, /api/reset, /api/machine, Ctrl+F12:
// anything core 1 services) would leave files from two machine states: the dump cancels.
// start is the reset count when the dump began; hardPending is a reset asked for or under way
// and not yet done.
struct DbgResetWatch {
    uint32_t start = 0;
    bool hit(uint32_t now, bool hardPending) const { return now != start || hardPending; }
};

// Every cancel's cleanup (Esc, F3, any reset): the file being written goes, and the finished CPU file (cpuFinal, or
// null when there is none) with it, so the card never keeps half a dump.
inline void dbgDumpDiscard(HexDumpFile& f, const char* tmpPath, const char* cpuFinal)
{
    f.abandon(tmpPath);
    if (cpuFinal) remove(cpuFinal);
}

// Where a dump is, as menu.cpp tells the page. The files: 0 the CPU's 64K, 1 the RAM.
enum class DumpPhase : uint8_t { Idle, Running, Done, Failed, Cancelled };
struct DumpView {
    DumpPhase phase = DumpPhase::Idle;
    char name[kDbgDumpNameSize] = "";   // DUMPnnn; "" when none is free or the card can't say
    uint32_t ramKB = 512;               // the RAM the machine runs
    uint8_t file = 0;                   // Running: the file being written
    uint32_t done = 0, total = 0;       // Running: bytes of memory dumped, of both files
    long kb[2] = {-1, -1};              // the files' sizes in KB once saved, else -1
    bool card = true;                   // Idle: false when the SD card is not there
    char error[41] = "";                // Failed or Cancelled: why
};
// The folder on the volume.
constexpr const char* kDbgDumpDir = "/coco/dumps/";
constexpr int kDbgNoteCols = 40;      // the status line

// --- the screen ---------------------------------------------------------------------

// How a Status or Memory line is coloured (STYLE_GUIDE 7.5: labels dim, values text, changes
// accent): each character's class. A line is segments split by two or more spaces; in each, the
// label runs through its first '=' or ':' ("PC=", "FF90:", "Task 0 FFA8:"), or, with neither,
// is its first word when that starts with a letter and is not hex ("MMU", "Task"); the rest is
// the value. A "--" byte (not read) is Missing. Spaces are Value: they have no colour.
enum : uint8_t { kDbgLabel, kDbgValue, kDbgMissing };
inline bool dbgHexChar(char ch) { return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F'); }
inline void dbgClassify(const char* s, uint8_t* cls, int n)
{
    int i = 0;
    while (i < n) {
        while (i < n && s[i] == ' ') cls[i++] = kDbgValue;
        if (i >= n) break;
        int e = i;
        while (e < n && !(s[e] == ' ' && (e + 1 >= n || s[e + 1] == ' '))) e++;
        int l = i;
        while (l < e && s[l] != '=' && s[l] != ':') l++;
        if (l < e) {
            l++;
        } else {
            const bool letter = (s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= 'a' && s[i] <= 'z');
            bool hex = true;
            for (l = i; l < e && s[l] != ' '; l++) hex = hex && dbgHexChar(s[l]);
            if (!letter || hex) l = i;
        }
        for (int k = i; k < e; k++) cls[k] = k < l ? kDbgLabel : kDbgValue;
        for (int k = l; k + 1 < e; k++)
            if (s[k] == '-' && s[k + 1] == '-' && (k == l || s[k - 1] == ' ') && (k + 2 >= e || s[k + 2] == ' '))
                cls[k] = cls[k + 1] = kDbgMissing;
        i = e;
    }
}

// The Debug screen's keys and painting. MenuModel owns one and gives it the keys while it
// is on show; back() says Esc asked for the main menu.
class DebugScreen {
public:
    enum class Act : uint8_t { None, Back, Read, Print, DumpStart, DumpCancel };

    // From the Debug tile: the page and the address it was left on, painted whole.
    void open()
    {
        invalidate();
        note_[0] = 0;
        noteError_ = false;
    }
    void invalidate() { frame_ = -1; }

    // Read: the page wants a fresh DebugState, DebugWindow (at addr()) or DumpView.
    // Print: Enter on Status or Memory, to Serial. DumpStart and DumpCancel: Enter and Esc on
    // the dump page. Back: Esc anywhere else.
    Act key(MenuKey k)
    {
        const bool running = dump_.phase == DumpPhase::Running;
        if (running) return k == MenuKey::Esc ? Act::DumpCancel : Act::None;   // the page waits
        switch (k) {
        case MenuKey::Left:
            page_ = page_ == 0 ? int(DebugPage::Count) - 1 : page_ - 1;
            note_[0] = 0;
            return Act::Read;
        case MenuKey::Right:
            page_ = (page_ + 1) % int(DebugPage::Count);
            note_[0] = 0;
            return Act::Read;
        case MenuKey::Esc:
            return Act::Back;
        case MenuKey::Enter:
            if (page() == DebugPage::DumpRam)       // menu.cpp names it, or says why not
                return dump_.card || dump_.phase == DumpPhase::Running ? Act::DumpStart : Act::None;
            return Act::Print;
        default:
            break;
        }
        if (page() != DebugPage::Memory) return Act::None;
        if (k == MenuKey::Up || k == MenuKey::PageUp) {
            addr_ = uint16_t(addr_ - kDbgDumpBytes);
            return Act::Read;
        }
        if (k == MenuKey::Down || k == MenuKey::PageDown) {
            addr_ = uint16_t(addr_ + kDbgDumpBytes);
            return Act::Read;
        }
        const int h = menuKeyHex(k);
        if (h < 0) return Act::None;
        addr_ = dbgRollAddr(addr_, h);
        return Act::Read;
    }

    DebugPage page() const { return DebugPage(page_); }
    uint16_t addr() const { return addr_; }
    const DumpView& dump() const { return dump_; }
    void setState(const DebugState& s)
    {
        state_ = s;
        stateNew_ = true;
    }
    void setWindow(const DebugWindow& w)
    {
        window_ = w;
        windowNew_ = true;
    }
    void setDump(const DumpView& d)
    {
        dump_ = d;
        dumpNew_ = true;
    }
    // A line under the page (the status line): "Sent to Serial", say, or an error (MC_ERROR).
    // Gone at a page change.
    void setNote(const char* text, bool error = false)
    {
        snprintf(note_, sizeof note_, "%s", text ? text : "");
        noteError_ = error;
    }

    // The page's frame is not on show: MenuModel paints the window around ui_body_rect() and the
    // status line, with title() in the header and keys() in the key bar, before render().
    bool frameStale() const { return frame_ != frameKey(); }
    const char* title() const
    {
        switch (page()) {
        case DebugPage::Status: return "CPU / GIME Status";
        case DebugPage::Memory: return "Memory Hex Dump";
        default:                return "Dump RAM to SD";
        }
    }
    // Today's hint keys as keycaps (STYLE_GUIDE 5.5). Returns how many, at most kKeysMax.
    static constexpr int kKeysMax = 5;
    int keys(menudraw::UiKey* out) const
    {
        using menudraw::UiKey;
        static constexpr UiKey kStatus[4] = {{"\x1b\x1a", "Page"}, {"ENTER", "To serial"}, {"ESC", "Back"}, {"F3", "Exit"}};
        static constexpr UiKey kMemory[5] = {
            {"\x1b\x1a", "Page"}, {"\x18\x19", "Scroll"}, {"0-F", "Address"}, {"ENTER", "To serial"}, {"ESC", "Back"}};
        static constexpr UiKey kIdle[4] = {{"\x1b\x1a", "Page"}, {"ENTER", "Save"}, {"ESC", "Back"}, {"F3", "Exit"}};
        static constexpr UiKey kRunning[1] = {{"ESC", "Cancel"}};
        static constexpr UiKey kAfter[4] = {{"\x1b\x1a", "Page"}, {"ENTER", "Save another"}, {"ESC", "Back"}, {"F3", "Exit"}};
        const UiKey* k = kAfter;
        int n = 4;
        if (page() == DebugPage::Status) k = kStatus;
        else if (page() == DebugPage::Memory) k = kMemory, n = 5;
        else if (dump_.phase == DumpPhase::Idle) k = kIdle;
        else if (dump_.phase == DumpPhase::Running) k = kRunning, n = 1;
        for (int i = 0; i < n; i++) out[i] = k[i];
        return n;
    }

    // The page: whole after a new frame (ui_body_rect(), each pixel once), then only what a new
    // snapshot, address or dump step changed; the note on the status line when it changes.
    template<class C>
    void render(C& c)
    {
        using namespace menudraw;
        const bool full = frameStale();
        if (full) {
            frame_ = frameKey();
            drawnPct_ = -1;
            drawnFile_ = -1;
            drawnNote_[0] = 1;     // not a string the note can be
            UiRect holes[kLinesMax];
            const int n = layout(holes);
            ui_fill(c, ui_body_rect(), theme().win, holes, n);
        }
        switch (page()) {
        case DebugPage::Status: paintStatus(c, full); break;
        case DebugPage::Memory: paintMemory(c, full); break;
        default:                paintDump(c, full); break;
        }
        if (strcmp(drawnNote_, note_) != 0) {
            ui_status_line(c, note_, noteError_ ? int(MC_ERROR) : -1);
            snprintf(drawnNote_, sizeof drawnNote_, "%s", note_);
        }
    }

    // The screen's layout, for the tests: sv_debug.cpp's, under the Midnight header.
    static constexpr int kX = 80, kY = menudraw::UI_BODY_Y + 12, kLh = 10;
    // The Memory page (Task 65c): the address line at kY, then a table centred in the window: a
    // header row (+0 .. +F) and the 8 rows, an address column ($XXXX) and 16 byte cells. Every
    // cell has a 1-px rule on its top and left (the table's right and bottom edges close it):
    // the outer box, the address column's rule, the header's and every 4th byte's are card, the
    // rest a light grid in panel. A cell's 8x8 text sits 4 px in from its rules.
    static constexpr int kTabAddrW = 49, kTabCellW = 23, kTabRowH = 15;
    static constexpr int kTabW = kTabAddrW + kDbgDumpCols * kTabCellW + 1;
    static constexpr int kTabH = (kDbgDumpRows + 1) * kTabRowH + 1;
    static constexpr int kTabX = menudraw::UI_WX + (menudraw::UI_WW - kTabW) / 2, kTabY = kY + 16;
    // The address line: "Addr:", the field (7 cells), the reminder.
    static constexpr int kAddrCols = 6 + 7 + 20;
    // x of the rule left of byte column i (16: the table's right edge); y of the rule over row r
    // (-1: the header; kDbgDumpRows: the bottom edge).
    static constexpr int tabColX(int i) { return kTabX + kTabAddrW + i * kTabCellW; }
    static constexpr int tabRowY(int r) { return kTabY + (r + 1) * kTabRowH; }
    // Where a cell's text goes: byte column i (-1: the address, 5 cells; the header's "Addr" 4,
    // centred) of row r (-1: the header).
    static constexpr menudraw::UiRect tabText(int r, int i)
    {
        return i >= 0 ? menudraw::UiRect{tabColX(i) + 4, tabRowY(r) + 4, 16, 8}
               : r < 0 ? menudraw::UiRect{kTabX + 9, tabRowY(r) + 4, 32, 8}
                       : menudraw::UiRect{kTabX + 5, tabRowY(r) + 4, 40, 8};
    }
    static constexpr int kBarW = 400, kBarH = 12;
    static constexpr int kLinesMax = 12;
    // The dump page's lines start 4 lower; its bar is 46 under them, the percentage after it.
    static constexpr int kDumpY = kY + 4, kBarY = kDumpY + 46, kPctX = kX + kBarW + 8;

private:
    // The frame on show: a page, or the dump page in one of its phases (the keys change).
    int frameKey() const { return page() == DebugPage::DumpRam ? 16 + int(dump_.phase) : page_; }

    // Where the Status page's line i is.
    static int statusY(int i)
    {
        int y = kY + (i >= kDbgStatusHeadGime ? 4 : 0);
        for (int j = 0; j < i; j++) y += (j == kDbgStatusHeadCpu || j == kDbgStatusHeadGime) ? kLh + 2 : kLh;
        return y;
    }
    // The y of the dump page's text line i, in the phase on show.
    int dumpLineY(int i) const
    {
        static const int kIdle[6] = {0, 16, 26, 42, 52, 68}, kRun[3] = {0, 16, 26}, kEnd[4] = {0, 16, 26, 36};
        const int* t = dump_.phase == DumpPhase::Idle ? kIdle : dump_.phase == DumpPhase::Running ? kRun : kEnd;
        return kDumpY + t[i];
    }
    int dumpLines() const { return dump_.phase == DumpPhase::Idle ? 6 : dump_.phase == DumpPhase::Running ? 3 : 4; }
    // The page's text lines (each padded to its columns) and the bar: what render() paints whole
    // in the body's fill. Returns how many.
    int layout(menudraw::UiRect* out) const
    {
        int n = 0;
        switch (page()) {
        case DebugPage::Status:
            for (int i = 0; i < kDbgStatusLines; i++) out[n++] = {kX, statusY(i), kDbgCols * 8, 8};
            break;
        case DebugPage::Memory:
            out[n++] = {kTabX, kY, kAddrCols * 8, 8};
            out[n++] = {kTabX, kTabY, kTabW, kTabH};       // paintGrid's, with holes for the text
            break;
        default:
            for (int i = 0; i < dumpLines(); i++) out[n++] = {kX, dumpLineY(i), kDbgCols * 8, 8};
            if (dump_.phase == DumpPhase::Running) {
                out[n++] = {kX, kBarY, kBarW, kBarH};
                out[n++] = {kPctX, kBarY + 2, 4 * 8, 8};
            }
            break;
        }
        return n;
    }

    // One text line in fg on win, padded with spaces to cols, so it covers a longer one (dbg_text).
    template<class C>
    static void text(C& c, int x, int y, const char* s, uint16_t fg, int cols = kDbgCols)
    {
        char line[kDbgCols + 1];
        if (cols > kDbgCols) cols = kDbgCols;
        snprintf(line, sizeof line, "%-*s", cols, s);
        menudraw::ui_text_on(c, 1, line, x, y, fg, menudraw::theme().win, cols);
    }
    // A Status or Memory line padded to cols, coloured by dbgClassify: labels dim, values text,
    // Missing faint; with was, a value character that differs from was's is accent. Each run of a
    // colour is one text with its cells, so the line is written once. Returns whether any was.
    template<class C>
    static bool segLine(C& c, int x, int y, const char* s, const char* was, int cols)
    {
        using namespace menudraw;
        const MenuTheme& t = theme();
        char line[kDbgCols + 1];
        uint8_t cls[kDbgCols];
        snprintf(line, sizeof line, "%-*s", cols, s);
        dbgClassify(line, cls, cols);
        const int wn = was ? int(strlen(was)) : 0;
        bool any = false;
        const auto colour = [&](int i) -> uint16_t {
            if (cls[i] == kDbgLabel) return t.dim;
            if (cls[i] == kDbgMissing) return t.faint;
            if (was && line[i] != ' ' && (i >= wn || was[i] != line[i])) {
                any = true;
                return t.accent;
            }
            return t.text;
        };
        int i = 0;
        uint16_t run = colour(0);
        while (i < cols) {
            int e = i + 1;
            while (e < cols && (line[e] == ' ' || colour(e) == run)) e++;
            const char keep = line[e < cols ? e : cols];
            line[e < cols ? e : cols] = 0;
            ui_text_on(c, 1, line + i, x + i * 8, y, run, t.win);
            line[e < cols ? e : cols] = keep;
            i = e;
            if (i < cols) run = colour(i);
        }
        return any;
    }

    template<class C>
    void paintStatus(C& c, bool full)
    {
        using namespace menudraw;
        if (!full && !stateNew_) return;
        char now[kDbgCols + 8], was[kDbgCols + 8];
        for (int i = 0; i < kDbgStatusLines; i++) {
            const uint16_t bit = uint16_t(1u << i);
            const bool head = i == kDbgStatusHeadCpu || i == kDbgStatusHeadGime;
            dbgStatusLine(state_, i, now, sizeof now);
            was[0] = 0;
            if (!full) dbgStatusLine(drawnState_, i, was, sizeof was);
            const bool diff = !full && strcmp(now, was) != 0;
            if (!full && !diff && !(accented_ & bit)) continue;
            if (head) {
                text(c, kX, statusY(i), now, theme().faint);
                continue;
            }
            const bool any = segLine(c, kX, statusY(i), now, diff ? was : nullptr, kDbgCols);
            accented_ = any ? uint16_t(accented_ | bit) : uint16_t(accented_ & ~bit);
        }
        drawnState_ = state_;
        stateNew_ = false;
    }

    // The table's rules and the cells' padding, each pixel once, with holes for every cell's text
    // (painted after it). A rule row is card or panel across, card where a card column crosses it.
    template<class C>
    static void paintGrid(C& c)
    {
        using namespace menudraw;
        const MenuTheme& t = theme();
        const auto heavyCol = [](int i) { return i % 4 == 0; };     // 0, 4, 8, 12, 16 (the edge)
        for (int y = kTabY; y < kTabY + kTabH; y++) {
            const int rel = (y - kTabY) % kTabRowH, r = (y - kTabY) / kTabRowH - 1;
            UiSpan s[kDbgDumpCols + 3];
            UiRect holes[kDbgDumpCols + 1];
            int n = 0, nh = 0;
            if (rel == 0) {
                const bool heavy = r == -1 || r == 0 || r == kDbgDumpRows;
                s[n++] = {kTabX, kTabX + kTabW - 1, heavy ? t.card : t.panel};
                if (!heavy) {
                    s[n++] = {kTabX, kTabX, t.card};
                    for (int i = 0; i <= kDbgDumpCols; i += 4) s[n++] = {tabColX(i), tabColX(i), t.card};
                }
            } else {
                s[n++] = {kTabX, kTabX + kTabW - 1, t.win};
                s[n++] = {kTabX, kTabX, t.card};
                for (int i = 0; i <= kDbgDumpCols; i++) s[n++] = {tabColX(i), tabColX(i), heavyCol(i) ? t.card : t.panel};
                if (rel >= 4 && rel < 12)
                    for (int i = -1; i < kDbgDumpCols; i++) holes[nh++] = tabText(r, i);
            }
            ui_spans(c, y, s, n, holes, nh);
        }
    }
    // Byte i of row r of the window on show, in its colour: faint not read, accent changed.
    template<class C>
    static void paintByte(C& c, int r, int i, const DebugWindow& w, uint16_t fg)
    {
        char b[3] = {'-', '-', 0};
        if (!(w.unread[r] & (1u << i))) {
            static const char kHex[] = "0123456789ABCDEF";
            const uint8_t v = w.bytes[r * kDbgDumpCols + i];
            b[0] = kHex[v >> 4];
            b[1] = kHex[v & 15];
        }
        const menudraw::UiRect at = tabText(r, i);
        menudraw::ui_text_on(c, 1, b, at.x, at.y, fg, menudraw::theme().win);
    }

    template<class C>
    void paintMemory(C& c, bool full)
    {
        using namespace menudraw;
        const MenuTheme& t = theme();
        const int x = kTabX;
        char buf[16];
        // The address line: "Addr:" dim, the field (it always takes hex digits) a chip, the
        // reminder dim; the field alone when the address changes. The table's rules and header
        // once, with the frame.
        if (full) {
            text(c, x, kY, "Addr:", t.dim, 6);
            text(c, x + 13 * 8, kY, " (type 4 hex digits)", t.dim, kAddrCols - 13);
            paintGrid(c);
            const UiRect a = tabText(-1, -1);
            ui_text_on(c, 1, "Addr", a.x, a.y, t.dim, t.win);
            for (int i = 0; i < kDbgDumpCols; i++) {
                const char h[3] = {'+', "0123456789ABCDEF"[i], 0};
                const UiRect at = tabText(-1, i);
                ui_text_on(c, 1, h, at.x, at.y, t.dim, t.win);
            }
            memset(memAccent_, 0, sizeof memAccent_);
        }
        if (full || drawnAddr_ != addr_) {
            snprintf(buf, sizeof buf, " $%04X ", unsigned(addr_));
            ui_text_on(c, 1, buf, x + 6 * 8, kY, t.chip_fg, t.chip_bg);
            drawnAddr_ = addr_;
        }
        if (!full && !windowNew_) return;
        // Another address is a new page of cells (the rules stay); at the same address a byte
        // that changed is accent until the next read, and only the cells that change are painted.
        const bool moved = full || drawnWindow_.addr != window_.addr;
        for (int r = 0; r < kDbgDumpRows; r++) {
            if (moved) {
                snprintf(buf, sizeof buf, "$%04X", unsigned(uint16_t(window_.addr + r * kDbgDumpCols)));
                const UiRect a = tabText(r, -1);
                ui_text_on(c, 1, buf, a.x, a.y, t.dim, t.win);
            }
            for (int i = 0; i < kDbgDumpCols; i++) {
                const uint16_t bit = uint16_t(1u << i);
                const bool un = window_.unread[r] & bit, wasUn = drawnWindow_.unread[r] & bit;
                const int k = r * kDbgDumpCols + i;
                const bool diff = moved || un != wasUn || (!un && window_.bytes[k] != drawnWindow_.bytes[k]);
                if (!diff && !(memAccent_[r] & bit)) continue;
                const bool acc = !moved && diff && !un;
                paintByte(c, r, i, window_, un ? t.faint : acc ? t.accent : t.text);
                memAccent_[r] = acc ? uint16_t(memAccent_[r] | bit) : uint16_t(memAccent_[r] & ~bit);
            }
        }
        drawnWindow_ = window_;
        windowNew_ = false;
    }

    // The bar (STYLE_GUIDE 5.4's level bar's colours): a card outline, card_lo inside, the part
    // done accent 2 px in. from >= 0: only the columns from there to the new fill (it grows).
    template<class C>
    static void paintBar(C& c, int fill, int from)
    {
        using namespace menudraw;
        const MenuTheme& t = theme();
        const int x = kX, y = kBarY;
        if (from >= 0) {
            if (fill > from) c.fillRect(x + 2 + from, y + 2, fill - from, kBarH - 4, t.accent);
            return;
        }
        for (int yy = y; yy < y + kBarH; yy++) {
            const bool edge = yy == y || yy == y + kBarH - 1, in = yy >= y + 2 && yy < y + kBarH - 2;
            const UiSpan s[4] = {{x, x + kBarW - 1, edge ? t.card : t.card_lo}, {x, x, t.card}, {x + kBarW - 1, x + kBarW - 1, t.card},
                                 in && fill > 0 ? UiSpan{x + 2, x + 1 + fill, t.accent} : UiSpan{1, 0, 0}};
            ui_spans(c, yy, s, 4);
        }
    }

    template<class C>
    void paintDump(C& c, bool full)
    {
        using namespace menudraw;
        const MenuTheme& t = theme();
        const int x = kX;
        char buf[kDbgCols + 8];
        const char* name = dump_.name[0] ? dump_.name : "DUMPnnn";
        const bool news = full || dumpNew_;
        dumpNew_ = false;
        switch (dump_.phase) {
        case DumpPhase::Idle:
            if (!news) return;
            snprintf(buf, sizeof buf, "Writes two hex-text files to %s:", kDbgDumpDir);
            text(c, x, dumpLineY(0), buf, t.text);
            snprintf(buf, sizeof buf, "  %s-CPU.txt  64KB CPU address space", name);
            text(c, x, dumpLineY(1), buf, t.text);
            snprintf(buf, sizeof buf, "  %s-RAM.txt  %uKB physical RAM", name, unsigned(dump_.ramKB));
            text(c, x, dumpLineY(2), buf, t.text);
            text(c, x, dumpLineY(3), "The machine stays paused during the dump.", t.dim);
            text(c, x, dumpLineY(4), "ESC cancels it; a file cut short is removed.", t.dim);
            text(c, x, dumpLineY(5), !dump_.card ? "No SD card" : dump_.name[0] ? "[ENTER] Save" : "No free name (DUMP001-999 taken)",
                 dump_.card && dump_.name[0] ? t.accent : MC_ERROR);
            return;
        case DumpPhase::Running: {
            if (drawnFile_ != dump_.file) {
                text(c, x, dumpLineY(0), "Saving to the SD card, please wait...", t.text);
                snprintf(buf, sizeof buf, "Writing %s%s-%s.txt", kDbgDumpDir, name, dump_.file ? "RAM" : "CPU");
                text(c, x, dumpLineY(1), buf, t.dim);
                text(c, x, dumpLineY(2), "Do not remove the card.", t.warn);
                drawnFile_ = dump_.file;
            }
            int pct = dump_.total ? int(uint64_t(dump_.done) * 100 / dump_.total) : 0;
            if (pct > 100) pct = 100;
            if (pct == drawnPct_) return;
            const int fill = (kBarW - 4) * pct / 100;
            paintBar(c, fill, drawnPct_ >= 0 && pct > drawnPct_ ? (kBarW - 4) * drawnPct_ / 100 : -1);
            drawnPct_ = pct;
            snprintf(buf, sizeof buf, "%3d%%", pct);
            ui_text_on(c, 1, buf, kPctX, kBarY + 2, t.text, t.win);
            return;
        }
        default:
            break;
        }
        if (!news) return;
        // Done, Failed, Cancelled: what is on the card now.
        const bool failed = dump_.phase == DumpPhase::Failed;
        if (failed) snprintf(buf, sizeof buf, "ERROR: %s", dump_.error);
        else if (dump_.phase == DumpPhase::Cancelled) snprintf(buf, sizeof buf, dump_.error[0] ? "Cancelled: %s" : "Cancelled.", dump_.error);
        else snprintf(buf, sizeof buf, "Saved to %s:", kDbgDumpDir);
        text(c, x, dumpLineY(0), buf, failed ? MC_ERROR : dump_.phase == DumpPhase::Cancelled ? t.warn : t.text);
        const bool any = dump_.kb[0] >= 0 || dump_.kb[1] >= 0;
        for (int f = 0; f < 2; f++) {
            if (dump_.kb[f] >= 0) snprintf(buf, sizeof buf, "  %s-%s.txt (%ld KB)", dump_.name, f ? "RAM" : "CPU", dump_.kb[f]);
            else buf[0] = 0;
            text(c, x, dumpLineY(1 + f), buf, t.text);
        }
        text(c, x, dumpLineY(3),
             any && dump_.phase != DumpPhase::Done ? "The file above is whole; nothing else was kept."
             : !any                               ? "Nothing was saved."
                                                  : "",
             t.dim);
    }

    int page_ = 0;
    uint16_t addr_ = 0;
    DebugState state_;
    DebugWindow window_;
    DumpView dump_;
    char note_[kDbgNoteCols + 1] = {};
    bool noteError_ = false;
    // What is painted: the frame (frameKey, -1 none), the snapshot and the window the lines show
    // (a new one's changes are accent: accented_ holds the Status lines that have some,
    // memAccent_ the Memory cells, a bit a byte as DebugWindow's unread),
    // the address field, the dump's bar and file, the note.
    DebugState drawnState_;
    DebugWindow drawnWindow_;
    bool stateNew_ = false, windowNew_ = false, dumpNew_ = false;
    uint16_t accented_ = 0, drawnAddr_ = 0;
    uint16_t memAccent_[kDbgDumpRows] = {};
    int frame_ = -1, drawnPct_ = -1, drawnFile_ = -1;
    char drawnNote_[kDbgNoteCols + 1] = {};
};
static_assert(DebugScreen::kTabX >= menudraw::UI_BODY_X && DebugScreen::kTabX + DebugScreen::kTabW <= menudraw::UI_BODY_X + menudraw::UI_BODY_W,
              "the Memory table is inside the body");
static_assert(DebugScreen::kTabY + DebugScreen::kTabH <= menudraw::ui_status_line_rect().y, "the Memory table is over the status line");
