// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_halt/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The boot halt screens' logic (Task 57, platform/halt_logic.h): which ROMs a boot needs,
//  the list of the bad ones, the lines of each screen, and the icons cut into cells of at
//  most two colours. How it looks on VGA is checked on the board.
// ============================================================================
#include <unity.h>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "platform/halt_logic.h"

using namespace halt;

static const char* kDir = "/coco/roms/";

void setUp() {}
void tearDown() {}

static const Line* findLine(const Screen& s, const char* text)
{
    for (int i = 0; i < s.lineCount; i++)
        if (strcmp(s.lines[i].text, text) == 0) return &s.lines[i];
    return nullptr;
}

static void expectLine(const Screen& s, const char* text, Colour c)
{
    const Line* l = findLine(s, text);
    TEST_ASSERT_NOT_NULL_MESSAGE(l, text);
    TEST_ASSERT_EQUAL_MESSAGE(int(c), int(l->colour), text);
}

// Every line on the grid, inside the width, below the icons, one line a row.
static void expectLayout(const Screen& s)
{
    bool used[kRows] = {};
    for (int i = 0; i < s.lineCount; i++) {
        const Line& l = s.lines[i];
        TEST_ASSERT_TRUE(l.row < kRows);
        TEST_ASSERT_TRUE(l.row >= kIconRow + kIconRows);
        TEST_ASSERT_FALSE(used[l.row]);
        used[l.row] = true;
        TEST_ASSERT_TRUE(int(strlen(l.text)) <= kCols);
        TEST_ASSERT_TRUE(lineCol(l) >= 0);
        TEST_ASSERT_TRUE(lineCol(l) + int(strlen(l.text)) <= kCols);
    }
    TEST_ASSERT_TRUE(strlen(s.fallback) > 0);
}

static RomReport reportFor(bool slotFilled, bool coco3Ok, long coco3Size, bool diskOk, long diskSize)
{
    RomNeed need[2];
    const int n = requiredRoms(slotFilled, need);
    RomReport r;
    for (int i = 0; i < n; i++) {
        const bool ok = i == 0 ? coco3Ok : diskOk;
        const long size = i == 0 ? coco3Size : diskSize;
        if (ok) continue;
        if (size < 0) r.add(need[i], RomFault::Missing);
        else r.add(need[i], RomFault::BadSize, size);
    }
    return r;
}

void test_required_roms()
{
    RomNeed need[2];
    TEST_ASSERT_EQUAL(2, requiredRoms(false, need));
    TEST_ASSERT_EQUAL_STRING("coco3.rom", need[0].name);
    TEST_ASSERT_EQUAL_UINT32(0x8000, need[0].size);
    TEST_ASSERT_EQUAL_STRING("disk11.rom", need[1].name);
    TEST_ASSERT_EQUAL_UINT32(0x2000, need[1].size);
}

// A pak or HDB-DOS in the slot: disk11.rom is not needed, so its absence is no problem.
void test_disk11_not_required_with_pak_or_hdbdos()
{
    RomNeed need[2];
    TEST_ASSERT_EQUAL(1, requiredRoms(true, need));
    TEST_ASSERT_EQUAL_STRING("coco3.rom", need[0].name);
    TEST_ASSERT_EQUAL(0, reportFor(true, true, 0, false, -1).count);
    const RomReport r = reportFor(true, false, -1, false, -1);
    TEST_ASSERT_EQUAL(1, r.count);
    TEST_ASSERT_EQUAL_STRING("coco3.rom", r.items[0].name);
}

void test_no_card_screen()
{
    Screen s;
    noCardScreen(s);
    TEST_ASSERT_EQUAL(int(Icon::Sd), int(s.icon));
    TEST_ASSERT_EQUAL(6, s.lineCount);
    TEST_ASSERT_EQUAL(0, s.serialCount);
    expectLine(s, "SD card not found or it has an incorrect format.", BrightRed);
    expectLine(s, "Please insert an SD card formatted \"FAT\" (FAT32)", BrightWhite);
    expectLine(s, "and restart the emulator.", BrightWhite);
    expectLine(s, "See the documentation at", BrightWhite);
    expectLine(s, "https://github.com/reyco2000/mame-coco3-ttgovga", BrightYellow);
    expectLine(s, "Emulator halted.", BrightCyan);
    TEST_ASSERT_EQUAL_STRING("SD card not found or it has an incorrect format.", s.lines[0].text);
    expectLayout(s);
}

