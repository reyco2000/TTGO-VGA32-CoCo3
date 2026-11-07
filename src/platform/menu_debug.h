// license:BSD-3-Clause
// copyright-holders:reyco
// The F3 menu's Debug screen (Task 54): a port of src/supervisor/sv_debug.cpp of
// TTGO-VGA32-COCO (same author, relicensed BSD-3-Clause here). Three pages, Left/Right
// between them as there: Status (the CPU and the GIME), Memory (128 bytes as the CPU sees
// them) and Dump RAM to SD (two hex-text files). The source's RS-232 page is not here: this
// machine has no ACIA. As the source, each page's frame is painted once and only its text
// is written again after that (sv_debug_invalidate), so typing an address does not flicker.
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
// out holds 56 characters and the NUL.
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
    void setState(const DebugState& s) { state_ = s; }
    void setWindow(const DebugWindow& w) { window_ = w; }
    void setDump(const DumpView& d) { dump_ = d; }
    // A line under the page (the status line): "Sent to Serial", say. Gone at a page change.
    void setNote(const char* text) { snprintf(note_, sizeof note_, "%s", text ? text : ""); }

    template<class C>
    void render(C& c)
    {
        using namespace menudraw;
        const int key = frameKey();
        if (frame_ != key) {
            sv_render_wide_frame(c, title(), hint());
            frame_ = key;
            drawnPct_ = -1;
            drawnFile_ = -1;
            drawnNote_[0] = 1;     // not a string the note can be
        }
        c.setTextFont(1);
        c.setTextDatum(TL_DATUM);
        switch (page()) {
        case DebugPage::Status: paintStatus(c); break;
        case DebugPage::Memory: paintMemory(c); break;
        default:                paintDump(c); break;
        }
        if (strcmp(drawnNote_, note_) != 0) {
            draw_status(c, note_);
            snprintf(drawnNote_, sizeof drawnNote_, "%s", note_);
        }
    }

    // The screen's layout, for the tests: sv_debug.cpp's.
    static constexpr int kX = menudraw::SVW_BOX_X + 40, kY = menudraw::SVW_BOX_Y + 36, kLh = 10;
    // The Memory page's 55 columns, centred in the box.
    static constexpr int kDumpX = menudraw::SVW_BOX_X + (menudraw::SVW_BOX_W - kDbgRowChars * 8) / 2;
    static constexpr int kBarW = 400, kBarH = 12;

