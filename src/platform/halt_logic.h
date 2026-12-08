// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/halt_logic.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The boot halt screens' content: warning icons and centred lines. Host-tested.
// ============================================================================

// The boot halt screens (Task 57), as the TTGO-VGA32-COCO project paints them: a red warning
// triangle and an SD card or a ROM chip icon, then centred lines in colour. Here they go on
// FabGL's text controller (80 x 34 cells of 8 x 14 pixels, 640 x 480, 16 colours): the icons
// are drawn pixel by pixel (iconPixel) and cut into cells of at most two colours each, every
// cell one glyph of the font (iconCell); boot_halt.cpp puts those glyphs in the font's upper
// half. Nothing of the board here: the native tests run it.
//
// Also which ROMs a boot needs (requiredRoms) and the list of the ones that are missing or
// the wrong size (RomReport), which loadRoms fills and the ROM screen shows.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace halt {

// The text controller's grid.
constexpr int kCols = 80, kRows = 34, kCellW = 8, kCellH = 14;
constexpr const char* kDocUrl = "https://github.com/reyco2000/mame-coco3-ttgovga";

// The text controller's 16 colours, in fabgl::Color's order (boot_halt.cpp checks it).
enum Colour : uint8_t {
    Black, Red, Green, Yellow, Blue, Magenta, Cyan, White,
    Grey, BrightRed, BrightGreen, BrightYellow, BrightBlue, BrightMagenta, BrightCyan, BrightWhite,
};

// --- the ROMs ---------------------------------------------------------------

struct RomNeed {
    const char* name;
    uint32_t size;
};
constexpr RomNeed kCoco3Rom{"coco3.rom", 0x8000}, kDiskRom{"disk11.rom", 0x2000};

// What a boot needs: coco3.rom always, disk11.rom only when nothing else is in the slot
// (no ROM pak and no HDB-DOS loaded). out has room for two; returns how many.
inline int requiredRoms(bool slotFilled, RomNeed out[2])
{
    int n = 0;
    out[n++] = kCoco3Rom;
    if (!slotFilled) out[n++] = kDiskRom;
    return n;
}

enum class RomFault : uint8_t { Missing, BadSize };
struct RomProblem {
    const char* name = "";
    uint32_t expected = 0;
    long actual = -1;           // the file's size for BadSize
    RomFault fault = RomFault::Missing;
};
// Every required ROM that is missing or the wrong size, in requiredRoms' order.
struct RomReport {
    static constexpr int kMax = 2;
    RomProblem items[kMax];
    int count = 0;
    void add(const RomNeed& need, RomFault fault, long actual = -1)
    {
        if (count < kMax) items[count++] = RomProblem{need.name, need.size, actual, fault};
    }
};

// "Missing: coco3.rom, disk11.rom (bad size)": at most maxCols characters and size - 1,
// cut with "..." when longer. Always terminated (for size > 0).
inline void missingLine(char* out, size_t size, const RomReport& r, int maxCols = kCols)
{
    if (!out || size == 0) return;
    char full[256];
    int n = snprintf(full, sizeof full, "Missing: ");
    for (int i = 0; i < r.count && n < int(sizeof full); i++)
        n += snprintf(full + n, sizeof full - size_t(n), "%s%s%s", i ? ", " : "", r.items[i].name,
                      r.items[i].fault == RomFault::BadSize ? " (bad size)" : "");
    size_t limit = size - 1;
    if (maxCols >= 0 && size_t(maxCols) < limit) limit = size_t(maxCols);
    const size_t len = strlen(full);
    if (len <= limit) {
        memcpy(out, full, len + 1);
        return;
    }
    if (limit >= 3) {
        memcpy(out, full, limit - 3);
        memcpy(out + limit - 3, "...", 3);
    } else {
        memcpy(out, full, limit);
    }
    out[limit] = '\0';
}

// One problem with its reason and the size expected, for Serial:
// "rom: /coco/roms/coco3.rom missing (expected 32768 bytes)",
// "rom: /coco/roms/disk11.rom is 4096 bytes, expected 8192".
inline void problemText(char* out, size_t size, const char* romDir, const RomProblem& p)
{
    if (p.fault == RomFault::BadSize)
        snprintf(out, size, "rom: %s%s is %ld bytes, expected %u", romDir, p.name, p.actual,
                 unsigned(p.expected));
    else
        snprintf(out, size, "rom: %s%s missing (expected %u bytes)", romDir, p.name, unsigned(p.expected));
}