void test_both_missing()
{
    const RomReport r = reportFor(false, false, -1, false, -1);
    TEST_ASSERT_EQUAL(2, r.count);
    Screen s;
    romScreen(s, r, kDir);
    TEST_ASSERT_EQUAL(int(Icon::Chip), int(s.icon));
    expectLine(s, "Required ROM files are missing.", BrightRed);
    expectLine(s, "Missing: coco3.rom, disk11.rom", BrightYellow);
    expectLine(s, "Copy them into the /coco/roms/ folder on the SD card", BrightWhite);
    expectLine(s, "and restart the emulator.", BrightWhite);
    expectLine(s, "CoCo 3 needs: coco3.rom, disk11.rom", BrightWhite);
    expectLine(s, "https://github.com/reyco2000/mame-coco3-ttgovga", BrightYellow);
    expectLine(s, "Emulator halted.", BrightCyan);
    TEST_ASSERT_EQUAL(2, s.serialCount);
    TEST_ASSERT_EQUAL_STRING("rom: /coco/roms/coco3.rom missing (expected 32768 bytes)", s.serial[0]);
    TEST_ASSERT_EQUAL_STRING("rom: /coco/roms/disk11.rom missing (expected 8192 bytes)", s.serial[1]);
    TEST_ASSERT_EQUAL_STRING("Required ROM files are missing. Missing: coco3.rom, disk11.rom", s.fallback);
    expectLayout(s);
}

void test_only_disk11_missing()
{
    const RomReport r = reportFor(false, true, 0, false, -1);
    Screen s;
    romScreen(s, r, kDir);
    expectLine(s, "Missing: disk11.rom", BrightYellow);
    TEST_ASSERT_EQUAL(1, s.serialCount);
    TEST_ASSERT_EQUAL_STRING("rom: /coco/roms/disk11.rom missing (expected 8192 bytes)", s.serial[0]);
    expectLayout(s);
}

void test_coco3_bad_size()
{
    const RomReport r = reportFor(false, false, 16384, true, 0);
    Screen s;
    romScreen(s, r, kDir);
    expectLine(s, "Missing: coco3.rom (bad size)", BrightYellow);
    TEST_ASSERT_EQUAL(1, s.serialCount);
    TEST_ASSERT_EQUAL_STRING("rom: /coco/roms/coco3.rom is 16384 bytes, expected 32768", s.serial[0]);
    expectLayout(s);
}

void test_both_bad_size_fits()
{
    const RomReport r = reportFor(false, false, 1, false, 99999);
    Screen s;
    romScreen(s, r, kDir);
    expectLine(s, "Missing: coco3.rom (bad size), disk11.rom (bad size)", BrightYellow);
    TEST_ASSERT_EQUAL_STRING("rom: /coco/roms/disk11.rom is 99999 bytes, expected 8192", s.serial[1]);
    expectLayout(s);
}