private:
    // The frame on show: a page, or the dump page in one of its phases (the hint changes).
    int frameKey() const { return page() == DebugPage::DumpRam ? 16 + int(dump_.phase) : page_; }
    const char* title() const
    {
        switch (page()) {
        case DebugPage::Status: return "CPU / GIME Status";
        case DebugPage::Memory: return "Memory Hex Dump";
        default:                return "Dump RAM to SD";
        }
    }
    const char* hint() const
    {
        switch (page()) {
        case DebugPage::Status: return "Left/Right Page   ENTER To serial   ESC Back   F3 Exit";
        case DebugPage::Memory: return "Left/Right Page  Up/Dn Scroll  0-F Address  ENTER To serial  ESC Back";
        default: break;
        }
        switch (dump_.phase) {
        case DumpPhase::Idle:    return "Left/Right Page   ENTER Save   ESC Back   F3 Exit";
        case DumpPhase::Running: return "ESC Cancel";
        default:                 return "Left/Right Page   ENTER Save another   ESC Back   F3 Exit";
        }
    }

    // One text line padded with spaces, so a shorter value erases a longer one (dbg_text).
    template<class C>
    static void text(C& c, int x, int y, const char* s, int cols = kDbgCols)
    {
        char line[kDbgCols + 1];
        if (cols > kDbgCols) cols = kDbgCols;
        snprintf(line, sizeof line, "%-*s", cols, s);
        c.drawString(line, x, y);
    }

    template<class C>
    void paintStatus(C& c) const
    {
        using namespace menudraw;
        int y = kY;
        char buf[kDbgCols + 8];
        for (int i = 0; i < kDbgStatusLines; i++) {
            const bool head = i == kDbgStatusHeadCpu || i == kDbgStatusHeadGime;
            if (i == kDbgStatusHeadGime) y += 4;
            dbgStatusLine(state_, i, buf, sizeof buf);
            c.setTextColor(head ? SVW_DKBLUE : SVW_BLACK, SVW_GREEN);
            text(c, kX, y, buf);
            y += head ? kLh + 2 : kLh;
        }
    }

    template<class C>
    void paintMemory(C& c) const
    {
        using namespace menudraw;
        const int x = kDumpX;
        int y = kY;
        char buf[kDbgCols + 8];
        // The address field: an accent bar, as it always takes hex digits.
        c.setTextColor(SVW_BLACK, SVW_GREEN);
        c.drawString("Addr:", x, y);
        c.setTextColor(SVW_WHITE, SVW_DKBLUE);
        snprintf(buf, sizeof buf, " $%04X ", unsigned(addr_));
        c.drawString(buf, x + 6 * 8, y);
        c.setTextColor(SVW_BLACK, SVW_GREEN);
        c.drawString("(type 4 hex digits)", x + 14 * 8, y);
        y += kLh + 4;
        c.setTextColor(SVW_DKBLUE, SVW_GREEN);
        c.drawString("ADDR  +0 +1 +2 +3 +4 +5 +6 +7  +8 +9 +A +B +C +D +E +F", x, y);
        y += kLh;
        c.setTextColor(SVW_BLACK, SVW_GREEN);
        for (int r = 0; r < kDbgDumpRows; r++) {
            const uint16_t a = uint16_t(window_.addr + r * kDbgDumpCols);
            dbgScreenRow(buf, sizeof buf, a, window_.bytes + r * kDbgDumpCols, window_.unread[r]);
            text(c, x, y, buf, kDbgRowChars);
            y += kLh;
        }
    }

    template<class C>
    void paintDump(C& c)
    {
        using namespace menudraw;
        const int x = kX;
        int y = kY + 4;
        char buf[kDbgCols + 8];
        const char* name = dump_.name[0] ? dump_.name : "DUMPnnn";
        switch (dump_.phase) {
        case DumpPhase::Idle:
            c.setTextColor(SVW_DKBLUE, SVW_GREEN);
            snprintf(buf, sizeof buf, "Writes two hex-text files to %s:", kDbgDumpDir);
            text(c, x, y, buf);
            y += 16;
            c.setTextColor(SVW_BLACK, SVW_GREEN);
            snprintf(buf, sizeof buf, "  %s-CPU.txt  64KB CPU address space", name);
            text(c, x, y, buf);
            y += 10;
            snprintf(buf, sizeof buf, "  %s-RAM.txt  %uKB physical RAM", name, unsigned(dump_.ramKB));
            text(c, x, y, buf);
            y += 16;
            text(c, x, y, "The machine stays paused during the dump.");
            y += 10;
            text(c, x, y, "ESC cancels it; a file cut short is removed.");
            y += 16;
            c.setTextColor(dump_.card && dump_.name[0] ? SVW_DKBLUE : SVW_RED, SVW_GREEN);
            text(c, x, y, !dump_.card ? "No SD card" : dump_.name[0] ? "[ENTER] Save" : "No free name (DUMP001-999 taken)");
            return;
        case DumpPhase::Running: {
            if (drawnFile_ != dump_.file) {
                c.setTextColor(SVW_DKBLUE, SVW_GREEN);
                text(c, x, y, "Saving to the SD card, please wait...");
                c.setTextColor(SVW_BLACK, SVW_GREEN);
                snprintf(buf, sizeof buf, "Writing %s%s-%s.txt", kDbgDumpDir, name, dump_.file ? "RAM" : "CPU");
                text(c, x, y + 16, buf);
                text(c, x, y + 26, "Do not remove the card.");
                drawnFile_ = dump_.file;
            }
            y += 46;
            const int pct = dump_.total ? int(uint64_t(dump_.done) * 100 / dump_.total) : 0;
            if (pct == drawnPct_) return;
            drawnPct_ = pct;
            c.drawRect(x, y, kBarW, kBarH, SVW_BLACK);
            const int fill = (kBarW - 4) * (pct > 100 ? 100 : pct) / 100;
            if (fill > 0) c.fillRect(x + 2, y + 2, fill, kBarH - 4, SVW_DKBLUE);
            snprintf(buf, sizeof buf, "%3d%%", pct > 100 ? 100 : pct);
            c.setTextColor(SVW_BLACK, SVW_GREEN);
            c.drawString(buf, x + kBarW + 8, y + 2);
            return;
        }
        default:
            break;
        }
        // Done, Failed, Cancelled: what is on the card now.
        const bool failed = dump_.phase == DumpPhase::Failed;
        c.setTextColor(failed ? SVW_RED : SVW_DKBLUE, SVW_GREEN);
        if (failed) snprintf(buf, sizeof buf, "ERROR: %s", dump_.error);
        else if (dump_.phase == DumpPhase::Cancelled) snprintf(buf, sizeof buf, dump_.error[0] ? "Cancelled: %s" : "Cancelled.", dump_.error);
        else snprintf(buf, sizeof buf, "Saved to %s:", kDbgDumpDir);
        text(c, x, y, buf);
        y += 16;
        c.setTextColor(SVW_BLACK, SVW_GREEN);
        const bool any = dump_.kb[0] >= 0 || dump_.kb[1] >= 0;
        for (int f = 0; f < 2; f++) {
            if (dump_.kb[f] >= 0) snprintf(buf, sizeof buf, "  %s-%s.txt (%ld KB)", dump_.name, f ? "RAM" : "CPU", dump_.kb[f]);
            else buf[0] = 0;
            text(c, x, y, buf);
            y += 10;
        }
        text(c, x, y, any && dump_.phase != DumpPhase::Done ? "The file above is whole; nothing else was kept."
                      : !any                               ? "Nothing was saved."
                                                           : "");
    }

    int page_ = 0;
    uint16_t addr_ = 0;
    DebugState state_;
    DebugWindow window_;
    DumpView dump_;
    char note_[kDbgNoteCols + 1] = {};
    // What is painted: the frame (frameKey, -1 none), the dump's bar and file, the note.
    int frame_ = -1, drawnPct_ = -1, drawnFile_ = -1;
    char drawnNote_[kDbgNoteCols + 1] = {};
};