// --- the screens ------------------------------------------------------------

enum class Icon : uint8_t { Sd, Chip };

struct Line {
    char text[kCols + 1];
    uint8_t row;
    Colour colour;
};
struct Screen {
    static constexpr int kMaxLines = 8, kMaxSerial = RomReport::kMax, kSerialLen = 120;
    Icon icon = Icon::Sd;
    Line lines[kMaxLines] = {};
    int lineCount = 0;
    // Serial only, ahead of the lines: each ROM's exact reason.
    char serial[kMaxSerial][kSerialLen] = {};
    int serialCount = 0;
    // The one line fatalHalt shows when this screen cannot be painted.
    char fallback[2 * kCols + 2] = "";

    // In place: a Screen is about 1 KB, so no temporary.
    void clear(Icon i)
    {
        icon = i;
        lineCount = serialCount = 0;
        fallback[0] = '\0';
    }
    void add(uint8_t row, Colour c, const char* text)
    {
        if (lineCount >= kMaxLines) return;
        Line& l = lines[lineCount++];
        snprintf(l.text, sizeof l.text, "%s", text);
        l.row = row;
        l.colour = c;
    }
};

// Where a line's text starts: centred, never off the left edge.
inline int lineCol(const Line& l)
{
    const int n = int(strlen(l.text));
    return n >= kCols ? 0 : (kCols - n) / 2;
}

inline void setFallback(Screen& s)
{
    if (s.lineCount >= 2)
        snprintf(s.fallback, sizeof s.fallback, "%s %s", s.lines[0].text, s.lines[1].text);
    else if (s.lineCount == 1)
        snprintf(s.fallback, sizeof s.fallback, "%s", s.lines[0].text);
}

// No card, or one that FAT cannot mount.
inline void noCardScreen(Screen& s)
{
    s.clear(Icon::Sd);
    s.add(14, BrightRed, "SD card not found or it has an incorrect format.");
    s.add(16, BrightWhite, "Please insert an SD card formatted \"FAT\" (FAT32)");
    s.add(17, BrightWhite, "and restart the emulator.");
    s.add(19, BrightWhite, "See the documentation at");
    s.add(20, BrightYellow, kDocUrl);
    s.add(23, BrightCyan, "Emulator halted.");
    setFallback(s);
}

// A card, but required ROMs missing or the wrong size (r.count > 0). romDir: kRomDir.
inline void romScreen(Screen& s, const RomReport& r, const char* romDir)
{
    s.clear(Icon::Chip);
    char buf[kCols + 1];
    s.add(14, BrightRed, "Required ROM files are missing.");
    missingLine(buf, sizeof buf, r);
    s.add(16, BrightYellow, buf);
    snprintf(buf, sizeof buf, "Copy them into the %s folder on the SD card", romDir);
    s.add(18, BrightWhite, buf);
    s.add(19, BrightWhite, "and restart the emulator.");
    snprintf(buf, sizeof buf, "CoCo 3 needs: %s, %s", kCoco3Rom.name, kDiskRom.name);
    s.add(21, BrightWhite, buf);
    s.add(23, BrightYellow, kDocUrl);
    s.add(25, BrightCyan, "Emulator halted.");
    for (int i = 0; i < r.count && s.serialCount < Screen::kMaxSerial; i++)
        problemText(s.serial[s.serialCount++], Screen::kSerialLen, romDir, r.items[i]);
    setFallback(s);
}

// --- the icons --------------------------------------------------------------
// One box of kIconRows cell rows from kIconRow: the triangle, a gap, then the SD card or the
// chip, centred. Every shape edge that would put a third colour in a cell is on a cell edge.

constexpr int kIconRow = 6, kIconRows = 6;
constexpr int kTriCols = 12, kGapCols = 5, kSdCols = 8, kChipCols = 10;
constexpr int kIconH = kIconRows * kCellH;  // 84 pixels

inline int iconCols(Icon i) { return kTriCols + kGapCols + (i == Icon::Sd ? kSdCols : kChipCols); }
inline int iconLeftCol(Icon i) { return (kCols - iconCols(i)) / 2; }