// Longer than the room: cut, with "...", never past maxCols or the buffer.
void test_missing_line_truncation()
{
    RomReport r;
    r.add(RomNeed{"a-very-long-rom-name-that-goes-on-and-on-and-on.rom", 1}, RomFault::BadSize, 2);
    r.add(RomNeed{"another-very-long-rom-name-that-goes-on-and-on.rom", 1}, RomFault::Missing);
    r.add(RomNeed{"ignored.rom", 1}, RomFault::Missing);    // past kMax
    TEST_ASSERT_EQUAL(2, r.count);

    char buf[kCols + 1];
    missingLine(buf, sizeof buf, r);
    TEST_ASSERT_EQUAL(kCols, int(strlen(buf)));
    TEST_ASSERT_EQUAL_STRING("...", buf + kCols - 3);
    TEST_ASSERT_EQUAL(0, strncmp(buf, "Missing: a-very-long", 20));

    missingLine(buf, sizeof buf, r, 20);
    TEST_ASSERT_EQUAL_STRING("Missing: a-very-l...", buf);

    char small[8];
    memset(small, 'x', sizeof small);
    missingLine(small, sizeof small, r);
    TEST_ASSERT_EQUAL_STRING("Miss...", small);

    char two[3];
    missingLine(two, sizeof two, r);
    TEST_ASSERT_EQUAL_STRING("Mi", two);

    char one[1] = {'x'};
    missingLine(one, sizeof one, r);
    TEST_ASSERT_EQUAL_STRING("", one);
    missingLine(nullptr, 0, r);     // nothing to write: no crash

    Screen s;
    romScreen(s, r, kDir);
    expectLayout(s);
}

void test_empty_report_line()
{
    RomReport r;
    char buf[kCols + 1];
    missingLine(buf, sizeof buf, r);
    TEST_ASSERT_EQUAL_STRING("Missing: ", buf);
}

// --- icons ------------------------------------------------------------------

static uint8_t g_fontOnes[256 * kCellH], g_fontChecker[256 * kCellH];

static void fillFonts()
{
    memset(g_fontOnes, 0xFF, sizeof g_fontOnes);
    for (size_t i = 0; i < sizeof g_fontChecker; i++) g_fontChecker[i] = (i & 1) ? 0xAA : 0x55;
}

// Each cell two colours at most, and the glyphs fit the font's upper half.
static void expectCells(Icon icon, const uint8_t* font)
{
    std::vector<std::vector<uint8_t>> glyphs;
    for (int r = 0; r < kIconRows; r++)
        for (int c = 0; c < iconCols(icon); c++) {
            Cell cell;
            const int n = iconCell(icon, c, r, font, &cell);
            char msg[64];
            snprintf(msg, sizeof msg, "icon %d cell %d,%d", int(icon), c, r);
            TEST_ASSERT_TRUE_MESSAGE(n >= 1 && n <= 2, msg);
            TEST_ASSERT_EQUAL_MESSAGE(n == 2, cell.glyph, msg);
            if (!cell.glyph) continue;
            TEST_ASSERT_NOT_EQUAL_MESSAGE(int(cell.fg), int(cell.bg), msg);
            std::vector<uint8_t> bits(cell.bits, cell.bits + kCellH);
            bool found = false;
            for (auto& g : glyphs) found = found || g == bits;
            if (!found) glyphs.push_back(bits);
        }
    TEST_ASSERT_TRUE(glyphs.size() > 0);
    TEST_ASSERT_TRUE(glyphs.size() <= 128);
}

void test_icon_cells_two_colours()
{
    fillFonts();
    for (Icon icon : {Icon::Sd, Icon::Chip}) {
        expectCells(icon, nullptr);
        expectCells(icon, g_fontOnes);
        expectCells(icon, g_fontChecker);
    }
}

void test_icon_box_centred()
{
    for (Icon icon : {Icon::Sd, Icon::Chip}) {
        const int left = iconLeftCol(icon), right = kCols - left - iconCols(icon);
        TEST_ASSERT_TRUE(left >= 0 && right >= 0);
        TEST_ASSERT_TRUE(left - right >= -1 && left - right <= 1);
    }
    TEST_ASSERT_TRUE(kIconRow + kIconRows <= kRows);
}

void test_icon_pixels()
{
    fillFonts();
    constexpr int iconX = (kTriCols + kGapCols) * kCellW;
    // Triangle: tip and base red, corners black, the "!" white.
    TEST_ASSERT_EQUAL(int(BrightRed), int(iconPixel(Icon::Sd, 48, 0, nullptr)));
    TEST_ASSERT_EQUAL(int(Black), int(iconPixel(Icon::Sd, 0, 0, nullptr)));
    TEST_ASSERT_EQUAL(int(BrightRed), int(iconPixel(Icon::Sd, 2, kIconH - 1, nullptr)));
    TEST_ASSERT_EQUAL(int(BrightWhite), int(iconPixel(Icon::Sd, 48, 40, nullptr)));
    TEST_ASSERT_EQUAL(int(BrightRed), int(iconPixel(Icon::Sd, 48, 60, nullptr)));
    TEST_ASSERT_EQUAL(int(BrightWhite), int(iconPixel(Icon::Sd, 48, 68, nullptr)));
    // The gap.
    TEST_ASSERT_EQUAL(int(Black), int(iconPixel(Icon::Sd, iconX - 1, 40, nullptr)));
    // SD card: cut corner, contacts, body, label with and without the font.
    TEST_ASSERT_EQUAL(int(Black), int(iconPixel(Icon::Sd, iconX + 63, 0, nullptr)));
    TEST_ASSERT_EQUAL(int(BrightBlue), int(iconPixel(Icon::Sd, iconX + 63, 30, nullptr)));
    TEST_ASSERT_EQUAL(int(BrightYellow), int(iconPixel(Icon::Sd, iconX + 5, 10, nullptr)));
    TEST_ASSERT_EQUAL(int(BrightBlue), int(iconPixel(Icon::Sd, iconX + 9, 10, nullptr)));
    TEST_ASSERT_EQUAL(int(BrightWhite), int(iconPixel(Icon::Sd, iconX + 20, 50, nullptr)));
    TEST_ASSERT_EQUAL(int(BrightBlue), int(iconPixel(Icon::Sd, iconX + 20, 50, g_fontOnes)));
    TEST_ASSERT_EQUAL(int(BrightWhite), int(iconPixel(Icon::Sd, iconX + 10, 50, g_fontOnes)));
    TEST_ASSERT_EQUAL(int(Black), int(iconPixel(Icon::Sd, iconX + 64, 50, nullptr)));
    // Chip: pins, gaps, body, notch, label.
    TEST_ASSERT_EQUAL(int(White), int(iconPixel(Icon::Chip, iconX + 4, 0, nullptr)));
    TEST_ASSERT_EQUAL(int(Black), int(iconPixel(Icon::Chip, iconX + 10, 0, nullptr)));
    TEST_ASSERT_EQUAL(int(White), int(iconPixel(Icon::Chip, iconX + 74, kIconH - 1, nullptr)));
    TEST_ASSERT_EQUAL(int(Grey), int(iconPixel(Icon::Chip, iconX + 70, 40, nullptr)));
    TEST_ASSERT_EQUAL(int(Black), int(iconPixel(Icon::Chip, iconX + 2, kIconH / 2, nullptr)));
    TEST_ASSERT_EQUAL(int(BrightWhite), int(iconPixel(Icon::Chip, iconX + 20, 30, g_fontOnes)));
    TEST_ASSERT_EQUAL(int(Grey), int(iconPixel(Icon::Chip, iconX + 20, 30, nullptr)));
    // Outside the box.
    TEST_ASSERT_EQUAL(int(Black), int(iconPixel(Icon::Chip, -1, 0, nullptr)));
    TEST_ASSERT_EQUAL(int(Black), int(iconPixel(Icon::Chip, 0, kIconH, nullptr)));
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_required_roms);
    RUN_TEST(test_disk11_not_required_with_pak_or_hdbdos);
    RUN_TEST(test_no_card_screen);
    RUN_TEST(test_both_missing);
    RUN_TEST(test_only_disk11_missing);
    RUN_TEST(test_coco3_bad_size);
    RUN_TEST(test_both_bad_size_fits);
    RUN_TEST(test_missing_line_truncation);
    RUN_TEST(test_empty_report_line);
    RUN_TEST(test_icon_cells_two_colours);
    RUN_TEST(test_icon_box_centred);
    RUN_TEST(test_icon_pixels);
    return UNITY_END();
}