namespace detail {

// A label in the 8 x 14 font, each font pixel scale x scale; true where the glyph is set.
inline bool labelPixel(const uint8_t* font, const char* text, int x0, int y0, int scale, int x, int y)
{
    if (!font || x < x0 || y < y0) return false;
    const int gx = (x - x0) / scale, gy = (y - y0) / scale;
    if (gy >= kCellH) return false;
    const int ch = gx / kCellW;
    if (ch >= int(strlen(text))) return false;
    const uint8_t row = font[uint8_t(text[ch]) * kCellH + gy];
    return (row >> (7 - gx % kCellW)) & 1;    // most significant bit leftmost, as FabGL
}

// The warning triangle, 96 x 84: red, with a white "!".
inline Colour triangle(int x, int y)
{
    constexpr int w = kTriCols * kCellW, mid = w / 2;
    const int half = 2 + y * (mid - 2) / (kIconH - 1);
    if (x < mid - half || x >= mid + half) return Black;
    if (x >= mid - 4 && x < mid + 4 && ((y >= 24 && y < 58) || (y >= 64 && y < 74))) return BrightWhite;
    return BrightRed;
}

// The SD card, 64 x 84: blue, the top right corner cut, five gold contacts, a white label.
inline Colour sdCard(int x, int y, const uint8_t* font)
{
    constexpr int w = kSdCols * kCellW, cutH = 19, cutW = 21;
    if (y < cutH && x >= w - (cutH - y) * cutW / cutH) return Black;
    if (y >= 8 && y < 32 && x >= 5 && x < 40 && (x - 5) % 7 < 4) return BrightYellow;
    if (x >= 8 && x < 56 && y >= 42 && y < 77)
        return labelPixel(font, "SD", 16, 45, 2, x, y) ? BrightBlue : BrightWhite;
    return BrightBlue;
}

// The ROM chip, 80 x 84: eight grey pins above and below a dark grey body with a notch on
// its left and a white label.
inline Colour chip(int x, int y, const uint8_t* font)
{
    constexpr int bodyTop = kCellH, bodyEnd = kIconH - kCellH;
    if (y < bodyTop || y >= bodyEnd) return (x >= 4 && (x - 4) % 10 < 5) ? White : Black;
    const int dx = x - 2, dy = y - kIconH / 2;
    if (dx * dx * 14 * 14 + dy * dy * 12 * 12 <= 12 * 12 * 14 * 14) return Black;
    return labelPixel(font, "ROM", 16, 28, 2, x, y) ? BrightWhite : Grey;
}

} // namespace detail

// The colour at pixel (x, y) of the icon box (from its top left). font: the text
// controller's 256 glyphs of 14 bytes, for the labels; null leaves them out.
inline Colour iconPixel(Icon icon, int x, int y, const uint8_t* font)
{
    if (x < 0 || y < 0 || y >= kIconH || x >= iconCols(icon) * kCellW) return Black;
    constexpr int triW = kTriCols * kCellW, iconX = (kTriCols + kGapCols) * kCellW;
    if (x < triW) return detail::triangle(x, y);
    if (x < iconX) return Black;
    return icon == Icon::Sd ? detail::sdCard(x - iconX, y, font) : detail::chip(x - iconX, y, font);
}

// One cell of the icon box: bg, and with two colours fg and the glyph's rows (a set bit is fg).
// Returns the number of colours the cell holds; past two, the two most used are kept and the
// rest drawn as bg.
struct Cell {
    Colour fg = Black, bg = Black;
    bool glyph = false;
    uint8_t bits[kCellH] = {};
};
inline int iconCell(Icon icon, int col, int row, const uint8_t* font, Cell* out)
{
    Colour px[kCellH][kCellW];
    int count[16] = {};
    for (int y = 0; y < kCellH; y++)
        for (int x = 0; x < kCellW; x++) {
            px[y][x] = iconPixel(icon, col * kCellW + x, row * kCellH + y, font);
            count[px[y][x]]++;
        }
    int colours = 0, first = -1, second = -1;
    for (int c = 0; c < 16; c++) {
        if (!count[c]) continue;
        colours++;
        if (first < 0 || count[c] > count[first]) {
            second = first;
            first = c;
        } else if (second < 0 || count[c] > count[second]) {
            second = c;
        }
    }
    *out = Cell{};
    out->bg = Colour(first);
    if (second >= 0) {
        out->fg = Colour(second);
        out->glyph = true;
        for (int y = 0; y < kCellH; y++)
            for (int x = 0; x < kCellW; x++)
                if (px[y][x] == out->fg) out->bits[y] |= uint8_t(0x80 >> x);
    }
    return colours;
}

} // namespace halt
