// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_menu/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The part of the F3 menu that knows nothing of the board: the listing, what each key
//  does, and what it paints (on a host MenuCanvas, with a recorder of the text drawn).
//  What it does to the machine is checked on the board: docs/perf.md.
// ============================================================================
#include <unity.h>
#include <array>
#include <atomic>
#include <initializer_list>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "platform/dw_logic.h"
#include "platform/menu_logic.h"
#include "platform/net_config.h"
#include "platform/wifi_logic.h"

using namespace menudraw;

static char g_root[64], g_a[96], g_b[96];
alignas(4) static uint8_t g_block[16 * 1024];   // what menu.cpp gets from internal RAM

// --- the canvas -----------------------------------------------------------------

static constexpr int W = 640, H = 240;
// The buffer starts all 0xFF, a byte the identity map never gives (it gives RRGGBB).
static constexpr uint8_t kUntouched = 0xFF;
alignas(4) static uint8_t g_fb[W * H], g_before[W * H];
// The host's raw map: the identity, so a pixel reads as its RRGGBB.
static const struct IdMap {
    uint8_t m[64];
    IdMap() { for (int i = 0; i < 64; i++) m[i] = uint8_t(i); }
} g_id;
// The board's font sizes (FabGL 6x8, 8x8, 8x14); every glyph a pattern, so text paints.
static uint8_t g_glyphs[256 * 14];
static const MenuFont kFonts[3] = {{6, 8, g_glyphs}, {8, 8, g_glyphs}, {8, 14, g_glyphs}};

struct Text {
    std::string s;
    int x, y;
    uint16_t fg, bg;
    // For the letter-spaced titles (ui_faux_bold with a pitch): x of the last letter drawn
    // and whether its bold copy was seen, so the letters join into one string in the notes.
    int px = -1000;
    bool dup = false;
};

// The Midnight base colours (MC_*, STYLE_GUIDE 3.1): every screen draws with these only (Phase
// 5), so a colour drawn with that is not one of them is counted.
static constexpr uint16_t kMidnightColours[] = {
    MC_K,     MC_D,      MC_G,   MC_W,    MC_NAVY,  MC_BLUE,   MC_INK,    MC_BBLUE,  MC_SKY,     MC_CYAN,
    MC_DTEAL, MC_TEAL,   MC_SLATE, MC_LSLATE, MC_RED, MC_MRED, MC_DRED, MC_DBROWN, MC_BROWN, MC_ORANGE,
    MC_GOLD,  MC_YELLOW, MC_CREAM, MC_DGREEN, MC_MGREEN, MC_GREEN, MC_LIME, MC_PURPLE};
static bool isMidnight(uint8_t rrggbb)
{
    for (uint16_t k : kMidnightColours)
        if (rgb565to222(k) == rrggbb) return true;
    return false;
}
static int g_nonMidnight;
static uint16_t onPalette(uint16_t c)
{
    if (!isMidnight(rgb565to222(c))) g_nonMidnight++;
    return c;
}
// The bg noted for text drawn without its cell (drawText): no colour a test compares with.
static constexpr uint16_t kNoBg = 0x0001;

// MenuCanvas, keeping a note of every string drawn and checking every colour.
struct RecCanvas {
    MenuCanvas c{g_fb, g_id.m};
    std::vector<Text> texts;
    RecCanvas() { c.setFonts(&kFonts[0], &kFonts[1], &kFonts[2]); }
    void fillScreen(uint16_t col) { c.fillScreen(onPalette(col)); }
    void drawPixel(int32_t x, int32_t y, uint16_t col) { c.drawPixel(x, y, onPalette(col)); }
    void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t col) { c.fillRect(x, y, w, h, onPalette(col)); }
    void drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t col) { c.drawRect(x, y, w, h, onPalette(col)); }
    void drawFastHLine(int32_t x, int32_t y, int32_t w, uint16_t col) { c.drawFastHLine(x, y, w, onPalette(col)); }
    void drawFastVLine(int32_t x, int32_t y, int32_t h, uint16_t col) { c.drawFastVLine(x, y, h, onPalette(col)); }
    void drawLine(int32_t a, int32_t b, int32_t d, int32_t e, uint16_t col) { c.drawLine(a, b, d, e, onPalette(col)); }
    void fillEllipse(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t col) { c.fillEllipse(x, y, w, h, onPalette(col)); }
    void setTextFont(uint8_t f) { c.setTextFont(f); }
    void setTextColor(uint16_t fg, uint16_t bg) { c.setTextColor(onPalette(fg), onPalette(bg)); }
    void setTextDatum(uint8_t d) { c.setTextDatum(d); }
    int16_t textWidth(const char* s) const { return c.textWidth(s); }
    int16_t fontHeight() const { return c.fontHeight(); }
    void drawString(const char* s, int32_t x, int32_t y)
    {
        if (s[0]) texts.push_back({s, int(x), int(y), c.textcolor, c.textbgcolor});
        c.drawString(s, x, y);
    }
    // A one-letter text that continues the last (its bold copy at +1, the next letter at the
    // title pitch) is joined to it; anything else is a note of its own.
    void noteText(const char* s, int x, int y, uint16_t fg)
    {
        if (s[1] == 0 && !texts.empty()) {
            Text& l = texts.back();
            if (l.y == y && l.fg == fg && l.bg == kNoBg && l.px != -1000) {
                if (!l.dup && x == l.px + 1 && l.s.back() == s[0]) { l.dup = true; return; }
                if (l.dup && x == l.px + UI_TITLE_PITCH) { l.s += s[0]; l.px = x; l.dup = false; return; }
            }
        }
        Text t{s, x, y, fg, kNoBg};
        if (s[1] == 0) t.px = x;
        texts.push_back(t);
    }
    // The Midnight helpers' (menu_canvas.h, Task 60).
    int32_t drawText(const char* s, int32_t x, int32_t y, uint16_t fg)
    {
        if (s && s[0]) noteText(s, int(x), int(y), fg);
        return c.drawText(s, x, y, onPalette(fg));
    }
    // Text with its cells (Task 63): noted as drawText's, which it replaces.
    int32_t drawTextOn(const char* s, int32_t x, int32_t y, uint16_t fg, uint16_t bg)
    {
        if (s && s[0]) noteText(s, int(x), int(y), fg);
        return c.drawTextOn(s, x, y, onPalette(fg), onPalette(bg));
    }
    void fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int r, uint16_t col)
    {
        c.fillRoundRect(x, y, w, h, r, onPalette(col));
    }
    void drawRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int r, uint16_t col)
    {
        c.drawRoundRect(x, y, w, h, r, onPalette(col));
    }
    void drawIcon(const MenuIcon* icon, int32_t x, int32_t y, uint16_t shadow565, bool dim = false)
    {
        for (int i = 1; i < icon->ncolors; i++) onPalette(icon->pal565[i]);
        c.drawIcon(icon, x, y, onPalette(shadow565), dim);
    }
    void drawIconOn(const MenuIcon* icon, int32_t x, int32_t y, uint16_t shadow565, uint16_t bg565, bool dim = false)
    {
        for (int i = 1; i < icon->ncolors; i++) onPalette(icon->pal565[i]);
        c.drawIconOn(icon, x, y, onPalette(shadow565), onPalette(bg565), dim);
    }
};
static RecCanvas g_canvas;

// The RRGGBB colour of a pixel, or kUntouched.
static uint8_t colourOf(const uint8_t* fb, int x, int y) { return menuPixel(fb, W, x, y); }
static uint8_t px(int x, int y) { return colourOf(g_fb, x, y); }
static uint8_t raw(uint16_t c) { return rgb565to222(c); }

// The whole screen, as on a change of screen, with only what it drew in the notes.
static void render(MenuModel& m)
{
    g_canvas.texts.clear();
    m.invalidate();
    m.render(g_canvas);
}
// What a key's repaint draws, from a screen already on the buffer.
static void renderChanges(MenuModel& m)
{
    g_canvas.texts.clear();
    m.render(g_canvas);
}
// The last string drawn holding this text (the one on top), or null.
static const Text* find(const char* text)
{
    for (auto t = g_canvas.texts.rbegin(); t != g_canvas.texts.rend(); ++t)
        if (t->s.find(text) != std::string::npos) return &*t;
    return nullptr;
}
static const Text* findFirst(const char* text)
{
    for (const Text& t : g_canvas.texts)
        if (t.s.find(text) != std::string::npos) return &t;
    return nullptr;
}
// Exactly this string, drawn at this y.
static bool drawnAt(const char* text, int y)
{
    for (const Text& t : g_canvas.texts)
        if (t.s == text && t.y == y) return true;
    return false;
}
static bool shown(const char* text) { return find(text) != nullptr; }
// The text drawn at y from x on, its pieces (a Debug line's colour runs) joined left to right
// where each starts at the last one's end; "" if none starts at x.
static std::string lineAt(int x, int y)
{
    std::string out;
    for (bool more = true; more;) {
        more = false;
        for (const Text& t : g_canvas.texts)
            if (t.y == y && t.x == x + int(out.size()) * 8) {
                out += t.s;
                more = true;
                break;
            }
    }
    return out;
}
// Shown, perhaps wrapped over a dialog's message lines: in all the text drawn, joined by
// spaces in the order it was drawn.
static bool said(const char* text)
{
    std::string all;
    for (const Text& t : g_canvas.texts) all += t.s + " ";
    return all.find(text) != std::string::npos;
}
// Drawn on the accent bar: a selected tile or option row (sel).
// Text with its cells (drawTextOn: a drive card, a file row) is noted without its bg: there the
// pixel 2 px left of it, which is its row's or card's face, says.
static bool highlighted(const char* text)
{
    const Text* t = nullptr;
    for (auto it = g_canvas.texts.rbegin(); it != g_canvas.texts.rend() && !t; ++it)
        if (it->s.find(text) != std::string::npos && it->bg != kNoBg) t = &*it;
    if (t) return t->bg == theme().sel;
    t = find(text);
    TEST_ASSERT_NOT_NULL_MESSAGE(t, text);
    return colourOf(g_fb, t->x - 2, t->y + 3) == rgb565to222(theme().sel);
}

// --- the list rows (Phase 3) -----------------------------------------------------
// A row's texts: its label at y + 1 (8x14), its control's at y + 4 (8x8), y its top.
static bool onRowBand(const Text& t, int y) { return t.y >= y && t.y < y + UI_ROW_H; }
// Exactly this text, drawn on the row whose top is y.
static bool onRow(const char* text, int y)
{
    for (const Text& t : g_canvas.texts)
        if (t.s == text && onRowBand(t, y)) return true;
    return false;
}
// The first text drawn on the row whose top is y that is not its label, or "".
static std::string valueAt(int y, const char* label)
{
    for (const Text& t : g_canvas.texts)
        if (onRowBand(t, y) && t.s != label) return t.s;
    return "";
}
// The value drawn right of a row's label on the list on show (a whole render), or "".
static std::string rowValue(MenuModel& m, int row, const char* label)
{
    render(m);
    return valueAt(m.rowY(row), label);
}
static std::array<int, 4> r4(UiRect r) { return {r.x, r.y, r.w, r.h}; }
// The header's WiFi glyph slot (ui_header_wifi), which a change of the connection repaints.
static constexpr std::array<int, 4> kHeaderWifi = {UI_WX + UI_WW - 42, UI_WY + 5, 32, 12};
// A row's toggle (STYLE_GUIDE 5.4) as painted: 1 on (MGREEN track), 0 off (D), -1 none.
static int toggleAt(int y)
{
    const uint8_t c = px(UI_ROW_RX - 25, y + 8);
    return c == raw(MC_MGREEN) ? 1 : c == raw(MC_D) ? 0 : -1;
}
// A row's segmented control: the option drawn in K, on the fill of the current one; or "".
static std::string segmentAt(int y)
{
    for (const Text& t : g_canvas.texts)
        if (onRowBand(t, y) && t.fg == MC_K && t.bg == kNoBg) return t.s;
    return "";
}

// --- the volume -----------------------------------------------------------------

static void touch(const char* dir, const std::string& name)
{
    std::string p = std::string(dir) + "/" + name;
    FILE* f = fopen(p.c_str(), "wb");
    TEST_ASSERT_NOT_NULL(f);
    fclose(f);
}

static void removeDir(const char* dir)
{
    DIR* d = opendir(dir);
    if (!d) return;
    while (dirent* e = readdir(d)) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        std::string p = std::string(dir) + "/" + e->d_name;
        struct stat st;
        if (stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) removeDir(p.c_str());
        else unlink(p.c_str());
    }
    closedir(d);
    rmdir(dir);
}

void setUp()
{
    strcpy(g_root, "/tmp/test_menu_XXXXXX");
    TEST_ASSERT_NOT_NULL(mkdtemp(g_root));
    snprintf(g_a, sizeof g_a, "%s/a", g_root);
    snprintf(g_b, sizeof g_b, "%s/b", g_root);
    mkdir(g_a, 0700);
    mkdir(g_b, 0700);
    memset(g_fb, kUntouched, sizeof g_fb);
    for (size_t i = 0; i < sizeof g_glyphs; i++) g_glyphs[i] = uint8_t(0x5A ^ i);
    g_canvas.texts.clear();
}
void tearDown() { removeDir(g_root); }

static bool load(FolderList& l, const char* dir, bool up = false, size_t maxEntries = kMenuMaxDisks,
                 size_t size = sizeof g_block)
{
    return l.load(dir, up, g_block, size, maxEntries);
}
static bool has(const FolderList& l, const char* name)
{
    return l.find(name) >= 0;
}
static std::string volumePath(const char* folder)
{
    return std::string(g_root) + folder;
}
static void makeDir(const char* folder)
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(volumePath(folder).c_str(), 0700));
}
// A model on this folder of the test's volume, listed the way menu.cpp does it.
static void browse(MenuModel& m, const char* folder)
{
    m.setFolder(folder);
    m.readFolder(g_root, g_block, sizeof g_block);
    m.showList(0);
}
static void moveCursorTo(MenuModel& m, const char* name)
{
    m.key(MenuKey::Home, true);
    const int i = m.list().find(name);
    TEST_ASSERT_TRUE_MESSAGE(i >= 0, name);
    for (int n = 0; n < i; n++) m.key(MenuKey::Down, true);
}
// Enter on this row, and the reading of the folder if that is what it asks for.
static MenuAct enterOn(MenuModel& m, const char* name)
{
    moveCursorTo(m, name);
    const MenuAct act = m.key(MenuKey::Enter, true);
    if (act == MenuAct::ReadFolder) m.readFolder(g_root, g_block, sizeof g_block);
    return act;
}

// From the main menu: onto this tile and into it.
static void openTile(MenuModel& m, MenuTile t)
{
    for (int i = 0; i < TILE_COLS; i++) {
        m.key(MenuKey::Up, true);
        m.key(MenuKey::Left, true);
    }
    const int n = int(t);
    if (n >= TILE_COLS) m.key(MenuKey::Down, true);
    for (int i = 0; i < n % TILE_COLS; i++) m.key(MenuKey::Right, true);
    TEST_ASSERT_EQUAL_INT(n, m.tile());
    m.key(MenuKey::Enter, true);
}
static void toRow(MenuModel& m, int r)
{
    for (int i = 0; i < 8; i++) m.key(MenuKey::Up, true);
    for (int i = 0; i < r; i++) m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_INT(r, m.row());
}
static void openDisksRow(MenuModel& m, DisksRow r)
{
    openTile(m, MenuTile::Disks);
    toRow(m, int(r));
}
// Setup -> Machine (Task 67), onto the Machine screen's first row.
static void openMachine(MenuModel& m)
{
    openTile(m, MenuTile::Setup);
    toRow(m, int(SetupRow::Machine));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Machine);
}
static void openMachineRow(MenuModel& m, MachineRow r)
{
    openMachine(m);
    toRow(m, int(r));
}
// Setup -> Keyboard (Task 47), or the Network tile (Task 67), onto this row.
static void openKeyboardRow(MenuModel& m, KeyboardRow r)
{
    openTile(m, MenuTile::Setup);
    toRow(m, int(SetupRow::Keyboard));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Keyboard);
    toRow(m, int(r));
}
// Setup -> Serial port (Task 70), onto this row.
static void openSerialRow(MenuModel& m, SerialRow r)
{
    openTile(m, MenuTile::Setup);
    toRow(m, int(SetupRow::Serial));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Serial);
    toRow(m, int(r));
}
static void openNetworkRow(MenuModel& m, NetworkRow r)
{
    openTile(m, MenuTile::Network);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Network);
    toRow(m, int(r));
}

// --- names ------------------------------------------------------------------

void test_display_name_truncation()
{
    const std::string forty = "0123456789012345678901234567890123456789";
    char out[kMenuNameCols + 1];
    menuDisplayName(forty.c_str(), out);
    TEST_ASSERT_EQUAL_size_t(36, strlen(out));
    TEST_ASSERT_EQUAL_CHAR('~', out[35]);
    TEST_ASSERT_EQUAL_STRING_LEN(forty.c_str(), out, 35);
}
void test_display_name_of_exactly_36_is_whole()
{
    const std::string n(36, 'x');
    char out[kMenuNameCols + 1];
    menuDisplayName(n.c_str(), out);
    TEST_ASSERT_EQUAL_STRING(n.c_str(), out);
}
void test_display_name_of_37_is_cut()
{
    const std::string n(37, 'x');
    char out[kMenuNameCols + 1];
    menuDisplayName(n.c_str(), out);
    TEST_ASSERT_EQUAL_size_t(36, strlen(out));
    TEST_ASSERT_EQUAL_CHAR('~', out[35]);
}
void test_is_disk_name()
{
    TEST_ASSERT_TRUE(menuIsDiskName("a.dsk"));
    TEST_ASSERT_TRUE(menuIsDiskName("GAME.DSK"));
    TEST_ASSERT_TRUE(menuIsDiskName("Mixed.DsK"));
    TEST_ASSERT_FALSE(menuIsDiskName(".dsk"));
    TEST_ASSERT_FALSE(menuIsDiskName("._GAME.DSK"));    // a Mac's shadow of the real one
    TEST_ASSERT_FALSE(menuIsDiskName("a.dsk.bak"));
    TEST_ASSERT_FALSE(menuIsDiskName("dsk"));
    TEST_ASSERT_FALSE(menuIsDiskName("a.ds"));
}
void test_hidden_names()
{
    TEST_ASSERT_TRUE(menuIsHiddenName("."));
    TEST_ASSERT_TRUE(menuIsHiddenName(".."));
    TEST_ASSERT_TRUE(menuIsHiddenName(".Trashes"));
    TEST_ASSERT_TRUE(menuIsHiddenName("System Volume Information"));
    TEST_ASSERT_TRUE(menuIsHiddenName("SYSTEM VOLUME INFORMATION"));
    TEST_ASSERT_FALSE(menuIsHiddenName("System"));
    TEST_ASSERT_FALSE(menuIsHiddenName("a.b"));
}

// --- paths ------------------------------------------------------------------

void test_join_path_within_and_past_the_limit()
{
    char out[8];
    TEST_ASSERT_TRUE(menuJoinPath("/a/", "b", "/", out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("/a/b/", out);
    TEST_ASSERT_TRUE(menuJoinPath("/", "123456", "", out, sizeof out));     // exactly fits
    TEST_ASSERT_EQUAL_STRING("/123456", out);
    TEST_ASSERT_FALSE(menuJoinPath("/", "1234567", "", out, sizeof out));
    TEST_ASSERT_FALSE(menuJoinPath("/", "123456", "/", out, sizeof out));
}
void test_parent_folder_keeps_what_it_left()
{
    char f[32] = "/coco/disks/", left[32];
    menuParentFolder(f, left);
    TEST_ASSERT_EQUAL_STRING("/coco/", f);
    TEST_ASSERT_EQUAL_STRING("disks", left);
    menuParentFolder(f, left);
    TEST_ASSERT_EQUAL_STRING("/", f);
    TEST_ASSERT_EQUAL_STRING("coco", left);
    menuParentFolder(f, left);      // nothing above the root
    TEST_ASSERT_EQUAL_STRING("/", f);
    TEST_ASSERT_EQUAL_STRING("", left);
}
// The Browser's path chip (Phase 4): the path whole when it fits, else ~ and its end.
void test_folder_is_shortened_from_the_left()
{
    char out[96];
    const int cols = 40;
    TEST_ASSERT_EQUAL_INT(6, ui_path_chip_text("/coco/", cols, out));
    TEST_ASSERT_EQUAL_STRING("/coco/", out);
    const std::string exact = "/" + std::string(38, 'x') + "/";
    TEST_ASSERT_EQUAL_INT(cols, ui_path_chip_text(exact.c_str(), cols, out));
    TEST_ASSERT_EQUAL_STRING(exact.c_str(), out);
    const std::string more = "/first/" + std::string(50, 'y') + "/end/";
    TEST_ASSERT_EQUAL_INT(cols, ui_path_chip_text(more.c_str(), cols, out));
    TEST_ASSERT_EQUAL_size_t(size_t(cols), strlen(out));
    TEST_ASSERT_EQUAL_CHAR('~', out[0]);
    TEST_ASSERT_EQUAL_STRING(more.c_str() + more.size() - (cols - 1), out + 1);
    // The room is what the title leaves: a longer title, a shorter chip; the chip ends at the
    // window's edge less 8 and starts 6 px after the title's last letter at the most.
    TEST_ASSERT_TRUE(ui_path_chip_cols("Hard disk 1") < ui_path_chip_cols("Drive 0"));
    for (const char* t : {"Drive 0", "Hard disk 1", "Cartridge"}) {
        const UiRect r = ui_path_chip_rect(ui_path_chip_cols(t));
        TEST_ASSERT_EQUAL_INT(UI_WX + UI_WW - 8, r.x + r.w);
        TEST_ASSERT_TRUE(r.x >= UI_WX + 50 + (int(strlen(t)) - 1) * UI_TITLE_PITCH + 9 + 6);
        TEST_ASSERT_TRUE(ui_path_chip_cols(t) >= 40);
    }
}

// --- listing ----------------------------------------------------------------

void test_list_sorts_ignoring_case_and_filters()
{
    for (const char* n : {"zeta.dsk", "ALPHA.DSK", "beta.Dsk", "notes.txt", "Gamma.dsk", "._ALPHA.DSK"}) touch(g_a, n);
    FolderList l;
    TEST_ASSERT_TRUE(load(l, g_a));
    TEST_ASSERT_EQUAL_INT(4, l.size());
    TEST_ASSERT_EQUAL_STRING("ALPHA.DSK", l.name(0));
    TEST_ASSERT_EQUAL_STRING("beta.Dsk", l.name(1));
    TEST_ASSERT_EQUAL_STRING("Gamma.dsk", l.name(2));
    TEST_ASSERT_EQUAL_STRING("zeta.dsk", l.name(3));
}
void test_up_then_folders_then_disks_each_sorted()
{
    for (const char* n : {"zed.dsk", "Able.DSK"}) touch(g_a, n);
    char sub[128];
    for (const char* n : {"yak", "Bear", "ape.dsk"}) {  // a folder may be called anything
        snprintf(sub, sizeof sub, "%s/%s", g_a, n);
        mkdir(sub, 0700);
    }
    FolderList l;
    TEST_ASSERT_TRUE(load(l, g_a, true));
    const char* want[] = {"..", "ape.dsk", "Bear", "yak", "Able.DSK", "zed.dsk"};
    const FolderList::Kind kinds[] = {FolderList::Kind::Up, FolderList::Kind::Folder, FolderList::Kind::Folder,
                                      FolderList::Kind::Folder, FolderList::Kind::Disk, FolderList::Kind::Disk};
    TEST_ASSERT_EQUAL_INT(6, l.size());
    for (int i = 0; i < 6; i++) {
        TEST_ASSERT_EQUAL_STRING(want[i], l.name(i));
        TEST_ASSERT_TRUE_MESSAGE(l.kind(i) == kinds[i], want[i]);
    }
}
void test_no_up_row_when_not_asked()
{
    touch(g_a, "a.dsk");
    FolderList l;
    load(l, g_a, false);
    TEST_ASSERT_EQUAL_INT(1, l.size());
    TEST_ASSERT_TRUE(l.kind(0) == FolderList::Kind::Disk);
}
void test_hidden_folders_and_files_do_not_list()
{
    char sub[128];
    for (const char* n : {".Spotlight-V100", "System Volume Information", "system volume information.d", "seen"}) {
        snprintf(sub, sizeof sub, "%s/%s", g_a, n);
        mkdir(sub, 0700);
    }
    touch(g_a, ".hidden.dsk");
    FolderList l;
    TEST_ASSERT_TRUE(load(l, g_a));
    TEST_ASSERT_EQUAL_INT(2, l.size());
    TEST_ASSERT_TRUE(has(l, "seen"));
    TEST_ASSERT_TRUE(has(l, "system volume information.d"));
    TEST_ASSERT_FALSE(has(l, ".."));    // the real one, as the host's readdir gives it
    TEST_ASSERT_FALSE(has(l, "."));
}
void test_list_of_a_missing_folder_fails_and_is_empty()
{
    touch(g_a, "a.dsk");
    FolderList l;
    load(l, g_a);
    TEST_ASSERT_FALSE(load(l, "/tmp/no/such/folder", true));
    TEST_ASSERT_EQUAL_INT(0, l.size());
    TEST_ASSERT_FALSE(l.full());
}
void test_list_stops_at_the_cap_and_says_so()
{
    char n[32];
    for (int i = 0; i < 1000; i++) {
        snprintf(n, sizeof n, "f%04d.dsk", i);
        touch(g_a, n);
    }
    FolderList l;
    TEST_ASSERT_TRUE(load(l, g_a, true, 256));
    TEST_ASSERT_TRUE(l.full());
    TEST_ASSERT_EQUAL_INT(257, l.size());   // .. isn't a name it holds
}
void test_exactly_the_cap_is_not_full()
{
    for (int i = 0; i < 20; i++) touch(g_a, "f" + std::to_string(i) + ".dsk");
    FolderList l;
    load(l, g_a, false, 20);
    TEST_ASSERT_FALSE(l.full());
    TEST_ASSERT_EQUAL_INT(20, l.size());
}
void test_folders_survive_the_cap()
{
    char n[32], sub[128];
    for (int i = 0; i < 300; i++) {
        snprintf(n, sizeof n, "a%04d.dsk", i);      // sort and likely read before the folders
        touch(g_a, n);
    }
    for (int i = 0; i < 5; i++) {
        snprintf(sub, sizeof sub, "%s/zfolder%d", g_a, i);
        mkdir(sub, 0700);
    }
    FolderList l;
    TEST_ASSERT_TRUE(load(l, g_a, false, 256));
    TEST_ASSERT_TRUE(l.full());
    TEST_ASSERT_EQUAL_INT(256, l.size());
    for (int i = 0; i < 5; i++) {
        snprintf(n, sizeof n, "zfolder%d", i);
        TEST_ASSERT_TRUE_MESSAGE(has(l, n), n);
        TEST_ASSERT_TRUE(l.kind(l.find(n)) == FolderList::Kind::Folder);
    }
    TEST_ASSERT_TRUE(l.kind(5) == FolderList::Kind::Disk);
}
void test_folders_survive_a_small_block()
{
    char n[80], sub[128];
    for (int i = 0; i < 200; i++) {
        snprintf(n, sizeof n, "a_name_long_enough_to_fill_the_block_%04d.dsk", i);
        touch(g_a, n);
    }
    for (int i = 0; i < 5; i++) {
        snprintf(sub, sizeof sub, "%s/zfolder%d", g_a, i);
        mkdir(sub, 0700);
    }
    FolderList l;
    TEST_ASSERT_TRUE(load(l, g_a, false, kMenuMaxDisks, 400));
    TEST_ASSERT_TRUE(l.full());
    TEST_ASSERT_TRUE(l.size() > 5 && l.size() < 205);
    for (int i = 0; i < 5; i++) {
        snprintf(n, sizeof n, "zfolder%d", i);
        TEST_ASSERT_TRUE_MESSAGE(has(l, n), n);
    }
}
void test_list_stops_when_the_block_is_used_up()
{
    char n[80];
    for (int i = 0; i < 20; i++) {
        snprintf(n, sizeof n, "a_name_long_enough_to_use_the_block_%04d.dsk", i);
        touch(g_a, n);
    }
    FolderList l;
    TEST_ASSERT_TRUE(load(l, g_a, false, kMenuMaxDisks, 300));
    TEST_ASSERT_TRUE(l.full());
    TEST_ASSERT_TRUE(l.size() > 0 && l.size() < 20);
}
void test_without_a_block_only_up_shows_and_it_says_so()
{
    touch(g_a, "a.dsk");
    FolderList l;
    TEST_ASSERT_TRUE(l.load(g_a, true, nullptr, 0));
    TEST_ASSERT_TRUE(l.full());
    TEST_ASSERT_EQUAL_INT(1, l.size());
    TEST_ASSERT_TRUE(l.kind(0) == FolderList::Kind::Up);
}
// All of it, or std::vector and std::string would bring back the malloc that goes to PSRAM.
void test_every_name_is_inside_the_block()
{
    char sub[128];
    snprintf(sub, sizeof sub, "%s/folder", g_a);
    mkdir(sub, 0700);
    for (int i = 0; i < 200; i++) touch(g_a, "file_" + std::to_string(i) + ".dsk");
    FolderList l;
    load(l, g_a);
    TEST_ASSERT_EQUAL_INT(201, l.size());
    for (int i = 0; i < l.size(); i++) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(l.name(i));
        TEST_ASSERT_TRUE(p >= g_block && p + strlen(l.name(i)) < g_block + sizeof g_block);
    }
}
void test_a_list_costs_two_bytes_more_than_its_names()
{
    std::string n(40, 'x');
    for (int i = 0; i < 10; i++) touch(g_a, n + char('0' + i) + ".dsk");
    FolderList l;
    const size_t need = 10 * (45 + 1 + 2);
    TEST_ASSERT_TRUE(load(l, g_a, false, kMenuMaxDisks, need));
    TEST_ASSERT_FALSE(l.full());
    TEST_ASSERT_EQUAL_INT(10, l.size());
    TEST_ASSERT_TRUE(load(l, g_a, false, kMenuMaxDisks, need - 1));
    TEST_ASSERT_TRUE(l.full());
    TEST_ASSERT_EQUAL_INT(9, l.size());
}
void test_clear_gives_the_block_back()
{
    touch(g_a, "a.dsk");
    FolderList l;
    load(l, g_a);
    TEST_ASSERT_EQUAL_PTR(g_block, l.clear());
    TEST_ASSERT_EQUAL_INT(0, l.size());
    TEST_ASSERT_NULL(l.clear());
}
void test_a_failed_load_still_gives_its_block_back()
{
    FolderList l;
    l.load("/tmp/no/such/folder", true, g_block, sizeof g_block);
    TEST_ASSERT_EQUAL_PTR(g_block, l.clear());
}

// --- browsing ---------------------------------------------------------------

void test_starts_in_coco()
{
    MenuModel m;
    TEST_ASSERT_EQUAL_STRING("/coco/", m.folder());
}
void test_going_in_and_up_builds_the_paths()
{
    makeDir("/a/deep");
    touch(volumePath("/a/deep").c_str(), "D.DSK");
    MenuModel m;
    browse(m, "/");
    TEST_ASSERT_FALSE(has(m.list(), ".."));     // none at the root
    TEST_ASSERT_TRUE(enterOn(m, "a") == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_STRING("/a/", m.folder());
    TEST_ASSERT_TRUE(m.list().kind(0) == FolderList::Kind::Up);
    TEST_ASSERT_TRUE(enterOn(m, "deep") == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_STRING("/a/deep/", m.folder());
    TEST_ASSERT_TRUE(enterOn(m, "D.DSK") == MenuAct::Mount);
    char path[kMenuPathSize];
    TEST_ASSERT_TRUE(m.diskPath(path, sizeof path));
    TEST_ASSERT_EQUAL_STRING("/a/deep/D.DSK", path);
    TEST_ASSERT_TRUE(enterOn(m, "..") == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_STRING("/a/", m.folder());
    TEST_ASSERT_TRUE(enterOn(m, "..") == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_STRING("/", m.folder());
    TEST_ASSERT_FALSE(has(m.list(), ".."));
}
void test_a_disk_at_the_root_has_one_slash()
{
    touch(g_root, "R.DSK");
    MenuModel m;
    browse(m, "/");
    TEST_ASSERT_TRUE(enterOn(m, "R.DSK") == MenuAct::Mount);
    char path[kMenuPathSize];
    TEST_ASSERT_TRUE(m.diskPath(path, sizeof path));
    TEST_ASSERT_EQUAL_STRING("/R.DSK", path);
}
void test_same_name_in_two_folders_gives_two_paths()
{
    touch(g_a, "GAME.DSK");
    touch(g_b, "GAME.DSK");
    char one[kMenuPathSize], two[kMenuPathSize];
    MenuModel m;
    browse(m, "/a/");
    TEST_ASSERT_TRUE(enterOn(m, "GAME.DSK") == MenuAct::Mount);
    TEST_ASSERT_TRUE(m.diskPath(one, sizeof one));
    browse(m, "/b/");
    TEST_ASSERT_TRUE(enterOn(m, "GAME.DSK") == MenuAct::Mount);
    TEST_ASSERT_TRUE(m.diskPath(two, sizeof two));
    TEST_ASSERT_EQUAL_STRING("/a/GAME.DSK", one);
    TEST_ASSERT_EQUAL_STRING("/b/GAME.DSK", two);
}
void test_cursor_returns_to_the_folder_it_came_from()
{
    char name[32], sub[128];
    for (int i = 0; i < 40; i++) {
        snprintf(name, sizeof name, "f%02d", i);
        snprintf(sub, sizeof sub, "%s/%s", g_a, name);
        mkdir(sub, 0700);
    }
    MenuModel m;
    browse(m, "/a/");
    TEST_ASSERT_TRUE(enterOn(m, "f30") == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_INT(0, m.listCursor());
    TEST_ASSERT_TRUE(enterOn(m, "..") == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_STRING("f30", m.list().name(m.listCursor()));
    render(m);
    TEST_ASSERT_TRUE(highlighted("f30"));     // and on the screen
}
void test_a_new_folder_starts_at_the_top()
{
    makeDir("/a/sub");
    touch(g_a, "x.dsk");
    MenuModel m;
    browse(m, "/a/");
    TEST_ASSERT_TRUE(enterOn(m, "sub") == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_INT(0, m.listCursor());
    render(m);
    TEST_ASSERT_TRUE(highlighted(".."));
}
void test_the_folder_is_remembered_between_lists()
{
    MenuModel m;
    openTile(m, MenuTile::Disks);
    browse(m, "/");
    enterOn(m, "b");
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::CloseList);
    m.hideList();
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    TEST_ASSERT_EQUAL_STRING("/b/", m.folder());
}
// The nearest that exists, saying nothing: /coco/ not being there is no error.
void test_a_start_folder_that_is_not_there_falls_back_quietly()
{
    MenuModel m;
    m.setFolder("/coco/");
    m.readFolder(g_root, g_block, sizeof g_block);
    TEST_ASSERT_EQUAL_STRING("/", m.folder());
    m.showList(0);
    TEST_ASSERT_TRUE(has(m.list(), "a"));
    render(m);
    TEST_ASSERT_FALSE(shown("Cannot"));
}
void test_a_folder_that_cannot_be_read_says_so_and_stays_usable()
{
    makeDir("/a/gone");
    touch(g_a, "here.dsk");
    MenuModel m;
    browse(m, "/a/");
    moveCursorTo(m, "gone");
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ReadFolder);
    removeDir(volumePath("/a/gone").c_str());
    m.readFolder(g_root, g_block, sizeof g_block);
    TEST_ASSERT_EQUAL_STRING("/a/", m.folder());
    render(m);
    TEST_ASSERT_TRUE(shown("Cannot read gone"));
    TEST_ASSERT_TRUE(shown("here.dsk"));
    TEST_ASSERT_TRUE(enterOn(m, "here.dsk") == MenuAct::Mount);
}
void test_a_card_that_cannot_be_read_says_so_and_esc_leaves()
{
    MenuModel m;
    m.setFolder("/");
    m.readFolder("/tmp/no/such/card", g_block, sizeof g_block);
    m.showList(0);
    render(m);
    TEST_ASSERT_TRUE(shown("Cannot read the card"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::CloseList);
}
void test_the_card_failing_on_open_is_on_the_status_line()
{
    MenuModel m;
    m.readFolder("/tmp/no/such/card", g_block, sizeof g_block);
    TEST_ASSERT_EQUAL_STRING("/", m.folder());
    TEST_ASSERT_EQUAL_INT(0, m.list().size());
    m.showList(0);
    render(m);
    const Text* t = find("Cannot read the card");
    TEST_ASSERT_NOT_NULL(t);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_Y, t->y);
}

// With the slashes 82 long; kMenuPathSize leaves room for 120, so a further 40 won't go.
static std::string longFolder(const char* a, const char* b)
{
    return "/" + std::string(a) + "/" + b + "/";
}
void test_a_folder_too_long_is_refused_and_nothing_moves()
{
    const std::string n40(40, 'x'), n39(39, 'y'), n40b(40, 'z');
    std::string f = longFolder(n40.c_str(), n39.c_str());
    makeDir(("/" + n40).c_str());
    makeDir(f.c_str());
    makeDir((f + n40b).c_str());
    MenuModel m;
    browse(m, f.c_str());
    TEST_ASSERT_TRUE(enterOn(m, n40b.c_str()) == MenuAct::None);
    TEST_ASSERT_EQUAL_STRING(f.c_str(), m.folder());
    TEST_ASSERT_EQUAL_STRING(n40b.c_str(), m.list().name(m.listCursor()));
    render(m);
    TEST_ASSERT_TRUE(shown("Folder path too long"));
}
void test_the_longest_folder_that_fits_goes_in()
{
    // kMenuPathSize - 1 with the last slash.
    const std::string n40(40, 'x'), n39(39, 'y'), last(kMenuPathSize - 1 - 82 - 1, 'z');
    std::string f = longFolder(n40.c_str(), n39.c_str());
    makeDir(("/" + n40).c_str());
    makeDir(f.c_str());
    makeDir((f + last).c_str());
    MenuModel m;
    browse(m, f.c_str());
    TEST_ASSERT_TRUE(enterOn(m, last.c_str()) == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_size_t(kMenuPathSize - 1, strlen(m.folder()));
    TEST_ASSERT_TRUE(enterOn(m, "..") == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_STRING(f.c_str(), m.folder());
}
void test_a_disk_path_too_long_is_refused_and_the_list_stays()
{
    const std::string n40(40, 'x'), n39(39, 'y'), last(kMenuPathSize - 1 - 82 - 1, 'z');
    const std::string f = longFolder(n40.c_str(), n39.c_str()) + last + "/";
    makeDir(("/" + n40).c_str());
    makeDir(longFolder(n40.c_str(), n39.c_str()).c_str());
    makeDir(f.c_str());
    touch(volumePath(f.c_str()).c_str(), "A.DSK");
    MenuModel m;
    browse(m, f.c_str());
    TEST_ASSERT_TRUE(enterOn(m, "A.DSK") == MenuAct::None);
    TEST_ASSERT_TRUE(m.inList());
    render(m);
    TEST_ASSERT_TRUE(shown("Path too long"));
}
void test_a_folder_at_the_limit_shows_shortened_from_the_left()
{
    const std::string a = "/" + std::string(40, 'x'), b = a + "/" + std::string(30, 'y'), f = b + "/end/";
    makeDir(a.c_str());
    makeDir(b.c_str());
    makeDir(f.c_str());
    MenuModel m;
    browse(m, f.c_str());
    render(m);
    const Text* t = find("/end/");
    TEST_ASSERT_NOT_NULL(t);
    TEST_ASSERT_EQUAL_INT(UI_WY + 7, t->y);                    // in the path chip
    TEST_ASSERT_EQUAL_CHAR('~', t->s[0]);
    const size_t cols = size_t(ui_path_chip_cols("Drive 0"));
    TEST_ASSERT_TRUE(f.size() > cols);
    TEST_ASSERT_TRUE(t->s.size() == cols && t->s.find("/end/") == cols - 5);
    TEST_ASSERT_EQUAL_INT(UI_WX + UI_WW - 8, t->x + int(cols) * 8 + 6);     // the chip ends at the edge less 8
}

// --- blank names ------------------------------------------------------------

void test_blank_name_skips_what_exists()
{
    char name[16];
    TEST_ASSERT_TRUE(menuBlankName([](const char*) { return false; }, name));
    TEST_ASSERT_EQUAL_STRING("NEW000.dsk", name);
    static int calls;
    calls = 0;
    TEST_ASSERT_TRUE(menuBlankName([](const char*) { return calls++ < 3; }, name));
    TEST_ASSERT_EQUAL_STRING("NEW003.dsk", name);
    TEST_ASSERT_FALSE(menuBlankName([](const char*) { return true; }, name));
}

// --- the main menu -------------------------------------------------------------

// sv_menu.cpp's 4x2 grid and order, Network in the source's WiFi place (Task 67).
void test_main_menu_shows_eight_tiles_on_disks()
{
    MenuModel m;
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
    TEST_ASSERT_EQUAL_INT(4, TILE_COLS);
    TEST_ASSERT_EQUAL_INT(8, int(MenuTile::Count));
    render(m);
    TEST_ASSERT_TRUE(shown("MENU"));
    for (const char* k : {"\x18\x19\x1b\x1a", "Move", "ENTER", "Open", "ESC", "Close", "F3"}) TEST_ASSERT_TRUE_MESSAGE(shown(k), k);
    const char* const labels[] = {"Disks", "Cartridge", "Setup", "Network", "Reset", "Debug", "About", "Resume"};
    // STYLE_GUIDE 7.1: 136x66 cards from (36,30), gaps 8 and 6.
    TEST_ASSERT_EQUAL_INT(36, tileX(0));
    TEST_ASSERT_EQUAL_INT(30, tileY(0));
    TEST_ASSERT_EQUAL_INT(36 + 3 * 144, tileX(3));
    TEST_ASSERT_EQUAL_INT(102, tileY(4));
    for (int i = 0; i < 8; i++) {
        const Text* t = nullptr;
        for (const Text& x : g_canvas.texts)
            if (x.s == labels[i] && x.bg != kNoBg) t = &x;
        TEST_ASSERT_NOT_NULL_MESSAGE(t, labels[i]);
        TEST_ASSERT_EQUAL_INT(tileX(i) + UI_TILE_W / 2, t->x);     // centred: TC_DATUM
        TEST_ASSERT_EQUAL_INT(tileY(i) + 44, t->y);
        TEST_ASSERT_EQUAL_INT(i == 0, t->bg == theme().sel);
    }
    // The description of the selected tile.
    TEST_ASSERT_TRUE(shown("\x10 Mount and eject .DSK and .VHD images"));
}
// sv_menu_on_key: no wrap at any edge.
void test_grid_moves_stop_at_the_edges()
{
    MenuModel m;
    m.key(MenuKey::Left, true);
    m.key(MenuKey::Up, true);
    TEST_ASSERT_EQUAL_INT(0, m.tile());
    m.key(MenuKey::Right, true);
    TEST_ASSERT_EQUAL_INT(1, m.tile());
    m.key(MenuKey::Right, true);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_EQUAL_INT(3, m.tile());
    m.key(MenuKey::Right, true);
    TEST_ASSERT_EQUAL_INT(3, m.tile());
    m.key(MenuKey::Up, true);
    TEST_ASSERT_EQUAL_INT(3, m.tile());
    m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_INT(7, m.tile());
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_EQUAL_INT(7, m.tile());
    m.key(MenuKey::Left, true);
    TEST_ASSERT_EQUAL_INT(6, m.tile());
    m.key(MenuKey::Left, true);
    m.key(MenuKey::Left, true);
    TEST_ASSERT_EQUAL_INT(4, m.tile());
    m.key(MenuKey::Left, true);
    TEST_ASSERT_EQUAL_INT(4, m.tile());
    m.key(MenuKey::Up, true);
    TEST_ASSERT_EQUAL_INT(0, m.tile());
    render(m);
    TEST_ASSERT_TRUE(highlighted("Disks"));
}
void test_enter_on_each_tile()
{
    const MenuScreen screens[] = {MenuScreen::Disks, MenuScreen::Cartridge, MenuScreen::Setup, MenuScreen::Network,
                                  MenuScreen::Main,  MenuScreen::Debug,     MenuScreen::About};
    for (int t = 0; t < 7; t++) {
        MenuModel m;
        openTile(m, MenuTile(t));
        TEST_ASSERT_TRUE(m.screen() == screens[t]);
        TEST_ASSERT_TRUE(m.popup() == (MenuTile(t) == MenuTile::Reset ? MenuPopup::Reset : MenuPopup::None));
    }
    MenuModel m;
    for (int i = 0; i < 3; i++) m.key(MenuKey::Right, true);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_INT(int(MenuTile::Resume), m.tile());
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Close);
}
void test_esc_goes_back_to_the_tile_that_opened_the_screen()
{
    const MenuTile tiles[] = {MenuTile::Disks, MenuTile::Cartridge, MenuTile::Setup, MenuTile::Network,
                              MenuTile::Debug, MenuTile::About};
    for (MenuTile t : tiles) {
        MenuModel m;
        openTile(m, t);
        m.key(MenuKey::Down, true);
        TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
        TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
        TEST_ASSERT_EQUAL_INT(int(t), m.tile());
    }
    MenuModel m;
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::Close);
}
void test_enter_on_about_goes_back_too()
{
    MenuModel m;
    openTile(m, MenuTile::About);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
    TEST_ASSERT_EQUAL_INT(int(MenuTile::About), m.tile());
}
// Every screen, popup and step of one.
void test_f3_closes_from_every_state()
{
    for (int s = 0; s < 12; s++) {
        MenuModel m;
        switch (s) {
        case 10: openKeyboardRow(m, KeyboardRow::Mode); break;
        case 11: openNetworkRow(m, NetworkRow::Network); break;
        case 1: openTile(m, MenuTile::Disks); break;
        case 2: openTile(m, MenuTile::Disks); browse(m, "/"); break;
        case 3: openMachine(m); break;
        case 4: openTile(m, MenuTile::Setup); break;
        case 5: openTile(m, MenuTile::About); break;
        case 6: openTile(m, MenuTile::Reset); break;
        case 7: openMachineRow(m, MachineRow::Memory); m.key(MenuKey::Enter, true); break;
        case 8: openMachineRow(m, MachineRow::Cpu); m.key(MenuKey::Enter, true); break;
        case 9:
            openMachineRow(m, MachineRow::Cpu);
            m.key(MenuKey::Enter, true);
            m.key(MenuKey::Down, true);
            m.key(MenuKey::Enter, true);
            TEST_ASSERT_TRUE(m.confirming());
            break;
        default: break;
        }
        TEST_ASSERT_TRUE_MESSAGE(m.key(MenuKey::F3, true) == MenuAct::Close, std::to_string(s).c_str());
    }
}
// Typematic repeats move cursors and nothing else.
void test_held_keys_only_move_the_cursor()
{
    MenuModel m;
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, false) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
    m.key(MenuKey::Down, false);
    TEST_ASSERT_EQUAL_INT(TILE_COLS, m.tile());
    m.key(MenuKey::Up, true);
    openTile(m, MenuTile::Setup);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, false) == MenuAct::None);
    TEST_ASSERT_FALSE(m.settings().joyLeft);
    m.key(MenuKey::Down, false);
    TEST_ASSERT_EQUAL_INT(1, m.row());
    TEST_ASSERT_TRUE(m.key(MenuKey::F3, false) == MenuAct::None);
}
void test_function_keys_work_from_any_screen()
{
    MenuModel m;
    TEST_ASSERT_TRUE(m.key(MenuKey::F11, true) == MenuAct::Perf);
    TEST_ASSERT_TRUE(m.settings().perfOn);
    TEST_ASSERT_TRUE(m.key(MenuKey::F12, true) == MenuAct::SoftReset);
    TEST_ASSERT_TRUE(m.key(MenuKey::CtrlF12, true) == MenuAct::HardReset);
    openTile(m, MenuTile::Setup);
    render(m);
    TEST_ASSERT_EQUAL_INT(1, toggleAt(m.rowY(int(SetupRow::Perf))));
    TEST_ASSERT_TRUE(m.key(MenuKey::F11, true) == MenuAct::Perf);
    renderChanges(m);       // the Perf row, live
    TEST_ASSERT_TRUE(shown("Perf overlay"));
    TEST_ASSERT_EQUAL_INT(0, toggleAt(m.rowY(int(SetupRow::Perf))));
    m.key(MenuKey::Esc, true);
    openTile(m, MenuTile::Disks);
    m.showList(0);
    TEST_ASSERT_TRUE(m.key(MenuKey::F11, true) == MenuAct::Perf);
    TEST_ASSERT_TRUE(m.settings().perfOn);
    TEST_ASSERT_TRUE(m.key(MenuKey::F12, true) == MenuAct::SoftReset);
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::CloseList);
    m.hideList();
    m.key(MenuKey::Esc, true);
    openTile(m, MenuTile::Reset);
    TEST_ASSERT_TRUE(m.key(MenuKey::CtrlF12, true) == MenuAct::HardReset);
}
void test_reopen_starts_on_main_on_the_last_tile()
{
    MenuModel m;
    openTile(m, MenuTile::Setup);
    m.reopen();
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
    TEST_ASSERT_EQUAL_INT(int(MenuTile::Setup), m.tile());
    openTile(m, MenuTile::Reset);
    m.reopen();
    TEST_ASSERT_TRUE(m.popup() == MenuPopup::None);
}

// --- reset ------------------------------------------------------------------

// F12 and Ctrl+F12, the menu's resets: hard wins in either order, and none is lost.
void test_reset_requests_hard_wins_over_soft()
{
    std::atomic<int> r{kResetNone};
    menuRequestReset(r, kResetSoft);
    TEST_ASSERT_EQUAL_INT(kResetSoft, r.load());
    menuRequestReset(r, kResetHard);
    TEST_ASSERT_EQUAL_INT(kResetHard, r.load());
    menuRequestReset(r, kResetSoft);    // an F12 after a size or CPU change's hard reset
    TEST_ASSERT_EQUAL_INT(kResetHard, r.load());
    menuRequestReset(r, kResetHard);
    TEST_ASSERT_EQUAL_INT(kResetHard, r.load());
    r.store(kResetNone);                // emuTask took it
    menuRequestReset(r, kResetSoft);
    menuRequestReset(r, kResetSoft);
    TEST_ASSERT_EQUAL_INT(kResetSoft, r.load());
}
void test_reset_popup_soft_hard_cancel()
{
    MenuModel m;
    openTile(m, MenuTile::Reset);
    TEST_ASSERT_EQUAL_INT(0, m.popupCursor());
    render(m);
    TEST_ASSERT_TRUE(shown("Reset machine?"));
    TEST_ASSERT_TRUE(highlighted("Soft reset"));
    TEST_ASSERT_FALSE(highlighted("Hard reset"));
    TEST_ASSERT_TRUE(shown("Cancel"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::SoftReset);
    TEST_ASSERT_TRUE(m.popup() == MenuPopup::None);

    openTile(m, MenuTile::Reset);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::HardReset);

    openTile(m, MenuTile::Reset);
    for (int i = 0; i < 4; i++) m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_INT(2, m.popupCursor());
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.popup() == MenuPopup::None);
    TEST_ASSERT_EQUAL_INT(int(MenuTile::Reset), m.tile());

    openTile(m, MenuTile::Reset);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.popup() == MenuPopup::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
    openTile(m, MenuTile::Reset);
    TEST_ASSERT_EQUAL_INT(0, m.popupCursor());      // Soft again
}

// --- machine ----------------------------------------------------------------

void test_memory_picker_marks_the_current_size()
{
    MenuModel m;
    openMachineRow(m, MachineRow::Memory);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.popup() == MenuPopup::Memory);
    TEST_ASSERT_EQUAL_INT(0, m.popupCursor());
    render(m);
    TEST_ASSERT_TRUE(shown("CoCo 3 Memory"));
    TEST_ASSERT_TRUE(highlighted("512K"));
    const Text* cur = find("(current)");
    TEST_ASSERT_NOT_NULL(cur);
    TEST_ASSERT_EQUAL_INT(find("512K")->y + 3, cur->y);      // same row: the 8x8 value 3 lower
    // The machine's own size: nothing happens, the popup goes.
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.popup() == MenuPopup::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Machine);
    TEST_ASSERT_EQUAL_INT(int(MachineRow::Memory), m.row());
}
void test_memory_picker_confirms_with_no_first()
{
    MenuModel m;
    openMachineRow(m, MachineRow::Memory);
    m.key(MenuKey::Enter, true);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.confirming());
    TEST_ASSERT_EQUAL_INT(0, m.popupCursor());
    render(m);
    TEST_ASSERT_TRUE(said("Set CoCo 3 memory to 2048K and reset?"));
    TEST_ASSERT_TRUE(highlighted("No"));
    TEST_ASSERT_FALSE(highlighted("Yes"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);     // No
    TEST_ASSERT_TRUE(m.popup() == MenuPopup::None);
    TEST_ASSERT_FALSE(m.settings().ram2M);
}
void test_memory_picker_yes_gives_the_memory_act()
{
    MenuModel m;
    m.setCpu6309(true);
    openMachineRow(m, MachineRow::Memory);
    m.key(MenuKey::Enter, true);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Enter, true);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Memory);
    TEST_ASSERT_TRUE(m.settings().ram2M);
    TEST_ASSERT_TRUE(m.settings().cpu6309);         // the other as the machine has it
    TEST_ASSERT_TRUE(m.popup() == MenuPopup::None);
    // Asked again, 2048K is now the current one.
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_EQUAL_INT(1, m.popupCursor());
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
}
void test_cpu_picker_yes_gives_the_cpu_act()
{
    MenuModel m;
    m.setRam2M(true);
    openMachineRow(m, MachineRow::Cpu);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.popup() == MenuPopup::Cpu);
    render(m);
    TEST_ASSERT_TRUE(shown("Choose CPU"));
    TEST_ASSERT_TRUE(highlighted("6809  (Motorola MC6809)"));
    TEST_ASSERT_EQUAL_INT(find("6809  (Motorola")->y + 3, find("(current)")->y);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.confirming());
    render(m);
    TEST_ASSERT_TRUE(shown("Switch to the HD6309 and reset?"));
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Cpu);
    TEST_ASSERT_TRUE(m.settings().cpu6309);
    TEST_ASSERT_TRUE(m.settings().ram2M);
}
void test_picker_esc_steps_back_one()
{
    MenuModel m;
    m.setCpu6309(true);
    openMachineRow(m, MachineRow::Cpu);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_EQUAL_INT(1, m.popupCursor());      // the machine's, preselected
    m.key(MenuKey::Up, true);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.confirming());
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_FALSE(m.confirming());
    TEST_ASSERT_TRUE(m.popup() == MenuPopup::Cpu);
    TEST_ASSERT_EQUAL_INT(0, m.popupCursor());      // on the one picked
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_TRUE(m.popup() == MenuPopup::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Machine);
    TEST_ASSERT_EQUAL_INT(int(MachineRow::Cpu), m.row());
    TEST_ASSERT_TRUE(m.settings().cpu6309);
}
void test_machine_rows_show_the_machine()
{
    MenuModel m;
    m.setRam2M(true);
    m.setCpu6309(true);
    openMachine(m);
    render(m);
    // Segmented controls (STYLE_GUIDE 7.3), the current option filled.
    TEST_ASSERT_EQUAL_STRING("2048K", segmentAt(m.rowY(int(MachineRow::Memory))).c_str());
    TEST_ASSERT_EQUAL_STRING("6309", segmentAt(m.rowY(int(MachineRow::Cpu))).c_str());
    TEST_ASSERT_EQUAL_STRING("RGB", segmentAt(m.rowY(int(MachineRow::Monitor))).c_str());
    TEST_ASSERT_EQUAL_STRING("Off", segmentAt(m.rowY(int(MachineRow::Artifact))).c_str());
    TEST_ASSERT_TRUE(onRow("512K", m.rowY(int(MachineRow::Memory))));       // the other option too
    TEST_ASSERT_TRUE(onRow("6809", m.rowY(int(MachineRow::Cpu))));
    TEST_ASSERT_TRUE(highlighted("Memory"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::None);     // a picker's row: Enter only
}
void test_monitor_brings_the_artifact_mode_it_implies()
{
    MenuModel m;
    openMachineRow(m, MachineRow::Monitor);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Monitor);
    TEST_ASSERT_TRUE(m.settings().composite);
    TEST_ASSERT_EQUAL_UINT8(1, m.settings().artifact);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Monitor);
    TEST_ASSERT_FALSE(m.settings().composite);
    TEST_ASSERT_EQUAL_UINT8(0, m.settings().artifact);
    m.key(MenuKey::Left, true);
    render(m);
    TEST_ASSERT_EQUAL_STRING("Composite", segmentAt(m.rowY(int(MachineRow::Monitor))).c_str());
    TEST_ASSERT_EQUAL_STRING("A", segmentAt(m.rowY(int(MachineRow::Artifact))).c_str());
}
void test_artifact_cycles_both_ways()
{
    MenuModel m;
    openMachineRow(m, MachineRow::Artifact);
    const uint8_t fwd[] = {1, 2, 0};
    for (uint8_t want : fwd) {
        TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Artifact);
        TEST_ASSERT_EQUAL_UINT8(want, m.settings().artifact);
    }
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::Artifact);
    TEST_ASSERT_EQUAL_UINT8(2, m.settings().artifact);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Artifact);
    TEST_ASSERT_EQUAL_UINT8(0, m.settings().artifact);
}
// Task 47: the row's label, with room before its value.
void test_machine_artifact_label()
{
    MenuModel m;
    openMachineRow(m, MachineRow::Artifact);
    for (int a = 0; a < 3; a++) {
        render(m);
        const int y = m.rowY(int(MachineRow::Artifact));
        TEST_ASSERT_TRUE(drawnAt("COMPOSITE-RGB Artifact", y + 1));
        TEST_ASSERT_TRUE(highlighted("COMPOSITE-RGB Artifact"));
        const char* const want[3] = {"Off", "A", "B"};
        TEST_ASSERT_EQUAL_STRING(want[a], segmentAt(y).c_str());
        const Text* label = find("COMPOSITE-RGB Artifact");
        const Text* value = nullptr;        // the segments' left-most text
        for (const Text& t : g_canvas.texts)
            if (onRowBand(t, y) && &t != label && (!value || t.x < value->x)) value = &t;
        TEST_ASSERT_NOT_NULL(value);
        TEST_ASSERT_TRUE(label->x + g_canvas.textWidth(label->s.c_str()) + 16 <= value->x);
        m.key(MenuKey::Right, true);
    }
    TEST_ASSERT_FALSE(onRow("Artifact", m.rowY(int(MachineRow::Artifact))));
}

// --- setup ------------------------------------------------------------------

static void assertChangesOnlyIn(std::initializer_list<std::array<int, 4>> rects, const char* what);

void test_setup_rows_toggle_live()
{
    MenuModel m;
    openTile(m, MenuTile::Setup);
    render(m);
    TEST_ASSERT_TRUE(shown("Settings"));
    TEST_ASSERT_EQUAL_STRING("Right", segmentAt(m.rowY(int(SetupRow::Joystick))).c_str());
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Joystick);
    TEST_ASSERT_TRUE(m.settings().joyLeft);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Joystick);
    TEST_ASSERT_FALSE(m.settings().joyLeft);
    // Key stick (Task 66): Off, Right, Left; ENTER and RIGHT go forward, LEFT back, wrapping.
    m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_INT(int(SetupRow::KeyJoystick), m.row());
    TEST_ASSERT_EQUAL_STRING("Off", segmentAt(m.rowY(int(SetupRow::KeyJoystick))).c_str());
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::KeyJoystick);
    TEST_ASSERT_EQUAL_INT(1, m.settings().keyJoy);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::KeyJoystick);
    TEST_ASSERT_EQUAL_INT(2, m.settings().keyJoy);
    render(m);
    TEST_ASSERT_EQUAL_STRING("Left", segmentAt(m.rowY(int(SetupRow::KeyJoystick))).c_str());
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::KeyJoystick);
    TEST_ASSERT_EQUAL_INT(0, m.settings().keyJoy);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::KeyJoystick);
    TEST_ASSERT_EQUAL_INT(2, m.settings().keyJoy);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::KeyJoystick);
    TEST_ASSERT_EQUAL_INT(1, m.settings().keyJoy);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::KeyJoystick);
    TEST_ASSERT_EQUAL_INT(0, m.settings().keyJoy);
    TEST_ASSERT_FALSE(m.settings().joyLeft);        // the mouse's side is its own
    // Keyboard: Left and Right do nothing, only Enter opens it.
    m.key(MenuKey::Down, true);
    const MenuSettings before = m.settings();
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::None);
    TEST_ASSERT_EQUAL_MEMORY(&before, &m.settings(), sizeof before);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Setup);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Perf);
    TEST_ASSERT_TRUE(m.settings().perfOn);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Setup);
    // Serial port (Task 70): as Machine, only Enter opens it.
    m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_INT(int(SetupRow::Serial), m.row());
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Setup);
    m.key(MenuKey::Down, true);                     // the last row: no wrap
    TEST_ASSERT_EQUAL_INT(int(SetupRow::Serial), m.row());
    render(m);
    TEST_ASSERT_TRUE(highlighted("Serial port"));
}

// Task 47: Joystick, Keyboard, Perf overlay, Network, all shown, centred as the other lists.
// Task 66: Joystick is now Mouse stick, and Key stick comes after it.
// Task 67: Network is a main tile; Machine is Setup's last row.
// Task 70: Serial port after Machine, the sixth and last row.
void test_setup_has_six_rows_in_order()
{
    MenuModel m;
    openTile(m, MenuTile::Setup);
    TEST_ASSERT_EQUAL_INT(6, int(SetupRow::Count));
    render(m);
    const char* const labels[] = {"Mouse stick", "Key stick", "Keyboard", "Perf overlay", "Machine", "Serial port"};
    for (int i = 0; i < 6; i++) TEST_ASSERT_TRUE_MESSAGE(onRow(labels[i], m.rowY(i)), labels[i]);
    TEST_ASSERT_FALSE(shown("Joystick"));
    // The moved rows are not on Setup any more.
    for (const char* t : {"Keyboard Mode", "Keyboard Language", "Key Mapper", "Network", "WiFi", "DriveWire", "Debug Server",
                          "Memory", "CPU", "Monitor"})
        TEST_ASSERT_FALSE_MESSAGE(shown(t), t);
    // STYLE_GUIDE 5.3: from the top of the body at pitch 17, the help panel under them.
    TEST_ASSERT_EQUAL_INT(UI_BODY_Y, m.rowY(0));
    TEST_ASSERT_EQUAL_INT(UI_BODY_Y + 5 * UI_ROW_PITCH, m.rowY(5));
    TEST_ASSERT_TRUE(ui_help_rect(6).y + UI_HELP_H < ui_status_line_rect().y);
    // Six rows fit (no list scrolls): the cursor stops on the last, and a move repaints two
    // rows (with their rings) and the help panel only.
    for (int i = 0; i < 8; i++) m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_INT(int(SetupRow::Serial), m.row());
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Up, true);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(4))), r4(ui_row_rect(m.rowY(5))), r4(ui_help_rect(6))}, "move");
}

void test_keyboard_machine_and_network_screens_open_and_esc_back()
{
    MenuModel m;
    openKeyboardRow(m, KeyboardRow::Mode);
    TEST_ASSERT_EQUAL_INT(3, int(KeyboardRow::Count));
    render(m);
    TEST_ASSERT_TRUE(shown("Keyboard"));                        // the title
    const char* const kb[] = {"Keyboard Mode", "Keyboard Language", "Key Mapper"};
    for (int i = 0; i < 3; i++) TEST_ASSERT_TRUE_MESSAGE(onRow(kb[i], m.rowY(i)), kb[i]);
    TEST_ASSERT_TRUE(highlighted("Keyboard Mode"));
    TEST_ASSERT_FALSE(shown("Joystick"));
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Down, true);                                 // no wrap
    TEST_ASSERT_EQUAL_INT(int(KeyboardRow::KeyMapper), m.row());
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Setup);
    TEST_ASSERT_EQUAL_INT(int(SetupRow::Keyboard), m.row());
    render(m);
    TEST_ASSERT_TRUE(highlighted("Keyboard"));
    // Esc from Setup: back to its tile, as before.
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
    TEST_ASSERT_EQUAL_INT(int(MenuTile::Setup), m.tile());

    MenuModel n;
    openNetworkRow(n, NetworkRow::Network);
    TEST_ASSERT_EQUAL_INT(4, int(NetworkRow::Count));
    render(n);
    const char* const net[] = {"Network", "WiFi", "DriveWire", "Debug Server"};
    for (int i = 0; i < 4; i++) TEST_ASSERT_TRUE_MESSAGE(onRow(net[i], n.rowY(i)), net[i]);
    TEST_ASSERT_FALSE(shown("Joystick"));
    for (int i = 0; i < 5; i++) n.key(MenuKey::Down, true);     // no wrap
    TEST_ASSERT_EQUAL_INT(int(NetworkRow::Debug), n.row());
    // Task 67: Network is a main tile, and Esc goes back to it.
    TEST_ASSERT_TRUE(n.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(n.screen() == MenuScreen::Main);
    TEST_ASSERT_EQUAL_INT(int(MenuTile::Network), n.tile());
    render(n);
    TEST_ASSERT_TRUE(highlighted("Network"));

    // Task 67: Machine is under Setup, and Esc goes back to its row there.
    MenuModel k;
    openMachine(k);
    TEST_ASSERT_EQUAL_INT(4, int(MachineRow::Count));
    render(k);
    TEST_ASSERT_TRUE(shown("Machine"));                         // the title
    const char* const mach[] = {"Memory", "CPU", "Monitor", "COMPOSITE-RGB Artifact"};
    for (int i = 0; i < 4; i++) TEST_ASSERT_TRUE_MESSAGE(onRow(mach[i], k.rowY(i)), mach[i]);
    for (int i = 0; i < 5; i++) k.key(MenuKey::Down, true);     // no wrap
    TEST_ASSERT_EQUAL_INT(int(MachineRow::Artifact), k.row());
    TEST_ASSERT_TRUE(k.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(k.screen() == MenuScreen::Setup);
    TEST_ASSERT_EQUAL_INT(int(SetupRow::Machine), k.row());
    render(k);
    TEST_ASSERT_TRUE(highlighted("Machine"));
    TEST_ASSERT_TRUE(k.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(k.screen() == MenuScreen::Main);
    TEST_ASSERT_EQUAL_INT(int(MenuTile::Setup), k.tile());
    // Left and Right on the Machine row do nothing; only Enter opens it.
    openTile(k, MenuTile::Setup);
    toRow(k, int(SetupRow::Machine));
    const MenuSettings before = k.settings();
    TEST_ASSERT_TRUE(k.key(MenuKey::Left, true) == MenuAct::None);
    TEST_ASSERT_TRUE(k.key(MenuKey::Right, true) == MenuAct::None);
    TEST_ASSERT_TRUE(k.screen() == MenuScreen::Setup);
    TEST_ASSERT_EQUAL_MEMORY(&before, &k.settings(), sizeof before);
}

// Task 66: the menu takes the keyboard stick the input task has (menuOpen), as it takes the
// language; the row repaints alone, and the rows after it still open their screens.
void test_setup_key_stick_seeded_from_outside()
{
    MenuModel m;
    m.setKeyJoy(2);
    openTile(m, MenuTile::Setup);
    render(m);
    TEST_ASSERT_EQUAL_STRING("Left", segmentAt(m.rowY(int(SetupRow::KeyJoystick))).c_str());
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setKeyJoy(1);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(SetupRow::KeyJoystick))))}, "key stick");
    TEST_ASSERT_EQUAL_STRING("Right", segmentAt(m.rowY(int(SetupRow::KeyJoystick))).c_str());
    m.setKeyJoy(9);                     // out of range: Off
    TEST_ASSERT_EQUAL_INT(0, m.settings().keyJoy);
    toRow(m, int(SetupRow::Keyboard));
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Keyboard);
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_EQUAL_INT(int(SetupRow::Keyboard), m.row());
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Perf);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Machine);
}

void test_keyboard_and_machine_rows_show_a_summary()
{
    MenuModel m;
    m.setLanguage(uint8_t(emu::KbdLang::EsLatam));
    m.setNetwork(true, true);
    openTile(m, MenuTile::Setup);
    TEST_ASSERT_EQUAL_STRING("Symbol, Spanish Latam", rowValue(m, int(SetupRow::Keyboard), "Keyboard").c_str());
    TEST_ASSERT_EQUAL_STRING("512K 6809 RGB", rowValue(m, int(SetupRow::Machine), "Machine").c_str());
    // The WiFi state is the Network screen's now: on Setup it lights the header's glyph alone.
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(m.setWifi("192.168.8.190", WifiState::Connected));
    renderChanges(m);
    assertChangesOnlyIn({kHeaderWifi}, "wifi on setup");
    TEST_ASSERT_FALSE(shown("192.168.8.190"));
    // The RAM or the CPU set from outside while Setup shows: the Machine row repaints (and the
    // header's chips).
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setRam2M(true);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(SetupRow::Machine)))), {UI_WX, UI_WY, UI_WW, 21}}, "machine summary");
    TEST_ASSERT_TRUE(onRow("2048K 6809 RGB", m.rowY(int(SetupRow::Machine))));
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setCpu6309(true);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(SetupRow::Machine)))), {UI_WX, UI_WY, UI_WW, 21}}, "machine summary cpu");
    TEST_ASSERT_TRUE(onRow("2048K 6309 RGB", m.rowY(int(SetupRow::Machine))));
    // Changed on the Machine screen: Setup's row shows it on the way back.
    toRow(m, int(SetupRow::Machine));
    m.key(MenuKey::Enter, true);
    toRow(m, int(MachineRow::Monitor));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Monitor);
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Setup);
    TEST_ASSERT_EQUAL_STRING("2048K 6309 Composite", rowValue(m, int(SetupRow::Machine), "Machine").c_str());
    // The Memory picker's Yes: the same on the way back.
    m.key(MenuKey::Enter, true);
    toRow(m, int(MachineRow::Memory));
    m.key(MenuKey::Enter, true);
    m.key(MenuKey::Up, true);                       // 512K
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.confirming());
    m.key(MenuKey::Down, true);                     // Yes
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Memory);
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_EQUAL_STRING("512K 6309 Composite", rowValue(m, int(SetupRow::Machine), "Machine").c_str());
    m.setRam2M(true);
    // Changed on the Keyboard screen: Setup's row shows it on the way back.
    toRow(m, int(SetupRow::Keyboard));
    TEST_ASSERT_EQUAL_INT(int(SetupRow::Keyboard), m.row());
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Keyboard);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::Language);
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_EQUAL_STRING("Positional, English (US)", rowValue(m, int(SetupRow::Keyboard), "Keyboard").c_str());
    // A language set from outside while Setup shows: the row repaints.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setLanguage(uint8_t(emu::KbdLang::Fr));
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(SetupRow::Keyboard))))}, "keyboard summary");
    TEST_ASSERT_TRUE(onRow("Positional, French", m.rowY(int(SetupRow::Keyboard))));
    // The widest summaries stay right of their labels.
    m.setLanguage(uint8_t(emu::KbdLang::PtBr));
    render(m);
    // The widest Machine summary, "2048K 6309 Composite", too.
    TEST_ASSERT_EQUAL_STRING("2048K 6309 Composite", valueAt(m.rowY(int(SetupRow::Machine)), "Machine").c_str());
    for (int r : {int(SetupRow::Keyboard), int(SetupRow::Machine)}) {
        const Text* label = nullptr;
        const Text* value = nullptr;
        for (const Text& t : g_canvas.texts)
            if (onRowBand(t, m.rowY(r))) (label ? value : label) = &t;
        TEST_ASSERT_NOT_NULL(value);
        // Its control (the pill's box or the status dot, 10 px left of the text) clear of the label.
        TEST_ASSERT_TRUE(label->x + g_canvas.textWidth(label->s.c_str()) + 16 <= value->x - 10);
        TEST_ASSERT_TRUE(value->x + g_canvas.textWidth(value->s.c_str()) <= UI_ROW_RX);
    }
}

void test_setup_debug_row()
{
    MenuModel m;
    openNetworkRow(m, NetworkRow::Debug);
    const MenuSettings before = m.settings();
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::DebugToggle);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::DebugToggle);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::DebugToggle);
    TEST_ASSERT_EQUAL_MEMORY(&before, &m.settings(), sizeof before);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Network);
    render(m);
    TEST_ASSERT_TRUE(shown("Off"));
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(m.setDebugText("http://1.2.3.4"));
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(NetworkRow::Debug))))}, "debug");
    TEST_ASSERT_TRUE(shown("http://1.2.3.4"));
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_FALSE(m.setDebugText("http://1.2.3.4"));
    renderChanges(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(m.setDebugText("On (Network Off)"));
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("On (Network Off)"));
    // On Setup: the text is kept and nothing paints.
    m.key(MenuKey::Esc, true);
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(m.setDebugText("On (failed)"));
    renderChanges(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Enter, true);
    render(m);
    TEST_ASSERT_TRUE(shown("On (failed)"));
}

void test_language_cycles_both_ways_and_wraps()
{
    MenuModel m;
    openKeyboardRow(m, KeyboardRow::Language);
    TEST_ASSERT_EQUAL_UINT8(0, m.settings().lang);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::Language);      // back from the first: wraps
    TEST_ASSERT_EQUAL_UINT8(uint8_t(emu::KbdLang::Count) - 1, m.settings().lang);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Language);     // forward from the last: wraps
    TEST_ASSERT_EQUAL_UINT8(0, m.settings().lang);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Language);
    TEST_ASSERT_EQUAL_UINT8(1, m.settings().lang);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Language);
    TEST_ASSERT_EQUAL_UINT8(2, m.settings().lang);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::Language);
    TEST_ASSERT_EQUAL_UINT8(1, m.settings().lang);
    render(m);
    TEST_ASSERT_TRUE(onRow("Spanish Latam", m.rowY(int(KeyboardRow::Language))));
    TEST_ASSERT_EQUAL_STRING("", m.statusText());       // Symbol mode: nothing to say
    // A language set from outside while the Keyboard screen shows: its row repaints alone.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setLanguage(uint8_t(emu::KbdLang::It));
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(KeyboardRow::Language))))}, "language");
    TEST_ASSERT_TRUE(shown("Italian"));
    for (int i = 0; i < int(emu::KbdLang::Count); i++) {
        m.setLanguage(uint8_t(i));
        TEST_ASSERT_EQUAL_STRING(emu::kbdLangName(emu::KbdLang(i)), emu::kbdLangName(emu::KbdLang(m.settings().lang)));
    }
    m.setLanguage(99);      // out of range: US
    TEST_ASSERT_EQUAL_UINT8(0, m.settings().lang);
}
void test_language_in_positional_mode_says_so()
{
    MenuModel m;
    openKeyboardRow(m, KeyboardRow::Mode);
    render(m);
    TEST_ASSERT_TRUE(onRow("Symbol", m.rowY(int(KeyboardRow::Mode))));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Keyboard);
    TEST_ASSERT_TRUE(m.settings().positional);
    renderChanges(m);
    TEST_ASSERT_TRUE(onRow("Positional", m.rowY(int(KeyboardRow::Mode))));
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::Keyboard);
    TEST_ASSERT_FALSE(m.settings().positional);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Keyboard);
    TEST_ASSERT_TRUE(m.settings().positional);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Language);
    TEST_ASSERT_EQUAL_STRING("Language applies to Symbol mode", m.statusText());
    m.key(MenuKey::Up, true);                           // any key clears it
    TEST_ASSERT_EQUAL_STRING("", m.statusText());
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Keyboard);
}
void test_key_mapper_row_value_and_opening()
{
    MenuModel m;
    openKeyboardRow(m, KeyboardRow::KeyMapper);
    m.setMappedCount(3);
    render(m);
    TEST_ASSERT_TRUE(onRow("3 mapped", m.rowY(int(KeyboardRow::KeyMapper))));
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setMappedCount(0);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(KeyboardRow::KeyMapper))))}, "mapped");
    render(m);
    TEST_ASSERT_FALSE(shown("mapped"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::None);     // only Enter opens it
    TEST_ASSERT_EQUAL_INT(int(MenuScreen::Keyboard), int(m.screen()));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_EQUAL_INT(int(MenuScreen::KeyMapper), int(m.screen()));
}

// --- disks ------------------------------------------------------------------

// A drive card's two lines (STYLE_GUIDE 7.2): the id at y + 4, the name at y + 17, from x 74.
static bool onCard(const char* text, int y, int dy)
{
    for (const Text& t : g_canvas.texts)
        if (t.s == text && t.y == y + dy && t.x == UI_BODY_X + UI_CARD_TEXT_DX) return true;
    return false;
}
void test_disks_rows_and_their_values()
{
    MenuModel m;
    m.setDrive(0, "GAME.DSK");
    m.setDrive(kMenuHardDisk0, "NITROS9.VHD");
    openTile(m, MenuTile::Disks);
    render(m);
    TEST_ASSERT_TRUE(shown("Disk Manager"));
    TEST_ASSERT_TRUE(highlighted("DRIVE 0"));
    TEST_ASSERT_FALSE(highlighted("DRIVE 1"));
    // The ids in accent, the image names in text (label_sel on the selected card), "- empty -"
    // in faint.
    const char* const ids[4] = {"DRIVE 0", "DRIVE 1", "HARD DISK 0", "HARD DISK 1"};
    for (int d = 0; d < 4; d++) {
        TEST_ASSERT_TRUE_MESSAGE(onCard(ids[d], m.rowY(d), 4), ids[d]);
        TEST_ASSERT_EQUAL_UINT16(theme().accent, find(ids[d])->fg);
    }
    TEST_ASSERT_TRUE(onCard("GAME.DSK", m.rowY(0), 17));
    TEST_ASSERT_TRUE(onCard("NITROS9.VHD", m.rowY(kMenuHardDisk0), 17));
    TEST_ASSERT_EQUAL_UINT16(theme().text, find("NITROS9.VHD")->fg);
    TEST_ASSERT_EQUAL_UINT16(theme().label_sel, find("GAME.DSK")->fg);
    TEST_ASSERT_TRUE(onCard("- empty -", m.rowY(1), 17));
    TEST_ASSERT_EQUAL_UINT16(theme().faint, find("- empty -")->fg);
    TEST_ASSERT_TRUE(shown("New blank disk"));
    TEST_ASSERT_EQUAL_INT(UI_DISKS_ROW_Y0, m.rowY(int(DisksRow::Eject)));
    // Up/Down don't wrap.
    m.key(MenuKey::Up, true);
    TEST_ASSERT_EQUAL_INT(0, m.row());
    for (int i = 0; i < 8; i++) m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_INT(int(DisksRow::NewBlank), m.row());
    m.setDrive(0, nullptr);
    TEST_ASSERT_TRUE(m.driveEmpty(0));
    TEST_ASSERT_FALSE(m.driveEmpty(kMenuHardDisk0));
}
void test_drive_rows_ask_for_the_list()
{
    for (int d = 0; d < kMenuDrives; d++) {
        MenuModel m;
        openDisksRow(m, DisksRow(d));
        TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::None);
        TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
        TEST_ASSERT_EQUAL_INT(d, m.actDrive());
    }
}
void test_eject_steps_through_all_four_drives()
{
    MenuModel m;
    openDisksRow(m, DisksRow::Eject);
    const char* const names[] = {"Drive 0", "Drive 1", "Hard disk 0", "Hard disk 1"};
    for (int i = 0; i < 5; i++) {
        render(m);
        TEST_ASSERT_TRUE_MESSAGE(onRow(names[i % 4], m.rowY(int(DisksRow::Eject))), names[i % 4]);
        m.key(MenuKey::Right, true);
    }
    m.key(MenuKey::Left, true);
    m.key(MenuKey::Left, true);                     // back round to hard disk 1
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(shown("Hard disk 1 is empty"));
    m.setDrive(kMenuHardDisk0 + 1, "OS9.VHD");
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Eject);
    TEST_ASSERT_EQUAL_INT(kMenuHardDisk0 + 1, m.actDrive());
}
void test_eject_only_with_something_in_the_drive()
{
    MenuModel m;
    openDisksRow(m, DisksRow::Eject);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(shown("Drive 0 is empty"));
    m.setDrive(0, "A.DSK");
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Eject);
    TEST_ASSERT_EQUAL_INT(0, m.actDrive());
}
void test_new_blank_targets_either_drive()
{
    MenuModel m;
    openDisksRow(m, DisksRow::NewBlank);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::NewBlank);
    TEST_ASSERT_EQUAL_INT(0, m.actDrive());
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(onRow("Drive 1", m.rowY(int(DisksRow::NewBlank))));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::NewBlank);
    TEST_ASSERT_EQUAL_INT(1, m.actDrive());
    m.key(MenuKey::Left, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::NewBlank);
    TEST_ASSERT_EQUAL_INT(0, m.actDrive());
}
void test_status_line_shows_one_line_and_clears_on_a_key()
{
    MenuModel m;
    openTile(m, MenuTile::Disks);
    m.setStatus("Bad disk image: bad size");
    render(m);
    const Text* t = find("Bad disk image: bad size");
    TEST_ASSERT_NOT_NULL(t);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_Y, t->y);
    m.key(MenuKey::Down, true);
    render(m);
    TEST_ASSERT_FALSE(shown("Bad disk image"));
    m.setStatus(std::string(100, 'x').c_str());     // stays inside the box
    render(m);
    TEST_ASSERT_EQUAL_size_t(40, find("xxxx")->s.size());
}

// --- the file list ----------------------------------------------------------

static void fill(MenuModel& m, int n)
{
    char name[32];
    for (int i = 0; i < n; i++) {
        snprintf(name, sizeof name, "f%03d.dsk", i);
        touch(g_a, name);
    }
    TEST_ASSERT_TRUE(load(m.list(), g_a));
}
void test_scrolling_reaches_the_last_of_150_files()
{
    MenuModel m;
    fill(m, 150);
    m.showList(0);
    render(m);
    TEST_ASSERT_TRUE(shown("f000.dsk"));
    TEST_ASSERT_TRUE(shown("1/150"));
    for (int i = 0; i < 149; i++) {
        m.key(MenuKey::Down, false);
        render(m);
        char want[16];
        snprintf(want, sizeof want, "f%03d.dsk", i + 1);
        TEST_ASSERT_TRUE_MESSAGE(shown(want), want);
        TEST_ASSERT_TRUE_MESSAGE(highlighted(want), want);
    }
    TEST_ASSERT_TRUE(shown("150/150"));
    TEST_ASSERT_EQUAL_INT(149, m.listCursor());
    m.key(MenuKey::Down, true);     // stays at the end
    TEST_ASSERT_EQUAL_INT(149, m.listCursor());
}
void test_paging_and_ends()
{
    MenuModel m;
    fill(m, 150);
    m.showList(0);
    m.key(MenuKey::PageDown, true);
    TEST_ASSERT_EQUAL_INT(kMenuListRows, m.listCursor());
    m.key(MenuKey::End, true);
    TEST_ASSERT_EQUAL_INT(149, m.listCursor());
    render(m);
    TEST_ASSERT_TRUE(highlighted("f149.dsk"));
    m.key(MenuKey::PageDown, true);
    TEST_ASSERT_EQUAL_INT(149, m.listCursor());
    m.key(MenuKey::PageUp, true);
    TEST_ASSERT_EQUAL_INT(149 - kMenuListRows, m.listCursor());
    m.key(MenuKey::Home, true);
    TEST_ASSERT_EQUAL_INT(0, m.listCursor());
    m.key(MenuKey::PageUp, true);
    TEST_ASSERT_EQUAL_INT(0, m.listCursor());
}
void test_enter_mounts_the_entry_under_the_cursor()
{
    MenuModel m;
    fill(m, 30);
    m.showList(1);
    for (int i = 0; i < 20; i++) m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, false) == MenuAct::None);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Mount);
    TEST_ASSERT_EQUAL_INT(1, m.actDrive());
    TEST_ASSERT_EQUAL_STRING("f020.dsk", m.list().name(m.listCursor()));
}
void test_esc_leaves_the_list_for_the_drive_row()
{
    MenuModel m;
    fill(m, 3);
    openDisksRow(m, DisksRow::Drive1);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    m.showList(m.actDrive());
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Browser);
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::CloseList);
    m.hideList();
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Disks);
    TEST_ASSERT_EQUAL_INT(int(DisksRow::Drive1), m.row());
    render(m);
    TEST_ASSERT_TRUE(highlighted("DRIVE 1"));
}
void test_truncated_names_show_with_a_tilde_and_stay_apart_by_cursor()
{
    const std::string base = "a_name_well_over_thirty_six_characters_long_";
    touch(g_a, base + "ONE.dsk");
    touch(g_a, base + "TWO.dsk");
    MenuModel m;
    load(m.list(), g_a);
    m.showList(0);
    render(m);
    int tildes = 0;
    for (const Text& t : g_canvas.texts)
        if (t.s.size() == size_t(kMenuNameCols) && t.s[35] == '~') tildes++;
    TEST_ASSERT_EQUAL_INT(2, tildes);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(base + "TWO.dsk" == m.list().name(m.listCursor()));
}
void test_same_name_in_two_folders_is_told_apart_by_the_folder_line()
{
    touch(g_a, "GAME.DSK");
    touch(g_b, "GAME.DSK");
    MenuModel m;
    browse(m, "/a/");
    render(m);
    TEST_ASSERT_EQUAL_INT(UI_WY + 7, find("/a/")->y);           // the path chip
    browse(m, "/b/");
    render(m);
    TEST_ASSERT_EQUAL_INT(UI_WY + 7, find("/b/")->y);
}
void test_folder_rows_say_dir_and_disk_rows_do_not()
{
    makeDir("/a/sub");
    touch(g_a, "x.dsk");
    MenuModel m;
    browse(m, "/a/");
    render(m);
    int dirs = 0;
    for (const Text& t : g_canvas.texts) dirs += t.s == "<DIR>";
    TEST_ASSERT_EQUAL_INT(2, dirs);     // .. and sub
    TEST_ASSERT_TRUE(drawnAt("<DIR>", find("..")->y));
    TEST_ASSERT_TRUE(drawnAt("<DIR>", find("sub")->y));
    TEST_ASSERT_FALSE(drawnAt("<DIR>", find("x.dsk")->y));
    TEST_ASSERT_EQUAL_STRING("x.dsk", find("x.dsk")->s.c_str());
}
void test_full_list_says_so()
{
    char n[32];
    for (int i = 0; i < 20; i++) {
        snprintf(n, sizeof n, "f%04d.dsk", i);
        touch(g_a, n);
    }
    MenuModel m;
    TEST_ASSERT_TRUE(load(m.list(), g_a, false, 10));
    m.showList(0);
    render(m);
    TEST_ASSERT_TRUE(shown("List full"));
}
void test_empty_root_says_so_and_enter_does_nothing()
{
    MenuModel m;
    load(m.list(), g_a);
    m.showList(0);
    render(m);
    TEST_ASSERT_TRUE(shown("No .dsk files"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::End, true);
    TEST_ASSERT_EQUAL_INT(0, m.listCursor());
}
void test_empty_folder_says_so_and_up_still_works()
{
    MenuModel m;
    browse(m, "/a/");
    TEST_ASSERT_EQUAL_INT(1, m.list().size());
    render(m);
    TEST_ASSERT_TRUE(shown("No .dsk files"));
    TEST_ASSERT_TRUE(highlighted(".."));
    TEST_ASSERT_TRUE(enterOn(m, "..") == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_STRING("/", m.folder());
}

// --- hard disks ----------------------------------------------------------------

void test_vhd_names()
{
    TEST_ASSERT_TRUE(menuIsVhdName("os9.vhd"));
    TEST_ASSERT_TRUE(menuIsVhdName("NITROS9.VHD"));
    TEST_ASSERT_FALSE(menuIsVhdName("._NITROS9.VHD"));
    TEST_ASSERT_FALSE(menuIsVhdName(".vhd"));
    TEST_ASSERT_FALSE(menuIsVhdName("a.dsk"));
    TEST_ASSERT_FALSE(menuIsDiskName("a.vhd"));
}
// The hard disk rows list .vhd files, the drives .dsk, from the same folder.
void test_hard_disk_list_shows_only_vhd_files()
{
    touch(g_a, "game.dsk");
    touch(g_a, "nitros9.vhd");
    touch(g_a, "BIG.VHD");
    touch(g_a, "._BIG.VHD");
    MenuModel m;
    m.setFolder("/a/");
    openDisksRow(m, DisksRow::Hard1);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    m.readFolder(g_root, g_block, sizeof g_block);
    m.showList(m.actDrive());
    TEST_ASSERT_TRUE(has(m.list(), "nitros9.vhd"));
    TEST_ASSERT_TRUE(has(m.list(), "BIG.VHD"));
    TEST_ASSERT_FALSE(has(m.list(), "game.dsk"));
    TEST_ASSERT_FALSE(has(m.list(), "._BIG.VHD"));
    render(m);
    TEST_ASSERT_EQUAL_INT(UI_WY + 4, find("Hard disk 1")->y);          // the header's title
    TEST_ASSERT_TRUE(enterOn(m, "nitros9.vhd") == MenuAct::Mount);
    TEST_ASSERT_EQUAL_INT(kMenuHardDisk0 + 1, m.actDrive());
    char path[kMenuPathSize];
    TEST_ASSERT_TRUE(m.diskPath(path, sizeof path));
    TEST_ASSERT_EQUAL_STRING("/a/nitros9.vhd", path);

    m.hideList();
    toRow(m, int(DisksRow::Drive0));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    m.readFolder(g_root, g_block, sizeof g_block);
    m.showList(m.actDrive());
    TEST_ASSERT_TRUE(has(m.list(), "game.dsk"));
    TEST_ASSERT_FALSE(has(m.list(), "nitros9.vhd"));
    render(m);
    TEST_ASSERT_EQUAL_INT(UI_WY + 4, find("Drive 0")->y);
}
void test_empty_hard_disk_list_says_no_vhd()
{
    touch(g_a, "game.dsk");
    MenuModel m;
    m.setFolder("/a/");
    openDisksRow(m, DisksRow::Hard0);
    m.key(MenuKey::Enter, true);
    m.readFolder(g_root, g_block, sizeof g_block);
    m.showList(m.actDrive());
    render(m);
    TEST_ASSERT_TRUE(shown("No .vhd files"));
}

// --- painting ---------------------------------------------------------------

// The Midnight window (STYLE_GUIDE 2) inside, without its rim.
static bool inWindow(int x, int y) { return x > UI_WX && x < UI_WX + UI_WW - 1 && y > UI_WY && y < UI_WY + UI_WH - 1; }
// A screen (every one is Midnight since Phase 5): every pixel painted; black outside the window
// and its shadow; only the Midnight base colours anywhere.
static void assertMidnightFrame(const char* what)
{
    char msg[96];
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const uint8_t c = px(x, y);
            const bool outside = x < UI_WX || x >= UI_WX + UI_WW + 2 || y < UI_WY || y >= UI_WY + UI_WH + 2;
            if (c == kUntouched || !isMidnight(c) || (outside && c != raw(MC_K))) {
                snprintf(msg, sizeof msg, "%s: pixel (%d, %d) is %02X", what, x, y, c);
                TEST_FAIL_MESSAGE(msg);
            }
        }
    TEST_ASSERT_EQUAL_HEX8(raw(theme().line), px(UI_WX + 10, UI_WY));             // the rim
    TEST_ASSERT_EQUAL_HEX8(raw(theme().win), px(UI_WX + 4, UI_WY + UI_WH - 40));     // the fill, left of the rows
}
// The screen on show painted its whole frame and nothing else.
static void assertPaintedInside(const MenuModel&, const char* what) { assertMidnightFrame(what); }
// The last dialog painted: inside the window, and its box (less the r3 corners) in the
// Midnight base colours only.
static void assertDialogClean(const MenuModel& m, const char* what)
{
    const UiRect r = m.lastDialog();
    char msg[96];
    snprintf(msg, sizeof msg, "%s: dialog (%d, %d, %d, %d)", what, r.x, r.y, r.w, r.h);
    TEST_ASSERT_TRUE_MESSAGE(r.w > 0 && inWindow(r.x, r.y) && inWindow(r.x + r.w - 1, r.y + r.h - 1), msg);
    const UiRect b = {r.x, r.y, r.w - 3, r.h - 3};
    for (int y = b.y; y < b.y + b.h; y++)
        for (int x = b.x; x < b.x + b.w; x++) {
            const bool corner = (y < b.y + 3 || y >= b.y + b.h - 3) && (x < b.x + 6 || x >= b.x + b.w - 6);
            if (corner || isMidnight(px(x, y))) continue;
            snprintf(msg, sizeof msg, "%s: dialog pixel (%d, %d) is %02X", what, x, y, px(x, y));
            TEST_FAIL_MESSAGE(msg);
        }
}
void test_every_screen_and_popup_paints_inside_the_box()
{
    g_nonMidnight = 0;
    for (int s = 0; s < 10; s++) {
        memset(g_fb, kUntouched, sizeof g_fb);
        MenuModel m;
        m.setDrive(0, std::string(60, 'L').c_str());
        m.setStatus(std::string(60, 'S').c_str());
        switch (s) {
        case 1: openTile(m, MenuTile::Disks); break;
        case 2: {
            for (int i = 0; i < 30; i++) touch(g_b, std::string(50, char('a' + i % 26)) + std::to_string(i) + ".dsk");
            openTile(m, MenuTile::Disks);
            browse(m, "/b/");
            m.key(MenuKey::End, true);
            break;
        }
        case 3: openMachine(m); break;
        case 4: openTile(m, MenuTile::Setup); break;
        case 5: openTile(m, MenuTile::About); break;
        case 6: openTile(m, MenuTile::Reset); break;
        case 7: openMachineRow(m, MachineRow::Memory); m.key(MenuKey::Enter, true); break;
        case 8: openMachineRow(m, MachineRow::Cpu); m.key(MenuKey::Enter, true); break;
        case 9:
            openMachineRow(m, MachineRow::Cpu);
            m.key(MenuKey::Enter, true);
            m.key(MenuKey::Down, true);
            m.key(MenuKey::Enter, true);
            break;
        default: break;
        }
        m.setStatus(std::string(60, 'S').c_str());
        render(m);
        m.key(MenuKey::Down, true);
        renderChanges(m);
        if (s >= 6) assertDialogClean(m, std::to_string(s).c_str());
        // Midnight: the main menu, the lists, Disks, the Browser, About, under their popups.
        assertMidnightFrame(std::to_string(s).c_str());
    }
    TEST_ASSERT_EQUAL_MESSAGE(0, g_nonMidnight, "a colour that is not a Midnight base colour");
}

// Every pixel that differs from g_before lies in one of the rectangles {x, y, w, h}.
static void assertChangesOnlyIn(std::initializer_list<std::array<int, 4>> rects, const char* what)
{
    int changed = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            if (colourOf(g_fb, x, y) == colourOf(g_before, x, y)) continue;
            changed++;
            const int sx = x;
            bool in = false;
            for (const auto& r : rects) in = in || (sx >= r[0] && sx < r[0] + r[2] && y >= r[1] && y < r[1] + r[3]);
            if (!in) {
                char msg[96];
                snprintf(msg, sizeof msg, "%s: pixel (%d, %d) changed", what, sx, y);
                TEST_FAIL_MESSAGE(msg);
            }
        }
    TEST_ASSERT_TRUE_MESSAGE(changed > 0, what);
}
void test_a_tile_move_repaints_only_the_two_tiles()
{
    MenuModel m;
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Right, true);
    renderChanges(m);
    auto r4 = [](UiRect r) { return std::array<int, 4>{r.x, r.y, r.w, r.h}; };
    assertChangesOnlyIn({r4(ui_tile_rect(0)), r4(ui_tile_rect(1)), r4(ui_desc_rect())}, "right");
    TEST_ASSERT_TRUE(shown("\x10 Load or unload a .CCC or .ROM program pak"));
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Down, true);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_tile_rect(1)), r4(ui_tile_rect(5)), r4(ui_desc_rect())}, "down");
    // And it looks as a full repaint would.
    memcpy(g_before, g_fb, sizeof g_fb);
    render(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    // A key that moves nothing paints nothing.
    m.key(MenuKey::Down, true);
    renderChanges(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
}
// The main menu (STYLE_GUIDE 7.1): black outside the window, Midnight colours only, the
// header's chips from the machine, the badges and the drive strip from the model.
void test_main_menu_frame_badges_and_strip()
{
    memset(g_fb, kUntouched, sizeof g_fb);
    MenuModel m;
    m.setSd(true);
    render(m);
    assertMidnightFrame("plain");
    TEST_ASSERT_TRUE(shown("CoCo 3") && shown("6809") && shown("512K"));
    for (const char* id : {"D0", "D1", "HD0", "HD1"}) TEST_ASSERT_TRUE_MESSAGE(shown(id), id);
    int empty = 0;
    for (const Text& t : g_canvas.texts) empty += t.s == "- empty -";
    TEST_ASSERT_EQUAL_INT(4, empty);
    TEST_ASSERT_FALSE(shown("ON"));
    // No count badge with nothing mounted: the badge slot is the (selected) card's face.
    const UiRect slot = ui_tile_badge_rect(int(MenuTile::Disks));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().sel), px(slot.x + slot.w - 2, slot.y + 5));

    m.setCpu6309(true);
    m.setRam2M(true);
    m.setDrive(0, "SQTLC-1.DSK");
    m.setDrive(3, std::string(40, 'V').c_str());
    m.setCart("/coco/carts/pak.ccc", "/coco/carts/pak.ccc", true);
    m.setWifi("10.0.0.2", WifiState::Connected);
    render(m);
    assertMidnightFrame("full");
    TEST_ASSERT_TRUE(shown("6309") && shown("2048K"));
    TEST_ASSERT_TRUE(shown("SQTLC-1.DSK"));
    bool two = false;
    for (const Text& t : g_canvas.texts) two = two || t.s == "2";
    TEST_ASSERT_TRUE(two);                              // Disks: two drives mounted
    int on = 0;
    for (const Text& t : g_canvas.texts) on += t.s == "ON";
    TEST_ASSERT_EQUAL_INT(2, on);                       // Cartridge and Network
    // A long name is cut to its strip column with a ~.
    const Text* hd1 = find("VVVV");
    TEST_ASSERT_NOT_NULL(hd1);
    TEST_ASSERT_EQUAL_CHAR('~', hd1->s.back());
    const UiRect col = ui_strip_rect(3);
    TEST_ASSERT_TRUE(hd1->x + int(hd1->s.size()) * 8 <= col.x + col.w);
    // The LEDs: mounted GREEN, empty D.
    TEST_ASSERT_EQUAL_HEX8(raw(MC_LED_MOUNTED), px(ui_strip_rect(0).x + 3, UI_STRIP_Y + 3));
    TEST_ASSERT_EQUAL_HEX8(raw(MC_LED_EMPTY), px(ui_strip_rect(1).x + 3, UI_STRIP_Y + 3));
}

// A mount, a pak or the WiFi changing while the main menu shows repaints only its parts.
void test_main_menu_repaints_a_badge_or_a_drive_alone()
{
    MenuModel m;
    render(m);
    auto r4 = [](UiRect r) { return std::array<int, 4>{r.x, r.y, r.w, r.h}; };
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setDrive(1, "GAME.DSK");
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_strip_rect(1)), r4(ui_tile_badge_rect(int(MenuTile::Disks)))}, "mount");
    TEST_ASSERT_TRUE(shown("GAME.DSK") && shown("1"));
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setCart("/coco/carts/pak.ccc", "/coco/carts/pak.ccc", true);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_tile_badge_rect(int(MenuTile::Cartridge)))}, "pak");
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setDrive(1, nullptr);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_strip_rect(1)), r4(ui_tile_badge_rect(int(MenuTile::Disks)))}, "eject");
    TEST_ASSERT_TRUE(shown("- empty -"));
    // And it looks as a full repaint would.
    memcpy(g_before, g_fb, sizeof g_fb);
    render(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
}

// The largest dialog (four message lines, three options) fits the window; a title too long
// for the box, or for the header before its chips, is cut.
void test_dialogs_fit_and_titles_are_cut()
{
    UiDialog d;
    d.lines[0] = d.lines[1] = d.lines[2] = d.lines[3] = "x";
    d.glyph = &ICON_WARNING;
    d.options = 3;
    const UiRect r = ui_dialog_rect(d);
    TEST_ASSERT_TRUE(inWindow(r.x, r.y) && inWindow(r.x + r.w - 1, r.y + r.h - 1));
    const UiRect last = ui_dialog_option_rect(d, 2);
    TEST_ASSERT_TRUE(last.y + last.h <= ui_dialog_box(d).y + ui_dialog_box(d).h - 10);   // over the hint

    memset(g_fb, kUntouched, sizeof g_fb);
    g_canvas.texts.clear();
    const std::string longTitle(60, 'T');
    d.title = longTitle.c_str();
    ui_dialog(g_canvas, d);
    const Text* t = find("TTTT");
    TEST_ASSERT_NOT_NULL(t);
    TEST_ASSERT_EQUAL_size_t(size_t(UI_DLG_TITLE_COLS), t->s.size());
    const UiRect b = ui_dialog_box(d);
    TEST_ASSERT_TRUE(t->x + (int(t->s.size()) - 1) * UI_TITLE_PITCH + 9 <= b.x + b.w - 8);

    g_canvas.texts.clear();
    const char* const chips[3] = {"CoCo 3", "6309", "2048K"};
    ui_header(g_canvas, longTitle.c_str(), chips, 3, true, true);
    t = find("TTTT");
    TEST_ASSERT_NOT_NULL(t);
    TEST_ASSERT_EQUAL_size_t(size_t(ui_header_title_cols(chips, 3)), t->s.size());
    TEST_ASSERT_TRUE(t->x + (int(t->s.size()) - 1) * UI_TITLE_PITCH + 9 <= ui_header_chips_x(chips, 3) - 4);
    TEST_ASSERT_EQUAL_INT(UI_TITLE_PITCH, 10);
    // The message lines: broken at spaces, 31 columns at most, a long word cut.
    char lines[4][UI_DLG_MSG_COLS + 1];
    const std::string word(40, 'w');
    const char* const msgs[2] = {"Changing the CPU hard-resets the CoCo.", word.c_str()};
    TEST_ASSERT_EQUAL_INT(4, ui_wrap(msgs, 2, lines, 4));
    TEST_ASSERT_EQUAL_STRING("Changing the CPU hard-resets", lines[0]);
    TEST_ASSERT_EQUAL_STRING("the CoCo.", lines[1]);
    TEST_ASSERT_EQUAL_STRING(std::string(31, 'w').c_str(), lines[2]);
    TEST_ASSERT_EQUAL_STRING("wwwwwwwww", lines[3]);
}

// About from the main menu (Phase 5): the window only, as a whole paint of it would leave it,
// and back the main menu whole.
void test_about_after_the_main_menu_paints_its_window()
{
    memset(g_fb, kUntouched, sizeof g_fb);
    MenuModel m;
    render(m);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Right, true);
    m.key(MenuKey::Right, true);
    m.key(MenuKey::Enter, true);                // About
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::About);
    renderChanges(m);
    assertMidnightFrame("about");
    memcpy(g_before, g_fb, sizeof g_fb);
    render(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    // Back on the main menu: painted whole again.
    m.key(MenuKey::Esc, true);
    renderChanges(m);
    assertMidnightFrame("back");
}

void test_a_row_move_repaints_only_the_two_rows()
{
    MenuModel m;
    openTile(m, MenuTile::Disks);
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Down, true);
    renderChanges(m);
    // The two drive cards (their rings included); Disks has no help panel.
    assertChangesOnlyIn({r4(m.rowRect(0)), r4(m.rowRect(1))}, "down");
    memcpy(g_before, g_fb, sizeof g_fb);
    render(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
}
void test_a_value_change_repaints_only_its_row()
{
    MenuModel m;
    openTile(m, MenuTile::Setup);
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Right, true);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(0)))}, "joystick");
    // F11 from the Setup screen, on the Perf row not under the cursor.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::F11, true);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(SetupRow::Perf))))}, "perf");
}
// Task 47: Perf overlay's icon is a speedometer (Phase 3: RICON_SPEEDO, through the row icon
// table): the row shows it in its slot, not the WiFi bars, selected or not.
void test_perf_row_has_the_speedometer_icon()
{
    TEST_ASSERT_TRUE(row_icon(ROW_ICON_SPEEDO) == &RICON_SPEEDO);
    for (bool hl : {false, true}) {
        MenuModel m;
        openTile(m, MenuTile::Setup);
        if (hl) toRow(m, int(SetupRow::Perf));
        render(m);
        const int iy = m.rowY(int(SetupRow::Perf)) + 2;
        const uint16_t shadow = hl ? MC_K : theme().icon_shadow;
        memcpy(g_before, g_fb, sizeof g_fb);
        g_canvas.drawIcon(&RICON_SPEEDO, UI_ROW_X + 6, iy, shadow);
        TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);       // already there
        g_canvas.drawIcon(&RICON_WIFI, UI_ROW_X + 6, iy, shadow);
        TEST_ASSERT_TRUE(memcmp(g_before, g_fb, sizeof g_fb) != 0);   // not the bars
    }
}
void test_the_status_line_repaints_on_its_own()
{
    MenuModel m;
    openTile(m, MenuTile::Disks);
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setStatus("Mounting...");
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_status_line_rect())}, "status");
    // The drive row a mount changes, with the status that goes.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setDrive(1, "GAME.DSK");
    m.setStatus("");
    renderChanges(m);
    assertChangesOnlyIn({r4(m.rowRect(1)), r4(ui_status_line_rect())},
                        "mount");
}
void test_a_file_list_move_repaints_two_rows_and_the_position()
{
    MenuModel m;
    fill(m, 30);
    m.showList(0);
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Down, true);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_fl_row_rect(0)), r4(ui_fl_row_rect(1)), r4(ui_fl_position_rect())}, "down");
    memcpy(g_before, g_fb, sizeof g_fb);
    render(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    // A page past the bottom scrolls: the rows, the scrollbar and the position, nothing else.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::PageDown, true);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_fl_rows_rect()), r4(ui_fl_scrollbar_rect()), r4(ui_fl_position_rect())}, "page");
    memcpy(g_before, g_fb, sizeof g_fb);
    render(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
}
void test_a_popup_paints_over_and_closing_repaints_underneath()
{
    MenuModel m;
    openMachine(m);
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Enter, true);
    renderChanges(m);
    // The Memory choice: two message lines (wrapped), two options.
    UiDialog d;
    d.lines[0] = d.lines[1] = "x";
    d.glyph = &ICON_ABOUT;
    d.options = 2;
    const UiRect box = ui_dialog_rect(d);
    assertChangesOnlyIn({{box.x, box.y, box.w, box.h}}, "open");
    TEST_ASSERT_TRUE(shown("CoCo 3 Memory"));
    TEST_ASSERT_FALSE(shown("Machine"));            // the list underneath is left alone
    // A move in it: the two option rows.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Down, true);
    renderChanges(m);
    const UiRect r0 = ui_dialog_option_rect(d, 0), r1 = ui_dialog_option_rect(d, 1);
    assertChangesOnlyIn({{r0.x, r0.y, r0.w, r0.h}, {r1.x, r1.y, r1.w, r1.h}}, "move");
    TEST_ASSERT_TRUE(highlighted("2048K (2 MB)"));
    TEST_ASSERT_FALSE(highlighted("512K"));
    m.key(MenuKey::Esc, true);
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("Machine"));
    TEST_ASSERT_TRUE(highlighted("Memory"));
}
void test_about_shows_the_credits_and_the_version_badge()
{
    g_nonMidnight = 0;
    memset(g_fb, kUntouched, sizeof g_fb);
    MenuModel m;
    m.setAboutStats(123 * 1024 + 5, 3000 * 1024);
    m.setBuildDate("Nov  4 2027");
    openTile(m, MenuTile::About);
    render(m);
    assertMidnightFrame("about");
    TEST_ASSERT_EQUAL_INT(0, g_nonMidnight);
    TEST_ASSERT_TRUE(shown("About"));                                     // the header's title
    TEST_ASSERT_EQUAL_INT(UI_WX + 50, find("About")->x);
    TEST_ASSERT_TRUE(shown("Tandy Color Computer 3 Emulator"));
    TEST_ASSERT_TRUE(shown("ESP32 TTGO VGA"));
    TEST_ASSERT_TRUE(shown("(C) 2027 Reinaldo Torres"));
    TEST_ASSERT_TRUE(shown("Based on MAME"));
    TEST_ASSERT_TRUE(shown("Co-developed with Claude Code"));
    TEST_ASSERT_EQUAL_UINT16(theme().text, find("(C) 2027 Reinaldo Torres")->fg);
    TEST_ASSERT_EQUAL_UINT16(theme().dim, find("Based on MAME")->fg);
    const Text* stats = find("Heap:123K  PSRAM:3000K");
    TEST_ASSERT_NOT_NULL(stats);
    TEST_ASSERT_EQUAL_UINT16(theme().dim, stats->fg);
    // The key bar: today's keys only.
    TEST_ASSERT_TRUE(drawnAt("ESC", UI_KEYBAR_Y + 1));
    TEST_ASSERT_TRUE(drawnAt("Back", UI_KEYBAR_Y + 1));
    TEST_ASSERT_TRUE(drawnAt("F3", UI_KEYBAR_Y + 1));
    TEST_ASSERT_TRUE(drawnAt("Exit", UI_KEYBAR_Y + 1));
    // The version: a chip (chip_fg on chip_bg), its text's width and 16, centred.
    char date[11], want[48];
    firmwareBuildDate(date, "Nov  4 2027");
    snprintf(want, sizeof want, "v0.4.0  Build %s  Standalone", date);   // host: no BUILD_TARGET
    const Text* ver = find(want);
    TEST_ASSERT_NOT_NULL(ver);
    TEST_ASSERT_EQUAL_size_t(strlen(want), ver->s.size());
    TEST_ASSERT_EQUAL_UINT16(theme().chip_fg, ver->fg);
    const UiRect b = ui_about_version_rect(want);
    TEST_ASSERT_EQUAL_INT(int(strlen(want)) * 8 + 16, b.w);
    TEST_ASSERT_EQUAL_INT(UI_WX + UI_WW / 2, b.x + b.w / 2);
    TEST_ASSERT_EQUAL_INT(b.x + 8, ver->x);
    TEST_ASSERT_EQUAL_HEX8(raw(theme().chip_bg), px(b.x + 2, b.y + 6));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().chip_bg), px(b.x + b.w - 3, b.y + 6));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().win), px(b.x - 1, b.y + 6));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().win), px(b.x + b.w, b.y + 6));
    // The logo in accent under the header, and the About icon top-left of the body.
    const int cx = UI_WX + UI_WW / 2;
    int logo = 0;
    for (int yy = UI_ABOUT_LOGO_Y; yy < UI_ABOUT_LOGO_Y + 24; yy++)
        for (int xx = cx - 91; xx < cx + 91; xx++) logo += px(xx, yy) == raw(theme().accent);
    TEST_ASSERT_TRUE(logo > 500);
    const UiRect icon = ui_about_icon_rect();
    TEST_ASSERT_EQUAL_INT(UI_BODY_X + 6, icon.x);
    TEST_ASSERT_EQUAL_INT(UI_BODY_Y + 6, icon.y);
    int lit = 0;
    for (int yy = icon.y; yy < icon.y + icon.h; yy++)
        for (int xx = icon.x; xx < icon.x + icon.w; xx++) lit += px(xx, yy) != raw(theme().win);
    TEST_ASSERT_TRUE(lit > 200);
    // The separators, card.
    TEST_ASSERT_EQUAL_HEX8(raw(theme().card), px(cx, 97));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().card), px(cx, 147));
}
void test_build_date_reads_as_dd_mm_yyyy()
{
    char d[11];
    firmwareBuildDate(d, "Nov  4 2027");
    TEST_ASSERT_EQUAL_STRING("04.11.2027", d);
    firmwareBuildDate(d, "Jan 31 2025");
    TEST_ASSERT_EQUAL_STRING("31.01.2025", d);
    firmwareBuildDate(d, "Dec 25 1999");
    TEST_ASSERT_EQUAL_STRING("25.12.1999", d);
    firmwareBuildDate(d, "Foo 1 2027");
    TEST_ASSERT_EQUAL_STRING("??.??.????", d);
    firmwareBuildDate(d, nullptr);
    TEST_ASSERT_EQUAL_STRING("??.??.????", d);
    firmwareBuildDate(d, __DATE__);   // this file's compile date: a real one parses
    TEST_ASSERT_EQUAL_size_t(10, strlen(d));
    TEST_ASSERT_EQUAL_CHAR('.', d[2]);
    TEST_ASSERT_EQUAL_CHAR('.', d[5]);
    TEST_ASSERT_TRUE(d[0] != '?');
    TEST_ASSERT_EQUAL_STRING("0.4.0", FIRMWARE_VERSION);
    // The host build passes no BUILD_TARGET: build_target.h's default is standalone.
    TEST_ASSERT_EQUAL_INT(BUILD_TARGET_STANDALONE, BUILD_TARGET);
    TEST_ASSERT_EQUAL_STRING("standalone", BUILD_TARGET_NAME);
    TEST_ASSERT_EQUAL_INT(0x2C0000, BOOTLOADER_OTA0_MAX_BYTES);
    TEST_ASSERT_EQUAL_STRING("CoCo3", BOOTLOADER_MENU_NAME);
}


// --- the Key Mapper ---------------------------------------------------------------

static const char* nameOf(uint16_t vk)
{
    static char buf[16];
    snprintf(buf, sizeof buf, "NAME%u", unsigned(vk));
    return buf;
}
static void openKeyMapper(MenuModel& m, emu::KeyRemap& remap)
{
    m.setRemap(&remap);
    m.setKeyNamer(nameOf);
    openKeyboardRow(m, KeyboardRow::KeyMapper);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_EQUAL_INT(int(MenuScreen::KeyMapper), int(m.screen()));
}
// The index of the (first) key with this label.
static int keyIndex(const char* label)
{
    for (int i = 0; i < kKb.count; i++)
        if (strcmp(kKb.keys[i].label, label) == 0) return i;
    TEST_FAIL_MESSAGE(label);
    return -1;
}
// Onto this key: to its row, then along it.
static void goToKey(MenuModel& m, const char* label)
{
    const int want = keyIndex(label);
    for (int n = 0; n < 8 && m.kmKey().row != kKb.keys[want].row; n++)
        m.key(m.kmKey().row < kKb.keys[want].row ? MenuKey::Down : MenuKey::Up, true);
    for (int n = 0; n < 20 && m.kmSelected() != want; n++)
        m.key(kKb.keys[m.kmSelected()].x < kKb.keys[want].x ? MenuKey::Right : MenuKey::Left, true);
    TEST_ASSERT_EQUAL_INT(want, m.kmSelected());
}

void test_the_coco3_keyboard_has_57_keys()
{
    TEST_ASSERT_EQUAL_INT(57, kKb.count);
    int rows[KB_ROWS] = {};
    int remappable = 0, two = 0, red = 0, arrows = 0;
    for (int i = 0; i < kKb.count; i++) {
        const KbKey& k = kKb.keys[i];
        rows[k.row]++;
        remappable += k.km[0] >= 0;
        two += k.km[1] >= 0;
        red += k.red;
        arrows += k.glyph != KB_GLYPH_NONE;
        TEST_ASSERT_TRUE(k.x >= 0 && k.x + k.w <= kKb.width);
    }
    TEST_ASSERT_EQUAL_INT(13, rows[0]);
    TEST_ASSERT_EQUAL_INT(14, rows[1]);
    TEST_ASSERT_EQUAL_INT(14, rows[2]);
    TEST_ASSERT_EQUAL_INT(13, rows[3]);
    TEST_ASSERT_EQUAL_INT(3, rows[4]);
    TEST_ASSERT_EQUAL_INT(1, red);
    TEST_ASSERT_EQUAL_INT(4, arrows);
    TEST_ASSERT_EQUAL_INT(6, two);      // : *   - =   ; +   , <   . >   / ?
    // Every remap target (0-30) is on exactly one key.
    int seen[emu::kRemapCount] = {};
    for (int i = 0; i < kKb.count; i++)
        for (int j = 0; j < 2; j++)
            if (kKb.keys[i].km[j] >= 0) seen[kKb.keys[i].km[j]]++;
    for (int i = 0; i < emu::kRemapCount; i++) TEST_ASSERT_EQUAL_INT_MESSAGE(1, seen[i], emu::remapLabel(i));
    TEST_ASSERT_EQUAL_INT(25, remappable);
    // The number row, as kb_add_number_row has it: index 9 is ":" main, "*" shift.
    const KbKey& zero = kKb.keys[9];
    TEST_ASSERT_EQUAL_STRING("0", zero.label);
    TEST_ASSERT_EQUAL_INT(-1, zero.km[0]);       // 0 has nothing to remap
    const KbKey& colon = kKb.keys[10];
    TEST_ASSERT_EQUAL_STRING(":", colon.label);
    TEST_ASSERT_EQUAL_INT(9, colon.km[0]);
    TEST_ASSERT_EQUAL_INT(10, colon.km[1]);
    TEST_ASSERT_EQUAL_CHAR('*', colon.shift);
}

void test_key_mapper_opens_on_the_first_key_and_esc_goes_back_to_keyboard()
{
    MenuModel m;
    emu::KeyRemap remap;
    openKeyMapper(m, remap);
    TEST_ASSERT_EQUAL_STRING("1", m.kmKey().label);
    TEST_ASSERT_TRUE(m.kmState() == KmState::List);
    TEST_ASSERT_FALSE(m.wantsRawKey());
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_EQUAL_INT(int(MenuScreen::Keyboard), int(m.screen()));
    TEST_ASSERT_EQUAL_INT(int(KeyboardRow::KeyMapper), m.row());
    // and Esc again: Setup, on the Keyboard row.
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_EQUAL_INT(int(MenuScreen::Setup), int(m.screen()));
    TEST_ASSERT_EQUAL_INT(int(SetupRow::Keyboard), m.row());
    // F3 closes the menu from the Key Mapper, as from everywhere.
    openKeyMapper(m, remap);
    TEST_ASSERT_TRUE(m.key(MenuKey::F3, true) == MenuAct::Close);
}

void test_the_arrows_move_across_the_rows()
{
    MenuModel m;
    emu::KeyRemap remap;
    openKeyMapper(m, remap);
    goToKey(m, "Q");
    m.key(MenuKey::Up, true);
    TEST_ASSERT_EQUAL_INT(0, m.kmKey().row);                 // the number row
    TEST_ASSERT_EQUAL_STRING("2", m.kmKey().label);          // nearest by centre
    m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_STRING("Q", m.kmKey().label);          // from "2" the nearest of the Q row
    goToKey(m, "Q");
    m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_STRING("A", m.kmKey().label);
    goToKey(m, "CTRL");
    TEST_ASSERT_EQUAL_INT(2, m.kmKey().row);
    m.key(MenuKey::Up, true);
    TEST_ASSERT_EQUAL_STRING("ALT", m.kmKey().label);
    m.key(MenuKey::Left, true);                              // nothing further left
    TEST_ASSERT_EQUAL_STRING("ALT", m.kmKey().label);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_EQUAL_STRING("Q", m.kmKey().label);          // the next one along the row
    // Right along a whole row ends on its last key, and Up from the top row stays.
    for (int i = 0; i < 30; i++) m.key(MenuKey::Right, true);
    TEST_ASSERT_EQUAL_STRING("UP", m.kmKey().label);
    goToKey(m, "1");
    m.key(MenuKey::Up, true);
    TEST_ASSERT_EQUAL_STRING("1", m.kmKey().label);
}

void test_enter_on_a_key_chooses_captures_or_does_nothing()
{
    MenuModel m;
    emu::KeyRemap remap;
    openKeyMapper(m, remap);
    goToKey(m, "Q");
    m.key(MenuKey::Enter, true);                             // nothing to remap
    TEST_ASSERT_TRUE(m.kmState() == KmState::List);
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::None);
    goToKey(m, "SHIFT");
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::None);
    goToKey(m, "@");                                         // one entry: the capture
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.kmState() == KmState::Capture);
    TEST_ASSERT_EQUAL_INT(13, m.kmCapturing());
    TEST_ASSERT_TRUE(m.wantsRawKey());
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_TRUE(m.kmState() == KmState::List);
    TEST_ASSERT_FALSE(m.wantsRawKey());
    goToKey(m, ";");                                         // two: ask which
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::Choose);
    TEST_ASSERT_EQUAL_INT(0, m.kmPopupCursor());
    render(m);
    TEST_ASSERT_TRUE(shown(emu::remapLabel(15)));
    TEST_ASSERT_TRUE(shown(emu::remapLabel(14)));
    TEST_ASSERT_TRUE(shown("Remap which character?"));
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Down, true);                              // no further than the second
    TEST_ASSERT_EQUAL_INT(1, m.kmPopupCursor());
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.kmState() == KmState::Capture);
    TEST_ASSERT_EQUAL_INT(14, m.kmCapturing());              // km[1], the shifted one
    // Esc in the popup closes it.
    m.key(MenuKey::Esc, true);
    goToKey(m, ";");
    m.key(MenuKey::Enter, true);
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::None);
    TEST_ASSERT_EQUAL_INT(int(MenuScreen::KeyMapper), int(m.screen()));
}

void test_capture_then_yes_sets_the_slot()
{
    MenuModel m;
    emu::KeyRemap remap;
    openKeyMapper(m, remap);
    goToKey(m, "@");
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.rawKey(0x21, 77, true, "F7", "x") == MenuAct::None);
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::ConfirmMap);
    TEST_ASSERT_TRUE(m.kmState() == KmState::List);
    render(m);
    char msg[64];
    snprintf(msg, sizeof msg, "Map  %s  to key  F7 ?", emu::remapLabel(13));
    TEST_ASSERT_TRUE(shown(msg));
    TEST_ASSERT_TRUE(highlighted("No"));
    // No (the default) leaves it.
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_EQUAL_INT(0, remap.count());
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::None);
    // Esc leaves it too.
    m.key(MenuKey::Enter, true);
    m.rawKey(0x21, 77, true, "F7", "x");
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_EQUAL_INT(0, remap.count());
    // Yes sets it.
    m.key(MenuKey::Enter, true);
    m.rawKey(0x21, 77, true, "F7", "x");
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::KeymapChanged);
    TEST_ASSERT_EQUAL_UINT16(0x21, remap.id(13));
    TEST_ASSERT_EQUAL_UINT16(77, remap.vk(13));
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::None);
    TEST_ASSERT_TRUE(m.kmState() == KmState::List);
    // The info lines name it, and the Setup row counts it.
    render(m);
    TEST_ASSERT_TRUE(shown("-> NAME77"));
    m.key(MenuKey::Esc, true);
    render(m);
    TEST_ASSERT_TRUE(shown("1 mapped"));
}

void test_capture_delete_escape_and_unbindable_keys()
{
    MenuModel m;
    emu::KeyRemap remap;
    remap.set(13, 0x21, 77);
    openKeyMapper(m, remap);
    goToKey(m, "@");
    m.key(MenuKey::Enter, true);
    // A key that can't be bound is ignored: still waiting.
    TEST_ASSERT_TRUE(m.rawKey(0x12, 0x30, false, "LSHIFT", "") == MenuAct::None);
    TEST_ASSERT_TRUE(m.kmState() == KmState::Capture);
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::None);
    // Esc cancels back to the list, the binding kept.
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_TRUE(m.kmState() == KmState::List);
    TEST_ASSERT_EQUAL_UINT16(0x21, remap.id(13));
    // Delete clears the slot.
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Del, true) == MenuAct::KeymapChanged);
    TEST_ASSERT_EQUAL_UINT16(0, remap.id(13));
    TEST_ASSERT_TRUE(m.kmState() == KmState::List);
    // Delete on the list itself does nothing.
    TEST_ASSERT_TRUE(m.key(MenuKey::Del, true) == MenuAct::None);
    // A raw key out of Capture and Test does nothing.
    TEST_ASSERT_TRUE(m.rawKey(0x21, 77, true, "F7", "x") == MenuAct::None);
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::None);
}

void test_c_asks_and_yes_clears_all()
{
    MenuModel m;
    emu::KeyRemap remap;
    remap.set(13, 0x21, 77);
    remap.set(5, 0x22, 78);
    openKeyMapper(m, remap);
    m.key(MenuKey::KeyC, true);
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::ConfirmClear);
    render(m);
    TEST_ASSERT_TRUE(shown("Clear all custom key mappings?"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);     // No
    TEST_ASSERT_EQUAL_INT(2, remap.count());
    m.key(MenuKey::KeyC, true);
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_EQUAL_INT(2, remap.count());
    m.key(MenuKey::KeyC, true);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::KeymapChanged);
    TEST_ASSERT_EQUAL_INT(0, remap.count());
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::None);
}

void test_the_test_screen_keeps_the_last_two_lines()
{
    MenuModel m;
    emu::KeyRemap remap;
    remap.set(13, 0x21, 77);
    openKeyMapper(m, remap);
    m.key(MenuKey::KeyT, true);
    TEST_ASSERT_TRUE(m.kmState() == KmState::Test);
    TEST_ASSERT_TRUE(m.wantsRawKey());
    TEST_ASSERT_EQUAL_STRING("", m.kmTestLine(1));
    m.rawKey(0x1C, 20, true, "A", "A");
    TEST_ASSERT_EQUAL_STRING("", m.kmTestLine(0));
    TEST_ASSERT_EQUAL_STRING("A -> A", m.kmTestLine(1));
    m.rawKey(0x32, 21, true, "B", "SHIFT+B");
    TEST_ASSERT_EQUAL_STRING("A -> A", m.kmTestLine(0));
    TEST_ASSERT_EQUAL_STRING("B -> SHIFT+B", m.kmTestLine(1));
    // A bound key says what it is bound to, whatever the platform described.
    m.rawKey(0x21, 77, true, "F7", "(nothing)");
    char want[48];
    snprintf(want, sizeof want, "F7 -> %s (custom)", emu::remapLabel(13));
    TEST_ASSERT_EQUAL_STRING(want, m.kmTestLine(1));
    TEST_ASSERT_EQUAL_STRING("B -> SHIFT+B", m.kmTestLine(0));
    // An unbindable key is shown too (SHIFT, the hotkeys).
    m.rawKey(0x12, 30, false, "LSHIFT", "LSHIFT");
    TEST_ASSERT_EQUAL_STRING("LSHIFT -> LSHIFT", m.kmTestLine(1));
    render(m);
    TEST_ASSERT_TRUE(shown("Key Mapper Test"));
    TEST_ASSERT_TRUE(shown("Press any key to test"));
    const Text* newest = find("LSHIFT -> LSHIFT");
    TEST_ASSERT_NOT_NULL(newest);
    TEST_ASSERT_EQUAL_UINT16(theme().text, newest->fg);
    const Text* older = find("F7 ->");
    TEST_ASSERT_NOT_NULL(older);
    TEST_ASSERT_EQUAL_UINT16(theme().dim, older->fg);
    TEST_ASSERT_TRUE(newest->y > older->y);
    // Esc goes back to the list; T again starts with empty lines.
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_TRUE(m.kmState() == KmState::List);
    TEST_ASSERT_EQUAL_INT(int(MenuScreen::KeyMapper), int(m.screen()));
    m.key(MenuKey::KeyT, true);
    TEST_ASSERT_EQUAL_STRING("", m.kmTestLine(0));
    TEST_ASSERT_EQUAL_STRING("", m.kmTestLine(1));
}

void test_the_info_lines_under_the_keyboard()
{
    MenuModel m;
    emu::KeyRemap remap;
    remap.set(15, 0x21, 77);
    openKeyMapper(m, remap);
    goToKey(m, ";");
    render(m);
    char l0[64], l1[64];
    snprintf(l0, sizeof l0, "%-11s -> NAME77", emu::remapLabel(15));
    snprintf(l1, sizeof l1, "%-11s -> default", emu::remapLabel(14));
    const Text* a = find(l0);
    const Text* b = find(l1);
    TEST_ASSERT_NOT_NULL(a);
    TEST_ASSERT_NOT_NULL(b);
    TEST_ASSERT_EQUAL_INT(KB_INFO_Y + 11, b->y);
    TEST_ASSERT_EQUAL_INT(KB_INFO_Y, a->y);
    TEST_ASSERT_EQUAL_UINT16(theme().text, a->fg);
    goToKey(m, "Q");
    renderChanges(m);
    const Text* c = find("Q  cannot be remapped");
    TEST_ASSERT_NOT_NULL(c);
    TEST_ASSERT_EQUAL_UINT16(theme().dim, c->fg);
    TEST_ASSERT_EQUAL_INT(50, int(c->s.size()));             // padded to wipe the old text
}

void test_the_keyboard_is_painted_with_its_colours()
{
    g_nonMidnight = 0;
    memset(g_fb, kUntouched, sizeof g_fb);
    MenuModel m;
    emu::KeyRemap remap;
    remap.set(13, 0x21, 77);
    openKeyMapper(m, remap);
    render(m);
    assertMidnightFrame("key mapper");
    const auto keyPixel = [](const char* label, int dx = 1, int dy = 1) {
        const KbKey& k = kKb.keys[keyIndex(label)];
        return menuPixel(g_fb, W, kbOriginX() + k.x + dx, KB_Y + k.row * KB_PITCH_Y + dy);
    };
    const MenuTheme& t = theme();
    TEST_ASSERT_EQUAL_HEX8(raw(MC_MRED), keyPixel("BRK"));
    TEST_ASSERT_EQUAL_HEX8(raw(t.card), keyPixel("ENTER"));        // nothing to remap
    TEST_ASSERT_EQUAL_HEX8(raw(t.card), keyPixel("Q"));
    TEST_ASSERT_EQUAL_HEX8(raw(t.warn), keyPixel("@"));            // has a binding
    TEST_ASSERT_EQUAL_HEX8(raw(t.card_hi), keyPixel(";"));         // remappable
    TEST_ASSERT_EQUAL_HEX8(raw(t.card_hi), keyPixel("2"));         // its shifted character is
    TEST_ASSERT_EQUAL_HEX8(raw(MC_YELLOW), keyPixel("1"));         // selected: the focus colour
    TEST_ASSERT_EQUAL_HEX8(raw(MC_K), keyPixel("1", kKb.keys[keyIndex("1")].w - 1, 5));
    // The cap's edge, bottom and right, K; the case a panel with a card outline.
    const KbKey& q = kKb.keys[keyIndex("Q")];
    TEST_ASSERT_EQUAL_HEX8(raw(MC_K), keyPixel("Q", q.w - 1, 5));
    TEST_ASSERT_EQUAL_HEX8(raw(MC_K), keyPixel("Q", 5, KB_KEY_H - 1));
    const UiRect cr = kb_case_rect();
    TEST_ASSERT_EQUAL_HEX8(raw(t.card), px(cr.x + 10, cr.y));
    TEST_ASSERT_EQUAL_HEX8(raw(t.panel), px(cr.x + 3, cr.y + 2));
    // The legends: text on card, K on every lighter face.
    const auto legend = [](const char* s) {
        for (const Text& x : g_canvas.texts)
            if (x.s == s && x.y >= KB_Y && x.y < KB_Y + KB_ROWS * KB_PITCH_Y) return x.fg;
        TEST_FAIL_MESSAGE(s);
        return uint16_t(0);
    };
    TEST_ASSERT_EQUAL_UINT16(t.text, legend("Q"));
    TEST_ASSERT_EQUAL_UINT16(MC_K, legend("+"));
    TEST_ASSERT_EQUAL_UINT16(MC_K, legend(";"));
    TEST_ASSERT_EQUAL_UINT16(MC_K, legend("@"));
    TEST_ASSERT_EQUAL_UINT16(MC_K, legend("1"));
    TEST_ASSERT_EQUAL_UINT16(MC_K, legend("BRK"));
    // The case, its badge and the dots.
    TEST_ASSERT_TRUE(shown("CoCo 3"));
    const int by = KB_Y + 4 * KB_PITCH_Y + 5;
    TEST_ASSERT_EQUAL_HEX8(raw(MC_MRED), menuPixel(g_fb, W, kbOriginX() + 6 + 2, by + 2));
    TEST_ASSERT_EQUAL_HEX8(raw(MC_GREEN), menuPixel(g_fb, W, kbOriginX() + 6 + 12, by + 2));
    TEST_ASSERT_EQUAL_HEX8(raw(MC_SKY), menuPixel(g_fb, W, kbOriginX() + 6 + 22, by + 2));
    TEST_ASSERT_TRUE(shown("Key Mapper"));
    // Today's hint keys as keycaps.
    for (const char* k : {"\x18\x19\x1b\x1a", "Select key", "ENTER", "Remap", "T", "Test", "C", "Clear all", "ESC", "Back"})
        TEST_ASSERT_TRUE_MESSAGE(drawnAt(k, UI_KEYBAR_Y + 1), k);
    TEST_ASSERT_EQUAL_MESSAGE(0, g_nonMidnight, "a colour that is not a Midnight base colour");
}

void test_a_key_mapper_move_repaints_two_keys_and_the_info()
{
    MenuModel m;
    emu::KeyRemap remap;
    openKeyMapper(m, remap);
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    const int from = m.kmSelected();
    m.key(MenuKey::Right, true);
    const int to = m.kmSelected();
    TEST_ASSERT_TRUE(from != to);
    renderChanges(m);
    const auto rect = [](int i) {
        const KbKey& k = kKb.keys[i];
        return std::array<int, 4>{kbOriginX() + k.x, KB_Y + k.row * KB_PITCH_Y, k.w, KB_KEY_H};
    };
    assertChangesOnlyIn({rect(from), rect(to), {kbOriginX(), KB_INFO_Y, 400, 19}}, "right");
    // And it looks as a full repaint would.
    memcpy(g_before, g_fb, sizeof g_fb);
    render(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    // A key that moves nothing paints nothing.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Up, true);
    renderChanges(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
}

void test_every_key_mapper_screen_paints_inside_the_box()
{
    g_nonMidnight = 0;
    for (int s = 0; s < 6; s++) {
        memset(g_fb, kUntouched, sizeof g_fb);
        MenuModel m;
        emu::KeyRemap remap;
        remap.set(13, 0x21, 77);
        openKeyMapper(m, remap);
        switch (s) {
        case 1: goToKey(m, ";"); m.key(MenuKey::Enter, true); break;                    // Choose
        case 2: goToKey(m, "@"); m.key(MenuKey::Enter, true); break;                    // Capture
        case 3:
            goToKey(m, "@");
            m.key(MenuKey::Enter, true);
            m.rawKey(0x22, 90, true, std::string(23, 'N').c_str(), "");                 // ConfirmMap
            break;
        case 4: m.key(MenuKey::KeyC, true); break;                                      // ConfirmClear
        case 5:
            m.key(MenuKey::KeyT, true);
            m.rawKey(0x22, 90, true, std::string(23, 'N').c_str(), std::string(23, 'D').c_str());
            break;
        default: break;
        }
        render(m);
        m.key(MenuKey::Down, true);
        renderChanges(m);
        assertMidnightFrame(std::to_string(s).c_str());
        if (s >= 1 && s <= 4) assertDialogClean(m, ("km " + std::to_string(s)).c_str());
    }
    TEST_ASSERT_EQUAL_MESSAGE(0, g_nonMidnight, "a colour that is not a Midnight base colour");
}

void test_the_capture_window_names_the_key_and_what_it_has()
{
    MenuModel m;
    emu::KeyRemap remap;
    remap.set(13, 0x21, 77);
    openKeyMapper(m, remap);
    goToKey(m, "@");
    m.key(MenuKey::Enter, true);
    render(m);
    TEST_ASSERT_TRUE(shown("Press the new key"));
    char msg[64];
    snprintf(msg, sizeof msg, "CoCo key  %s   (now: NAME77)", emu::remapLabel(13));
    TEST_ASSERT_TRUE(shown(msg));
    TEST_ASSERT_TRUE(shown("DEL clears the mapping, ESC cancels."));
    // An ignored key repaints nothing, a cancel brings the keyboard back whole.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.rawKey(0x12, 30, false, "LSHIFT", "");
    renderChanges(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Esc, true);
    renderChanges(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    render(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
}


// --- the Network row and network.cfg ------------------------------------------------

// The value drawn on the Network row (right of its label), or "".
// The Network row as painted (Phase 3): its toggle as On or Off, then " (restart)" when that
// note (in warn) is left of it. From what is on the buffer and in the notes.
static std::string networkShown(MenuModel& m)
{
    const int y = m.rowY(int(NetworkRow::Network));
    const int on = toggleAt(y);
    TEST_ASSERT_TRUE_MESSAGE(on >= 0, "the Network row has a toggle");
    std::string v = on ? "On" : "Off";
    for (const Text& t : g_canvas.texts)
        if (onRowBand(t, y) && t.s != "Network") {
            TEST_ASSERT_EQUAL_STRING("(restart)", t.s.c_str());
            TEST_ASSERT_EQUAL_UINT16(theme().warn, t.fg);
            v += " " + t.s;
        }
    return v;
}
static std::string networkValue(MenuModel& m)
{
    render(m);
    return networkShown(m);
}

// A change the board does not run yet: nothing changes and nothing is saved until Yes, which
// saves and restarts. Any of the three keys asks; No (first) and Esc leave it all as it was.
static void checkNetworkPopup(bool running)
{
    const char* const row = running ? "On" : "Off";
    for (MenuKey k : {MenuKey::Enter, MenuKey::Left, MenuKey::Right}) {
        MenuModel m;
        m.setNetwork(running, running);
        openNetworkRow(m, NetworkRow::Network);
        TEST_ASSERT_EQUAL_STRING(row, networkValue(m).c_str());
        auto ask = [&] {
            TEST_ASSERT_TRUE(m.key(k, true) == MenuAct::None);
            TEST_ASSERT_TRUE(m.popup() == MenuPopup::Network);
            TEST_ASSERT_EQUAL_INT(0, m.popupCursor());
            TEST_ASSERT_TRUE(m.settings().network == running);
            TEST_ASSERT_EQUAL_STRING("", m.statusText());
        };
        auto unchanged = [&] {
            TEST_ASSERT_TRUE(m.popup() == MenuPopup::None);
            TEST_ASSERT_TRUE(m.screen() == MenuScreen::Network);
            TEST_ASSERT_TRUE(m.settings().network == running);
            TEST_ASSERT_EQUAL_STRING("", m.statusText());
            TEST_ASSERT_EQUAL_STRING(row, networkValue(m).c_str());
        };
        ask();
        TEST_ASSERT_TRUE(m.key(MenuKey::Enter, false) == MenuAct::None);    // a held Enter answers nothing
        TEST_ASSERT_TRUE(m.popup() == MenuPopup::Network);
        TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);     // No
        unchanged();
        ask();
        m.key(MenuKey::Down, true);
        TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);       // Esc, even on Yes
        unchanged();
        ask();
        m.key(MenuKey::Down, true);
        TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::NetworkRestart);   // Yes
        TEST_ASSERT_TRUE(m.popup() == MenuPopup::None);
        TEST_ASSERT_TRUE(m.settings().network == !running);
    }
    // F3 closes the menu from the popup: nothing changed either.
    MenuModel m;
    m.setNetwork(running, running);
    openNetworkRow(m, NetworkRow::Network);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::F3, true) == MenuAct::Close);
    TEST_ASSERT_TRUE(m.settings().network == running);
}

void test_network_row_off_asks_then_restarts() { checkNetworkPopup(true); }
void test_network_row_on_asks_then_restarts() { checkNetworkPopup(false); }

void test_network_popup_says_what_happens()
{
    g_nonMidnight = 0;
    for (int running = 0; running < 2; running++) {
        MenuModel m;
        m.setNetwork(running, running);
        openNetworkRow(m, NetworkRow::Network);
        render(m);
        m.key(MenuKey::Enter, true);
        renderChanges(m);
        TEST_ASSERT_TRUE(shown(running ? "Turn Network off?" : "Turn Network on?"));
        // Whole lines: each fits the dialog's columns.
        TEST_ASSERT_EQUAL(running, shown("WiFi and debug server go off."));
        TEST_ASSERT_TRUE(shown("The board restarts to apply it."));
        TEST_ASSERT_TRUE(highlighted("No"));
        TEST_ASSERT_TRUE(shown("no change"));
        TEST_ASSERT_TRUE(shown("Yes"));
        TEST_ASSERT_TRUE(shown("restart now"));
        assertDialogClean(m, running ? "network off" : "network on");
        m.key(MenuKey::Down, true);
        renderChanges(m);
        TEST_ASSERT_TRUE(highlighted("Yes"));
        assertMidnightFrame(running ? "network off" : "network on");
    }
    TEST_ASSERT_EQUAL_MESSAGE(0, g_nonMidnight, "a colour that is not a Midnight base colour");
}

// The card has the other value than this boot runs: back to what runs is saved at once, no
// question and no restart.
void test_network_row_back_to_what_runs_saves_at_once()
{
    for (int running = 0; running < 2; running++) {
        MenuModel m;
        m.setNetwork(!running, running);
        openNetworkRow(m, NetworkRow::Network);
        TEST_ASSERT_EQUAL_STRING(running ? "Off (restart)" : "On (restart)", networkValue(m).c_str());
        TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Network);
        TEST_ASSERT_TRUE(m.popup() == MenuPopup::None);
        TEST_ASSERT_TRUE(m.settings().network == bool(running));
        m.networkSaveResult(true);
        TEST_ASSERT_EQUAL_STRING("", m.statusText());
        TEST_ASSERT_EQUAL_STRING(running ? "On" : "Off", networkValue(m).c_str());
    }
}

// A failed save: the saved value back, and the failure said; with or without the popup.
void test_network_failed_save_puts_back_the_saved_value()
{
    for (int running = 0; running < 2; running++) {
        MenuModel m;
        m.setNetwork(running, running);
        openNetworkRow(m, NetworkRow::Network);
        render(m);
        m.key(MenuKey::Enter, true);
        m.key(MenuKey::Down, true);
        TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::NetworkRestart);
        m.networkSaveResult(false);
        TEST_ASSERT_TRUE(m.settings().network == bool(running));
        TEST_ASSERT_EQUAL_STRING("Cannot save network setting", m.statusText());
        renderChanges(m);
        TEST_ASSERT_TRUE(shown("Cannot save network setting"));
        TEST_ASSERT_EQUAL_STRING(running ? "On" : "Off", networkShown(m).c_str());
    }
    MenuModel m;
    m.setNetwork(true, false);
    openNetworkRow(m, NetworkRow::Network);
    render(m);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Network);
    m.networkSaveResult(false);
    TEST_ASSERT_TRUE(m.settings().network);
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("Cannot save network setting"));
    TEST_ASSERT_EQUAL_STRING("On (restart)", networkShown(m).c_str());     // the row repainted
}

void test_network_cfg_parse()
{
    TEST_ASSERT_FALSE(netCfgParse(nullptr));                    // no file
    TEST_ASSERT_FALSE(netCfgParse(""));
    TEST_ASSERT_TRUE(netCfgParse("network=on\n"));
    TEST_ASSERT_FALSE(netCfgParse("network=off\n"));
    TEST_ASSERT_TRUE(netCfgParse("network=on"));                // no final newline
    TEST_ASSERT_TRUE(netCfgParse("network=on\r\n"));            // CRLF
    TEST_ASSERT_TRUE(netCfgParse("  Network =  ON \t\r\n"));    // any case, spaces
    TEST_ASSERT_FALSE(netCfgParse("ssid=home\n# a comment\n")); // missing line: Off
    TEST_ASSERT_FALSE(netCfgParse("network=yes\n"));            // a bad value is skipped
    TEST_ASSERT_TRUE(netCfgParse("network=on\nnetwork=maybe\n"));
    TEST_ASSERT_FALSE(netCfgParse("network=on\nnetwork=off\n"));    // the last one counts
    TEST_ASSERT_TRUE(netCfgParse("ssid=x\r\nnetwork=on\r\npass=y"));
    TEST_ASSERT_FALSE(netCfgParse("networks=on\n"));            // another key
    TEST_ASSERT_FALSE(netCfgParse("network on\n"));             // no =
    TEST_ASSERT_FALSE(netCfgParse("\x01\xff junk\n=on\n"));
}

void test_network_cfg_serialize_keeps_other_lines()
{
    char out[kNetCfgMax + kNetCfgSlack];
    TEST_ASSERT_TRUE(netCfgSerialize(true, nullptr, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("network=on\n", out);
    TEST_ASSERT_TRUE(netCfgSerialize(false, "", out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("network=off\ndebug=off\n", out);
    // Other keys kept in order, CRLF made LF, every network= line replaced by the one first.
    TEST_ASSERT_TRUE(netCfgSerialize(true, "ssid=home\r\nnetwork=off\r\n Network = junk\npass=a b", out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("network=on\nssid=home\npass=a b\n", out);
    TEST_ASSERT_TRUE(netCfgParse(out));
    // Round trip.
    TEST_ASSERT_TRUE(netCfgSerialize(false, out, out + 512, 512));
    TEST_ASSERT_EQUAL_STRING("network=off\ndebug=off\nssid=home\npass=a b\n", out + 512);
    TEST_ASSERT_FALSE(netCfgParse(out + 512));
    // Too small: false.
    TEST_ASSERT_FALSE(netCfgSerialize(true, nullptr, out, 11));
    TEST_ASSERT_TRUE(netCfgSerialize(true, nullptr, out, 12));
    TEST_ASSERT_FALSE(netCfgSerialize(true, "ssid=home\n", out, 21));
    TEST_ASSERT_TRUE(netCfgSerialize(true, "ssid=home\n", out, 22));
    // The largest file there can be always fits in kNetCfgMax + kNetCfgSlack.
    std::string big(kNetCfgMax, 'x');
    TEST_ASSERT_TRUE(netCfgSerialize(false, big.c_str(), out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(12 + 10 + kNetCfgMax + 1, strlen(out));
}

// Off is written with debug=off, in one text; On leaves the debug= lines as they are.
void test_network_cfg_off_turns_the_debug_server_off()
{
    const char* old = "# mine\r\nnetwork=on\r\nssid=Home\r\n Debug = ON\r\npassword=a=b c d e\r\ndrivewire=on\r\n"
                      "dw_host=h\r\ndw_port=65504\r\ndw_rom=timeout\r\ndebug=on\r\ndebugger=on";
    char out[kNetCfgMax + kNetCfgSlack];
    TEST_ASSERT_TRUE(netCfgSerialize(false, old, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("network=off\ndebug=off\n# mine\nssid=Home\npassword=a=b c d e\ndrivewire=on\ndw_host=h\n"
                             "dw_port=65504\ndw_rom=timeout\ndebugger=on\n", out);
    TEST_ASSERT_FALSE(netCfgParse(out));
    TEST_ASSERT_FALSE(netCfgDebug(out));
    // On again: debug stays off, and one that is on stays on.
    char again[sizeof out];
    TEST_ASSERT_TRUE(netCfgSerialize(true, out, again, sizeof again));
    TEST_ASSERT_TRUE(netCfgParse(again));
    TEST_ASSERT_FALSE(netCfgDebug(again));
    TEST_ASSERT_TRUE(netCfgSerialize(true, "network=off\ndebug=on\n", out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("network=on\ndebug=on\n", out);
    // Too small for both keys: false, at each length up to the whole text and its NUL.
    const size_t whole = strlen("network=off\ndebug=off\nssid=x\n") + 1;
    for (size_t n = 0; n < whole; n++) TEST_ASSERT_FALSE(netCfgSerialize(false, "ssid=x\ndebug=on\n", out, n));
    TEST_ASSERT_TRUE(netCfgSerialize(false, "ssid=x\ndebug=on\n", out, whole));
}

// The file itself, in a temp folder: the text written is what is read back.
void test_network_cfg_file_round_trip()
{
    char dir[] = "/tmp/t42_netcfg_XXXXXX";
    TEST_ASSERT_NOT_NULL(mkdtemp(dir));
    const std::string path = std::string(dir) + "/network.cfg";
    FILE* f = fopen(path.c_str(), "wb");
    TEST_ASSERT_NOT_NULL(f);
    fputs("# kept\r\nnetwork=off\r\nssid=x\r\n", f);
    fclose(f);
    char old[kNetCfgMax + 1] = {};
    f = fopen(path.c_str(), "rb");
    old[fread(old, 1, kNetCfgMax, f)] = 0;
    fclose(f);
    TEST_ASSERT_FALSE(netCfgParse(old));
    char out[kNetCfgMax + kNetCfgSlack];
    TEST_ASSERT_TRUE(netCfgSerialize(true, old, out, sizeof out));
    f = fopen(path.c_str(), "wb");
    fputs(out, f);
    fclose(f);
    f = fopen(path.c_str(), "rb");
    old[fread(old, 1, kNetCfgMax, f)] = 0;
    fclose(f);
    TEST_ASSERT_EQUAL_STRING("network=on\n# kept\nssid=x\n", old);
    TEST_ASSERT_TRUE(netCfgParse(old));
    unlink(path.c_str());
    TEST_ASSERT_EQUAL_INT(0, rmdir(dir));
}

void test_a_failed_save_shows_on_the_key_mapper_until_the_next_key()
{
    MenuModel m;
    emu::KeyRemap remap;
    openKeyMapper(m, remap);
    goToKey(m, "@");
    m.key(MenuKey::Enter, true);
    m.rawKey(0x21, 77, true, "F7", "x");
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::KeymapChanged);
    m.setStatus("Cannot save keyboard settings");
    render(m);
    const Text* t = find("Cannot save keyboard settings");
    TEST_ASSERT_NOT_NULL(t);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_Y, t->y);
    // Repainting with nothing new draws nothing more; the next key clears the status line.
    memcpy(g_before, g_fb, sizeof g_fb);
    renderChanges(m);
    TEST_ASSERT_FALSE(shown("Cannot save"));
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Right, true);
    renderChanges(m);
    TEST_ASSERT_FALSE(shown("Cannot save"));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().win), px(t->x + 2, t->y + 3));
    // The same on the Test screen, and a status set while a change is painted.
    m.key(MenuKey::KeyT, true);
    render(m);
    m.setStatus("Cannot save keyboard settings");
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("Cannot save keyboard settings"));
    m.key(MenuKey::Esc, true);
    renderChanges(m);
    TEST_ASSERT_FALSE(shown("Cannot save"));
}

// The platform's rule (input_ps2.cpp handleKey): a key the Key Mapper took raw has its
// repeats dropped. Held Down as the captured key leaves ConfirmMap on No.
void test_repeats_of_the_captured_key_do_not_move_the_popup()
{
    MenuModel m;
    emu::KeyRemap remap;
    emu::RawHold hold;
    openKeyMapper(m, remap);
    goToKey(m, "@");
    m.key(MenuKey::Enter, true);
    const uint16_t id = 0x72;           // the Down arrow
    TEST_ASSERT_TRUE(m.wantsRawKey());
    hold.press(id);                     // its first press, raw
    m.rawKey(id, 40, true, "DOWN", "DOWN");
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::ConfirmMap);
    for (int i = 0; i < 5; i++) {       // typematic repeats
        if (hold.holds(id)) continue;
        m.key(MenuKey::Down, false);
    }
    TEST_ASSERT_EQUAL_INT(0, m.kmPopupCursor());
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_EQUAL_INT(0, remap.count());
    // After its release the key is an ordinary one again, and the table holds four.
    hold.release(id);
    TEST_ASSERT_FALSE(hold.holds(id));
    for (uint16_t i = 1; i <= 4; i++) hold.press(i);
    for (uint16_t i = 1; i <= 4; i++) TEST_ASSERT_TRUE(hold.holds(i));
    TEST_ASSERT_FALSE(hold.holds(0));
}


// --- the WiFi row, network.cfg's WiFi keys and the station's state ---------------------

void test_wifi_row_shows_the_state_and_repaints_alone()
{
    MenuModel m;
    openNetworkRow(m, NetworkRow::Wifi);
    render(m);
    TEST_ASSERT_TRUE(onRow("Off", m.rowY(int(NetworkRow::Wifi))));      // before any state
    const MenuSettings before = m.settings();
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::None);
    // Enter opens the WiFi screen (Task 43b); Esc comes back to this row.
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Wifi);
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Network);
    TEST_ASSERT_EQUAL_INT(int(NetworkRow::Wifi), m.row());
    TEST_ASSERT_EQUAL_MEMORY(&before, &m.settings(), sizeof before);
    TEST_ASSERT_EQUAL_STRING("", m.statusText());
    render(m);
    // A new state repaints that row only; the same one again paints nothing.
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(m.setWifi("Connecting", WifiState::Connecting));
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(NetworkRow::Wifi))))}, "wifi");
    TEST_ASSERT_TRUE(onRow("Connecting", m.rowY(int(NetworkRow::Wifi))));
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_FALSE(m.setWifi("Connecting", WifiState::Connecting));
    renderChanges(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    // Off the Network screen the text is kept for the next time it shows. On the main menu
    // connecting repaints the header's WiFi glyph and the Network tile's ON badge alone (Task
    // 67: the badge was Setup's); a new IP while connected paints nothing.
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
    TEST_ASSERT_EQUAL_INT(int(MenuTile::Network), m.tile());
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(m.setWifi("192.168.1.50", WifiState::Connected));
    renderChanges(m);
    const UiRect badge = ui_tile_badge_rect(int(MenuTile::Network));
    assertChangesOnlyIn({{UI_WX + UI_WW - 42, UI_WY + 5, 32, 12}, {badge.x, badge.y, badge.w, badge.h}}, "connected");
    TEST_ASSERT_TRUE(shown("ON"));
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(m.setWifi("192.168.1.51", WifiState::Connected));
    renderChanges(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(m.setWifi("192.168.1.50", WifiState::Connected));
    openNetworkRow(m, NetworkRow::Wifi);
    render(m);
    TEST_ASSERT_TRUE(onRow("192.168.1.50", m.rowY(int(NetworkRow::Wifi))));
}

// Task 67: the ON badge of a connected WiFi is the Network tile's; Setup has none.
void test_network_tile_has_the_wifi_badge_setup_none()
{
    MenuModel m;
    m.setNetwork(true, true);
    m.setWifi("192.168.8.190", WifiState::Connected);
    render(m);
    const UiRect net = ui_tile_badge_rect(int(MenuTile::Network)), setup = ui_tile_badge_rect(int(MenuTile::Setup));
    int on = 0;
    for (const Text& t : g_canvas.texts)
        if (t.s == "ON") {
            on++;
            TEST_ASSERT_TRUE(t.x >= net.x && t.x < net.x + net.w && t.y >= net.y && t.y < net.y + net.h);
        }
    TEST_ASSERT_EQUAL_INT(1, on);
    // Setup's badge slot is its card's face, as is Network's with the WiFi down.
    TEST_ASSERT_EQUAL_HEX8(raw(theme().card), px(setup.x + setup.w - 2, setup.y + 5));
    TEST_ASSERT_TRUE(m.setWifi("Disconnected", WifiState::Stopped));
    render(m);
    TEST_ASSERT_FALSE(shown("ON"));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().card), px(net.x + net.w - 2, net.y + 5));
}

// Task 67: Setup's Machine summary, every combination of its three settings, fits the row in
// font 2 (8 px a character): right of the label with a 16 px gap (the pill's box 5 px left of
// its text), and the pill's ► inside the row's right margin.
// Tasks 70 and 71: the Serial screen, its four rows and what each key does to them.
void test_serial_screen_rows_and_keys()
{
    MenuModel m;
    openSerialRow(m, SerialRow::Port);
    render(m);
    TEST_ASSERT_TRUE(shown("Serial port"));                     // the title
    const char* const labels[] = {"Port", "Output", "Mode", "Baud"};
    for (int i = 0; i < 4; i++) TEST_ASSERT_TRUE_MESSAGE(onRow(labels[i], m.rowY(i)), labels[i]);
    // The defaults: Off, Console, Printer, 600.
    TEST_ASSERT_EQUAL_STRING("Off", segmentAt(m.rowY(int(SerialRow::Port))).c_str());
    TEST_ASSERT_EQUAL_STRING("Console", segmentAt(m.rowY(int(SerialRow::Output))).c_str());
    TEST_ASSERT_EQUAL_STRING("Printer", segmentAt(m.rowY(int(SerialRow::Mode))).c_str());
    TEST_ASSERT_EQUAL_STRING("600", valueAt(m.rowY(int(SerialRow::Baud)), "Baud").c_str());
    // Port: Enter, Left and Right each switch it, and ask for the change to be applied.
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Serial);
    TEST_ASSERT_TRUE(m.settings().serialOn);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::Serial);
    TEST_ASSERT_FALSE(m.settings().serialOn);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Serial);
    TEST_ASSERT_TRUE(m.settings().serialOn);
    render(m);
    TEST_ASSERT_EQUAL_STRING("On", segmentAt(m.rowY(int(SerialRow::Port))).c_str());
    // Output: Right and Enter forward, Left back, wrapping both ways.
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Serial);
    TEST_ASSERT_TRUE(m.serialCfg().dest == SerialDest::File);
    render(m);
    TEST_ASSERT_EQUAL_STRING("File", segmentAt(m.rowY(int(SerialRow::Output))).c_str());
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Serial);
    TEST_ASSERT_TRUE(m.serialCfg().dest == SerialDest::Both);
    render(m);
    TEST_ASSERT_EQUAL_STRING("Both", segmentAt(m.rowY(int(SerialRow::Output))).c_str());
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Serial);
    TEST_ASSERT_TRUE(m.serialCfg().dest == SerialDest::Console);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::Serial);
    TEST_ASSERT_TRUE(m.serialCfg().dest == SerialDest::Both);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::Serial);
    TEST_ASSERT_TRUE(m.serialCfg().dest == SerialDest::File);
    // Mode.
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Serial);
    TEST_ASSERT_TRUE(m.settings().serialTerminal);
    render(m);
    TEST_ASSERT_EQUAL_STRING("Terminal", segmentAt(m.rowY(int(SerialRow::Mode))).c_str());
    // Baud: Right and Enter forward, Left back, wrapping both ways.
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Down, true);                                 // the last row: no wrap
    TEST_ASSERT_EQUAL_INT(int(SerialRow::Baud), m.row());
    static const uint32_t fwd[] = {1200, 2400, 4800, 9600, 300, 600};
    for (uint32_t b : fwd) {
        TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Serial);
        TEST_ASSERT_EQUAL_UINT32(b, m.serialCfg().baud);
    }
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::Serial);
    TEST_ASSERT_EQUAL_UINT32(300, m.serialCfg().baud);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::Serial);
    TEST_ASSERT_EQUAL_UINT32(9600, m.serialCfg().baud);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Serial);
    TEST_ASSERT_EQUAL_UINT32(300, m.serialCfg().baud);
    render(m);
    TEST_ASSERT_EQUAL_STRING("300", valueAt(m.rowY(int(SerialRow::Baud)), "Baud").c_str());
    const SerialCfg c = m.serialCfg();
    TEST_ASSERT_TRUE(c.on && c.terminal && c.dest == SerialDest::File);
    // Esc: back to Setup, on the Serial port row, which shows the summary.
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Setup);
    TEST_ASSERT_EQUAL_INT(int(SetupRow::Serial), m.row());
    TEST_ASSERT_EQUAL_STRING("File 300 Term", rowValue(m, int(SetupRow::Serial), "Serial port").c_str());
}

// The settings from outside (serial.cfg at the menu's open, or what core 1 took): Setup's row
// and the Serial screen show them; only the Serial row repaints on Setup.
void test_serial_settings_seeded_from_outside()
{
    MenuModel m;
    openTile(m, MenuTile::Setup);
    TEST_ASSERT_EQUAL_STRING("Off", rowValue(m, int(SetupRow::Serial), "Serial port").c_str());
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setSerial(true, false, 600);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(SetupRow::Serial))))}, "serial summary");
    TEST_ASSERT_TRUE(onRow("Console 600 Prn", m.rowY(int(SetupRow::Serial))));
    m.setSerial(true, true, 9600);
    TEST_ASSERT_EQUAL_STRING("Console 9600 Term", rowValue(m, int(SetupRow::Serial), "Serial port").c_str());
    m.setSerial(true, false, 600, SerialDest::Both);
    TEST_ASSERT_EQUAL_STRING("Both 600 Prn", rowValue(m, int(SetupRow::Serial), "Serial port").c_str());
    // The print folder full: only the Serial row repaints, and says so.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setSerialFileFull(true);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(SetupRow::Serial))))}, "serial full");
    TEST_ASSERT_TRUE(onRow("Both full 600 Prn", m.rowY(int(SetupRow::Serial))));
    m.setSerialFileFull(false);
    TEST_ASSERT_EQUAL_STRING("Both 600 Prn", rowValue(m, int(SetupRow::Serial), "Serial port").c_str());
    // Off shows Off whatever the mode, the output and the baud.
    m.setSerial(false, true, 2400, SerialDest::File);
    TEST_ASSERT_EQUAL_STRING("Off", rowValue(m, int(SetupRow::Serial), "Serial port").c_str());
    // A baud the menu has no step for shows as the default.
    m.setSerial(true, false, 1234, SerialDest::File);
    TEST_ASSERT_EQUAL_UINT32(600, m.serialCfg().baud);
    TEST_ASSERT_TRUE(m.serialCfg().dest == SerialDest::File);
    toRow(m, int(SetupRow::Serial));
    m.key(MenuKey::Enter, true);
    render(m);
    TEST_ASSERT_EQUAL_STRING("On", segmentAt(m.rowY(int(SerialRow::Port))).c_str());
    TEST_ASSERT_EQUAL_STRING("File", segmentAt(m.rowY(int(SerialRow::Output))).c_str());
    TEST_ASSERT_EQUAL_STRING("600", valueAt(m.rowY(int(SerialRow::Baud)), "Baud").c_str());
}

// The widest summaries, "Console 9600 Term" and "Both full 9600 Term", fit right of the label.
void test_setup_serial_summary_widest_fits_the_row()
{
    for (int k = 0; k < 2; k++) {
        MenuModel m;
        m.setSerial(true, true, 9600, k ? SerialDest::Both : SerialDest::Console);
        m.setSerialFileFull(k);
        openTile(m, MenuTile::Setup);
        const std::string v = rowValue(m, int(SetupRow::Serial), "Serial port");
        TEST_ASSERT_EQUAL_STRING(k ? "Both full 9600 Term" : "Console 9600 Term", v.c_str());
        const int y = m.rowY(int(SetupRow::Serial));
        const Text* label = nullptr;
        const Text* value = nullptr;
        for (const Text& t : g_canvas.texts)
            if (onRowBand(t, y) && (t.s == "Serial port" || t.s == v)) (t.s == "Serial port" ? label : value) = &t;
        TEST_ASSERT_NOT_NULL(label);
        TEST_ASSERT_NOT_NULL(value);
        TEST_ASSERT_EQUAL_INT(8 * int(v.size()), g_canvas.textWidth(value->s.c_str()));
        TEST_ASSERT_TRUE(label->x + g_canvas.textWidth(label->s.c_str()) + 16 <= value->x - 5);
    }
}

void test_setup_machine_summary_widest_fits_the_row()
{
    for (int k = 0; k < 8; k++) {
        MenuModel m;
        m.setRam2M(k & 1);
        m.setCpu6309(k & 2);
        openTile(m, MenuTile::Setup);
        if (k & 4) {
            toRow(m, int(SetupRow::Machine));
            m.key(MenuKey::Enter, true);
            toRow(m, int(MachineRow::Monitor));
            TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Monitor);
            m.key(MenuKey::Esc, true);
        }
        const std::string v = rowValue(m, int(SetupRow::Machine), "Machine");
        const std::string want = std::string(k & 1 ? "2048K" : "512K") + (k & 2 ? " 6309" : " 6809") + (k & 4 ? " Composite" : " RGB");
        TEST_ASSERT_EQUAL_STRING(want.c_str(), v.c_str());
        const int y = m.rowY(int(SetupRow::Machine));
        const Text* label = nullptr;
        const Text* value = nullptr;
        for (const Text& t : g_canvas.texts)
            if (onRowBand(t, y) && (t.s == "Machine" || t.s == v)) (t.s == "Machine" ? label : value) = &t;
        TEST_ASSERT_NOT_NULL(label);
        TEST_ASSERT_NOT_NULL(value);
        TEST_ASSERT_EQUAL_INT(8 * int(v.size()), g_canvas.textWidth(value->s.c_str()));
        TEST_ASSERT_TRUE(label->x + g_canvas.textWidth(label->s.c_str()) + 16 <= value->x - 5);
        TEST_ASSERT_TRUE(value->x + g_canvas.textWidth(value->s.c_str()) + 8 <= UI_ROW_RX);
    }
}

void test_network_cfg_wifi_keys()
{
    NetWifi w;
    TEST_ASSERT_TRUE(netCfgWifi(nullptr, &w) == WifiCfg::None);
    TEST_ASSERT_TRUE(netCfgWifi("", &w) == WifiCfg::None);
    TEST_ASSERT_TRUE(netCfgWifi("network=on\n", &w) == WifiCfg::None);    // missing
    TEST_ASSERT_TRUE(netCfgWifi("network=on\nssid=\npassword=12345678\n", &w) == WifiCfg::None);  // empty
    // Spaces inside kept, blanks around trimmed, CRLF, keys in any case.
    TEST_ASSERT_TRUE(netCfgWifi("network=on\r\n SSID = My Home Net \r\nPassword=\tpass word 1\t\r\n", &w) == WifiCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("My Home Net", w.ssid);
    TEST_ASSERT_EQUAL_STRING("pass word 1", w.password);
    // An = in the value: all after the first one.
    TEST_ASSERT_TRUE(netCfgWifi("ssid=a=b\npassword==x=y=z==\n", &w) == WifiCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("a=b", w.ssid);
    TEST_ASSERT_EQUAL_STRING("=x=y=z==", w.password);
    // No password line, or an empty one: an open network.
    TEST_ASSERT_TRUE(netCfgWifi("ssid=cafe", &w) == WifiCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("cafe", w.ssid);
    TEST_ASSERT_EQUAL_STRING("", w.password);
    TEST_ASSERT_TRUE(netCfgWifi("ssid=cafe\npassword=\n", &w) == WifiCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("", w.password);
    // The last line of a key counts; other keys that start the same don't.
    TEST_ASSERT_TRUE(netCfgWifi("ssid=one\nssid=two\nssids=three\npasswords=x\n", &w) == WifiCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("two", w.ssid);
    TEST_ASSERT_EQUAL_STRING("", w.password);
    // The limits: SSID 32, password 8..63.
    const std::string s32(32, 's'), p8(8, 'p'), p63(63, 'p');
    TEST_ASSERT_TRUE(netCfgWifi(("ssid=" + s32 + "\npassword=" + p63).c_str(), &w) == WifiCfg::Ok);
    TEST_ASSERT_EQUAL_STRING(s32.c_str(), w.ssid);
    TEST_ASSERT_EQUAL_STRING(p63.c_str(), w.password);
    TEST_ASSERT_TRUE(netCfgWifi(("ssid=x\npassword=" + p8).c_str(), &w) == WifiCfg::Ok);
    TEST_ASSERT_TRUE(netCfgWifi(("ssid=" + s32 + "s\npassword=" + p8).c_str(), &w) == WifiCfg::SsidTooLong);
    TEST_ASSERT_EQUAL_STRING("", w.ssid);
    TEST_ASSERT_TRUE(netCfgWifi(("ssid=x\npassword=" + p63 + "p").c_str(), &w) == WifiCfg::BadPassword);
    TEST_ASSERT_EQUAL_STRING("", w.ssid);
    TEST_ASSERT_EQUAL_STRING("", w.password);
    TEST_ASSERT_TRUE(netCfgWifi("ssid=x\npassword=1234567\n", &w) == WifiCfg::BadPassword);
    // The network= line is still read as before.
    TEST_ASSERT_TRUE(netCfgParse("ssid=x\nnetwork=on\npassword=network=off\n"));
}

void test_network_cfg_save_keeps_the_wifi_keys()
{
    const char* old = "ssid=My Home Net\r\npassword=a=b c d e\r\nnetwork=off\r\n";
    char out[kNetCfgMax + kNetCfgSlack];
    TEST_ASSERT_TRUE(netCfgSerialize(true, old, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("network=on\nssid=My Home Net\npassword=a=b c d e\n", out);
    TEST_ASSERT_TRUE(netCfgParse(out));
    NetWifi w;
    TEST_ASSERT_TRUE(netCfgWifi(out, &w) == WifiCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("My Home Net", w.ssid);
    TEST_ASSERT_EQUAL_STRING("a=b c d e", w.password);
    // A file with the longest values has room to spare under kNetCfgMax.
    const std::string big = "network=on\nssid=" + std::string(kWifiSsidMax, 's') + "\npassword=" +
                            std::string(kWifiPassMax, 'p') + "\n";
    TEST_ASSERT_TRUE(big.size() < kNetCfgMax / 4);
}

// --- DriveWire (Task 44) ----------------------------------------------------------------

void test_network_cfg_drivewire_keys()
{
    NetDw d;
    TEST_ASSERT_TRUE(netCfgDw(nullptr, &d) == DwCfg::Off);
    TEST_ASSERT_EQUAL_UINT(65504, d.port);
    TEST_ASSERT_FALSE(d.romTimeout);
    TEST_ASSERT_TRUE(netCfgDw("network=on\ndw_host=10.0.0.2\n", &d) == DwCfg::Off);    // drivewire= missing
    TEST_ASSERT_EQUAL_STRING("", d.host);
    TEST_ASSERT_TRUE(netCfgDw("drivewire=on\n", &d) == DwCfg::NoHost);
    TEST_ASSERT_TRUE(netCfgDw("drivewire=on\ndw_host=\n", &d) == DwCfg::NoHost);
    // Keys in any case, blanks, CRLF; the defaults.
    TEST_ASSERT_TRUE(netCfgDw("network=on\r\n DriveWire = ON \r\nDW_HOST=\t192.168.1.20 \r\n", &d) == DwCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("192.168.1.20", d.host);
    TEST_ASSERT_EQUAL_UINT(65504, d.port);
    TEST_ASSERT_TRUE(netCfgDw("drivewire=on\ndw_host=pc-1.local\ndw_port=6800\n", &d) == DwCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("pc-1.local", d.host);
    TEST_ASSERT_EQUAL_UINT(6800, d.port);
    TEST_ASSERT_TRUE(netCfgDw("drivewire=on\ndw_host=h\ndw_port=1\n", &d) == DwCfg::Ok);
    TEST_ASSERT_EQUAL_UINT(1, d.port);
    TEST_ASSERT_TRUE(netCfgDw("drivewire=on\ndw_host=h\ndw_port=65535\n", &d) == DwCfg::Ok);
    TEST_ASSERT_EQUAL_UINT(65535, d.port);
    TEST_ASSERT_TRUE(netCfgDw("drivewire=on\ndw_host=h\ndw_port=\n", &d) == DwCfg::Ok);      // empty: default
    TEST_ASSERT_EQUAL_UINT(65504, d.port);
    for (const char* bad : {"0", "65536", "123456", "65a", "-1", "80 80"}) {
        const std::string t = std::string("drivewire=on\ndw_host=h\ndw_port=") + bad + "\n";
        TEST_ASSERT_TRUE_MESSAGE(netCfgDw(t.c_str(), &d) == DwCfg::BadPort, bad);
        TEST_ASSERT_EQUAL_UINT(65504, d.port);
        TEST_ASSERT_EQUAL_STRING("", d.host);
    }
    // The host: 63 bytes at most, letters, digits, '.' and '-' only.
    const std::string h63(63, 'h');
    TEST_ASSERT_TRUE(netCfgDw(("drivewire=on\ndw_host=" + h63).c_str(), &d) == DwCfg::Ok);
    TEST_ASSERT_EQUAL_STRING(h63.c_str(), d.host);
    TEST_ASSERT_TRUE(netCfgDw(("drivewire=on\ndw_host=" + h63 + "h").c_str(), &d) == DwCfg::BadHost);
    for (const char* bad : {"my pc", "a/b", "h:65504", "x_y", "\xC3\xA9"}) {
        const std::string t = std::string("drivewire=on\ndw_host=") + bad + "\n";
        TEST_ASSERT_TRUE_MESSAGE(netCfgDw(t.c_str(), &d) == DwCfg::BadHost, bad);
    }
    // Last line counts; drivewire= and dw_rom= skip values they don't know.
    TEST_ASSERT_TRUE(netCfgDw("drivewire=on\ndw_host=a\ndw_host=b\ndrivewire=maybe\n", &d) == DwCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("b", d.host);
    TEST_ASSERT_TRUE(netCfgDw("drivewire=on\ndw_host=a\ndrivewire=off\n", &d) == DwCfg::Off);
    TEST_ASSERT_TRUE(netCfgDw("dw_hosts=a\ndrivewire=on\n", &d) == DwCfg::NoHost);
}

void test_network_cfg_dw_rom_variant()
{
    NetDw d;
    netCfgDw("drivewire=on\ndw_host=h\n", &d);
    TEST_ASSERT_FALSE(d.romTimeout);
    netCfgDw("dw_rom=timeout\n", &d);
    TEST_ASSERT_TRUE(d.romTimeout);
    netCfgDw("dw_rom = TimeOut \r\n", &d);
    TEST_ASSERT_TRUE(d.romTimeout);
    netCfgDw("dw_rom=timeout\ndw_rom=standard\n", &d);
    TEST_ASSERT_FALSE(d.romTimeout);
    // No file names, paths or anything else: skipped, so the last known value counts.
    for (const char* bad : {"hdbdw3bc3t.rom", "../timeout", "/coco/roms/x.rom", "timeouts", "", "t"}) {
        const std::string t = std::string("dw_rom=timeout\ndw_rom=") + bad + "\n";
        netCfgDw(t.c_str(), &d);
        TEST_ASSERT_TRUE_MESSAGE(d.romTimeout, bad);
    }
    TEST_ASSERT_EQUAL_STRING("hdbdw3bc3.rom", dwRomFile(false));
    TEST_ASSERT_EQUAL_STRING("hdbdw3bc3t.rom", dwRomFile(true));
    // The WiFi and network= readers don't see the DriveWire lines, and the reverse.
    NetWifi w;
    TEST_ASSERT_TRUE(netCfgWifi("drivewire=on\ndw_host=ssid\n", &w) == WifiCfg::None);
    TEST_ASSERT_FALSE(netCfgParse("drivewire=on\n"));
    TEST_ASSERT_TRUE(netCfgDw("network=on\nssid=x\n", &d) == DwCfg::Off);
}

void test_network_cfg_saves_keep_the_drivewire_keys()
{
    const char* old = "network=off\r\ndrivewire=on\r\ndw_host=10.0.0.9\r\ndw_port=65500\r\ndw_rom=timeout\r\nssid=Home\r\n";
    char out[kNetCfgMax + kNetCfgWifiSlack];
    NetDw d;
    TEST_ASSERT_TRUE(netCfgSerialize(true, old, out, sizeof out));
    TEST_ASSERT_TRUE(netCfgParse(out));
    TEST_ASSERT_TRUE(netCfgDw(out, &d) == DwCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("10.0.0.9", d.host);
    TEST_ASSERT_EQUAL_UINT(65500, d.port);
    TEST_ASSERT_TRUE(d.romTimeout);
    TEST_ASSERT_TRUE(netCfgSerializeWifi("Other", "password1", old, out, sizeof out));
    TEST_ASSERT_TRUE(netCfgDw(out, &d) == DwCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("10.0.0.9", d.host);
    TEST_ASSERT_TRUE(d.romTimeout);
    // The longest file still has room under kNetCfgMax.
    const std::string big = "network=on\nssid=" + std::string(kWifiSsidMax, 's') + "\npassword=" +
                            std::string(kWifiPassMax, 'p') + "\ndrivewire=off\ndw_host=" + std::string(kDwHostMax, 'h') +
                            "\ndw_port=65504\ndw_rom=standard\n";
    TEST_ASSERT_TRUE(big.size() < kNetCfgMax / 2);
}

static std::string dwText(const DwLink& l)
{
    char t[80];
    l.text(t, sizeof t);
    return t;
}

void test_dw_link_states_and_texts()
{
    DwLink l;
    TEST_ASSERT_EQUAL_STRING("Off", dwText(l).c_str());
    l.configure(false, DwCfg::Ok, "10.0.0.2", 65504);
    TEST_ASSERT_TRUE(l.state() == DwState::Off);
    TEST_ASSERT_FALSE(l.enabled());
    l.configure(true, DwCfg::Off, "", 65504);
    TEST_ASSERT_EQUAL_STRING("Off", dwText(l).c_str());
    l.configure(true, DwCfg::NoHost, "", 65504);
    TEST_ASSERT_EQUAL_STRING("No host", dwText(l).c_str());
    TEST_ASSERT_FALSE(l.enabled());
    l.configure(true, DwCfg::BadPort, "", 65504);
    TEST_ASSERT_EQUAL_STRING("Bad network.cfg", dwText(l).c_str());
    l.configure(true, DwCfg::BadHost, "", 65504);
    TEST_ASSERT_EQUAL_STRING("Bad network.cfg", dwText(l).c_str());
    l.configure(true, DwCfg::Ok, "10.0.0.2", 65504);
    TEST_ASSERT_TRUE(l.enabled());
    TEST_ASSERT_EQUAL_STRING("Waiting for WiFi", dwText(l).c_str());
    l.connecting();
    TEST_ASSERT_EQUAL_STRING("Connecting 10.0.0.2:65504", dwText(l).c_str());
    l.connected();
    TEST_ASSERT_EQUAL_STRING("Connected 10.0.0.2:65504", dwText(l).c_str());
    TEST_ASSERT_EQUAL_UINT(1, l.connects());
    l.failed(ECONNRESET, 0);
    char want[24];
    snprintf(want, sizeof want, "Failed (%d)", ECONNRESET);
    TEST_ASSERT_EQUAL_STRING(want, dwText(l).c_str());
    l.failed(0, 0);
    TEST_ASSERT_EQUAL_STRING("Failed (DNS)", dwText(l).c_str());
    l.shutDown();
    TEST_ASSERT_EQUAL_STRING("Off", dwText(l).c_str());
    l.configure(true, DwCfg::Ok, "10.0.0.2", 65504);
    l.connected();
    l.waitWifi();
    TEST_ASSERT_TRUE(l.state() == DwState::WaitWifi);
    const uint32_t c = l.changes();
    l.waitWifi();                           // no change, nothing to log
    TEST_ASSERT_EQUAL_UINT(c, l.changes());
    // A long host is cut to the panel's 63 characters, never past the buffer.
    l.configure(true, DwCfg::Ok, std::string(63, 'h').c_str(), 65504);
    l.connected();
    WifiPanel p{};
    l.text(p.dw, sizeof p.dw);
    TEST_ASSERT_EQUAL_UINT(63, strlen(p.dw));
}

// Task 49: lwIP's keepalive (or retransmission) abort gives ECONNABORTED: "Server lost", and
// it counts in lost() only when it ends a connection, not when a connect fails with it.
void test_dw_link_server_lost()
{
    DwLink l;
    l.configure(true, DwCfg::Ok, "10.0.0.2", 65504);
    l.connecting();
    l.connected();
    l.failed(ECONNABORTED, 0);
    TEST_ASSERT_EQUAL_STRING("Server lost", dwText(l).c_str());
    TEST_ASSERT_EQUAL_UINT(1, l.lost());
    TEST_ASSERT_EQUAL_UINT(1000, l.lastRetryDelayMs());     // the usual retry
    TEST_ASSERT_TRUE(l.retryDue(1000));
    l.connecting();
    l.failed(ECONNABORTED, 1000);                           // not connected: not a loss
    TEST_ASSERT_EQUAL_UINT(1, l.lost());
    l.connecting();
    l.connected();
    l.failed(ECONNRESET, 5000);                             // the server closed it: not a loss
    TEST_ASSERT_EQUAL_UINT(1, l.lost());
    l.connecting();
    l.connected();
    l.failed(ECONNABORTED, 9000);
    TEST_ASSERT_EQUAL_UINT(2, l.lost());
    TEST_ASSERT_EQUAL_UINT(3, l.connects());
}

// /api/becker's "link": the state's name.
void test_dw_state_names()
{
    TEST_ASSERT_EQUAL_STRING("Off", dwStateName(DwState::Off));
    TEST_ASSERT_EQUAL_STRING("NoHost", dwStateName(DwState::NoHost));
    TEST_ASSERT_EQUAL_STRING("BadConfig", dwStateName(DwState::BadConfig));
    TEST_ASSERT_EQUAL_STRING("WaitWifi", dwStateName(DwState::WaitWifi));
    TEST_ASSERT_EQUAL_STRING("Connecting", dwStateName(DwState::Connecting));
    TEST_ASSERT_EQUAL_STRING("Connected", dwStateName(DwState::Connected));
    TEST_ASSERT_EQUAL_STRING("Failed", dwStateName(DwState::Failed));
    TEST_ASSERT_EQUAL_STRING("?", dwStateName(DwState(99)));
}

void test_dw_link_backoff()
{
    DwLink l;
    l.configure(true, DwCfg::Ok, "h", 1);
    const uint32_t t0 = 0xFFFFF000u;        // wraps on the way
    uint32_t t = t0;
    for (uint32_t want : {1000u, 2000u, 4000u, 8000u, 16000u, 30000u, 30000u}) {
        l.connecting();
        l.failed(104, t);
        TEST_ASSERT_EQUAL_UINT(want, l.lastRetryDelayMs());
        TEST_ASSERT_FALSE(l.retryDue(t + want - 1));
        TEST_ASSERT_TRUE(l.retryDue(t + want));
        t += want;
    }
    l.connecting();
    l.connected();
    l.failed(104, t);
    TEST_ASSERT_EQUAL_UINT(1000, l.lastRetryDelayMs());
    TEST_ASSERT_FALSE(DwLink().retryDue(t));    // not Failed: nothing due
}

static const uint8_t kIp[4] = {192, 168, 1, 50};

static std::string wifiText(const WifiLink& l)
{
    char t[40];
    l.text(t, sizeof t);
    return t;
}

void test_wifi_link_states_and_texts()
{
    WifiLink l;
    TEST_ASSERT_TRUE(l.state() == WifiState::Off);
    TEST_ASSERT_EQUAL_STRING("Off", wifiText(l).c_str());
    l.noConfig(false);
    TEST_ASSERT_EQUAL_STRING("No SSID", wifiText(l).c_str());
    l.noConfig(true);
    TEST_ASSERT_EQUAL_STRING("Bad network.cfg", wifiText(l).c_str());
    // Off and NoConfig ignore the events.
    l.disconnected(201, 0);
    l.gotIp(kIp, 0);
    TEST_ASSERT_TRUE(l.state() == WifiState::NoConfig);
    TEST_ASSERT_FALSE(l.retryDue(100000));

    WifiLink c;
    c.connecting();
    TEST_ASSERT_EQUAL_STRING("Connecting", wifiText(c).c_str());
    char ip[16];
    TEST_ASSERT_FALSE(c.ip(ip, sizeof ip));
    TEST_ASSERT_EQUAL_STRING("", ip);
    const uint32_t n0 = c.changes();
    c.gotIp(kIp, 5000);
    TEST_ASSERT_TRUE(c.changes() != n0);
    TEST_ASSERT_TRUE(c.state() == WifiState::Connected);
    TEST_ASSERT_EQUAL_STRING("192.168.1.50", wifiText(c).c_str());
    TEST_ASSERT_TRUE(c.ip(ip, sizeof ip));
    TEST_ASSERT_EQUAL_STRING("192.168.1.50", ip);
    c.disconnected(201, 6000);
    TEST_ASSERT_TRUE(c.state() == WifiState::Failed);
    TEST_ASSERT_EQUAL_INT(201, c.reason());
    TEST_ASSERT_EQUAL_STRING("Failed (201)", wifiText(c).c_str());
    TEST_ASSERT_FALSE(c.ip(ip, sizeof ip));

    WifiLink f;
    f.startFailed();
    TEST_ASSERT_EQUAL_STRING("Not started", wifiText(f).c_str());
    TEST_ASSERT_FALSE(f.retrying());
    f.disconnected(2, 0);                       // no retry for a driver that never started
    TEST_ASSERT_FALSE(f.retryDue(100000));
    TEST_ASSERT_EQUAL_STRING("Not started", wifiText(f).c_str());

    // esp_wifi_connect itself failing (reason 0) is retried, and says so.
    WifiLink r;
    r.connecting();
    r.disconnected(0, 0);
    TEST_ASSERT_TRUE(r.retrying());
    TEST_ASSERT_EQUAL_STRING("Failed (retry)", wifiText(r).c_str());
    // Every text fits the row's value (kMenuNameCols), the longest IP included.
    const uint8_t wide[4] = {255, 255, 255, 255};
    r.gotIp(wide, 1);
    TEST_ASSERT_TRUE(wifiText(r).size() <= size_t(kMenuNameCols));
    TEST_ASSERT_TRUE(strlen("Bad network.cfg") <= size_t(kMenuNameCols));
}

// Every failure waits twice as long as the one before, up to 30 s; an IP starts over at 1 s.
void test_wifi_link_backoff()
{
    WifiLink l;
    l.connecting();
    uint32_t now = 0xFFFFF000u;                 // the millisecond count wraps on the way
    const uint32_t expect[] = {1000, 2000, 4000, 8000, 16000, 30000, 30000};
    for (uint32_t d : expect) {
        l.disconnected(15, now);
        TEST_ASSERT_TRUE(l.retrying());
        TEST_ASSERT_EQUAL_UINT32(d, l.lastRetryDelayMs());
        TEST_ASSERT_FALSE(l.retryDue(now));
        TEST_ASSERT_FALSE(l.retryDue(now + d - 1));
        // A second event while it waits changes the reason, not the time.
        l.disconnected(205, now + 1);
        TEST_ASSERT_EQUAL_INT(205, l.reason());
        TEST_ASSERT_EQUAL_UINT32(d, l.lastRetryDelayMs());
        TEST_ASSERT_TRUE(l.retryDue(now + d));
        TEST_ASSERT_FALSE(l.retryDue(now + d));     // once
        l.connecting();
        now += d;
    }
    l.gotIp(kIp, now);
    l.disconnected(8, now);
    TEST_ASSERT_EQUAL_UINT32(1000, l.lastRetryDelayMs());
}

void test_wifi_link_heap_report_once_10_s_after_the_first_ip()
{
    WifiLink l;
    l.connecting();
    TEST_ASSERT_FALSE(l.heapReportDue(50000));      // never connected
    l.gotIp(kIp, 1000);
    TEST_ASSERT_FALSE(l.heapReportDue(10999));
    TEST_ASSERT_TRUE(l.heapReportDue(11000));
    TEST_ASSERT_FALSE(l.heapReportDue(20000));
    // A reconnect later doesn't bring it back.
    l.disconnected(1, 30000);
    l.retryDue(31000);
    l.connecting();
    l.gotIp(kIp, 32000);
    TEST_ASSERT_FALSE(l.heapReportDue(50000));
}

// --- the WiFi screen (Task 43b) ---------------------------------------------------------

static WifiNet g_nets[kWifiNetsMax];

static void openWifiScreen(MenuModel& m, bool running = true)
{
    m.setNetwork(running, running);
    openNetworkRow(m, NetworkRow::Wifi);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Wifi);
}
static void addNet(int& n, const char* ssid, int rssi, bool secure)
{
    wifiNetAdd(g_nets, n, kWifiNetsMax, reinterpret_cast<const uint8_t*>(ssid), strlen(ssid), rssi, secure);
}
// Config WiFi, and a scan that found these: "Home" (secured), "Cafe" (open), "Lab" (secured).
static void scanTo(MenuModel& m, int count = 3)
{
    for (int i = 0; i < 4; i++) m.key(MenuKey::Up, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::WifiScan);
    TEST_ASSERT_TRUE(m.wifiScanning());
    int n = 0;
    if (count >= 1) addNet(n, "Home", -50, true);
    if (count >= 2) addNet(n, "Cafe", -60, false);
    if (count >= 3) addNet(n, "Lab", -80, true);
    for (int i = 3; i < count; i++) addNet(n, ("Net" + std::to_string(i)).c_str(), -81 - i, true);
    TEST_ASSERT_TRUE(m.wifiScanResult(g_nets, n));
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Nets);
}
static void type(MenuModel& m, const char* text)
{
    for (const char* p = text; *p; p++) m.textKey(TextKey::Char, uint8_t(*p), true);
}

void test_wifi_screen_with_network_off_has_one_line()
{
    MenuModel m;
    openWifiScreen(m, false);
    render(m);
    TEST_ASSERT_TRUE(shown("Set Network On and restart"));
    TEST_ASSERT_FALSE(shown("Config WiFi"));
    TEST_ASSERT_FALSE(shown("State"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.key(MenuKey::Down, true) == MenuAct::None);
    TEST_ASSERT_FALSE(m.wantsText());
    renderChanges(m);
    TEST_ASSERT_TRUE(g_canvas.texts.empty());
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Network);
    TEST_ASSERT_EQUAL_INT(int(NetworkRow::Wifi), m.row());
}

void test_wifi_screen_actions_in_ttgo_order()
{
    MenuModel m;
    openWifiScreen(m);
    WifiPanel p = {"Connected", "Home", "192.168.1.50"};
    m.setWifiPanel(p);
    render(m);
    for (const char* t : {"State", "SSID", "IP", "Connected", "Home", "192.168.1.50", "Config WiFi", "Connect (saved)",
                          "Stop / Disconnect", "Forget Credentials", "none"})
        TEST_ASSERT_TRUE_MESSAGE(shown(t), t);
    TEST_ASSERT_TRUE(highlighted("Config WiFi"));
    TEST_ASSERT_EQUAL_INT(WIFI_LIST_Y + 1, find("Config WiFi")->y);
    m.setWifiSaved("MyNet");
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("MyNet"));
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::WifiConnectSaved);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::WifiDisconnect);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Down, true);     // the last row stays
    TEST_ASSERT_EQUAL_INT(int(WifiRow::Forget), m.wifiRow());
    renderChanges(m);
    TEST_ASSERT_TRUE(highlighted("Forget Credentials"));
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Network);
    TEST_ASSERT_EQUAL_INT(int(NetworkRow::Wifi), m.row());
}

void test_wifi_forget_asks_with_no_first()
{
    MenuModel m;
    openWifiScreen(m);
    for (int i = 0; i < 3; i++) m.key(MenuKey::Down, true);
    render(m);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.wifiForgetAsked());
    TEST_ASSERT_EQUAL_INT(0, m.wifiPopupCursor());
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("Forget credentials?"));
    TEST_ASSERT_TRUE(highlighted("No"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);     // No
    TEST_ASSERT_FALSE(m.wifiForgetAsked());
    m.key(MenuKey::Enter, true);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);       // Esc: nothing
    TEST_ASSERT_FALSE(m.wifiForgetAsked());
    m.key(MenuKey::Enter, true);
    m.key(MenuKey::Down, true);
    renderChanges(m);
    TEST_ASSERT_TRUE(highlighted("Yes"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::WifiForget);
    TEST_ASSERT_FALSE(m.wifiForgetAsked());
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("Forget Credentials"));                      // the screen again
}

void test_wifi_config_scans_and_lists_the_networks()
{
    MenuModel m;
    openWifiScreen(m);
    TEST_ASSERT_FALSE(m.wifiScanResult(g_nets, 0));                     // not waiting for one
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::WifiScan);
    render(m);
    TEST_ASSERT_TRUE(shown("Scanning for WiFi networks..."));
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::WifiScanCancel);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Main);
    scanTo(m);
    render(m);
    for (const char* t : {"Home", "Cafe", "Lab", "Other network...", "open"}) TEST_ASSERT_TRUE_MESSAGE(shown(t), t);
    TEST_ASSERT_TRUE(highlighted("Home"));
    TEST_ASSERT_EQUAL_INT(ui_row_y(0) + 1, find("Home")->y);
    TEST_ASSERT_EQUAL_INT(ui_row_y(3) + 1, find("Other network...")->y);
    // The lock (dim) on the secured rows only, at the value's place: its shackle's corner.
    const int lx = UI_ROW_RX - 12 + 3;
    TEST_ASSERT_EQUAL_HEX8(raw(theme().dim), px(lx, ui_row_y(0) + 2));     // Home, selected
    TEST_ASSERT_EQUAL_HEX8(raw(theme().win), px(lx, ui_row_y(1) + 2));     // Cafe, open
    TEST_ASSERT_TRUE(onRow("open", ui_row_y(1)));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().dim), px(lx, ui_row_y(2) + 2));     // Lab
    // The signal bars in the icon slot, in accent.
    TEST_ASSERT_EQUAL_HEX8(raw(theme().accent), px(UI_ROW_X + 6 + 4 + 18, ui_row_y(2) + 2 + 11));
    for (int i = 0; i < 6; i++) m.key(MenuKey::Down, false);           // held: stops on the last
    TEST_ASSERT_EQUAL_INT(3, m.netCursor());
    renderChanges(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::Up, true);
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(ui_row_y(2))), r4(ui_row_rect(ui_row_y(3)))}, "net move");
    TEST_ASSERT_TRUE(m.key(MenuKey::KeyR, true) == MenuAct::WifiScan);  // rescan
    TEST_ASSERT_TRUE(m.wifiScanning());
    TEST_ASSERT_TRUE(m.wifiScanResult(g_nets, 0));
    render(m);
    TEST_ASSERT_TRUE(shown("no networks found"));
    TEST_ASSERT_TRUE(highlighted("Other network..."));
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::WifiCloseNets);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Main);
    TEST_ASSERT_TRUE(m.takeNets() == g_nets);
    TEST_ASSERT_NULL(m.takeNets());
    TEST_ASSERT_EQUAL_INT(0, m.netCount());
    // A scan that fails: back on the actions, and why.
    m.key(MenuKey::Enter, true);
    m.wifiScanFailed("Scan failed");
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Main);
    render(m);
    TEST_ASSERT_TRUE(shown("Scan failed"));
}

void test_wifi_long_list_scrolls()
{
    MenuModel m;
    openWifiScreen(m);
    scanTo(m, kWifiNetsMax);
    TEST_ASSERT_EQUAL_INT(kWifiNetsMax, m.netCount());
    render(m);
    for (int i = 0; i < 40; i++) m.key(MenuKey::Down, false);
    TEST_ASSERT_EQUAL_INT(kWifiNetsMax, m.netCursor());               // Other network..., last
    TEST_ASSERT_EQUAL_INT(kWifiNetsMax + 1 - UI_NET_ROWS, m.netTop());
    renderChanges(m);
    TEST_ASSERT_TRUE(drawnAt("Other network...", ui_row_y(UI_NET_ROWS - 1) + 1));
    // The scrollbar's thumb at the bottom.
    // The scrollbar right of the rows: its thumb (accent) at the bottom of the card track.
    TEST_ASSERT_EQUAL_HEX8(raw(theme().accent), px(UI_ROW_X + UI_ROW_W + 2, UI_ROW_Y0 - 1 + UI_NET_ROWS * UI_ROW_PITCH - 1));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().card), px(UI_ROW_X + UI_ROW_W + 2, UI_ROW_Y0 - 1));
}

void test_wifi_secured_network_asks_for_the_password()
{
    MenuModel m;
    openWifiScreen(m);
    scanTo(m);
    TEST_ASSERT_FALSE(m.wantsText());
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Password);
    TEST_ASSERT_TRUE(m.wantsText());
    TEST_ASSERT_FALSE(m.wantsRawKey());
    render(m);
    TEST_ASSERT_TRUE(shown("WiFi password"));
    TEST_ASSERT_TRUE(shown("Network: Home"));
    TEST_ASSERT_TRUE(shown("Other network..."));        // the list underneath
    type(m, "secrex");
    m.textKey(TextKey::Backspace, 0, true);
    TEST_ASSERT_EQUAL_STRING("secre", m.wifiText());
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::None);    // 5: too short
    render(m);
    TEST_ASSERT_TRUE(said("A password needs at least 8 characters."));
    type(m, "t pw");
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::WifiConnectNew);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Main);
    NetWifi w;
    m.takePick(&w);
    TEST_ASSERT_EQUAL_STRING("Home", w.ssid);
    TEST_ASSERT_EQUAL_STRING("secret pw", w.password);
    TEST_ASSERT_EQUAL_STRING("", m.wifiText());         // wiped
    // An empty password is too short for a secured network; Esc goes back to the list.
    scanTo(m);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::None);
    type(m, "abc");
    TEST_ASSERT_TRUE(m.textKey(TextKey::Esc, 27, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Nets);
    TEST_ASSERT_EQUAL_STRING("", m.wifiText());
}

void test_wifi_open_network_connects_at_once()
{
    MenuModel m;
    openWifiScreen(m);
    scanTo(m);
    m.key(MenuKey::Down, true);                         // Cafe
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::WifiConnectNew);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Main);
    NetWifi w;
    m.takePick(&w);
    TEST_ASSERT_EQUAL_STRING("Cafe", w.ssid);
    TEST_ASSERT_EQUAL_STRING("", w.password);
}

void test_wifi_other_network_asks_the_name_first()
{
    MenuModel m;
    openWifiScreen(m);
    scanTo(m);
    for (int i = 0; i < 3; i++) m.key(MenuKey::Down, true);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Ssid);
    render(m);
    TEST_ASSERT_TRUE(shown("Network name"));
    TEST_ASSERT_TRUE(shown("Type the network name (SSID)."));
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::None);    // empty: stays
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Ssid);
    type(m, "My Net");
    m.textKey(TextKey::Enter, 13, true);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Password);
    TEST_ASSERT_EQUAL_STRING("My Net", m.wifiPickSsid());
    TEST_ASSERT_EQUAL_STRING("", m.wifiText());
    render(m);
    TEST_ASSERT_TRUE(said("ENTER connects (empty = open network)."));
    // Esc: back to the name, as typed; again: the list.
    type(m, "pw");
    m.textKey(TextKey::Esc, 27, true);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Ssid);
    TEST_ASSERT_EQUAL_STRING("My Net", m.wifiText());
    m.textKey(TextKey::Enter, 13, true);
    type(m, "1234567");                                  // 7: too short
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::None);
    for (int i = 0; i < 7; i++) m.textKey(TextKey::Backspace, 8, i == 0);   // held: repeats
    TEST_ASSERT_EQUAL_STRING("", m.wifiText());
    m.textKey(TextKey::Backspace, 8, false);            // nothing left: fine
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::WifiConnectNew);   // open
    NetWifi w;
    m.takePick(&w);
    TEST_ASSERT_EQUAL_STRING("My Net", w.ssid);
    TEST_ASSERT_EQUAL_STRING("", w.password);
    // Esc from the name goes to the list.
    scanTo(m);
    for (int i = 0; i < 3; i++) m.key(MenuKey::Down, true);
    m.key(MenuKey::Enter, true);
    m.textKey(TextKey::Esc, 27, true);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Nets);
}

void test_wifi_text_entry_limits_repeats_and_blanks()
{
    MenuModel m;
    openWifiScreen(m);
    scanTo(m);
    for (int i = 0; i < 3; i++) m.key(MenuKey::Down, true);
    m.key(MenuKey::Enter, true);
    type(m, std::string(40, 'n').c_str());
    TEST_ASSERT_EQUAL_size_t(kWifiSsidMax, strlen(m.wifiText()));
    // Only printable ASCII; a control code or 127 or a key with none (0) types nothing.
    for (uint8_t a : {uint8_t(0), uint8_t(9), uint8_t(31), uint8_t(127), uint8_t(200)}) m.textKey(TextKey::Char, a, true);
    TEST_ASSERT_EQUAL_size_t(kWifiSsidMax, strlen(m.wifiText()));
    for (int i = 0; i < 40; i++) m.textKey(TextKey::Backspace, 8, false);
    // Repeats of a character type it again; of Enter and Esc do nothing.
    for (int i = 0; i < 3; i++) m.textKey(TextKey::Char, 'x', i == 0);
    TEST_ASSERT_EQUAL_STRING("xxx", m.wifiText());
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, false) == MenuAct::None);
    TEST_ASSERT_TRUE(m.textKey(TextKey::Esc, 27, false) == MenuAct::None);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Ssid);
    // A blank at either end could not be kept in network.cfg.
    m.textKey(TextKey::Char, ' ', true);
    m.textKey(TextKey::Enter, 13, true);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Ssid);
    render(m);
    TEST_ASSERT_TRUE(said("No spaces at the start or the end."));
    m.textKey(TextKey::Backspace, 8, true);
    m.textKey(TextKey::Enter, 13, true);
    TEST_ASSERT_TRUE(m.wifiView() == WifiView::Password);
    type(m, std::string(70, 'p').c_str());
    TEST_ASSERT_EQUAL_size_t(kWifiPassMax, strlen(m.wifiText()));
    m.textKey(TextKey::Backspace, 8, true);
    m.textKey(TextKey::Char, ' ', true);
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(said("No spaces at the start or the end."));
    // F3 closes from the entry, and the half-typed password goes with it.
    TEST_ASSERT_TRUE(m.key(MenuKey::F3, true) == MenuAct::Close);
    TEST_ASSERT_EQUAL_STRING("", m.wifiText());
    m.reopen();
    TEST_ASSERT_FALSE(m.wantsText());
    // Text keys elsewhere do nothing.
    TEST_ASSERT_TRUE(m.textKey(TextKey::Char, 'a', true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::None);
}

void test_wifi_entry_shows_the_last_39_characters_and_a_cursor()
{
    MenuModel m;
    openWifiScreen(m);
    scanTo(m);
    m.key(MenuKey::Enter, true);
    render(m);
    TEST_ASSERT_TRUE(shown("_"));
    std::string pw;
    for (int i = 0; i < 50; i++) pw += char('A' + i % 26);
    type(m, pw.c_str());
    // A key repaints the field only.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.textKey(TextKey::Char, 'z', true);
    renderChanges(m);
    pw += 'z';
    const std::string field = pw.substr(pw.size() - 39) + "_";
    TEST_ASSERT_TRUE(shown(field.c_str()));
    // The field's text and its cursor drawn again in accent, nothing else.
    TEST_ASSERT_EQUAL_size_t(2, g_canvas.texts.size());
    TEST_ASSERT_EQUAL_STRING("_", g_canvas.texts[1].s.c_str());
    TEST_ASSERT_EQUAL_HEX16(theme().accent, g_canvas.texts[1].fg);
    const Text& f = g_canvas.texts[0];
    TEST_ASSERT_EQUAL_INT(f.x + 39 * 8, g_canvas.texts[1].x);
    assertChangesOnlyIn({{f.x - 6, f.y - 1, UI_DLG_W - 8, 16}}, "field");
    // Nothing new: nothing painted.
    renderChanges(m);
    TEST_ASSERT_TRUE(g_canvas.texts.empty());
}

void test_wifi_panel_repaints_alone_and_shows_a_note()
{
    MenuModel m;
    openWifiScreen(m);
    WifiPanel p = {"Connecting", "Home", ""};
    m.setWifiPanel(p);
    render(m);
    TEST_ASSERT_TRUE(shown("Connecting"));
    memcpy(g_before, g_fb, sizeof g_fb);
    WifiPanel q = {"Connected", "Home", "10.0.0.7"};
    TEST_ASSERT_TRUE(m.setWifiPanel(q));
    renderChanges(m);
    assertChangesOnlyIn({{UI_ROW_X, WIFI_PANEL_Y, UI_ROW_W, WIFI_PANEL_H}}, "panel");
    TEST_ASSERT_TRUE(shown("10.0.0.7"));
    TEST_ASSERT_FALSE(m.setWifiPanel(q));
    memcpy(g_before, g_fb, sizeof g_fb);
    renderChanges(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    m.setWifiNote("Not saved: cannot write the card");
    renderChanges(m);
    const Text* t = find("Not saved: cannot write the card");
    TEST_ASSERT_NOT_NULL(t);
    TEST_ASSERT_TRUE(t->y + 8 <= WIFI_PANEL_Y + WIFI_PANEL_H);
    // The status line under the rows.
    m.setStatus("No saved network");
    renderChanges(m);
    TEST_ASSERT_TRUE(drawnAt("No saved network", UI_STATUS_Y));
    TEST_ASSERT_TRUE(ui_row_y(int(WifiRow::Count), WIFI_LIST_Y) <= ui_status_line_rect().y);
}

// Board finding on 0d46156: a select() every ms while idle cost core 0 ~50 points. Idle is
// no lwIP but a liveness recv every 500 ms; active from a send until the reply, then 20 ms.
void test_dw_pacer_idle_and_active()
{
    DwPacer p;
    const uint32_t t0 = 0xFFFFFF00u;        // wraps on the way
    p.start(t0);
    TEST_ASSERT_FALSE(p.active(t0));
    TEST_ASSERT_FALSE(p.awaiting(t0));
    TEST_ASSERT_FALSE(p.livenessDue(t0 + 499));
    TEST_ASSERT_TRUE(p.livenessDue(t0 + 500));
    TEST_ASSERT_FALSE(p.livenessDue(t0 + 501));
    TEST_ASSERT_TRUE(p.livenessDue(t0 + 1000));
    // A request: active and awaiting until the reply's first byte, however slow (to 1 s).
    uint32_t t = t0 + 2000;
    p.sent(t);
    TEST_ASSERT_TRUE(p.awaiting(t + 300));
    TEST_ASSERT_TRUE(p.active(t + DwPacer::kAwaitMaxMs - 1));
    p.received(t + 300);
    TEST_ASSERT_FALSE(p.awaiting(t + 300));
    TEST_ASSERT_TRUE(p.active(t + 300 + DwPacer::kQuietMs - 1));
    // More of the reply keeps it going; quiet for 20 ms ends it.
    p.received(t + 310);
    TEST_ASSERT_TRUE(p.active(t + 329));
    TEST_ASSERT_FALSE(p.active(t + 330));
    // A received byte also restarts the liveness wait.
    TEST_ASSERT_FALSE(p.livenessDue(t + 310 + 499));
    // A request with no reply (OP_RESET, say): active for kAwaitMaxMs, then idle.
    t += 5000;
    p.sent(t);
    TEST_ASSERT_TRUE(p.active(t + DwPacer::kAwaitMaxMs - 1));
    TEST_ASSERT_FALSE(p.active(t + DwPacer::kAwaitMaxMs));
    TEST_ASSERT_FALSE(p.awaiting(t + DwPacer::kAwaitMaxMs));
    // start() is idle again.
    p.sent(t);
    p.start(t + 1);
    TEST_ASSERT_FALSE(p.active(t + 1));
}

// A CoCo reset keeps the connection: the old reply is drained until 50 ms of quiet, 500 ms at most.
void test_dw_resync_quiet_period()
{
    DwResync r;
    const uint32_t t0 = 0xFFFFFFF0u;
    r.start(t0);
    TEST_ASSERT_FALSE(r.done(t0 + 49));
    TEST_ASSERT_TRUE(r.done(t0 + 50));
    r.start(t0);
    for (uint32_t t = t0; t != t0 + 400; t += 10) {
        r.got(100, t);
        TEST_ASSERT_FALSE(r.done(t + 49));
    }
    TEST_ASSERT_EQUAL_UINT(4000, r.discarded());
    TEST_ASSERT_TRUE(r.done(t0 + 390 + 50));
    // A server that never stops: given up at 500 ms.
    r.start(t0);
    for (uint32_t t = t0; t != t0 + 499; t++) {
        r.got(1, t);
        TEST_ASSERT_FALSE(r.done(t));
    }
    r.got(1, t0 + 499);
    TEST_ASSERT_TRUE(r.done(t0 + 500));
}

// Task 52: after a drop, the request the server never answered goes again on the next
// connection. Board (t48): HDB-DOS's boot request went in full into a stale server's
// backlog, the server's restart reset the link, and the CoCo waited forever.
// The fix round: only one whole HDB-DOS disk request goes (OP_READEX/OP_REREADEX, 5 bytes;
// OP_WRITE/OP_REWRITE, 263 bytes: pyDriveWire's dwconstants.py and cmdReadEx/cmdWrite), only
// with the standard ROM, at most kMaxTries times, and never once it is kMaxAgeMs old.
namespace {
const uint8_t kReadEx[5] = {0xD2, 0x00, 0x00, 0x01, 0x42};
void fillWrite(uint8_t* w, uint8_t op)
{
    w[0] = op;
    w[1] = 0;
    w[2] = 0;
    w[3] = 0x01;
    w[4] = 0x42;
    for (int i = 0; i < 256; i++) w[5 + i] = uint8_t(0x41 + i % 26);   // text: ck_hi in opcode range
    w[261] = 0x57;
    w[262] = 0x12;
}
} // namespace

void test_dw_replay_request_lengths()
{
    TEST_ASSERT_EQUAL_UINT(5, DwReplay::requestLen(0xD2));     // OP_READEX
    TEST_ASSERT_EQUAL_UINT(5, DwReplay::requestLen(0xF2));     // OP_REREADEX
    TEST_ASSERT_EQUAL_UINT(263, DwReplay::requestLen(0x57));   // OP_WRITE
    TEST_ASSERT_EQUAL_UINT(263, DwReplay::requestLen(0x77));   // OP_REWRITE
    // Everything else is not replayed: OP_READ (0x52, HDB-DOS uses READEX), OP_INIT and
    // OP_TIME (not HDB-DOS's), NitrOS-9's virtual channels, OP_PRINT, OP_NOP.
    for (uint8_t op : {0x00, 0x23, 0x43, 0x44, 0x46, 0x47, 0x49, 0x50, 0x52, 0x53, 0x54, 0x5A, 0x63, 0x64, 0x72, 0xC3, 0xC4})
        TEST_ASSERT_EQUAL_UINT(0, DwReplay::requestLen(op));
}

void test_dw_replay_after_drop()
{
    uint8_t buf[512];
    DwReplay r;
    r.attach(buf, sizeof buf);
    TEST_ASSERT_EQUAL_UINT(0, r.start(0, true, 0));
    r.sent(kReadEx, 2, 100);        // in pieces, as the socket takes them
    r.sent(kReadEx + 2, 3, 101);
    // The link drops (nothing to call), a new one comes up: those 5 go first.
    TEST_ASSERT_EQUAL_UINT(5, r.start(2000, true, 0));
    TEST_ASSERT_EQUAL_MEMORY(kReadEx, r.data(), 5);
    r.replayed(2000);
    TEST_ASSERT_EQUAL_UINT(1, r.replays());
    // I1: kept after the replay until the reply's first byte. A replay into a stale server's
    // backlog, then that server's restart: the next connection sends it again.
    TEST_ASSERT_EQUAL_UINT(5, r.pending());
    TEST_ASSERT_EQUAL_UINT(5, r.start(9000, true, 0));
    TEST_ASSERT_EQUAL_MEMORY(kReadEx, r.data(), 5);
    r.replayed(9000);
    TEST_ASSERT_EQUAL_UINT(5, r.start(15000, true, 0));
    r.replayed(15000);
    TEST_ASSERT_EQUAL_UINT(3, r.replays());
    // Bounded: after kMaxTries connections it is dropped and counted as skipped.
    TEST_ASSERT_EQUAL_UINT(3, DwReplay::kMaxTries);
    TEST_ASSERT_EQUAL_UINT(0, r.start(20000, true, 0));
    TEST_ASSERT_EQUAL_UINT(0, r.pending());
    TEST_ASSERT_EQUAL_UINT(1, r.skipped());
    TEST_ASSERT_EQUAL_UINT(3, r.replays());
    // A reply ends it, and the next request has its own tries.
    r.received();
    r.sent(kReadEx, 5, 21000);
    TEST_ASSERT_EQUAL_UINT(5, r.start(22000, true, 0));
    r.replayed(22000);
    r.received();                   // answered: nothing more
    TEST_ASSERT_EQUAL_UINT(0, r.start(23000, true, 0));
    TEST_ASSERT_EQUAL_UINT(4, r.replays());
    TEST_ASSERT_EQUAL_UINT(1, r.skipped());
}

void test_dw_replay_whole_writes_and_rereads()
{
    uint8_t buf[512], w[263];
    DwReplay r;
    r.attach(buf, sizeof buf);
    for (uint8_t op : {0x57, 0x77}) {
        fillWrite(w, op);
        r.sent(w, 100, 0);
        r.sent(w + 100, 163, 1);
        TEST_ASSERT_EQUAL_UINT(263, r.start(1000, true, 0));
        TEST_ASSERT_EQUAL_MEMORY(w, r.data(), 263);
        r.replayed(1000);
        r.received();
    }
    const uint8_t reread[5] = {0xF2, 0, 0, 1, 0x42};
    r.sent(reread, 5, 2000);
    TEST_ASSERT_EQUAL_UINT(5, r.start(2500, true, 0));
    r.replayed(2500);
    TEST_ASSERT_EQUAL_UINT(3, r.replays());
}

// I3: a copy that is not one whole request is never sent as a command.
void test_dw_replay_skips_what_is_not_one_whole_request()
{
    uint8_t buf[512], w[263];
    fillWrite(w, 0x57);
    DwReplay r;
    r.attach(buf, sizeof buf);
    // OP_READEX's checksum after the sector came: ck_hi 0x57 would read as OP_WRITE, 0xD2 as
    // OP_READEX.
    for (uint8_t ck : {0x57, 0xD2, 0x23}) {
        const uint8_t sum[2] = {ck, 0x12};
        r.received();
        r.sent(sum, 2, 0);
        TEST_ASSERT_EQUAL_UINT(0, r.start(1000, true, 0));
    }
    TEST_ASSERT_EQUAL_UINT(3, r.skipped());
    // Two requests in one copy.
    r.received();
    r.sent(kReadEx, 5, 0);
    r.sent(kReadEx, 5, 0);
    TEST_ASSERT_EQUAL_UINT(0, r.start(1000, true, 0));
    // A write's tail on its own (it starts with sector data).
    r.received();
    r.sent(w + 100, 163, 0);
    TEST_ASSERT_EQUAL_UINT(0, r.start(1000, true, 0));
    // NitrOS-9's virtual-channel traffic (SERWRITE, SERSETSTAT).
    const uint8_t ser[4] = {0xC3, 0x01, 0x41, 0xC4};
    r.received();
    r.sent(ser, 4, 0);
    TEST_ASSERT_EQUAL_UINT(0, r.start(1000, true, 0));
    TEST_ASSERT_EQUAL_UINT(6, r.skipped());
    TEST_ASSERT_EQUAL_UINT(0, r.replays());
    // A skipped copy is not at a request's start, so nothing more is kept until the server's
    // next byte: the bytes after it would be the rest of an exchange.
    r.sent(kReadEx, 5, 0);
    TEST_ASSERT_EQUAL_UINT(0, r.pending());
    TEST_ASSERT_EQUAL_UINT(0, r.start(1000, true, 0));
    TEST_ASSERT_EQUAL_UINT(6, r.skipped());
    r.received();
    r.sent(kReadEx, 5, 0);
    TEST_ASSERT_EQUAL_UINT(5, r.pending());
}

// A drop part-way through a request: the copy is its start, and the rest is still queued
// (the chunk's unsent rest and the tx ring), so the server gets it whole.
void test_dw_replay_start_of_a_request_whose_rest_is_queued()
{
    uint8_t buf[512], w[263];
    fillWrite(w, 0x57);
    DwReplay r;
    r.attach(buf, sizeof buf);
    r.sent(w, 100, 0);
    TEST_ASSERT_EQUAL_UINT(100, r.start(1000, true, 163));
    r.replayed(1000);
    r.received();
    // Less than the rest queued: not the start of a whole request (an OP_WRITE-looking
    // checksum with a byte behind it, say).
    r.sent(w, 100, 0);
    TEST_ASSERT_EQUAL_UINT(0, r.start(1000, true, 162));
    TEST_ASSERT_EQUAL_UINT(1, r.skipped());
    r.received();
    r.sent(kReadEx, 3, 0);
    TEST_ASSERT_EQUAL_UINT(3, r.start(1000, true, 2));
}

// I2: the timeout HDB-DOS has given up on the request (and retried) by the time the board
// reconnects, so a replay's reply would land unasked.
void test_dw_replay_not_with_the_timeout_rom()
{
    uint8_t buf[512];
    DwReplay r;
    r.attach(buf, sizeof buf);
    r.sent(kReadEx, 5, 0);
    TEST_ASSERT_EQUAL_UINT(0, r.start(1000, false, 0));
    TEST_ASSERT_EQUAL_UINT(0, r.pending());
    TEST_ASSERT_EQUAL_UINT(1, r.skipped());
    TEST_ASSERT_EQUAL_UINT(0, r.replays());
}

// M2: never replayed into a much later session.
void test_dw_replay_too_old_is_dropped()
{
    uint8_t buf[512];
    DwReplay r;
    r.attach(buf, sizeof buf);
    TEST_ASSERT_EQUAL_UINT(120000, DwReplay::kMaxAgeMs);
    r.sent(kReadEx, 5, 0xFFFFF000u);         // the millisecond count wraps fine
    TEST_ASSERT_EQUAL_UINT(5, r.start(0xFFFFF000u + DwReplay::kMaxAgeMs, true, 0));
    r.replayed(0xFFFFF000u + DwReplay::kMaxAgeMs);
    // The age counts from the last time it went out, the replay included.
    const uint32_t t = 0xFFFFF000u + 2 * DwReplay::kMaxAgeMs;
    TEST_ASSERT_EQUAL_UINT(5, r.start(t, true, 0));
    TEST_ASSERT_EQUAL_UINT(0, r.start(t + 1, true, 0));
    TEST_ASSERT_EQUAL_UINT(1, r.skipped());
    TEST_ASSERT_EQUAL_UINT(1, r.replays());
}

// Task 53: the board's fixed local port. Only a busy 4-tuple (the board's own TIME_WAIT or a
// closing connection, EADDRINUSE from lwIP's tcp_connect) or a failed option or bind moves the
// try to an ephemeral port; every other connect error is the try's own (DwLink's backoff).
void test_dw_local_port_fallback()
{
    using S = DwLocalPort::Step;
    // Not in lwIP's ephemeral range (TCP_LOCAL_PORT_RANGE_START 0xC000): no other socket of
    // the board is given it. And not DriveWire's own port.
    TEST_ASSERT_TRUE(DwLocalPort::kPort < 0xC000);
    TEST_ASSERT_TRUE(DwLocalPort::kPort >= 1024);
    TEST_ASSERT_NOT_EQUAL(int(kDwDefaultPort), int(DwLocalPort::kPort));
    TEST_ASSERT_TRUE(DwLocalPort::fallBack(S::Connect, EADDRINUSE));
    TEST_ASSERT_FALSE(DwLocalPort::fallBack(S::Connect, ECONNREFUSED));
    TEST_ASSERT_FALSE(DwLocalPort::fallBack(S::Connect, EHOSTUNREACH));
    TEST_ASSERT_FALSE(DwLocalPort::fallBack(S::Connect, ENOMEM));
    TEST_ASSERT_TRUE(DwLocalPort::fallBack(S::Bind, EADDRINUSE));
    TEST_ASSERT_TRUE(DwLocalPort::fallBack(S::Bind, EINVAL));
    TEST_ASSERT_TRUE(DwLocalPort::fallBack(S::Option, ENOPROTOOPT));
}

// Task 53b (M4): openSocket's order, through DwLocalPort::open with a stand-in for
// startConnect: the fixed port first, an ephemeral port only when the fixed one is busy.
namespace {
struct FakeStart {
    int fixedErr = 0, ephemeralErr = 0;     // 0: that try's connect starts
    int calls = 0;
    bool fixedAt[4] = {};
    int operator()(bool fixed, int* err, bool* busy)
    {
        fixedAt[calls++ & 3] = fixed;
        const int e = fixed ? fixedErr : ephemeralErr;
        *busy = fixed && e && DwLocalPort::fallBack(DwLocalPort::Step::Connect, e);
        if (e) {
            *err = e;
            return -1;
        }
        return fixed ? 7 : 8;
    }
};
} // namespace

void test_dw_local_port_open_order()
{
    {   // The fixed port connects: one try, no fallback.
        FakeStart f;
        DwLocalPort::Try t;
        int err = 0;
        TEST_ASSERT_EQUAL_INT(7, DwLocalPort::open(f, &err, &t));
        TEST_ASSERT_EQUAL_INT(1, f.calls);
        TEST_ASSERT_TRUE(f.fixedAt[0]);
        TEST_ASSERT_TRUE(t.fixed);
        TEST_ASSERT_FALSE(t.fellBack);
    }
    {   // The fixed 4-tuple busy (the board's TIME_WAIT): the same try from an ephemeral port.
        FakeStart f;
        f.fixedErr = EADDRINUSE;
        DwLocalPort::Try t;
        int err = 0;
        TEST_ASSERT_EQUAL_INT(8, DwLocalPort::open(f, &err, &t));
        TEST_ASSERT_EQUAL_INT(2, f.calls);
        TEST_ASSERT_TRUE(f.fixedAt[0]);
        TEST_ASSERT_FALSE(f.fixedAt[1]);
        TEST_ASSERT_FALSE(t.fixed);
        TEST_ASSERT_TRUE(t.fellBack);
        TEST_ASSERT_EQUAL_INT(EADDRINUSE, t.fixedErr);
    }
    {   // Any other error is the try's own: no second socket, DwLink's backoff.
        FakeStart f;
        f.fixedErr = EHOSTUNREACH;
        DwLocalPort::Try t;
        int err = 0;
        TEST_ASSERT_EQUAL_INT(-1, DwLocalPort::open(f, &err, &t));
        TEST_ASSERT_EQUAL_INT(1, f.calls);
        TEST_ASSERT_EQUAL_INT(EHOSTUNREACH, err);
        TEST_ASSERT_FALSE(t.fellBack);
    }
    {   // Both fail: the ephemeral try's errno is the one reported, the fallback still counted.
        FakeStart f;
        f.fixedErr = EADDRINUSE;
        f.ephemeralErr = ENOMEM;
        DwLocalPort::Try t;
        int err = 0;
        TEST_ASSERT_EQUAL_INT(-1, DwLocalPort::open(f, &err, &t));
        TEST_ASSERT_EQUAL_INT(2, f.calls);
        TEST_ASSERT_EQUAL_INT(ENOMEM, err);
        TEST_ASSERT_TRUE(t.fellBack);
        TEST_ASSERT_EQUAL_INT(EADDRINUSE, t.fixedErr);
    }
}

// Task 53b (I1): after a fallback the link goes back to the fixed port at an idle moment,
// once the port is free on the board, so a later power cycle meets a stale connection on
// 48504 (which the fixed port clears) rather than one on an ephemeral port (which it cannot).
void test_dw_port_return_rule()
{
    using L = DwPortReturn::Link;
    const uint32_t q = DwPortReturn::kMoveQuietMs;
    TEST_ASSERT_EQUAL_UINT(2000, q);
    const L idle{false, false, false, false, false, q};
    // Busy: each reason alone.
    TEST_ASSERT_TRUE(DwPortReturn::idle(idle));
    TEST_ASSERT_FALSE(DwPortReturn::idle(L{true, false, false, false, false, q}));     // the pacer: a reply due, bytes moving
    TEST_ASSERT_FALSE(DwPortReturn::idle(L{false, true, false, false, false, q}));     // rx the CoCo has not read
    TEST_ASSERT_FALSE(DwPortReturn::idle(L{false, false, true, false, false, q}));     // sent, not answered (the copy too)
    TEST_ASSERT_FALSE(DwPortReturn::idle(L{false, false, false, true, false, q}));     // a CoCo reset pending
    TEST_ASSERT_FALSE(DwPortReturn::idle(L{false, false, false, false, true, q}));     // the machine paused

    const uint32_t k = DwPortReturn::kCheckMs;
    TEST_ASSERT_EQUAL_UINT(10000, k);
    const uint32_t t0 = 0xFFFFF000u;        // the millisecond count wraps fine
    DwPortReturn p;
    // On the fixed port: never a check.
    p.connected(true, t0);
    TEST_ASSERT_FALSE(p.away());
    TEST_ASSERT_FALSE(p.checkDue(idle, t0 + 6 * k));
    // From an ephemeral port: no check before kCheckMs.
    p.connected(false, t0);
    TEST_ASSERT_TRUE(p.away());
    TEST_ASSERT_FALSE(p.checkDue(idle, t0 + k - 1));
    // Busy -> stay, however long it lasts.
    const L busy{false, false, true, false, false, q};
    TEST_ASSERT_FALSE(p.checkDue(busy, t0 + k));
    TEST_ASSERT_FALSE(p.checkDue(busy, t0 + 5 * k));
    // Idle, the port still taken -> stay; the next check kCheckMs later.
    TEST_ASSERT_TRUE(p.checkDue(idle, t0 + 5 * k));
    TEST_ASSERT_FALSE(p.move(false));
    TEST_ASSERT_TRUE(p.away());
    TEST_ASSERT_EQUAL_UINT(0, p.returns());
    TEST_ASSERT_FALSE(p.checkDue(idle, t0 + 6 * k - 1));
    // Idle and the port free -> move, counted.
    TEST_ASSERT_TRUE(p.checkDue(idle, t0 + 6 * k));
    TEST_ASSERT_TRUE(p.move(true));
    TEST_ASSERT_EQUAL_UINT(1, p.returns());
    TEST_ASSERT_FALSE(p.away());
    TEST_ASSERT_FALSE(p.checkDue(idle, t0 + 20 * k));
    // The next connection says where it is: from the fixed port, nothing more to do.
    p.connected(true, t0 + 20 * k);
    TEST_ASSERT_FALSE(p.checkDue(idle, t0 + 30 * k));
    // Another fallback later: the checks start again, the count goes on.
    p.connected(false, t0 + 30 * k);
    TEST_ASSERT_FALSE(p.checkDue(idle, t0 + 31 * k - 1));
    TEST_ASSERT_TRUE(p.checkDue(idle, t0 + 31 * k));
    TEST_ASSERT_TRUE(p.move(true));
    TEST_ASSERT_EQUAL_UINT(2, p.returns());
}

// Task 53c (N1): the move waits for kMoveQuietMs with no byte either way, and never while the
// machine is paused, nor right after (the quiet counts running time only: a pause between a
// READEX's 256 bytes and its checksum must not look like two quiet seconds).
void test_dw_port_return_waits_for_quiet_and_running()
{
    using L = DwPortReturn::Link;
    const uint32_t q = DwPortReturn::kMoveQuietMs, k = DwPortReturn::kCheckMs;
    const uint32_t t0 = 0xFFFFF000u;
    const auto link = [](bool paused, uint32_t quiet) { return L{false, false, false, false, paused, quiet}; };
    DwPortReturn p;
    // Quiet under kMoveQuietMs: stay (and the check is not used up).
    p.connected(false, t0);
    TEST_ASSERT_FALSE(p.checkDue(link(false, 0), t0 + k));
    TEST_ASSERT_FALSE(p.checkDue(link(false, q - 1), t0 + k));
    TEST_ASSERT_TRUE(p.checkDue(link(false, q), t0 + k));
    // Paused: stay, however long.
    p.connected(false, t0);
    TEST_ASSERT_FALSE(p.checkDue(link(true, 100 * q), t0 + k));
    TEST_ASSERT_FALSE(p.checkDue(link(true, 100 * q), t0 + 5 * k));
    // Resumed: the quiet is counted from the last look at the pause, not from the last byte.
    TEST_ASSERT_FALSE(p.checkDue(link(false, 100 * q), t0 + 5 * k + 1));
    TEST_ASSERT_FALSE(p.checkDue(link(false, 100 * q), t0 + 5 * k + q - 1));
    TEST_ASSERT_TRUE(p.checkDue(link(false, 100 * q), t0 + 5 * k + q));
    // Both short: the shorter wins (a byte after the pause restarts the quiet).
    p.connected(false, t0);
    TEST_ASSERT_FALSE(p.checkDue(link(true, 0), t0 + k));
    TEST_ASSERT_FALSE(p.checkDue(link(false, 5), t0 + k + 2 * q));
    TEST_ASSERT_TRUE(p.checkDue(link(false, q + 5), t0 + k + 2 * q + 1));
}

void test_dw_replay_cleared_by_a_reply_or_a_reset()
{
    uint8_t buf[16];
    DwReplay r;
    r.attach(buf, sizeof buf);
    // The reply's first byte: the server has the request, and the CoCo took that byte, so a
    // whole reply on top of it would confuse it. Never replayed then.
    r.sent(kReadEx, 5, 0);
    r.received();
    TEST_ASSERT_EQUAL_UINT(0, r.pending());
    TEST_ASSERT_EQUAL_UINT(0, r.start(10, true, 0));
    // What is sent after a reply is a new request, kept on its own.
    r.sent(kReadEx, 5, 0);
    TEST_ASSERT_EQUAL_UINT(5, r.pending());
    // A CoCo reset drops the old request.
    r.reset();
    TEST_ASSERT_EQUAL_UINT(0, r.pending());
    TEST_ASSERT_EQUAL_UINT(0, r.start(10, true, 0));
    TEST_ASSERT_EQUAL_UINT(0, r.replays());
    TEST_ASSERT_EQUAL_UINT(0, r.skipped());
    // A reset also ends the hold after a skip.
    const uint8_t sum[2] = {0x57, 1};
    r.sent(sum, 2, 0);
    r.start(10, true, 0);
    r.reset();
    r.sent(kReadEx, 5, 0);
    TEST_ASSERT_EQUAL_UINT(5, r.pending());
}

void test_dw_replay_overflow_keeps_nothing()
{
    uint8_t buf[8];
    DwReplay r;
    r.attach(buf, sizeof buf);
    const uint8_t b[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    TEST_ASSERT_FALSE(r.sent(b, 8, 0));     // exactly the bound: kept
    TEST_ASSERT_EQUAL_UINT(8, r.pending());
    TEST_ASSERT_EQUAL_UINT(0, r.overflows());
    TEST_ASSERT_TRUE(r.sent(b, 1, 0));      // past it: nothing kept, one overflow
    TEST_ASSERT_EQUAL_UINT(0, r.pending());
    TEST_ASSERT_EQUAL_UINT(1, r.overflows());
    TEST_ASSERT_FALSE(r.sent(b, 1, 0));     // and nothing more until a reply or a reset
    TEST_ASSERT_EQUAL_UINT(0, r.pending());
    TEST_ASSERT_EQUAL_UINT(1, r.overflows());
    TEST_ASSERT_EQUAL_UINT(0, r.start(10, true, 0));   // no replay, and not a skip
    TEST_ASSERT_EQUAL_UINT(0, r.skipped());
    r.sent(b, 2, 0);                        // a new connection is mid-stream too: still nothing
    TEST_ASSERT_EQUAL_UINT(0, r.pending());
    r.received();                           // a reply starts it again
    r.sent(b + 4, 4, 0);
    TEST_ASSERT_EQUAL_UINT(4, r.pending());
    TEST_ASSERT_EQUAL_MEMORY(b + 4, r.data(), 4);
    // One send bigger than the bound.
    r.reset();
    uint8_t big[9] = {};
    TEST_ASSERT_TRUE(r.sent(big, 9, 0));
    TEST_ASSERT_EQUAL_UINT(0, r.pending());
    TEST_ASSERT_EQUAL_UINT(2, r.overflows());
}

void test_dw_replay_without_a_buffer_keeps_nothing()
{
    DwReplay r;                     // not attached (DriveWire off, or no memory)
    r.sent(kReadEx, 5, 0);
    TEST_ASSERT_EQUAL_UINT(0, r.pending());
    TEST_ASSERT_EQUAL_UINT(0, r.start(10, true, 0));
    TEST_ASSERT_EQUAL_UINT(0, r.replays());
    TEST_ASSERT_EQUAL_UINT(0, r.skipped());
}

// M5: the copy and the chunk together, as dw_client.cpp drives them (pushTx, a drop, and on
// the new connection the chunk topped up, the copy, then the chunk's rest): the server on the
// new connection gets the request once, whole, no byte twice and none lost.
namespace {
struct TxRing {
    std::array<uint8_t, 512> b{};
    size_t head = 0, tail = 0;
    void write(const uint8_t* p, size_t n)
    {
        for (size_t i = 0; i < n; i++) b[head++ % b.size()] = p[i];
    }
    size_t pop(uint8_t* p, size_t max)
    {
        size_t n = 0;
        while (tail != head && n < max) p[n++] = b[tail++ % b.size()];
        return n;
    }
};
struct Wire {
    std::array<uint8_t, 1024> got{};
    size_t n = 0;
    void put(const uint8_t* p, size_t k)
    {
        memcpy(got.data() + n, p, k);
        n += k;
    }
};
// pushTx: up to `room` bytes the socket takes, from the chunk, refilled from the ring.
void pushTx(DwChunk& c, DwReplay& r, TxRing& ring, Wire& w, size_t room, uint32_t t)
{
    while (room) {
        if (c.done() && !c.refill([&](uint8_t* p, size_t m) { return ring.pop(p, m); })) return;
        const size_t k = c.restLen() < room ? c.restLen() : room;
        w.put(c.rest(), k);
        r.sent(c.rest(), k, t);
        c.sent(k);
        room -= k;
    }
}
// runLink's start: the chunk topped up, then the copy if it may go; a skipped copy's rest
// is dropped from the chunk's front.
void reconnect(DwChunk& c, DwReplay& r, TxRing& ring, Wire& w, uint32_t t, bool allowed = true)
{
    if (r.pending()) c.topUp([&](uint8_t* p, size_t m) { return ring.pop(p, m); });
    const size_t n = r.start(t, allowed, c.restLen());
    c.discard(r.skippedRest());
    if (n) {
        w.put(r.data(), n);
        r.replayed(t);
    }
}
} // namespace

void test_dw_replay_and_the_chunk_send_each_byte_once()
{
    uint8_t w[263];
    fillWrite(w, 0x57);
    // (a) A drop after the whole request went out: the copy alone, the chunk is done.
    {
        uint8_t rb[512], cb[512];
        DwReplay r;
        DwChunk c;
        r.attach(rb, sizeof rb);
        c.attach(cb, sizeof cb);
        TxRing ring;
        Wire w1, w2;
        ring.write(w, 263);
        pushTx(c, r, ring, w1, 1000, 0);
        TEST_ASSERT_EQUAL_UINT(263, w1.n);
        reconnect(c, r, ring, w2, 1000);
        pushTx(c, r, ring, w2, 1000, 1000);
        TEST_ASSERT_EQUAL_UINT(263, w2.n);
        TEST_ASSERT_EQUAL_MEMORY(w, w2.got.data(), 263);
    }
    // (b) A drop mid-chunk: 100 sent, the CoCo's last bytes still in the ring. Then a second
    // drop before the reply (I1): the third connection gets the whole request again.
    {
        uint8_t rb[512], cb[512];
        DwReplay r;
        DwChunk c;
        r.attach(rb, sizeof rb);
        c.attach(cb, sizeof cb);
        TxRing ring;
        Wire w1, w2, w3;
        ring.write(w, 200);                 // the CoCo is still writing
        pushTx(c, r, ring, w1, 100, 0);
        ring.write(w + 200, 63);
        TEST_ASSERT_EQUAL_UINT(100, w1.n);
        reconnect(c, r, ring, w2, 1000);
        pushTx(c, r, ring, w2, 1000, 1000);
        TEST_ASSERT_EQUAL_UINT(263, w2.n);
        TEST_ASSERT_EQUAL_MEMORY(w, w2.got.data(), 263);
        reconnect(c, r, ring, w3, 2000);
        pushTx(c, r, ring, w3, 1000, 2000);
        TEST_ASSERT_EQUAL_UINT(263, w3.n);
        TEST_ASSERT_EQUAL_MEMORY(w, w3.got.data(), 263);
        TEST_ASSERT_EQUAL_UINT(2, r.replays());
    }
    // (c) A drop with only the chunk's start sent and its rest in the chunk: the same.
    {
        uint8_t rb[512], cb[512];
        DwReplay r;
        DwChunk c;
        r.attach(rb, sizeof rb);
        c.attach(cb, sizeof cb);
        TxRing ring;
        Wire w1, w2;
        ring.write(w, 263);
        pushTx(c, r, ring, w1, 37, 0);
        reconnect(c, r, ring, w2, 1000);
        pushTx(c, r, ring, w2, 1000, 1000);
        TEST_ASSERT_EQUAL_UINT(263, w2.n);
        TEST_ASSERT_EQUAL_MEMORY(w, w2.got.data(), 263);
    }
}

// Task 52 fix 2 (N1): a copy goes only when it and what is queued behind it are exactly one
// request. More queued means the CoCo has moved on (a client that does not wait after a
// request, a timeout-capable driver).
void test_dw_replay_nothing_queued_past_the_request()
{
    uint8_t buf[512];
    DwReplay r;
    r.attach(buf, sizeof buf);
    // P1: a READEX checksum that reads as the start of an OP_WRITE, with 300 bytes queued
    // behind it: skipped, not sent as an OP_WRITE's start.
    const uint8_t sum[2] = {0x57, 0x12};
    r.sent(sum, 2, 0);
    TEST_ASSERT_EQUAL_UINT(0, r.start(1000, true, 300));
    TEST_ASSERT_EQUAL_UINT(1, r.skipped());
    // P2: a whole READEX with the CoCo's retry queued: the copy is not sent, so the server
    // gets the request once.
    r.received();
    r.sent(kReadEx, 5, 0);
    TEST_ASSERT_EQUAL_UINT(0, r.start(1000, true, 5));
    TEST_ASSERT_EQUAL_UINT(0, r.skippedRest());     // a whole copy has no rest to drop
    TEST_ASSERT_EQUAL_UINT(2, r.skipped());
    TEST_ASSERT_EQUAL_UINT(0, r.replays());
    // Exactly the rest queued still goes.
    r.received();
    r.sent(kReadEx, 3, 0);
    TEST_ASSERT_EQUAL_UINT(3, r.start(1000, true, 2));
    TEST_ASSERT_EQUAL_UINT(0, r.skippedRest());
}

// P2 and P3 through the chunk, as dw_client.cpp drives them: each request reaches the server
// once and whole, and a skipped request's rest never goes out alone (N2).
void test_dw_replay_skip_sends_no_fragment_and_no_duplicate()
{
    uint8_t w[263];
    fillWrite(w, 0x57);
    // P2: a whole READEX went out, the drop, and the CoCo's retry is queued: only the retry.
    {
        uint8_t rb[512], cb[512];
        DwReplay r;
        DwChunk c;
        r.attach(rb, sizeof rb);
        c.attach(cb, sizeof cb);
        TxRing ring;
        Wire w1, w2;
        ring.write(kReadEx, 5);
        pushTx(c, r, ring, w1, 1000, 0);
        ring.write(kReadEx, 5);             // the retry
        reconnect(c, r, ring, w2, 1000);
        pushTx(c, r, ring, w2, 1000, 1000);
        TEST_ASSERT_EQUAL_UINT(5, w2.n);
        TEST_ASSERT_EQUAL_MEMORY(kReadEx, w2.got.data(), 5);
    }
    // P3: a drop 100 bytes into a WRITE, its rest queued, and the copy skipped (the timeout
    // ROM): the 163-byte rest is dropped with it, nothing goes out.
    {
        uint8_t rb[512], cb[512];
        DwReplay r;
        DwChunk c;
        r.attach(rb, sizeof rb);
        c.attach(cb, sizeof cb);
        TxRing ring;
        Wire w1, w2;
        ring.write(w, 263);
        pushTx(c, r, ring, w1, 100, 0);
        reconnect(c, r, ring, w2, 1000, false);
        TEST_ASSERT_EQUAL_UINT(1, r.skipped());
        TEST_ASSERT_EQUAL_UINT(163, r.skippedRest());
        pushTx(c, r, ring, w2, 1000, 1000);
        TEST_ASSERT_EQUAL_UINT(0, w2.n);
    }
    // P3 too old (the standard ROM), with the CoCo's next request queued behind the rest:
    // the rest is dropped, the next request goes whole.
    {
        uint8_t rb[512], cb[512];
        DwReplay r;
        DwChunk c;
        r.attach(rb, sizeof rb);
        c.attach(cb, sizeof cb);
        TxRing ring;
        Wire w1, w2;
        ring.write(w, 263);
        pushTx(c, r, ring, w1, 100, 0);
        ring.write(kReadEx, 5);
        reconnect(c, r, ring, w2, 1 + DwReplay::kMaxAgeMs);
        TEST_ASSERT_EQUAL_UINT(1, r.skipped());
        pushTx(c, r, ring, w2, 1000, 1 + DwReplay::kMaxAgeMs);
        TEST_ASSERT_EQUAL_UINT(5, w2.n);
        TEST_ASSERT_EQUAL_MEMORY(kReadEx, w2.got.data(), 5);
    }
    // Less than the rest queued: not dropped (a checksum that reads as an OP_WRITE, with the
    // timeout ROM's retry behind it), so the retry goes.
    {
        uint8_t rb[512], cb[512];
        DwReplay r;
        DwChunk c;
        r.attach(rb, sizeof rb);
        c.attach(cb, sizeof cb);
        TxRing ring;
        Wire w1, w2;
        const uint8_t sum[2] = {0x57, 0x12};
        ring.write(sum, 2);
        pushTx(c, r, ring, w1, 1000, 0);
        ring.write(kReadEx, 5);
        reconnect(c, r, ring, w2, 1000, false);
        TEST_ASSERT_EQUAL_UINT(0, r.skippedRest());
        pushTx(c, r, ring, w2, 1000, 1000);
        TEST_ASSERT_EQUAL_UINT(5, w2.n);
        TEST_ASSERT_EQUAL_MEMORY(kReadEx, w2.got.data(), 5);
    }
}

// Task 53b (M4): a request's start with exactly its rest queued, replayed on kMaxTries
// connections that each dropped before the rest went: on the next one it is skipped, and its
// rest goes with it, so neither goes out as a fragment.
void test_dw_replay_start_skipped_after_its_tries()
{
    uint8_t w[263];
    fillWrite(w, 0x57);
    uint8_t rb[512], cb[512];
    DwReplay r;
    DwChunk c;
    r.attach(rb, sizeof rb);
    c.attach(cb, sizeof cb);
    TxRing ring;
    Wire w0;
    ring.write(w, 263);
    pushTx(c, r, ring, w0, 100, 0);         // 100 out, the drop
    for (uint32_t i = 1; i <= DwReplay::kMaxTries; i++) {
        Wire wi;
        reconnect(c, r, ring, wi, 1000 * i);
        TEST_ASSERT_EQUAL_UINT(100, wi.n);  // the start again; the drop before the rest
        TEST_ASSERT_EQUAL_MEMORY(w, wi.got.data(), 100);
        TEST_ASSERT_EQUAL_UINT(163, c.restLen());
    }
    TEST_ASSERT_EQUAL_UINT(3, r.replays());
    Wire wn;
    reconnect(c, r, ring, wn, 1000 * (DwReplay::kMaxTries + 1));
    TEST_ASSERT_EQUAL_UINT(1, r.skipped());
    TEST_ASSERT_EQUAL_UINT(163, r.skippedRest());
    pushTx(c, r, ring, wn, 1000, 1000 * (DwReplay::kMaxTries + 1));
    TEST_ASSERT_EQUAL_UINT(0, wn.n);
    TEST_ASSERT_EQUAL_UINT(3, r.replays());
}

void test_dw_chunk_refill_and_top_up()
{
    uint8_t cb[8];
    DwChunk c;
    c.attach(cb, sizeof cb);
    TxRing ring;
    const uint8_t b[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    auto pop = [&](uint8_t* p, size_t m) { return ring.pop(p, m); };
    TEST_ASSERT_TRUE(c.done());
    TEST_ASSERT_EQUAL_UINT(0, c.refill(pop));
    ring.write(b, 12);
    TEST_ASSERT_EQUAL_UINT(8, c.refill(pop));
    TEST_ASSERT_EQUAL_UINT(8, c.refill(pop));       // not done: kept as it is
    c.sent(6);
    TEST_ASSERT_EQUAL_UINT(2, c.restLen());
    c.topUp(pop);                                    // the rest to the front, the room filled
    TEST_ASSERT_EQUAL_UINT(6, c.restLen());
    TEST_ASSERT_EQUAL_MEMORY(b + 6, c.rest(), 6);
    c.discard(2);                                    // a skipped copy's rest, off the front
    TEST_ASSERT_EQUAL_UINT(4, c.restLen());
    TEST_ASSERT_EQUAL_MEMORY(b + 8, c.rest(), 4);
    c.discard(0);
    TEST_ASSERT_EQUAL_UINT(4, c.restLen());
    c.discard(9);                                    // never past the end
    TEST_ASSERT_TRUE(c.done());
    c.refill(pop);
    c.drop();
    TEST_ASSERT_TRUE(c.done());
    TEST_ASSERT_EQUAL_UINT(0, c.restLen());
}

void test_wifi_panel_shows_the_drivewire_line()
{
    MenuModel m;
    openWifiScreen(m);
    render(m);
    TEST_ASSERT_TRUE(shown("DriveWire"));
    const Text* off = find("Off");
    TEST_ASSERT_NOT_NULL(off);
    memcpy(g_before, g_fb, sizeof g_fb);
    WifiPanel p = {"Connected", "Home", "10.0.0.7", "Connected 192.168.1.20:65504"};
    TEST_ASSERT_TRUE(m.setWifiPanel(p));
    renderChanges(m);
    assertChangesOnlyIn({{UI_ROW_X, WIFI_PANEL_Y, UI_ROW_W, WIFI_PANEL_H}}, "panel");
    const Text* dw = find("Connected 192.168.1.20:65504");
    TEST_ASSERT_NOT_NULL(dw);
    TEST_ASSERT_EQUAL_INT(find("DriveWire")->y, dw->y);
    TEST_ASSERT_TRUE(dw->y > find("10.0.0.7")->y);
    // Only the DriveWire text changing repaints the panel too.
    WifiPanel q = p;
    snprintf(q.dw, sizeof q.dw, "Failed (113)");
    TEST_ASSERT_TRUE(m.setWifiPanel(q));
    // A 63-character line is cut with a ~ and ends inside the panel; the note goes under it.
    memset(q.dw, 'x', 63);
    q.dw[63] = 0;
    m.setWifiPanel(q);
    m.setWifiNote("Not saved: cannot write the card");
    renderChanges(m);
    const Text* longest = find("xxxx");
    TEST_ASSERT_NOT_NULL(longest);
    TEST_ASSERT_TRUE(longest->s.size() < 63);
    TEST_ASSERT_EQUAL_CHAR('~', longest->s.back());
    TEST_ASSERT_TRUE(longest->x + g_canvas.textWidth(longest->s.c_str()) <= UI_ROW_X + UI_ROW_W - 8);
    // A 32-character SSID ends inside the panel too (cut with a ~ only if it is wider).
    WifiPanel r = q;
    snprintf(r.ssid, sizeof r.ssid, "%s", std::string(32, 'S').c_str());
    m.setWifiPanel(r);
    renderChanges(m);
    const Text* ssid = find("SSSS");
    TEST_ASSERT_NOT_NULL(ssid);
    TEST_ASSERT_TRUE(ssid->s.size() == 32 || ssid->s.back() == '~');
    TEST_ASSERT_TRUE(ssid->x + g_canvas.textWidth(ssid->s.c_str()) <= UI_ROW_X + UI_ROW_W - 8);
    const Text* note = find("Not saved: cannot write the card");
    TEST_ASSERT_TRUE(note->y >= longest->y + 9);
    TEST_ASSERT_TRUE(note->y + 8 <= WIFI_PANEL_Y + WIFI_PANEL_H);
}

void test_every_wifi_view_paints_inside_the_box()
{
    g_nonMidnight = 0;
    for (int s = 0; s < 8; s++) {
        memset(g_fb, kUntouched, sizeof g_fb);
        MenuModel m;
        openWifiScreen(m, s != 7);
        WifiPanel p = {"Failed (201)", "0123456789012345678901234567890X", "255.255.255.255"};
        m.setWifiPanel(p);
        m.setWifiNote(std::string(60, 'N').c_str());
        m.setWifiSaved(std::string(32, 'S').c_str());
        switch (s) {
        case 1: for (int i = 0; i < 3; i++) m.key(MenuKey::Down, true); m.key(MenuKey::Enter, true); break;
        case 2: m.key(MenuKey::Enter, true); break;                         // scanning
        case 3: scanTo(m, kWifiNetsMax); break;
        case 4: scanTo(m); m.key(MenuKey::Enter, true); type(m, std::string(63, 'W').c_str()); break;
        case 5: scanTo(m); for (int i = 0; i < 3; i++) m.key(MenuKey::Down, true); m.key(MenuKey::Enter, true);
                type(m, std::string(32, 'W').c_str()); break;
        case 6: scanTo(m, 0); break;
        default: break;
        }
        m.setStatus(std::string(60, 'S').c_str());
        render(m);
        m.key(MenuKey::Down, true);
        renderChanges(m);
        assertPaintedInside(m, ("wifi " + std::to_string(s)).c_str());
        if (s == 1 || s == 4 || s == 5) assertDialogClean(m, ("wifi " + std::to_string(s)).c_str());
    }
    TEST_ASSERT_EQUAL_MESSAGE(0, g_nonMidnight, "a colour that is not a Midnight base colour");
}

void test_wifi_scan_list_merges_sorts_and_limits()
{
    WifiNet l[4];
    int n = 0;
    auto add = [&](const char* s, int r, bool sec = true) {
        wifiNetAdd(l, n, 4, reinterpret_cast<const uint8_t*>(s), strlen(s), r, sec);
    };
    add("B", -70);
    add("A", -40);
    add("C", -90);
    TEST_ASSERT_EQUAL_INT(3, n);
    TEST_ASSERT_EQUAL_STRING("A", l[0].ssid);
    TEST_ASSERT_EQUAL_STRING("B", l[1].ssid);
    TEST_ASSERT_EQUAL_STRING("C", l[2].ssid);
    add("C", -95);                  // weaker duplicate: ignored
    TEST_ASSERT_EQUAL_INT(-90, l[2].rssi);
    add("C", -30, false);           // stronger duplicate: replaces, moves up, keeps its flags
    TEST_ASSERT_EQUAL_INT(3, n);
    TEST_ASSERT_EQUAL_STRING("C", l[0].ssid);
    TEST_ASSERT_EQUAL_INT(-30, l[0].rssi);
    TEST_ASSERT_FALSE(l[0].secure);
    add("", -10);                   // hidden
    const uint8_t rec[33] = {0};
    wifiNetAdd(l, n, 4, rec, sizeof rec, -10, true);
    add(std::string(33, 'x').c_str(), -10);     // too long
    TEST_ASSERT_EQUAL_INT(3, n);
    add("D", -70);                  // as strong as B: after it
    TEST_ASSERT_EQUAL_STRING("B", l[2].ssid);
    TEST_ASSERT_EQUAL_STRING("D", l[3].ssid);
    add("E", -99);                  // full, weakest: dropped
    TEST_ASSERT_EQUAL_INT(4, n);
    for (int i = 0; i < n; i++) TEST_ASSERT_TRUE(strcmp(l[i].ssid, "E") != 0);
    add("F", -20);                  // full, strongest: in first, the weakest goes
    TEST_ASSERT_EQUAL_INT(4, n);
    TEST_ASSERT_EQUAL_STRING("F", l[0].ssid);
    TEST_ASSERT_EQUAL_STRING("B", l[3].ssid);
    // A record's field: NUL-padded 33 bytes, 32 of them used.
    uint8_t full[33] = {};
    memset(full, 'z', 32);
    WifiNet one[1];
    int k = 0;
    wifiNetAdd(one, k, 1, full, sizeof full, -200, true);
    TEST_ASSERT_EQUAL_INT(1, k);
    TEST_ASSERT_EQUAL_size_t(32, strlen(one[0].ssid));
    TEST_ASSERT_EQUAL_INT(-128, one[0].rssi);
    // "AB" and "A" are different networks.
    n = 0;
    add("AB", -50);
    add("A", -60);
    TEST_ASSERT_EQUAL_INT(2, n);
}

void test_network_cfg_serialize_wifi_keeps_other_lines()
{
    char out[kNetCfgMax + kNetCfgWifiSlack];
    const char* old = "# mine\r\nnetwork=on\r\nSSID = Old\r\npassword=oldpassword\r\nother=1";
    TEST_ASSERT_TRUE(netCfgSerializeWifi("New Net", "pass=word 1", old, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("# mine\nnetwork=on\nother=1\nssid=New Net\npassword=pass=word 1\n", out);
    TEST_ASSERT_TRUE(netCfgParse(out));
    NetWifi w;
    TEST_ASSERT_TRUE(netCfgWifi(out, &w) == WifiCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("New Net", w.ssid);
    TEST_ASSERT_EQUAL_STRING("pass=word 1", w.password);
    // Open network: no password line. Forget: neither.
    TEST_ASSERT_TRUE(netCfgSerializeWifi("Cafe", "", old, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("# mine\nnetwork=on\nother=1\nssid=Cafe\n", out);
    TEST_ASSERT_TRUE(netCfgSerializeWifi(nullptr, nullptr, old, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("# mine\nnetwork=on\nother=1\n", out);
    TEST_ASSERT_TRUE(netCfgWifi(out, &w) == WifiCfg::None);
    TEST_ASSERT_TRUE(netCfgSerializeWifi("", "x", nullptr, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("", out);
    TEST_ASSERT_TRUE(netCfgSerializeWifi("A", "12345678", nullptr, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("ssid=A\npassword=12345678\n", out);
    // What could not be read back as it is.
    TEST_ASSERT_FALSE(netCfgSerializeWifi(std::string(33, 's').c_str(), "", old, out, sizeof out));
    TEST_ASSERT_FALSE(netCfgSerializeWifi("A", "1234567", old, out, sizeof out));
    TEST_ASSERT_FALSE(netCfgSerializeWifi("A", std::string(64, 'p').c_str(), old, out, sizeof out));
    TEST_ASSERT_FALSE(netCfgSerializeWifi(" A", "", old, out, sizeof out));
    TEST_ASSERT_FALSE(netCfgSerializeWifi("A", "12345678 ", old, out, sizeof out));
    TEST_ASSERT_FALSE(netCfgSerializeWifi("A\nnetwork=off", "", old, out, sizeof out));
    // The longest values fit with the largest old file.
    TEST_ASSERT_TRUE(netCfgSerializeWifi(std::string(32, 's').c_str(), std::string(63, 'p').c_str(), nullptr, out, sizeof out));
    const std::string big(kNetCfgMax, 'x');
    TEST_ASSERT_TRUE(netCfgSerializeWifi(std::string(32, 's').c_str(), std::string(63, 'p').c_str(), big.c_str(), out, sizeof out));
    TEST_ASSERT_FALSE(netCfgSerializeWifi("A", "", big.c_str(), out, kNetCfgMax + 4));      // too small
    // The Network row's save keeps what this wrote.
    TEST_ASSERT_TRUE(netCfgSerializeWifi("Home", "12345678", "network=on\n", out, sizeof out));
    char again[kNetCfgMax + kNetCfgSlack];
    TEST_ASSERT_TRUE(netCfgSerialize(false, out, again, sizeof again));
    TEST_ASSERT_EQUAL_STRING("network=off\ndebug=off\nssid=Home\npassword=12345678\n", again);
}

// Save, then Forget, on a file in a temp folder: the other lines stay.
void test_network_cfg_wifi_file_round_trip()
{
    char dir[] = "/tmp/t43b_netcfg_XXXXXX";
    TEST_ASSERT_NOT_NULL(mkdtemp(dir));
    const std::string path = std::string(dir) + "/network.cfg";
    auto write = [&](const char* text) {
        FILE* f = fopen(path.c_str(), "wb");
        TEST_ASSERT_NOT_NULL(f);
        fputs(text, f);
        fclose(f);
    };
    auto read = [&](char* buf) {
        FILE* f = fopen(path.c_str(), "rb");
        TEST_ASSERT_NOT_NULL(f);
        buf[fread(buf, 1, kNetCfgMax, f)] = 0;
        fclose(f);
    };
    write("network=on\r\n# keep me\r\n");
    char old[kNetCfgMax + 1], out[kNetCfgMax + kNetCfgWifiSlack];
    read(old);
    TEST_ASSERT_TRUE(netCfgSerializeWifi("Home", "a secret!", old, out, sizeof out));
    write(out);
    read(old);
    TEST_ASSERT_EQUAL_STRING("network=on\n# keep me\nssid=Home\npassword=a secret!\n", old);
    NetWifi w;
    TEST_ASSERT_TRUE(netCfgWifi(old, &w) == WifiCfg::Ok);
    TEST_ASSERT_EQUAL_STRING("a secret!", w.password);
    TEST_ASSERT_TRUE(netCfgSerializeWifi(nullptr, nullptr, old, out, sizeof out));
    write(out);
    read(old);
    TEST_ASSERT_EQUAL_STRING("network=on\n# keep me\n", old);
    TEST_ASSERT_TRUE(netCfgParse(old));
    unlink(path.c_str());
    TEST_ASSERT_EQUAL_INT(0, rmdir(dir));
}

// input_ps2.cpp's handleKey through menuRoute: the text entry takes repeats, the Key
// Mapper's raw screens still drop them (Task 36), F3 always reaches the menu.
void test_netcfg_debug()
{
    TEST_ASSERT_FALSE(netCfgDebug(nullptr));
    TEST_ASSERT_FALSE(netCfgDebug(""));
    TEST_ASSERT_FALSE(netCfgDebug("network=on\nssid=x\n"));
    TEST_ASSERT_TRUE(netCfgDebug("debug = ON\r\n"));
    TEST_ASSERT_FALSE(netCfgDebug("debug=off"));
    TEST_ASSERT_TRUE(netCfgDebug("debug=on\ndebug=maybe\n"));     // an unknown value is skipped
    TEST_ASSERT_FALSE(netCfgDebug("debug=on\nDEBUG=Off\n"));      // the last one counts

    char out[kNetCfgMax + kNetCfgDebugSlack];
    const char* old = "ssid=Net\r\nnetwork=on\r\npassword=12345678\ndrivewire=on\ndw_host=h\ndebug=off\nother=1";
    TEST_ASSERT_TRUE(netCfgSerializeDebug(true, old, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("ssid=Net\nnetwork=on\npassword=12345678\ndrivewire=on\ndw_host=h\nother=1\ndebug=on\n", out);
    TEST_ASSERT_TRUE(netCfgDebug(out));
    char again[sizeof out];
    TEST_ASSERT_TRUE(netCfgSerializeDebug(true, out, again, sizeof again));
    TEST_ASSERT_EQUAL_STRING(out, again);
    TEST_ASSERT_TRUE(netCfgSerializeDebug(false, out, again, sizeof again));
    TEST_ASSERT_FALSE(netCfgDebug(again));
    TEST_ASSERT_TRUE(strstr(again, "debug=off\n") != nullptr);
    TEST_ASSERT_TRUE(netCfgSerializeDebug(true, nullptr, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("debug=on\n", out);
    // The Network row's On keeps a debug= line.
    TEST_ASSERT_TRUE(netCfgSerialize(true, "debug=on\n", out, sizeof out));
    TEST_ASSERT_TRUE(netCfgDebug(out));
    TEST_ASSERT_FALSE(netCfgSerializeDebug(true, old, out, 8));         // too small
}

void test_netcfg_dw_serialize()
{
    char out[kNetCfgMax + kNetCfgDwSlack];
    const char* old = "network=on\nssid=Net\nDrivewire = off\ndw_host=old\ndw_port=1\ndw_rom=timeout\ndebug=on\n";
    NetDw dw;
    memset(&dw, 0, sizeof dw);
    strcpy(dw.host, "192.168.8.137");
    dw.port = 6800;
    dw.romTimeout = true;
    // All four (/api/bus).
    TEST_ASSERT_TRUE(netCfgSerializeDw(kDwFieldAll, true, dw, old, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("network=on\nssid=Net\ndebug=on\ndrivewire=on\ndw_host=192.168.8.137\ndw_port=6800\ndw_rom=timeout\n", out);
    NetDw back;
    TEST_ASSERT_TRUE(netCfgDw(out, &back) == DwCfg::Ok);
    TEST_ASSERT_EQUAL_STRING(dw.host, back.host);
    TEST_ASSERT_EQUAL_UINT16(6800, back.port);
    TEST_ASSERT_TRUE(back.romTimeout);
    TEST_ASSERT_TRUE(netCfgDebug(out));
    TEST_ASSERT_TRUE(netCfgParse(out));
    // Idempotent.
    char again[sizeof out];
    TEST_ASSERT_TRUE(netCfgSerializeDw(kDwFieldAll, true, back, out, again, sizeof again));
    TEST_ASSERT_EQUAL_STRING(out, again);
    // Off alone: the host and the rest stay as they were, for the next time.
    TEST_ASSERT_TRUE(netCfgSerializeDw(kDwFieldOn, false, back, out, again, sizeof again));
    TEST_ASSERT_EQUAL_STRING("network=on\nssid=Net\ndebug=on\ndw_host=192.168.8.137\ndw_port=6800\ndw_rom=timeout\ndrivewire=off\n", again);
    TEST_ASSERT_TRUE(netCfgDw(again, &back) == DwCfg::Off);
    // No host, all four: no dw_host line; the standard ROM.
    memset(&dw, 0, sizeof dw);
    dw.port = kDwDefaultPort;
    TEST_ASSERT_TRUE(netCfgSerializeDw(kDwFieldAll, true, dw, nullptr, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("drivewire=on\ndw_port=65504\ndw_rom=standard\n", out);
    TEST_ASSERT_TRUE(netCfgDw(out, &back) == DwCfg::NoHost);
    // Values that would not read back, and a too small buffer.
    strcpy(dw.host, "bad host");
    TEST_ASSERT_FALSE(netCfgSerializeDw(kDwFieldAll, true, dw, nullptr, out, sizeof out));
    TEST_ASSERT_FALSE(netCfgSerializeDw(kDwFieldHost, true, dw, nullptr, out, sizeof out));
    strcpy(dw.host, "h");
    dw.port = 0;
    TEST_ASSERT_FALSE(netCfgSerializeDw(kDwFieldAll, true, dw, nullptr, out, sizeof out));
    TEST_ASSERT_FALSE(netCfgSerializeDw(kDwFieldPort, true, dw, nullptr, out, sizeof out));
    dw.port = 1;
    TEST_ASSERT_FALSE(netCfgSerializeDw(kDwFieldAll, true, dw, nullptr, out, 10));
}

// Task 50: a save from the DriveWire screen writes the one key the user changed; the other
// DriveWire lines keep their text, bad or not.
void test_netcfg_dw_serialize_writes_only_the_field_changed()
{
    char out[kNetCfgMax + kNetCfgDwSlack];
    const char* old = "network=on\ndrivewire=on\ndw_host=my pc\ndw_port=0\ndw_rom=timeout\n";
    NetDw dw;
    memset(&dw, 0, sizeof dw);
    strcpy(dw.host, "ignored");     // not written: the field is not in the mask
    dw.port = 6800;
    TEST_ASSERT_TRUE(netCfgSerializeDw(kDwFieldPort, true, dw, old, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("network=on\ndrivewire=on\ndw_host=my pc\ndw_rom=timeout\ndw_port=6800\n", out);
    // The toggle keeps both bad lines as they are (the base's host and port are not used).
    strcpy(dw.host, "bad host");
    dw.port = 0;
    TEST_ASSERT_TRUE(netCfgSerializeDw(kDwFieldOn, false, dw, old, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("network=on\ndw_host=my pc\ndw_port=0\ndw_rom=timeout\ndrivewire=off\n", out);
    // A host: the bad port stays.
    strcpy(dw.host, "pc.lan");
    TEST_ASSERT_TRUE(netCfgSerializeDw(kDwFieldHost, true, dw, old, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("network=on\ndrivewire=on\ndw_port=0\ndw_rom=timeout\ndw_host=pc.lan\n", out);
    NetDwFile f;
    netCfgDwFile(out, &f);
    TEST_ASSERT_EQUAL_STRING("pc.lan", f.dw.host);
    TEST_ASSERT_EQUAL_STRING("", f.badHost);
    TEST_ASSERT_EQUAL_STRING("0", f.badPort);
    // An empty host: the line goes, nothing in its place.
    dw.host[0] = 0;
    TEST_ASSERT_TRUE(netCfgSerializeDw(kDwFieldHost, true, dw, old, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("network=on\ndrivewire=on\ndw_port=0\ndw_rom=timeout\n", out);
}

// Task 50: a bad dw_host= or dw_port= kept as its first 12 bytes, and netCfgDwCfg giving
// netCfgDw's verdict on the same text.
void test_netcfg_dw_file_keeps_bad_values()
{
    NetDwFile f;
    netCfgDwFile("drivewire=on\ndw_host=a host with spaces in it\ndw_port=70000\n", &f);
    TEST_ASSERT_EQUAL_STRING("", f.dw.host);
    TEST_ASSERT_EQUAL_STRING("a host with ", f.badHost);
    TEST_ASSERT_EQUAL_STRING("70000", f.badPort);
    TEST_ASSERT_EQUAL_UINT(65504, f.dw.port);
    netCfgDwFile(("drivewire=on\ndw_host=" + std::string(64, 'h') + "\ndw_port=6800\n").c_str(), &f);
    TEST_ASSERT_EQUAL_STRING("hhhhhhhhhhhh", f.badHost);     // too long: bad too
    TEST_ASSERT_EQUAL_STRING("", f.badPort);
    netCfgDwFile("drivewire=on\ndw_host=pc\ndw_port=\n", &f);  // empty: the default, not bad
    TEST_ASSERT_EQUAL_STRING("", f.badPort);
    TEST_ASSERT_EQUAL_UINT(65504, f.dw.port);
    const char* const texts[] = {
        nullptr, "", "drivewire=off\ndw_host=my pc\n", "drivewire=on\n", "drivewire=on\ndw_host=\n",
        "drivewire=on\ndw_host=my pc\n", "drivewire=on\ndw_host=my pc\ndw_port=0\n", "drivewire=on\ndw_host=pc\ndw_port=0\n",
        "drivewire=on\ndw_host=pc\ndw_port=6800\n", "drivewire=on\ndw_port=abc\n", "drivewire=on\ndw_host=pc\ndw_host=my pc\n",
    };
    for (const char* t : texts) {
        NetDw d;
        netCfgDwFile(t, &f);
        TEST_ASSERT_TRUE_MESSAGE(netCfgDwCfg(f) == netCfgDw(t, &d), t ? t : "(null)");
        if (netCfgDwCfg(f) == DwCfg::Ok) TEST_ASSERT_EQUAL_STRING(d.host, f.dw.host);
        TEST_ASSERT_EQUAL_UINT(d.port, f.dw.port);
    }
}

void test_menu_route_text_entry_and_the_key_mapper()
{
    using emu::MenuRoute;
    using emu::menuRoute;
    // Text: every press and repeat, Esc and Enter too, but F3.
    TEST_ASSERT_TRUE(menuRoute(true, false, true, false, false, false) == MenuRoute::Text);
    TEST_ASSERT_TRUE(menuRoute(false, false, true, false, false, false) == MenuRoute::Text);
    TEST_ASSERT_TRUE(menuRoute(true, false, true, false, true, false) == MenuRoute::Text);  // Esc
    TEST_ASSERT_TRUE(menuRoute(true, false, true, false, true, true) == MenuRoute::Menu);   // F3
    // Raw: first presses only, not the menu's own keys; a held captured key goes nowhere.
    TEST_ASSERT_TRUE(menuRoute(true, false, false, true, false, false) == MenuRoute::Raw);
    TEST_ASSERT_TRUE(menuRoute(false, false, false, true, false, false) == MenuRoute::Drop);
    TEST_ASSERT_TRUE(menuRoute(false, true, false, true, false, false) == MenuRoute::Drop);
    TEST_ASSERT_TRUE(menuRoute(true, false, false, true, true, false) == MenuRoute::Menu);
    TEST_ASSERT_TRUE(menuRoute(false, true, false, false, false, false) == MenuRoute::Drop);  // after Capture
    // Elsewhere: the menu, repeats included (the model drops what it doesn't repeat).
    TEST_ASSERT_TRUE(menuRoute(true, false, false, false, false, false) == MenuRoute::Menu);
    TEST_ASSERT_TRUE(menuRoute(false, false, false, false, false, false) == MenuRoute::Menu);

    // The Key Mapper with the routing: a held Down captured raw leaves ConfirmMap on No.
    MenuModel m;
    emu::KeyRemap remap;
    emu::RawHold hold;
    openKeyMapper(m, remap);
    goToKey(m, "@");
    m.key(MenuKey::Enter, true);
    const uint16_t id = 0x72;
    auto press = [&](bool first, MenuKey mk) {
        const bool own = mk == MenuKey::Esc || mk == MenuKey::Del || mk == MenuKey::F3;
        switch (menuRoute(first, hold.holds(id), m.wantsText(), m.wantsRawKey(), own, mk == MenuKey::F3)) {
        case MenuRoute::Raw: hold.press(id); m.rawKey(id, 40, true, "DOWN", "DOWN"); break;
        case MenuRoute::Menu: m.key(mk, first); break;
        default: break;
        }
    };
    press(true, MenuKey::Down);
    TEST_ASSERT_TRUE(m.kmPopup() == KmPopup::ConfirmMap);
    for (int i = 0; i < 5; i++) press(false, MenuKey::Down);
    TEST_ASSERT_EQUAL_INT(0, m.kmPopupCursor());
    // And on the WiFi screen a held character types again, never marked in RawHold.
    MenuModel w;
    openWifiScreen(w);
    scanTo(w);
    w.key(MenuKey::Enter, true);
    emu::RawHold none;
    for (int i = 0; i < 4; i++) {
        const MenuRoute r = menuRoute(i == 0, none.holds(0x1C), w.wantsText(), w.wantsRawKey(), false, false);
        TEST_ASSERT_TRUE(r == MenuRoute::Text);
        w.textKey(TextKey::Char, 'a', i == 0);
    }
    TEST_ASSERT_EQUAL_STRING("aaaa", w.wifiText());
    TEST_ASSERT_FALSE(none.holds(0x1C));
}

void test_wifi_link_stop_and_its_leave_event()
{
    WifiLink l;
    l.connecting();
    l.gotIp(kIp, 100);
    l.stop(150);
    TEST_ASSERT_TRUE(l.state() == WifiState::Stopped);
    TEST_ASSERT_EQUAL_STRING("Disconnected", wifiText(l).c_str());
    TEST_ASSERT_TRUE(l.leavePending());
    // Disconnect, then Connect at once: the leave event lands on the new try and is not a failure.
    l.stop(150);
    TEST_ASSERT_TRUE(l.leavePending());
    l.userConnect();
    l.disconnected(WifiLink::kReasonLeave, 200);
    TEST_ASSERT_TRUE(l.state() == WifiState::Connecting);
    TEST_ASSERT_FALSE(l.leavePending());
    // A real failure after it still retries, from 1 s.
    l.disconnected(201, 300);
    TEST_ASSERT_TRUE(l.state() == WifiState::Failed);
    TEST_ASSERT_TRUE(l.retrying());
    TEST_ASSERT_EQUAL_UINT32(1000, l.lastRetryDelayMs());
    // Stopped: no retries, events and IPs ignored.
    l.stop(350);
    TEST_ASSERT_FALSE(l.leavePending());        // it was not associated
    TEST_ASSERT_FALSE(l.retryDue(100000));
    l.disconnected(2, 400);
    l.gotIp(kIp, 500);
    TEST_ASSERT_TRUE(l.state() == WifiState::Stopped);
    // A connect from the menu from NoConfig; an IP clears a leave never seen.
    WifiLink n;
    n.noConfig(false);
    n.stop(5);
    TEST_ASSERT_FALSE(n.leavePending());
    n.userConnect();
    n.stop(5);
    TEST_ASSERT_TRUE(n.leavePending());
    n.userConnect();
    n.gotIp(kIp, 10);
    TEST_ASSERT_TRUE(n.state() == WifiState::Connected);
    TEST_ASSERT_FALSE(n.leavePending());
    char st[24];
    n.stateText(st, sizeof st);
    TEST_ASSERT_EQUAL_STRING("Connected", st);
    TEST_ASSERT_EQUAL_STRING("192.168.1.50", wifiText(n).c_str());
}

// The ignore-once of the leave event lasts kLeaveWaitMs: past it a reason 8 is a failure.
void test_wifi_link_leave_event_expires()
{
    WifiLink l;
    l.connecting();
    l.stop(1000);                                   // was trying: a leave may come
    TEST_ASSERT_TRUE(l.leavePending());
    l.userConnect();
    l.disconnected(WifiLink::kReasonLeave, 1000 + WifiLink::kLeaveWaitMs - 1);     // just in time
    TEST_ASSERT_TRUE(l.state() == WifiState::Connecting);
    // A leave that never came: the next reason 8, later, fails and retries.
    l.stop(5000);
    l.userConnect();
    l.disconnected(WifiLink::kReasonLeave, 5000 + WifiLink::kLeaveWaitMs);
    TEST_ASSERT_TRUE(l.state() == WifiState::Failed);
    TEST_ASSERT_TRUE(l.retrying());
    TEST_ASSERT_EQUAL_UINT8(WifiLink::kReasonLeave, l.reason());
    TEST_ASSERT_FALSE(l.leavePending());
    // Across the millisecond wrap.
    WifiLink w;
    w.connecting();
    w.stop(0xFFFFFF00u);
    w.userConnect();
    w.disconnected(WifiLink::kReasonLeave, 0x100u);  // 512 ms later
    TEST_ASSERT_TRUE(w.state() == WifiState::Connecting);
}

// A canvas whose font 2 is 12 pixels a glyph: the field drops characters to stay in its row.
struct WideCanvas : RecCanvas {
    int16_t textWidth(const char* s) const { return int16_t(strlen(s) * 12); }
};
void test_wifi_entry_field_stays_in_the_popup_with_wide_glyphs()
{
    MenuModel m;
    openWifiScreen(m);
    scanTo(m);
    m.key(MenuKey::Enter, true);
    type(m, std::string(50, 'W').c_str());
    WideCanvas wide;
    m.invalidate();
    m.render(wide);
    const Text* field = nullptr;
    for (const Text& t : wide.texts)
        if (t.s.size() > 1 && t.s.back() == '_') field = &t;
    TEST_ASSERT_NOT_NULL(field);
    TEST_ASSERT_TRUE(int(field->s.size()) * 12 <= UI_FIELD_TEXT_W);
    TEST_ASSERT_TRUE(field->x + int(field->s.size()) * 12 <= (W + UI_DLG_W) / 2 - 10);
    TEST_ASSERT_EQUAL_size_t(size_t(UI_FIELD_TEXT_W / 12), field->s.size());   // as many as fit
    // With the board's 8-pixel font all 39 and the cursor fit.
    render(m);
    TEST_ASSERT_TRUE(shown((std::string(39, 'W') + "_").c_str()));
}

// --- the DriveWire screen (Task 46) -------------------------------------------------------

static NetDw dwOf(const char* host, uint16_t port, bool romTimeout = false)
{
    NetDw d;
    memset(&d, 0, sizeof d);
    snprintf(d.host, sizeof d.host, "%s", host);
    d.port = port;
    d.romTimeout = romTimeout;
    return d;
}
// Setup -> DriveWire, with the file and this boot both at on, 10.0.0.9:65504.
static void openDwScreen(MenuModel& m)
{
    m.setNetwork(true, true);
    m.setDwSaved(true, dwOf("10.0.0.9", 65504));
    m.setDwRunning(true, dwOf("10.0.0.9", 65504));
    openNetworkRow(m, NetworkRow::DriveWire);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::DriveWire);
}
static void toDwRow(MenuModel& m, DwRow r)
{
    for (int i = 0; i < 4; i++) m.key(MenuKey::Up, true);
    for (int i = 0; i < int(r); i++) m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_INT(int(r), m.dwRow());
}

void test_netcfg_dw_saved_keeps_the_host_when_off()
{
    NetDwFile f;
    netCfgDwFile(nullptr, &f);
    TEST_ASSERT_FALSE(f.on);
    TEST_ASSERT_EQUAL_STRING("", f.dw.host);
    TEST_ASSERT_EQUAL_UINT(65504, f.dw.port);
    netCfgDwFile("drivewire=off\ndw_host=pc.lan\ndw_port=6800\ndw_rom=timeout\n", &f);
    TEST_ASSERT_FALSE(f.on);
    TEST_ASSERT_EQUAL_STRING("pc.lan", f.dw.host);
    TEST_ASSERT_EQUAL_UINT(6800, f.dw.port);
    TEST_ASSERT_TRUE(f.dw.romTimeout);
    netCfgDwFile("drivewire=on\n", &f);
    TEST_ASSERT_TRUE(f.on);
    TEST_ASSERT_EQUAL_STRING("", f.dw.host);
    // A bad host is not shown as saved, but as bad.
    netCfgDwFile("drivewire=on\ndw_host=my pc\n", &f);
    TEST_ASSERT_TRUE(f.on);
    TEST_ASSERT_EQUAL_STRING("", f.dw.host);
    TEST_ASSERT_EQUAL_STRING("my pc", f.badHost);
    // The screen's checks are the file's.
    TEST_ASSERT_TRUE(netCfgDwHostOk(""));
    TEST_ASSERT_TRUE(netCfgDwHostOk("192.168.8.137"));
    TEST_ASSERT_TRUE(netCfgDwHostOk(std::string(63, 'h').c_str()));
    TEST_ASSERT_FALSE(netCfgDwHostOk(std::string(64, 'h').c_str()));
    TEST_ASSERT_FALSE(netCfgDwHostOk("my pc"));
    TEST_ASSERT_FALSE(netCfgDwHostOk("a:1"));
    uint16_t p = 0;
    TEST_ASSERT_TRUE(netCfgDwPortParse("65504", &p));
    TEST_ASSERT_EQUAL_UINT(65504, p);
    TEST_ASSERT_TRUE(netCfgDwPortParse("1", &p));
    TEST_ASSERT_TRUE(netCfgDwPortParse("65535", &p));
    for (const char* bad : {"", "0", "65536", "70000", "123456", "6a"}) TEST_ASSERT_FALSE_MESSAGE(netCfgDwPortParse(bad, &p), bad);
}

void test_setup_reaches_the_drivewire_row_and_its_values()
{
    MenuModel m;
    m.setNetwork(true, true);
    m.setDwSaved(false, dwOf("10.0.0.9", 65504));
    openNetworkRow(m, NetworkRow::DriveWire);
    TEST_ASSERT_EQUAL_INT(int(NetworkRow::Wifi) + 1, int(NetworkRow::DriveWire));
    render(m);
    TEST_ASSERT_TRUE(highlighted("DriveWire"));
    // On its row: the WiFi and Debug rows show Off too.
    auto valueOnRow = [&](const char* v) { return onRow(v, m.rowY(int(NetworkRow::DriveWire))); };
    TEST_ASSERT_TRUE(valueOnRow("Off"));
    // Left and Right do nothing on it; a new saved value repaints the row alone.
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Network);
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setDwSaved(true, dwOf("10.0.0.9", 65504));
    renderChanges(m);
    assertChangesOnlyIn({r4(ui_row_rect(m.rowY(int(NetworkRow::DriveWire))))}, "dw row");
    TEST_ASSERT_TRUE(valueOnRow("On"));
    m.setDwSaved(true, dwOf("", 65504));
    renderChanges(m);
    TEST_ASSERT_TRUE(valueOnRow("On (no host)"));
    // Network Off saved for the next boot: DriveWire won't run, whatever the host.
    m.setNetwork(false, true);
    renderChanges(m);
    TEST_ASSERT_TRUE(valueOnRow("On (Network Off)"));
    m.setDwSaved(true, dwOf("pc", 65504));
    renderChanges(m);
    TEST_ASSERT_TRUE(valueOnRow("On (Network Off)"));
    // Enter opens the screen; Esc comes back to the row.
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::DriveWire);
    TEST_ASSERT_EQUAL_INT(0, m.dwRow());
    render(m);
    TEST_ASSERT_TRUE(shown("Restart now"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Network);
    TEST_ASSERT_EQUAL_INT(int(NetworkRow::DriveWire), m.row());
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
    TEST_ASSERT_EQUAL_INT(int(MenuTile::Network), m.tile());
}

void test_dw_screen_rows_and_toggle()
{
    MenuModel m;
    openDwScreen(m);
    render(m);
    TEST_ASSERT_TRUE(highlighted("DriveWire"));
    TEST_ASSERT_TRUE(shown("10.0.0.9"));
    TEST_ASSERT_TRUE(shown("65504"));
    // The arrows don't wrap.
    m.key(MenuKey::Up, true);
    TEST_ASSERT_EQUAL_INT(0, m.dwRow());
    for (int i = 0; i < 6; i++) m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_INT(int(DwRow::Restart), m.dwRow());
    toDwRow(m, DwRow::Enable);
    // Enter, Left and Right toggle: the act, the value to save, the row as the file has it.
    bool on = true;
    NetDw d;
    for (MenuKey k : {MenuKey::Enter, MenuKey::Left, MenuKey::Right}) {
        TEST_ASSERT_TRUE(m.key(k, true) == MenuAct::DwToggle);
        m.dwPending(&on, &d);
        TEST_ASSERT_FALSE(on);
        TEST_ASSERT_EQUAL_STRING("10.0.0.9", d.host);
        TEST_ASSERT_EQUAL_UINT(65504, d.port);
        TEST_ASSERT_TRUE(m.dwSavedOn());            // not yet: the file is as it was
    }
    m.dwSaveResult(true);
    TEST_ASSERT_FALSE(m.dwSavedOn());
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("Off"));
    // A failed save keeps the old value and says so.
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::DwToggle);
    m.dwSaveResult(false);
    TEST_ASSERT_FALSE(m.dwSavedOn());
    renderChanges(m);
    TEST_ASSERT_TRUE(drawnAt("cannot write the card", UI_STATUS_Y));
    // The ROM variant goes back as the file had it (dw_rom stays file-only).
    m.setDwSaved(false, dwOf("10.0.0.9", 65504, true));
    m.key(MenuKey::Enter, true);
    m.dwPending(&on, &d);
    TEST_ASSERT_TRUE(on);
    TEST_ASSERT_TRUE(d.romTimeout);
}

void test_dw_server_entry_accept_cancel_reject()
{
    MenuModel m;
    openDwScreen(m);
    toDwRow(m, DwRow::Server);
    TEST_ASSERT_FALSE(m.wantsText());
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::None);    // Enter only
    TEST_ASSERT_FALSE(m.wantsText());
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.wantsText());
    TEST_ASSERT_TRUE(m.dwEditing() == DwEdit::Host);
    TEST_ASSERT_EQUAL_STRING("10.0.0.9", m.wifiText());               // prefilled
    render(m);
    TEST_ASSERT_TRUE(shown("10.0.0.9_"));
    // Esc cancels: nothing saved, the screen repainted.
    TEST_ASSERT_TRUE(m.textKey(TextKey::Esc, 27, true) == MenuAct::None);
    TEST_ASSERT_FALSE(m.wantsText());
    TEST_ASSERT_EQUAL_STRING("", m.wifiText());
    // A bad host: the reason on the status line, the entry stays, nothing saved.
    m.key(MenuKey::Enter, true);
    for (int i = 0; i < 8; i++) m.textKey(TextKey::Backspace, 8, true);
    TEST_ASSERT_EQUAL_STRING("", m.wifiText());
    type(m, "my pc");
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.wantsText());
    render(m);
    TEST_ASSERT_TRUE(drawnAt("Host: letters, digits, . and - only", UI_STATUS_Y));
    // At most 63 characters go in.
    for (int i = 0; i < 5; i++) m.textKey(TextKey::Backspace, 8, true);
    type(m, std::string(70, 'h').c_str());
    TEST_ASSERT_EQUAL_size_t(kDwHostMax, strlen(m.wifiText()));
    for (int i = 0; i < 70; i++) m.textKey(TextKey::Backspace, 8, false);   // repeats too
    // A good one: DwSave with the new host, and the old port.
    type(m, "pc-1.lan");
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, false) == MenuAct::None);  // a repeat: no
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::DwSave);
    TEST_ASSERT_FALSE(m.wantsText());
    bool on = false;
    NetDw d;
    m.dwPending(&on, &d);
    TEST_ASSERT_TRUE(on);
    TEST_ASSERT_EQUAL_STRING("pc-1.lan", d.host);
    TEST_ASSERT_EQUAL_UINT(65504, d.port);
    m.dwSaveResult(true);
    render(m);
    TEST_ASSERT_TRUE(shown("pc-1.lan"));
    TEST_ASSERT_FALSE(drawnAt("Host: letters, digits, . and - only", UI_STATUS_Y));
    // An empty host is allowed: the row says none.
    m.key(MenuKey::Enter, true);
    for (int i = 0; i < 8; i++) m.textKey(TextKey::Backspace, 8, true);
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::DwSave);
    m.dwPending(&on, &d);
    TEST_ASSERT_EQUAL_STRING("", d.host);
    m.dwSaveResult(true);
    render(m);
    TEST_ASSERT_TRUE(shown("none"));
    // A failed save: the old host stays.
    m.key(MenuKey::Enter, true);
    type(m, "x");
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::DwSave);
    m.dwSaveResult(false);
    render(m);
    TEST_ASSERT_TRUE(shown("none"));
    TEST_ASSERT_TRUE(drawnAt("cannot write the card", UI_STATUS_Y));
}

void test_dw_port_entry_digits_only_and_range()
{
    MenuModel m;
    openDwScreen(m);
    toDwRow(m, DwRow::Port);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.dwEditing() == DwEdit::Port);
    TEST_ASSERT_EQUAL_STRING("65504", m.wifiText());
    for (int i = 0; i < 5; i++) m.textKey(TextKey::Backspace, 8, true);
    type(m, "7a0 .000");                    // digits only, 5 at most
    TEST_ASSERT_EQUAL_STRING("70000", m.wifiText());
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(drawnAt("Port: a number from 1 to 65535", UI_STATUS_Y));
    for (int i = 0; i < 5; i++) m.textKey(TextKey::Backspace, 8, true);
    type(m, "0");
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::None);
    m.textKey(TextKey::Backspace, 8, true);
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::None);     // empty
    TEST_ASSERT_TRUE(m.wantsText());
    type(m, "6800");
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::DwSave);
    bool on = false;
    NetDw d;
    m.dwPending(&on, &d);
    TEST_ASSERT_TRUE(on);
    TEST_ASSERT_EQUAL_STRING("10.0.0.9", d.host);
    TEST_ASSERT_EQUAL_UINT(6800, d.port);
    m.dwSaveResult(true);
    render(m);
    TEST_ASSERT_TRUE(shown("6800"));
    // Esc cancels.
    m.key(MenuKey::Enter, true);
    type(m, "1");
    TEST_ASSERT_TRUE(m.textKey(TextKey::Esc, 27, true) == MenuAct::None);
    TEST_ASSERT_FALSE(m.wantsText());
    render(m);
    TEST_ASSERT_TRUE(shown("6800"));
    // F3 closes from the entry; the next open has no entry.
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::F3, true) == MenuAct::Close);
    m.reopen();
    TEST_ASSERT_FALSE(m.wantsText());
    TEST_ASSERT_TRUE(m.dwEditing() == DwEdit::None);
}

// Task 50: the restart mark compares both sides through the same check: a file bad at boot
// and still bad is no restart; fixing it is.
void test_dw_restart_mark_with_a_bad_file()
{
    MenuModel m;
    NetDwFile boot, saved;
    // drivewire=on, a good host, a bad port: no mark at boot.
    netCfgDwFile("drivewire=on\ndw_host=pc\ndw_port=0\n", &boot);
    m.setDwRunning(boot);
    m.setDwSaved(boot);
    TEST_ASSERT_FALSE(m.dwNeedsRestart());
    // Still bad after a toggle there and back (the file's bad line kept): no mark.
    netCfgDwFile("dw_host=pc\ndw_port=0\ndrivewire=on\n", &saved);
    m.setDwSaved(saved);
    TEST_ASSERT_FALSE(m.dwNeedsRestart());
    // The port fixed: DriveWire would now run.
    netCfgDwFile("drivewire=on\ndw_host=pc\ndw_port=6800\n", &saved);
    m.setDwSaved(saved);
    TEST_ASSERT_TRUE(m.dwNeedsRestart());
    // A bad host at boot, still bad (another port does not matter): no mark.
    netCfgDwFile("drivewire=on\ndw_host=my pc\n", &boot);
    m.setDwRunning(boot);
    netCfgDwFile("drivewire=on\ndw_host=my pc\ndw_port=6800\n", &saved);
    m.setDwSaved(saved);
    TEST_ASSERT_FALSE(m.dwNeedsRestart());
    // Fixed through the screen's own save: the mark.
    m.setNetwork(true, true);
    openNetworkRow(m, NetworkRow::DriveWire);
    m.key(MenuKey::Enter, true);
    toDwRow(m, DwRow::Server);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_EQUAL_STRING("", m.wifiText());         // a bad host is not offered back
    type(m, "pc");
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::DwSave);
    TEST_ASSERT_EQUAL_UINT8(kDwFieldHost, m.dwPendingFields());
    m.dwSaveResult(true);
    TEST_ASSERT_TRUE(m.dwNeedsRestart());
    // The ROM mode differs (only /api/bus writes dw_rom): the two files run differently.
    NetDwFile std_, tmo;
    netCfgDwFile("drivewire=on\ndw_host=pc\ndw_port=6800\ndw_rom=standard\n", &std_);
    netCfgDwFile("drivewire=on\ndw_host=pc\ndw_port=6800\ndw_rom=timeout\n", &tmo);
    TEST_ASSERT_FALSE(netCfgDwSameRun(std_, tmo));
    TEST_ASSERT_FALSE(netCfgDwSameRun(tmo, std_));
    TEST_ASSERT_TRUE(netCfgDwSameRun(tmo, tmo));
    m.setDwRunning(std_);
    m.setDwSaved(tmo);
    TEST_ASSERT_TRUE(m.dwNeedsRestart());
}

// Task 50: a bad saved host or port shows as "bad: <first 12 chars>", and a save of another
// field keeps it.
void test_dw_rows_show_bad_saved_values()
{
    MenuModel m;
    m.setNetwork(true, true);
    NetDwFile f;
    netCfgDwFile("drivewire=on\ndw_host=a host with spaces\ndw_port=70000\n", &f);
    m.setDwSaved(f);
    m.setDwRunning(f);
    openNetworkRow(m, NetworkRow::DriveWire);
    TEST_ASSERT_EQUAL_STRING("On (bad host)", rowValue(m, int(NetworkRow::DriveWire), "DriveWire").c_str());
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::DriveWire);
    render(m);
    TEST_ASSERT_TRUE(shown("bad: a host with "));
    TEST_ASSERT_TRUE(shown("bad: 70000"));
    // Each save says which field: the toggle On, the port Port.
    toDwRow(m, DwRow::Enable);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::DwToggle);
    TEST_ASSERT_EQUAL_UINT8(kDwFieldOn, m.dwPendingFields());
    m.dwSaveResult(true);
    render(m);
    TEST_ASSERT_TRUE(shown("bad: a host with "));
    TEST_ASSERT_TRUE(shown("bad: 70000"));
    toDwRow(m, DwRow::Port);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_EQUAL_STRING("", m.wifiText());         // a bad port is not offered back
    type(m, "6800");
    TEST_ASSERT_TRUE(m.textKey(TextKey::Enter, 13, true) == MenuAct::DwSave);
    TEST_ASSERT_EQUAL_UINT8(kDwFieldPort, m.dwPendingFields());
    m.dwSaveResult(true);
    render(m);
    TEST_ASSERT_TRUE(shown("bad: a host with "));
    TEST_ASSERT_TRUE(shown("6800"));
    TEST_ASSERT_FALSE(shown("bad: 70000"));
    // A bad port with a good host: the Network row says so.
    netCfgDwFile("drivewire=on\ndw_host=pc\ndw_port=x\n", &f);
    m.setDwSaved(f);
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_EQUAL_STRING("On (bad port)", rowValue(m, int(NetworkRow::DriveWire), "DriveWire").c_str());
}

void test_dw_restart_to_apply_only_when_saved_differs()
{
    MenuModel m;
    openDwScreen(m);
    m.setDwPanel("Connected 10.0.0.9:65504", 1234, 5678);
    render(m);
    TEST_ASSERT_TRUE(shown("Connected 10.0.0.9:65504"));
    TEST_ASSERT_TRUE(shown("1234 to the server, 5678 from it"));
    TEST_ASSERT_FALSE(shown("Restart to apply"));
    TEST_ASSERT_FALSE(m.dwNeedsRestart());
    const Text* t = find("1234 to the server, 5678 from it");
    TEST_ASSERT_TRUE(t->y + 8 <= WIFI_PANEL_Y + WIFI_PANEL_H);
    // Another port saved: the panel alone repaints.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setDwSaved(true, dwOf("10.0.0.9", 6800));
    TEST_ASSERT_TRUE(m.dwNeedsRestart());
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("Restart to apply"));
    const Text* r = find("Restart to apply");
    TEST_ASSERT_TRUE(r->y + 8 <= WIFI_PANEL_Y + WIFI_PANEL_H);
    // Back as it runs: gone.
    m.setDwSaved(true, dwOf("10.0.0.9", 65504));
    TEST_ASSERT_FALSE(m.dwNeedsRestart());
    m.setDwSaved(true, dwOf("pc", 65504));
    TEST_ASSERT_TRUE(m.dwNeedsRestart());
    m.setDwSaved(false, dwOf("10.0.0.9", 65504));
    TEST_ASSERT_TRUE(m.dwNeedsRestart());
    // Off both ways: the host and port don't matter.
    m.setDwRunning(false, dwOf("", 65504));
    TEST_ASSERT_FALSE(m.dwNeedsRestart());
    m.setDwSaved(false, dwOf("other", 1));
    TEST_ASSERT_FALSE(m.dwNeedsRestart());
    // The panel's text unchanged: nothing paints.
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_FALSE(m.setDwPanel("Connected 10.0.0.9:65504", 1234, 5678));
    renderChanges(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(m.setDwPanel("Off", 1234, 5679));
    renderChanges(m);
    assertChangesOnlyIn({{UI_ROW_X, WIFI_PANEL_Y, UI_ROW_W, WIFI_PANEL_H}}, "panel");
    // The rows fit above the status line.
    TEST_ASSERT_TRUE(ui_row_y(int(DwRow::Count), WIFI_LIST_Y) <= ui_status_line_rect().y);
    render(m);
    const Text* last = find("Restart now");
    TEST_ASSERT_NOT_NULL(last);
    TEST_ASSERT_EQUAL_INT(ui_row_y(3, WIFI_LIST_Y) + 1, last->y);
}

void test_dw_restart_now_asks_first()
{
    MenuModel m;
    openDwScreen(m);
    toDwRow(m, DwRow::Restart);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::None);
    TEST_ASSERT_FALSE(m.dwConfirming());
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.dwConfirming());
    TEST_ASSERT_EQUAL_INT(0, m.dwPopupCursor());        // No first
    render(m);
    TEST_ASSERT_TRUE(shown("Restart the board?"));
    TEST_ASSERT_TRUE(highlighted("No"));
    // No goes back.
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_FALSE(m.dwConfirming());
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::DriveWire);
    render(m);
    TEST_ASSERT_FALSE(shown("Restart the board?"));
    // Esc too, from Yes.
    m.key(MenuKey::Enter, true);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_FALSE(m.dwConfirming());
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::DriveWire);
    // Yes: the restart act.
    m.key(MenuKey::Enter, true);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_INT(1, m.dwPopupCursor());
    render(m);
    TEST_ASSERT_TRUE(highlighted("Yes"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::DwRestart);
}

void test_every_dw_view_paints_inside_the_box()
{
    g_nonMidnight = 0;
    for (int s = 0; s < 4; s++) {
        memset(g_fb, kUntouched, sizeof g_fb);
        MenuModel m;
        openDwScreen(m);
        m.setDwSaved(true, dwOf(std::string(63, 'h').c_str(), 65535));
        m.setDwPanel(std::string(63, 'x').c_str(), 4294967295u, 4294967295u);
        m.setStatus(std::string(60, 'S').c_str());
        switch (s) {
        case 1: toDwRow(m, DwRow::Server); m.key(MenuKey::Enter, true); break;
        case 2: toDwRow(m, DwRow::Port); m.key(MenuKey::Enter, true); break;
        case 3: toDwRow(m, DwRow::Restart); m.key(MenuKey::Enter, true); break;
        default: break;
        }
        render(m);
        assertPaintedInside(m, ("dw " + std::to_string(s)).c_str());
        if (s > 0) assertDialogClean(m, ("dw " + std::to_string(s)).c_str());
        if (s == 0) {
            const Text* bytes = find("4294967295 to the server, 4294967295 from it");
            TEST_ASSERT_NOT_NULL(bytes);
            TEST_ASSERT_TRUE(bytes->x + g_canvas.textWidth(bytes->s.c_str()) <= UI_ROW_X + UI_ROW_W - 1);
            // The longest link line fits the panel (cut with a ~ if it would not).
            const Text* link = find("xxxxxxxxxx");
            TEST_ASSERT_NOT_NULL(link);
            TEST_ASSERT_TRUE(link->x + g_canvas.textWidth(link->s.c_str()) <= UI_ROW_X + UI_ROW_W - 1);
        }
    }
    TEST_ASSERT_EQUAL_MESSAGE(0, g_nonMidnight, "a colour that is not a Midnight base colour");
}

// --- the Debug screen (Task 54, sv_debug.cpp) ------------------------------------

void test_menu_key_hex_digits()
{
    const MenuKey keys[16] = {MenuKey::Key0, MenuKey::Key1, MenuKey::Key2, MenuKey::Key3, MenuKey::Key4, MenuKey::Key5,
                              MenuKey::Key6, MenuKey::Key7, MenuKey::Key8, MenuKey::Key9, MenuKey::KeyA, MenuKey::KeyB,
                              MenuKey::KeyC, MenuKey::KeyD, MenuKey::KeyE, MenuKey::KeyF};
    for (int i = 0; i < 16; i++) TEST_ASSERT_EQUAL_INT(i, menuKeyHex(keys[i]));
    for (MenuKey k : {MenuKey::None, MenuKey::Up, MenuKey::Enter, MenuKey::KeyT, MenuKey::KeyR, MenuKey::Esc})
        TEST_ASSERT_EQUAL_INT(-1, menuKeyHex(k));
}
// sv_debug_on_key's rolling entry: four digits set the address, a fifth rolls the first out.
void test_debug_address_rolls_in()
{
    uint16_t a = 0x1234;
    for (int d : {0xC, 0, 0, 0}) a = dbgRollAddr(a, d);
    TEST_ASSERT_EQUAL_HEX16(0xC000, a);
    a = dbgRollAddr(a, 0xF);
    TEST_ASSERT_EQUAL_HEX16(0x000F, a);
    TEST_ASSERT_EQUAL_HEX16(0xFFF0, dbgRollAddr(0xFFFF, 0));
}
void test_debug_row_and_line_formats()
{
    uint8_t b[16];
    for (int i = 0; i < 16; i++) b[i] = uint8_t(i == 1 ? 'A' : i == 15 ? 0x7F : i);
    char row[64];
    TEST_ASSERT_EQUAL_INT(kDbgRowChars - 1, dbgScreenRow(row, sizeof row, 0xC000, b, 0));   // no trailing blank
    TEST_ASSERT_EQUAL_STRING("C000: 00 41 02 03 04 05 06 07  08 09 0A 0B 0C 0D 0E 7F", row);
    dbgScreenRow(row, sizeof row, 0xFF00, b, 0xFFFF);
    TEST_ASSERT_EQUAL_STRING("FF00: -- -- -- -- -- -- -- --  -- -- -- -- -- -- -- --", row);
    dbgScreenRow(row, sizeof row, 0xFFD0, b, 0x0003);
    TEST_ASSERT_EQUAL_STRING("FFD0: -- -- 02 03 04 05 06 07  08 09 0A 0B 0C 0D 0E 7F", row);

    char line[kDbgLineMax];
    int n = dbgHexLine(line, 0xC000, b, 0, 4);
    TEST_ASSERT_EQUAL_STRING("C000: 00 41 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 7F |.A..............|\n", line);
    TEST_ASSERT_EQUAL_INT(int(strlen(line)), n);
    dbgHexLine(line, 0x1FFF0, b, 0x8001, 5);
    TEST_ASSERT_EQUAL_STRING("1FFF0: -- 41 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E -- |.A..............|\n", line);
    n = dbgHexLine(line, 0x1FFFF0, b, 0, 6);
    TEST_ASSERT_EQUAL_INT(6 + 2 + 48 + 18 + 1, n);
    TEST_ASSERT_TRUE(n < kDbgLineMax);
    TEST_ASSERT_EQUAL_INT(4, dbgRamDigits(0x10000));
    TEST_ASSERT_EQUAL_INT(5, dbgRamDigits(512 * 1024));
    TEST_ASSERT_EQUAL_INT(6, dbgRamDigits(2048 * 1024));
}
static DebugState sampleState(bool hd6309)
{
    DebugState s;
    s.hd6309 = hd6309;
    s.r.pc = 0xA1B2;
    s.r.s = 0x3FF0;
    s.r.u = 0x1234;
    s.r.x = 0x0400;
    s.r.y = 0x0E00;
    s.r.a = 0x12;
    s.r.b = 0x34;
    s.r.dp = 0x20;
    s.r.cc = 0x94;      // E, I, Z
    s.r.w = 0xBEEF;
    s.r.v = 0xCAFE;
    s.r.md = 0x01;
    for (int i = 0; i < 16; i++) {
        s.gime[i] = uint8_t(0x90 + i);
        s.mmu[i] = uint8_t(0x30 + i);
    }
    s.gime[0] = 0x4C;   // MMU on
    s.gime[1] = 0x01;   // task 1
    s.gime[13] = 0xD8;
    s.gime[14] = 0x01;
    s.cycles = 123456789;
    return s;
}
void test_debug_status_lines()
{
    char l[kDbgCols + 8];
    const DebugState m = sampleState(false), h = sampleState(true);
    dbgStatusLine(m, kDbgStatusHeadCpu, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING("CPU Registers (MC6809)", l);
    dbgStatusLine(m, kDbgStatusPc, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING("PC=A1B2  S=3FF0  U=1234", l);
    dbgStatusLine(m, kDbgStatusX, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING(" X=0400  Y=0E00  A=12  B=34", l);
    dbgStatusLine(m, kDbgStatusCc, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING("DP=20  CC=94 [E--I-Z--]", l);
    // The HD6309's W, V and MD at the end of the same three lines.
    dbgStatusLine(h, kDbgStatusHeadCpu, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING("CPU Registers (HD6309)", l);
    dbgStatusLine(h, kDbgStatusPc, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING("PC=A1B2  S=3FF0  U=1234  W=BEEF", l);
    dbgStatusLine(h, kDbgStatusX, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING(" X=0400  Y=0E00  A=12  B=34  V=CAFE", l);
    dbgStatusLine(h, kDbgStatusCc, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING("DP=20  CC=94 [E--I-Z--]  MD=01 native", l);
    dbgStatusLine(m, kDbgStatusCycles, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING("Cycles=123456789", l);
    dbgStatusLine(m, kDbgStatusFf90, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING("FF90: 4C 01 92 93 94 95 96 97  98 99 9A 9B 9C D8 01 9F", l);
    dbgStatusLine(m, kDbgStatusMode, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING("MMU On  Task 1  VMODE=98  VRES=99  VOFF=6C008", l);
    dbgStatusLine(m, kDbgStatusTask0, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING("Task 0 FFA0: 30 31 32 33 34 35 36 37", l);
    dbgStatusLine(m, kDbgStatusTask1, l, sizeof l);
    TEST_ASSERT_EQUAL_STRING("Task 1 FFA8: 38 39 3A 3B 3C 3D 3E 3F  <", l);
    for (int i = 0; i < kDbgStatusLines; i++) {
        dbgStatusLine(h, i, l, sizeof l);
        TEST_ASSERT_TRUE(strlen(l) <= size_t(kDbgCols));
    }
}
void test_debug_dump_names()
{
    std::vector<std::string> taken;
    auto exists = [&](const char* f) { return std::find(taken.begin(), taken.end(), f) != taken.end(); };
    char name[kDbgDumpNameSize];
    TEST_ASSERT_TRUE(dbgDumpName(exists, name));
    TEST_ASSERT_EQUAL_STRING("DUMP001", name);
    taken = {"DUMP001-RAM.txt", "DUMP002-CPU.txt"};     // a dump cancelled after its CPU file
    TEST_ASSERT_TRUE(dbgDumpName(exists, name));
    TEST_ASSERT_EQUAL_STRING("DUMP003", name);
    TEST_ASSERT_FALSE(dbgDumpName([](const char*) { return true; }, name));
    TEST_ASSERT_EQUAL_STRING("", name);
}
static std::string slurp(const std::string& p)
{
    std::string out;
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return "<none>";
    char b[512];
    size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0) out.append(b, n);
    fclose(f);
    return out;
}
static bool fileThere(const std::string& p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}
// Written through the small buffer, renamed when whole; abandoned or failed, no file stays.
void test_hex_dump_file_commit_and_abandon()
{
    const std::string tmp = std::string(g_root) + "/D-RAM.tmp", fin = std::string(g_root) + "/D-RAM.txt";
    uint8_t mem[64];
    for (int i = 0; i < 64; i++) mem[i] = uint8_t(0x40 + i);
    char buf[100];      // a line and a bit: flushes on every second line
    {
        HexDumpFile f;
        TEST_ASSERT_TRUE(f.open(tmp.c_str(), buf, sizeof buf));
        const uint16_t unread[4] = {0, 0, 0x0001, 0};
        TEST_ASSERT_TRUE(f.lines(0x7FFC0, mem, unread, 64, 5));
        TEST_ASSERT_EQUAL_UINT64(4 * 74, f.size());
        TEST_ASSERT_TRUE(f.commit(tmp.c_str(), fin.c_str()));
    }
    TEST_ASSERT_FALSE(fileThere(tmp));
    const std::string text = slurp(fin);
    TEST_ASSERT_EQUAL_INT(4 * 74, int(text.size()));
    char want[kDbgLineMax];
    dbgHexLine(want, 0x7FFC0, mem, 0, 5);
    TEST_ASSERT_EQUAL_STRING(want, text.substr(0, 74).c_str());
    dbgHexLine(want, 0x7FFE0, mem + 32, 1, 5);
    TEST_ASSERT_EQUAL_STRING(want, text.substr(148, 74).c_str());
    {
        HexDumpFile f;
        TEST_ASSERT_TRUE(f.open(tmp.c_str(), buf, sizeof buf));
        TEST_ASSERT_TRUE(f.lines(0, mem, nullptr, 64, 4));
        f.abandon(tmp.c_str());
    }
    TEST_ASSERT_FALSE(fileThere(tmp));
    // The rename fails (a folder is in the way): the temporary file goes too.
    const std::string dir = std::string(g_root) + "/D-CPU.txt";
    mkdir(dir.c_str(), 0700);
    {
        HexDumpFile f;
        TEST_ASSERT_TRUE(f.open(tmp.c_str(), buf, sizeof buf));
        TEST_ASSERT_TRUE(f.lines(0, mem, nullptr, 64, 4));
        TEST_ASSERT_FALSE(f.commit(tmp.c_str(), dir.c_str()));
    }
    TEST_ASSERT_FALSE(fileThere(tmp));
    // No file to write to: nothing written, and it says so.
    HexDumpFile f;
    TEST_ASSERT_FALSE(f.open((std::string(g_root) + "/no/such/dir/x.tmp").c_str(), buf, sizeof buf));
    TEST_ASSERT_FALSE(f.lines(0, mem, nullptr, 16, 4));
}
// A hard reset during a dump cancels it: the file being written and a finished CPU file go.
void test_dump_reset_watch_and_discard()
{
    DbgResetWatch w;
    w.start = 7;
    TEST_ASSERT_FALSE(w.hit(7, false));
    TEST_ASSERT_TRUE(w.hit(8, false));      // core 1 took a reset
    TEST_ASSERT_TRUE(w.hit(7, true));       // one asked for, not taken yet
    const std::string tmp = std::string(g_root) + "/R-RAM.tmp", cpu = std::string(g_root) + "/R-CPU.txt";
    FILE* c = fopen(cpu.c_str(), "wb");
    fputs("x", c);
    fclose(c);
    char buf[100];
    uint8_t mem[16] = {};
    HexDumpFile f;
    TEST_ASSERT_TRUE(f.open(tmp.c_str(), buf, sizeof buf));
    TEST_ASSERT_TRUE(f.lines(0, mem, nullptr, 16, 4));
    dbgDumpDiscard(f, tmp.c_str(), cpu.c_str());
    TEST_ASSERT_FALSE(fileThere(tmp));
    TEST_ASSERT_FALSE(fileThere(cpu));
    // In the CPU file: no finished file to remove.
    TEST_ASSERT_TRUE(f.open(tmp.c_str(), buf, sizeof buf));
    dbgDumpDiscard(f, tmp.c_str(), nullptr);
    TEST_ASSERT_FALSE(fileThere(tmp));
    // Cancelled with a reason shows it (every cancel removes the dump's files: dumpCancel in menu.cpp).
    MenuModel m;
    openTile(m, MenuTile::Debug);
    m.key(MenuKey::Left, true);
    DumpView v;
    v.phase = DumpPhase::Cancelled;
    snprintf(v.error, sizeof v.error, "machine reset");
    m.debug().setDump(v);
    render(m);
    TEST_ASSERT_TRUE(shown("Cancelled: machine reset"));
    TEST_ASSERT_TRUE(shown("Nothing was saved."));
}
// No card: the Dump page says so and Enter does nothing.
void test_dump_page_without_card()
{
    MenuModel m;
    openTile(m, MenuTile::Debug);
    m.key(MenuKey::Left, true);
    DumpView v;
    v.card = false;
    m.debug().setDump(v);
    render(m);
    TEST_ASSERT_TRUE(shown("No SD card"));
    TEST_ASSERT_FALSE(shown("[ENTER] Save"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    v.card = true;
    snprintf(v.name, sizeof v.name, "DUMP001");
    m.debug().setDump(v);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::DumpStart);
}
// A failed rename is told apart from a failed write.
void test_hex_dump_file_rename_failure_flag()
{
    const std::string tmp = std::string(g_root) + "/F-RAM.tmp", dir = std::string(g_root) + "/F-DIR.txt";
    mkdir(dir.c_str(), 0700);
    char buf[100];
    uint8_t mem[16] = {};
    HexDumpFile f;
    TEST_ASSERT_TRUE(f.open(tmp.c_str(), buf, sizeof buf));
    TEST_ASSERT_TRUE(f.lines(0, mem, nullptr, 16, 4));
    TEST_ASSERT_FALSE(f.commit(tmp.c_str(), dir.c_str()));
    TEST_ASSERT_TRUE(f.renameFailed());
    const std::string ok = std::string(g_root) + "/F-OK.txt";
    TEST_ASSERT_TRUE(f.open(tmp.c_str(), buf, sizeof buf));
    TEST_ASSERT_TRUE(f.commit(tmp.c_str(), ok.c_str()));
    TEST_ASSERT_FALSE(f.renameFailed());
}
// The hex keys clear the status line on the Debug screen only.
void test_hex_keys_leave_status_outside_debug()
{
    MenuModel m;
    openTile(m, MenuTile::Disks);
    m.setStatus("Cannot write the disk: card full?");
    for (MenuKey k : {MenuKey::KeyA, MenuKey::Key5, MenuKey::KeyF})
        TEST_ASSERT_TRUE(m.key(k, true) == MenuAct::None);
    TEST_ASSERT_EQUAL_STRING("Cannot write the disk: card full?", m.statusText());
    m.key(MenuKey::Esc, true);
    openTile(m, MenuTile::Debug);
    m.setStatus("x");
    m.key(MenuKey::Right, true);
    m.key(MenuKey::KeyA, true);
    TEST_ASSERT_EQUAL_STRING("", m.statusText());
}
// From the Debug tile: Left/Right wrap over the three pages, Esc goes back to the tile.
void test_debug_pages_and_back()
{
    MenuModel m;
    openTile(m, MenuTile::Debug);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Debug);
    TEST_ASSERT_TRUE(m.debug().page() == DebugPage::Status);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::DebugRead);
    TEST_ASSERT_TRUE(m.debug().page() == DebugPage::Memory);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_TRUE(m.debug().page() == DebugPage::DumpRam);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_TRUE(m.debug().page() == DebugPage::Status);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::DebugRead);
    TEST_ASSERT_TRUE(m.debug().page() == DebugPage::DumpRam);
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
    TEST_ASSERT_EQUAL_INT(int(MenuTile::Debug), m.tile());
    // Back in: the page it was left on; Enter there is the dump's.
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.debug().page() == DebugPage::DumpRam);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::DumpStart);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::DebugPrint);     // Status: to Serial
    TEST_ASSERT_TRUE(m.key(MenuKey::Key5, true) == MenuAct::None);            // no address here
    TEST_ASSERT_TRUE(m.key(MenuKey::F3, true) == MenuAct::Close);
}
void test_debug_memory_page_address_keys()
{
    MenuModel m;
    openTile(m, MenuTile::Debug);
    m.key(MenuKey::Right, true);
    for (MenuKey k : {MenuKey::KeyC, MenuKey::Key0, MenuKey::Key0, MenuKey::Key0})
        TEST_ASSERT_TRUE(m.key(k, true) == MenuAct::DebugRead);
    TEST_ASSERT_EQUAL_HEX16(0xC000, m.debug().addr());
    TEST_ASSERT_TRUE(m.key(MenuKey::Key1, false) == MenuAct::None);  // a held digit types once
    TEST_ASSERT_EQUAL_HEX16(0xC000, m.debug().addr());
    m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_HEX16(0xC080, m.debug().addr());
    m.key(MenuKey::Down, false);                                    // held: scrolls on
    TEST_ASSERT_EQUAL_HEX16(0xC100, m.debug().addr());
    m.key(MenuKey::Up, true);
    m.key(MenuKey::Up, true);
    m.key(MenuKey::Up, true);
    TEST_ASSERT_EQUAL_HEX16(0xBF80, m.debug().addr());
    for (MenuKey k : {MenuKey::KeyF, MenuKey::KeyF, MenuKey::KeyC, MenuKey::Key0}) m.key(k, true);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_EQUAL_HEX16(0x00C0, m.debug().addr());             // wraps at the top of memory
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::DebugPrint);
}
// While a dump runs the page stays: Esc cancels it, the rest waits; F3 still closes.
void test_debug_keys_while_dumping()
{
    MenuModel m;
    openTile(m, MenuTile::Debug);
    m.key(MenuKey::Left, true);
    DumpView v;
    v.phase = DumpPhase::Running;
    m.debug().setDump(v);
    for (MenuKey k : {MenuKey::Left, MenuKey::Right, MenuKey::Enter, MenuKey::Up}) {
        TEST_ASSERT_TRUE(m.key(k, true) == MenuAct::None);
        TEST_ASSERT_TRUE(m.debug().page() == DebugPage::DumpRam);
    }
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::DumpCancel);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Debug);
    TEST_ASSERT_TRUE(m.key(MenuKey::F3, true) == MenuAct::Close);
    v.phase = DumpPhase::Cancelled;
    m.debug().setDump(v);
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
}
// The colours of a line, character by character.
void test_debug_line_classes()
{
    const auto classes = [](const char* s) {
        std::string out;
        uint8_t c[kDbgCols];
        const int n = int(strlen(s));
        dbgClassify(s, c, n);
        for (int i = 0; i < n; i++) out += s[i] == ' ' ? ' ' : c[i] == kDbgLabel ? 'L' : c[i] == kDbgMissing ? 'M' : 'V';
        return out;
    };
    TEST_ASSERT_EQUAL_STRING("LLLVVVV  LLVVVV", classes("PC=A1B2  S=3FF0").c_str());
    TEST_ASSERT_EQUAL_STRING(" LLVVVV", classes(" X=0400").c_str());
    TEST_ASSERT_EQUAL_STRING("LLLVV  LLLVV VVVVVVVVVV", classes("DP=20  CC=94 [E--I-Z--]").c_str());
    TEST_ASSERT_EQUAL_STRING("LLLLL VV VV  VV VV", classes("FF90: 4C 01  C8 01").c_str());
    TEST_ASSERT_EQUAL_STRING("LLL VV  LLLL V  LLLLLLVV", classes("MMU On  Task 1  VMODE=98").c_str());
    TEST_ASSERT_EQUAL_STRING("LLLL L LLLLL VV  V", classes("Task 1 FFA8: 38  <").c_str());
    TEST_ASSERT_EQUAL_STRING("LLLLL MM MM VV  MM", classes("FF00: -- -- 4C  --").c_str());
}
// The Memory page's table (Task 65c): the cell a byte's text is in, and what each pixel of the
// table may be.
static std::string textAt(menudraw::UiRect r)
{
    for (const Text& t : g_canvas.texts)
        if (t.x == r.x && t.y == r.y) return t.s;
    return "";
}
static uint16_t textFgAt(menudraw::UiRect r)
{
    for (const Text& t : g_canvas.texts)
        if (t.x == r.x && t.y == r.y) return t.fg;
    return kNoBg;
}
static bool inRect(int x, int y, const menudraw::UiRect& r) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }
// The Status page's tables (Task 65d): the cell of table tab, row row (-1: Cycles' row), column
// col; the text drawn exactly at a rect's corner.
static const DebugScreen::StCell& stCell(int tab, int row, int col)
{
    const DebugScreen::StCell* c = DebugScreen::stCells();
    for (int k = 0; k < DebugScreen::kStCells; k++)
        if (c[k].tab == tab && c[k].row == row && c[k].col == col) return c[k];
    TEST_FAIL_MESSAGE("no such cell");
    return c[0];
}
static const Text* textAtRect(menudraw::UiRect r)
{
    for (const Text& t : g_canvas.texts)
        if (t.x == r.x && t.y == r.y) return &t;
    return nullptr;
}
static std::string padTo(const char* s, int n) { return (s + std::string(n, ' ')).substr(0, size_t(n)); }
void test_debug_status_values()
{
    char v[24];
    const DebugState m = sampleState(false), h = sampleState(true);
    const std::pair<int, const char*> want[] = {
        {kDbgVPc, "A1B2"}, {kDbgVS, "3FF0"}, {kDbgVU, "1234"}, {kDbgVX, "0400"}, {kDbgVY, "0E00"}, {kDbgVDp, "20"},
        {kDbgVA, "12"}, {kDbgVB, "34"}, {kDbgVCc, "94 E--I-Z--"}, {kDbgVCycles, "123456789"}, {kDbgVMmu, "On"},
        {kDbgVTask, "1"}, {kDbgVVmode, "98"}, {kDbgVVres, "99"}, {kDbgVVoff, "6C008"}, {kDbgVGime, "4C"},
        {kDbgVGime + 15, "9F"}, {kDbgVBank, "30"}, {kDbgVBank + 15, "3F"}, {kDbgVTaskRow, " 0 FFA0"},
        {kDbgVTaskRow + 1, "\x10" "1 FFA8"}, {kDbgVW, ""}, {kDbgVV, ""}, {kDbgVMd, ""}};
    for (const auto& w : want) {
        dbgStatusValue(m, w.first, v, sizeof v);
        TEST_ASSERT_EQUAL_STRING(w.second, v);
    }
    dbgStatusValue(h, kDbgVW, v, sizeof v);
    TEST_ASSERT_EQUAL_STRING("BEEF", v);
    dbgStatusValue(h, kDbgVV, v, sizeof v);
    TEST_ASSERT_EQUAL_STRING("CAFE", v);
    dbgStatusValue(h, kDbgVMd, v, sizeof v);
    TEST_ASSERT_EQUAL_STRING("01 native", v);
    DebugState e = h;
    e.r.md = 0;
    e.gime[0] = 0;
    e.cycles = ~0ull;
    dbgStatusValue(e, kDbgVMd, v, sizeof v);
    TEST_ASSERT_EQUAL_STRING("00 emulation", v);
    dbgStatusValue(e, kDbgVMmu, v, sizeof v);
    TEST_ASSERT_EQUAL_STRING("Off", v);
    dbgStatusValue(e, kDbgVCycles, v, sizeof v);
    TEST_ASSERT_EQUAL_STRING("18446744073709551615", v);
    // Every value fits its cell; every cell is a label or a value.
    const DebugScreen::StCell* c = DebugScreen::stCells();
    for (int k = 0; k < DebugScreen::kStCells; k++) {
        TEST_ASSERT_TRUE((c[k].label != nullptr) != (c[k].value >= 0));
        if (c[k].label) TEST_ASSERT_TRUE(int(strlen(c[k].label)) <= c[k].chars);
        else {
            dbgStatusValue(e, c[k].value, v, sizeof v);
            TEST_ASSERT_TRUE(int(strlen(v)) <= c[k].chars);
            dbgStatusValue(h, c[k].value, v, sizeof v);
            TEST_ASSERT_TRUE(int(strlen(v)) <= c[k].chars);
        }
    }
}
// Every cell of the page on show: its text where it should be, labels dim, values text (or as
// fg says), inside its cell clear of the rules; and what each table's pixels are.
static void assertStatusPage(const DebugState& s)
{
    using D = DebugScreen;
    const bool hd = s.hd6309;
    const D::StCell* c = D::stCells();
    const uint8_t card = raw(theme().card), panel = raw(theme().panel), win = raw(theme().win);
    char v[24];
    for (int k = 0; k < D::kStCells; k++) {
        const UiRect r = D::stCellText(c[k], hd);
        const Text* t = textAtRect(r);
        if (!D::stCellShown(c[k], hd)) continue;      // the HD6309's row: Cycles' on an MC6809
        TEST_ASSERT_NOT_NULL(t);
        if (c[k].label) {
            TEST_ASSERT_EQUAL_STRING(padTo(c[k].label, c[k].chars).c_str(), t->s.c_str());
            TEST_ASSERT_EQUAL_UINT16(theme().dim, t->fg);
        } else {
            dbgStatusValue(s, c[k].value, v, sizeof v);
            TEST_ASSERT_EQUAL_STRING(padTo(v, c[k].chars).c_str(), t->s.c_str());
            const bool active = c[k].value >= kDbgVTaskRow && (s.gime[1] & 1) == c[k].value - kDbgVTaskRow;
            TEST_ASSERT_EQUAL_UINT16(c[k].value < kDbgVTaskRow || active ? theme().text : theme().dim, t->fg);
        }
        // Inside its cell: 3 px or more from each rule.
        const int row = D::stCellRow(c[k], hd);
        const int16_t* cols;
        uint32_t heavy;
        D::stCols(c[k].tab, row, hd, &cols, &heavy);
        const int l = D::stTabX(c[k].tab) + cols[c[k].col], rr = D::stTabX(c[k].tab) + cols[c[k].col + 1];
        const int top = D::stTabY(c[k].tab) + row * D::kTabRowH;
        TEST_ASSERT_TRUE(r.x - l >= 3 && rr - (r.x + r.w) >= 3);
        TEST_ASSERT_TRUE(r.y - top >= 3 && top + D::kTabRowH - (r.y + r.h) >= 3);
    }
    // Each table: the box card; inside, card/panel on rules and win between, never in a text;
    // win just outside.
    for (int t = 0; t < D::kStTabs; t++) {
        const int x0 = D::stTabX(t), y0 = D::stTabY(t), w = D::stTabW(t), h = D::stTabH(t, hd);
        for (int y = y0; y < y0 + h; y++)
            for (int x = x0; x < x0 + w; x++) {
                char msg[64];
                snprintf(msg, sizeof msg, "table %d pixel (%d, %d)", t, x, y);
                if (y == y0 || y == y0 + h - 1 || x == x0 || x == x0 + w - 1) {
                    TEST_ASSERT_EQUAL_HEX8_MESSAGE(card, px(x, y), msg);
                    continue;
                }
                bool text = false;
                for (int k = 0; k < D::kStCells && !text; k++)
                    text = c[k].tab == t && D::stCellShown(c[k], hd) && inRect(x, y, D::stCellText(c[k], hd));
                if (text) continue;
                const int rel = (y - y0) % D::kTabRowH, r = (y - y0) / D::kTabRowH;
                const int16_t* cols;
                uint32_t heavy;
                int vcol = -1;                  // the vertical rule of row r at x, if any
                const int nc = D::stCols(t, r, hd, &cols, &heavy);
                for (int i = 0; i < nc; i++)
                    if (x == x0 + cols[i]) vcol = i;
                uint8_t want = win;
                if (rel == 0) {
                    want = D::stHeavyRow(t, r, hd) ? card : panel;
                    for (int rr = r - 1; rr <= r && want == panel; rr++) {
                        if (rr < 0 || rr >= D::stTabRows(t, hd)) continue;
                        const int n2 = D::stCols(t, rr, hd, &cols, &heavy);
                        for (int i = 0; i < n2; i++)
                            if (x == x0 + cols[i] && (heavy & (1u << i))) want = card;
                    }
                } else if (vcol >= 0) {
                    want = (heavy & (1u << vcol)) ? card : panel;
                }
                TEST_ASSERT_EQUAL_HEX8_MESSAGE(want, px(x, y), msg);
            }
        TEST_ASSERT_EQUAL_HEX8(win, px(x0 - 1, y0 + 5));
        TEST_ASSERT_EQUAL_HEX8(win, px(x0 + w, y0 + 5));
        TEST_ASSERT_EQUAL_HEX8(win, px(x0 + 5, y0 + h));
        TEST_ASSERT_EQUAL_HEX8(win, px(x0 + 5, y0 - 1));
    }
    // Inside the body, over the status line, clear of each other and of the titles.
    const UiRect body = ui_body_rect();
    const auto inBody = [&](UiRect r) {
        return r.x >= body.x && r.x + r.w <= body.x + body.w && r.y >= body.y && r.y + r.h <= ui_status_line_rect().y;
    };
    UiRect rects[D::kStTabs + 3];
    for (int t = 0; t < D::kStTabs; t++) rects[t] = {D::stTabX(t), D::stTabY(t), D::stTabW(t), D::stTabH(t, hd)};
    for (int i = 0; i < 3; i++) rects[D::kStTabs + i] = D::stTitle(i);
    for (int i = 0; i < D::kStTabs + 3; i++) {
        TEST_ASSERT_TRUE(inBody(rects[i]));
        for (int j = i + 1; j < D::kStTabs + 3; j++) {
            const UiRect &a = rects[i], &b = rects[j];
            TEST_ASSERT_FALSE(a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h);
        }
    }
    // A few spot checks the loops above take from the same tables: the CPU's light rule between
    // label and value, its group rule card, no rule across Cycles' row but the group one.
    const int cx = D::stTabX(D::kStCpu), cy = D::stTabY(D::kStCpu);
    TEST_ASSERT_EQUAL_HEX8(panel, px(cx + 24, cy + 2));
    TEST_ASSERT_EQUAL_HEX8(card, px(cx + 64, cy + 2));
    const int cyc = cy + (D::stTabRows(D::kStCpu, hd) - 1) * D::kTabRowH;
    TEST_ASSERT_EQUAL_HEX8(win, px(cx + 24, cyc + 2));
    TEST_ASSERT_EQUAL_HEX8(card, px(cx + 64, cyc + 2));
    TEST_ASSERT_EQUAL_HEX8(win, px(cx + 152, cyc + 2));
    TEST_ASSERT_EQUAL_INT(hd ? 76 : 61, D::stTabH(D::kStCpu, hd));
}
void test_debug_status_page_shows_the_snapshot()
{
    using D = DebugScreen;
    MenuModel m;
    openTile(m, MenuTile::Debug);
    g_nonMidnight = 0;
    m.debug().setState(sampleState(true));
    render(m);
    TEST_ASSERT_TRUE(shown("CPU / GIME Status"));
    for (const char* k : {"\x1b\x1a", "Page", "ENTER", "To serial", "ESC", "Back", "F3", "Exit"})
        TEST_ASSERT_TRUE_MESSAGE(drawnAt(k, UI_KEYBAR_Y + 1), k);
    TEST_ASSERT_EQUAL_INT(0, g_nonMidnight);
    const Text* title = textAtRect(D::stTitle(0));
    TEST_ASSERT_NOT_NULL(title);
    TEST_ASSERT_EQUAL_STRING("CPU Registers (HD6309)", title->s.c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().faint, title->fg);
    TEST_ASSERT_EQUAL_STRING("GIME State", textAtRect(D::stTitle(1))->s.c_str());
    TEST_ASSERT_EQUAL_STRING("GIME Registers", textAtRect(D::stTitle(2))->s.c_str());
    assertStatusPage(sampleState(true));
    // A few by name.
    TEST_ASSERT_EQUAL_STRING("A1B2", textAtRect(D::stCellText(stCell(D::kStCpu, 0, 1), true))->s.c_str());
    TEST_ASSERT_EQUAL_STRING("94 E--I-Z--", textAtRect(D::stCellText(stCell(D::kStCpu, 2, 5), true))->s.c_str());
    TEST_ASSERT_EQUAL_STRING("01 native   ", textAtRect(D::stCellText(stCell(D::kStCpu, 3, 5), true))->s.c_str());
    TEST_ASSERT_EQUAL_STRING("123456789           ", textAtRect(D::stCellText(stCell(D::kStCpu, -1, 1), true))->s.c_str());
    TEST_ASSERT_EQUAL_STRING("6C008", textAtRect(D::stCellText(stCell(D::kStState, 1, 4), true))->s.c_str());
    TEST_ASSERT_EQUAL_STRING("4C", textAtRect(D::stCellText(stCell(D::kStGime, 1, 1), true))->s.c_str());
    TEST_ASSERT_EQUAL_STRING("+F", textAtRect(D::stCellText(stCell(D::kStGime, 0, 16), true))->s.c_str());
    const Text* t1 = textAtRect(D::stCellText(stCell(D::kStMmu, 2, 0), true));
    TEST_ASSERT_EQUAL_STRING("\x10" "1 FFA8", t1->s.c_str());       // task 1 active: marked, text
    TEST_ASSERT_EQUAL_UINT16(theme().text, t1->fg);
    // A new snapshot with the PC moved: that cell only, accent; no other pixel.
    DebugState s = sampleState(true);
    s.r.pc = 0xA1B4;
    memcpy(g_before, g_fb, sizeof g_fb);
    m.debug().setState(s);
    renderChanges(m);
    const UiRect pc = D::stCellText(stCell(D::kStCpu, 0, 1), true);
    TEST_ASSERT_EQUAL_INT(1, int(g_canvas.texts.size()));
    TEST_ASSERT_EQUAL_STRING("A1B4", textAtRect(pc)->s.c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().accent, textAtRect(pc)->fg);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (!inRect(x, y, pc)) TEST_ASSERT_EQUAL_HEX8(colourOf(g_before, x, y), px(x, y));
    // The next, the same: the accent goes; then nothing.
    m.debug().setState(s);
    renderChanges(m);
    TEST_ASSERT_EQUAL_INT(1, int(g_canvas.texts.size()));
    TEST_ASSERT_EQUAL_UINT16(theme().text, textAtRect(pc)->fg);
    m.debug().setState(s);
    renderChanges(m);
    TEST_ASSERT_EQUAL_INT(0, int(g_canvas.texts.size()));
    // The task switched: $FF91 and Task accent, the two task rows swap their marks (not accent).
    s.gime[1] = 0;
    m.debug().setState(s);
    renderChanges(m);
    TEST_ASSERT_EQUAL_INT(4, int(g_canvas.texts.size()));
    TEST_ASSERT_EQUAL_UINT16(theme().accent, textAtRect(D::stCellText(stCell(D::kStGime, 1, 2), true))->fg);
    TEST_ASSERT_EQUAL_UINT16(theme().accent, textAtRect(D::stCellText(stCell(D::kStState, 1, 1), true))->fg);
    const Text* r0 = textAtRect(D::stCellText(stCell(D::kStMmu, 1, 0), true));
    const Text* r1 = textAtRect(D::stCellText(stCell(D::kStMmu, 2, 0), true));
    TEST_ASSERT_EQUAL_STRING("\x10" "0 FFA0", r0->s.c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().text, r0->fg);
    TEST_ASSERT_EQUAL_STRING(" 1 FFA8", r1->s.c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().dim, r1->fg);
    m.debug().setState(s);
    renderChanges(m);
    TEST_ASSERT_EQUAL_INT(2, int(g_canvas.texts.size()));       // the two accents back to text
    // An MC6809: another frame (its CPU table a row shorter), painted whole.
    m.debug().setState(sampleState(false));
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("CPU / GIME Status"));
    TEST_ASSERT_EQUAL_STRING("CPU Registers (MC6809)", textAtRect(D::stTitle(0))->s.c_str());
    TEST_ASSERT_FALSE(shown("BEEF"));
    assertStatusPage(sampleState(false));
    TEST_ASSERT_EQUAL_INT(0, g_nonMidnight);
    m.debug().setNote("Sent to Serial");
    renderChanges(m);
    TEST_ASSERT_TRUE(drawnAt("Sent to Serial", UI_STATUS_Y));
    TEST_ASSERT_EQUAL_UINT16(theme().warn, find("Sent to Serial")->fg);
    renderChanges(m);
    TEST_ASSERT_FALSE(shown("Sent to Serial"));         // drawn once
    m.debug().setNote("The machine did not answer", true);
    renderChanges(m);
    TEST_ASSERT_EQUAL_UINT16(MC_ERROR, find("The machine did not answer")->fg);
}
// Typing an address repaints the field, the addresses and the cells' text, not the rules
// (sv_debug_invalidate); a new read at the same address the cells that changed.
void test_debug_memory_page_repaints_only_the_text()
{
    using D = DebugScreen;
    MenuModel m;
    openTile(m, MenuTile::Debug);
    m.key(MenuKey::Right, true);
    DebugWindow w;
    w.addr = 0xFF00;
    for (int i = 0; i < kDbgDumpBytes; i++) w.bytes[i] = uint8_t(i);
    for (int r = 0; r < kDbgDumpRows; r++) w.unread[r] = r < 6 ? 0xFFFF : 0;   // $FF00-$FF5F
    m.debug().setWindow(w);
    render(m);
    TEST_ASSERT_TRUE(shown("Memory Hex Dump"));
    for (const char* k : {"\x1b\x1a", "Page", "\x18\x19", "Scroll", "0-F", "Address", "ENTER", "To serial", "ESC", "Back"})
        TEST_ASSERT_TRUE_MESSAGE(drawnAt(k, UI_KEYBAR_Y + 1), k);
    TEST_ASSERT_EQUAL_INT(0, g_nonMidnight);
    // The table is inside the body, over the status line.
    const UiRect body = ui_body_rect();
    TEST_ASSERT_TRUE(D::kTabX >= body.x && D::kTabX + D::kTabW <= body.x + body.w);
    TEST_ASSERT_TRUE(D::kTabY > D::kY + 8 && D::kTabY + D::kTabH <= ui_status_line_rect().y);
    // The header: "Addr" and +0 .. +F, dim; the addresses $XXXX dim; bytes text, not read faint.
    TEST_ASSERT_EQUAL_STRING("Addr", textAt(D::tabText(-1, -1)).c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().dim, textFgAt(D::tabText(-1, -1)));
    TEST_ASSERT_EQUAL_STRING("+0", textAt(D::tabText(-1, 0)).c_str());
    TEST_ASSERT_EQUAL_STRING("+F", textAt(D::tabText(-1, 15)).c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().dim, textFgAt(D::tabText(-1, 9)));
    TEST_ASSERT_EQUAL_STRING("$FF00", textAt(D::tabText(0, -1)).c_str());
    TEST_ASSERT_EQUAL_STRING("$FF70", textAt(D::tabText(7, -1)).c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().dim, textFgAt(D::tabText(7, -1)));
    TEST_ASSERT_EQUAL_STRING("--", textAt(D::tabText(0, 0)).c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().faint, textFgAt(D::tabText(0, 0)));
    for (int i = 0; i < kDbgDumpCols; i++) {
        char hex[3];
        snprintf(hex, sizeof hex, "%02X", 0x70 + i);
        TEST_ASSERT_EQUAL_STRING(hex, textAt(D::tabText(7, i)).c_str());
        TEST_ASSERT_EQUAL_UINT16(theme().text, textFgAt(D::tabText(7, i)));
    }
    // Each text sits in its cell, clear of the rules (3 px or more each side), and the rules are
    // where they should be: card for the box, the address column, the header and every 4th
    // byte, panel between the rest; win around the text.
    const uint8_t card = raw(theme().card), panel = raw(theme().panel), win = raw(theme().win);
    for (int r = -1; r < kDbgDumpRows; r++)
        for (int i = -1; i < kDbgDumpCols; i++) {
            const UiRect t = D::tabText(r, i);
            const int l = i < 0 ? D::kTabX : D::tabColX(i), rr = i < 0 ? D::tabColX(0) : D::tabColX(i + 1);
            TEST_ASSERT_TRUE(t.x - l >= 4 && rr - (t.x + t.w) >= 3);
            TEST_ASSERT_TRUE(t.y - D::tabRowY(r) >= 4 && D::tabRowY(r + 1) - (t.y + t.h) >= 3);
        }
    for (int y = D::kTabY; y < D::kTabY + D::kTabH; y++)
        for (int x = D::kTabX; x < D::kTabX + D::kTabW; x++) {
            const bool hRule = (y - D::kTabY) % D::kTabRowH == 0;
            int col = -2;                       // the vertical rule at x: -1 the left edge, i byte i's
            if (x == D::kTabX) col = -1;
            for (int i = 0; i <= kDbgDumpCols; i++)
                if (x == D::tabColX(i)) col = i;
            const int hr = (y - D::kTabY) / D::kTabRowH - 1;
            const bool heavyH = hRule && (hr == -1 || hr == 0 || hr == kDbgDumpRows);
            const bool heavyV = col == -1 || (col >= 0 && col % 4 == 0);
            bool text = false;
            for (int r = -1; r < kDbgDumpRows && !text; r++)
                for (int i = -1; i < kDbgDumpCols && !text; i++) text = inRect(x, y, D::tabText(r, i));
            const uint8_t want = heavyH || heavyV ? card : hRule || col >= 0 ? panel : win;
            if (text) continue;
            char msg[64];
            snprintf(msg, sizeof msg, "table pixel (%d, %d)", x, y);
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(want, px(x, y), msg);
        }
    // Just outside the table: win.
    TEST_ASSERT_EQUAL_HEX8(win, px(D::kTabX - 1, D::kTabY + 20));
    TEST_ASSERT_EQUAL_HEX8(win, px(D::kTabX + D::kTabW, D::kTabY + 20));
    TEST_ASSERT_EQUAL_HEX8(win, px(D::kTabX + 20, D::kTabY + D::kTabH));
    TEST_ASSERT_TRUE(shown(" $0000 "));
    // A digit: the field, the addresses and the cells' text; the rules are not written.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.key(MenuKey::KeyC, true);
    w.addr = m.debug().addr();
    m.debug().setWindow(w);
    renderChanges(m);
    TEST_ASSERT_FALSE(shown("Memory Hex Dump"));
    const Text* f = find(" $000C ");
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL_UINT16(theme().chip_fg, f->fg);
    int field = 0;                                  // the field: on chip_bg
    for (int yy = f->y; yy < f->y + 8; yy++)
        for (int xx = f->x; xx < f->x + 56; xx++) field += px(xx, yy) == raw(theme().chip_bg);
    TEST_ASSERT_TRUE(field > 50);
    TEST_ASSERT_EQUAL_STRING("$000C", textAt(D::tabText(0, -1)).c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().dim, textFgAt(D::tabText(0, -1)));
    TEST_ASSERT_EQUAL_STRING("--", textAt(D::tabText(0, 1)).c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().faint, textFgAt(D::tabText(0, 1)));     // a new page: no accent
    TEST_ASSERT_EQUAL_UINT16(theme().text, textFgAt(D::tabText(7, 1)));
    TEST_ASSERT_TRUE(find("+0") == nullptr);                                 // the header stays
    TEST_ASSERT_TRUE(find("Addr") == nullptr);
    for (int yy = 0; yy < H; yy++)
        for (int xx = 0; xx < W; xx++) {
            if (px(xx, yy) == colourOf(g_before, xx, yy) || inRect(xx, yy, {f->x, f->y, 56, 8})) continue;
            bool in = false;
            for (int r = 0; r < kDbgDumpRows && !in; r++)
                for (int i = -1; i < kDbgDumpCols && !in; i++) in = inRect(xx, yy, D::tabText(r, i));
            char msg[64];
            snprintf(msg, sizeof msg, "a digit: pixel (%d, %d) changed", xx, yy);
            TEST_ASSERT_TRUE_MESSAGE(in, msg);
        }
    // The same address read again with a byte changed: that cell only, accent.
    w.bytes[0x70] = 0xEE;
    m.debug().setWindow(w);
    renderChanges(m);
    TEST_ASSERT_EQUAL_INT(1, int(g_canvas.texts.size()));
    TEST_ASSERT_EQUAL_STRING("EE", textAt(D::tabText(7, 0)).c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().accent, textFgAt(D::tabText(7, 0)));
    // A byte that is read now (was "--") is accent too; the last accent goes back to text.
    w.unread[5] = 0xFFFE;
    m.debug().setWindow(w);
    renderChanges(m);
    TEST_ASSERT_EQUAL_INT(2, int(g_canvas.texts.size()));
    TEST_ASSERT_EQUAL_STRING("50", textAt(D::tabText(5, 0)).c_str());
    TEST_ASSERT_EQUAL_UINT16(theme().accent, textFgAt(D::tabText(5, 0)));
    TEST_ASSERT_EQUAL_UINT16(theme().text, textFgAt(D::tabText(7, 0)));
    m.debug().setWindow(w);
    renderChanges(m);
    TEST_ASSERT_EQUAL_UINT16(theme().text, textFgAt(D::tabText(5, 0)));
    m.debug().setWindow(w);
    renderChanges(m);
    TEST_ASSERT_EQUAL_INT(0, int(g_canvas.texts.size()));                     // nothing new
}
void test_debug_dump_page_phases()
{
    MenuModel m;
    openTile(m, MenuTile::Debug);
    m.key(MenuKey::Left, true);
    DumpView v;
    snprintf(v.name, sizeof v.name, "DUMP004");
    v.ramKB = 2048;
    m.debug().setDump(v);
    render(m);
    TEST_ASSERT_TRUE(shown("Dump RAM to SD"));
    TEST_ASSERT_TRUE(shown("Writes two hex-text files to /coco/dumps/:"));
    TEST_ASSERT_TRUE(shown("  DUMP004-CPU.txt  64KB CPU address space"));
    TEST_ASSERT_TRUE(shown("  DUMP004-RAM.txt  2048KB physical RAM"));
    TEST_ASSERT_TRUE(drawnAt("Save", UI_KEYBAR_Y + 1));
    TEST_ASSERT_EQUAL_UINT16(theme().accent, find("[ENTER] Save")->fg);
    // Running: a new frame (its key is ESC Cancel), then only the bar as it moves.
    v.phase = DumpPhase::Running;
    v.total = 0x10000 + 2048 * 1024;
    v.done = 0x2000;
    m.debug().setDump(v);
    renderChanges(m);
    TEST_ASSERT_TRUE(drawnAt("Cancel", UI_KEYBAR_Y + 1));
    TEST_ASSERT_TRUE(shown("Writing /coco/dumps/DUMP004-CPU.txt"));
    TEST_ASSERT_TRUE(shown("  0%"));
    memcpy(g_before, g_fb, sizeof g_fb);
    v.done = v.total / 2;
    v.file = 1;
    m.debug().setDump(v);
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("Writing /coco/dumps/DUMP004-RAM.txt"));
    TEST_ASSERT_TRUE(shown(" 50%"));
    TEST_ASSERT_FALSE(shown("Cancel"));
    // The bar: a card outline, card_lo inside, accent to the half.
    const int barY = DebugScreen::kBarY, bx = DebugScreen::kX;
    TEST_ASSERT_EQUAL_HEX8(raw(theme().card), px(bx + 100, barY));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().accent), px(bx + 100, barY + 5));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().card_lo), px(bx + 300, barY + 5));
    memcpy(g_before, g_fb, sizeof g_fb);
    v.done += 0x2000;           // still 50%: nothing to paint
    m.debug().setDump(v);
    renderChanges(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    v.done = v.total * 3 / 4;
    m.debug().setDump(v);
    renderChanges(m);
    assertChangesOnlyIn({{DebugScreen::kX, barY, DebugScreen::kBarW + 8 + 4 * 8, DebugScreen::kBarH}}, "the bar");
    memcpy(g_before, g_fb, sizeof g_fb);
    render(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);      // as a whole paint
    // The ends.
    v.phase = DumpPhase::Done;
    v.kb[0] = 300;
    v.kb[1] = 9600;
    m.debug().setDump(v);
    renderChanges(m);
    TEST_ASSERT_TRUE(shown("Saved to /coco/dumps/:"));
    TEST_ASSERT_TRUE(shown("  DUMP004-RAM.txt (9600 KB)"));
    v.phase = DumpPhase::Failed;
    v.kb[1] = -1;
    snprintf(v.error, sizeof v.error, "Cannot write the card: card full?");
    m.debug().setDump(v);
    renderChanges(m);
    const Text* t = find("ERROR: Cannot write the card: card full?");
    TEST_ASSERT_NOT_NULL(t);
    TEST_ASSERT_EQUAL_HEX16(MC_ERROR, t->fg);
    TEST_ASSERT_TRUE(shown("  DUMP004-CPU.txt (300 KB)"));
    TEST_ASSERT_TRUE(shown("The file above is whole"));
}
// --- the Cartridge screen (Task 55) ------------------------------------------------------

void test_cart_config_parse()
{
    char out[kCartPathMax];
    cartCfgParse(nullptr, out, sizeof out);
    TEST_ASSERT_EQUAL_STRING("", out);
    cartCfgParse("network=on\n", out, sizeof out);
    TEST_ASSERT_EQUAL_STRING("", out);
    cartCfgParse("cart=/coco/carts/game.ccc\n", out, sizeof out);
    TEST_ASSERT_EQUAL_STRING("/coco/carts/game.ccc", out);
    cartCfgParse("x=1\r\n  CART = /My Paks/Big Game.rom \r\ny=2", out, sizeof out);
    TEST_ASSERT_EQUAL_STRING("/My Paks/Big Game.rom", out);
    cartCfgParse("cart=/a.ccc\ncart=/b.rom\n", out, sizeof out);       // the last counts
    TEST_ASSERT_EQUAL_STRING("/b.rom", out);
    cartCfgParse("cart=/a.ccc\ncart=\n", out, sizeof out);             // empty: none
    TEST_ASSERT_EQUAL_STRING("", out);
    cartCfgParse("cart=carts/a.ccc", out, sizeof out);                 // not from the root
    TEST_ASSERT_EQUAL_STRING("", out);
    const std::string longer = "cart=/" + std::string(kCartPathMax, 'x');
    cartCfgParse(longer.c_str(), out, sizeof out);                     // too long
    TEST_ASSERT_EQUAL_STRING("", out);
    cartCfgParse("cartridge=/a.ccc", out, sizeof out);                 // another key
    TEST_ASSERT_EQUAL_STRING("", out);
}

void test_cart_config_serialize_keeps_the_other_lines()
{
    char out[kMachineCfgMax + kMachineCfgSlack];
    TEST_ASSERT_TRUE(cartCfgSerialize("/coco/carts/a.ccc", nullptr, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("cart=/coco/carts/a.ccc\n", out);
    TEST_ASSERT_TRUE(cartCfgSerialize("/b.rom", "ram=2m\r\ncart=/a.ccc\n# note", out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("ram=2m\n# note\ncart=/b.rom\n", out);
    TEST_ASSERT_TRUE(cartCfgSerialize("", "ram=2m\ncart=/a.ccc\n", out, sizeof out));   // unload
    TEST_ASSERT_EQUAL_STRING("ram=2m\n", out);
    TEST_ASSERT_TRUE(cartCfgSerialize("", nullptr, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("", out);
    // What the parse would not give back as it is.
    TEST_ASSERT_FALSE(cartCfgSerialize("a.ccc", nullptr, out, sizeof out));
    TEST_ASSERT_FALSE(cartCfgSerialize("/a.ccc ", nullptr, out, sizeof out));
    TEST_ASSERT_FALSE(cartCfgSerialize("/a\n.ccc", nullptr, out, sizeof out));
    TEST_ASSERT_FALSE(cartCfgSerialize(("/" + std::string(kCartPathMax, 'x')).c_str(), nullptr, out, sizeof out));
    char small[12];
    TEST_ASSERT_FALSE(cartCfgSerialize("/coco/carts/a.ccc", nullptr, small, sizeof small));
    // Round trip, at the longest path and the biggest old file.
    const std::string path = "/" + std::string(kCartPathMax - 2, 'p');
    const std::string old(kMachineCfgMax - 1, 'z');
    TEST_ASSERT_TRUE(cartCfgSerialize(path.c_str(), old.c_str(), out, sizeof out));
    char back[kCartPathMax];
    cartCfgParse(out, back, sizeof back);
    TEST_ASSERT_EQUAL_STRING(path.c_str(), back);
}

void test_cart_file_names_and_list()
{
    TEST_ASSERT_TRUE(menuIsCartName("game.ccc"));
    TEST_ASSERT_TRUE(menuIsCartName("GAME.CCC"));
    TEST_ASSERT_TRUE(menuIsCartName("pak.Rom"));
    TEST_ASSERT_FALSE(menuIsCartName(".ccc"));
    TEST_ASSERT_FALSE(menuIsCartName("._game.ccc"));
    TEST_ASSERT_FALSE(menuIsCartName("game.dsk"));
    TEST_ASSERT_FALSE(menuIsCartName("game.ccc.txt"));
    touch(g_a, "b.ccc");
    touch(g_a, "A.ROM");
    touch(g_a, "c.dsk");
    touch(g_a, "d.vhd");
    mkdir((std::string(g_a) + "/sub").c_str(), 0700);
    FolderList l;
    TEST_ASSERT_TRUE(l.load(g_a, false, g_block, sizeof g_block, kMenuMaxDisks, FolderList::Files::Cart));
    TEST_ASSERT_EQUAL_INT(3, l.size());
    TEST_ASSERT_EQUAL_STRING("sub", l.name(0));
    TEST_ASSERT_EQUAL_STRING("A.ROM", l.name(1));
    TEST_ASSERT_EQUAL_STRING("b.ccc", l.name(2));
    TEST_ASSERT_TRUE(l.load(g_a, false, g_block, sizeof g_block, kMenuMaxDisks, FolderList::Files::Dsk));
    TEST_ASSERT_TRUE(has(l, "c.dsk") && !has(l, "b.ccc"));
}

static std::string cartValue(MenuModel& m) { return rowValue(m, int(CartRow::Name), "Cartridge"); }

// Task 55b: with a pak that runs, the Disks screen says the floppies are not seen, on opening and
// after a mount; with none (or one that did not load) the status stays empty.
void test_disks_screen_says_a_pak_has_no_fdc()
{
    touch(g_root, "R.DSK");
    MenuModel m;
    openTile(m, MenuTile::Disks);
    render(m);
    TEST_ASSERT_FALSE(shown("Pak in slot"));
    m.setCart("/coco/carts/game.ccc", "/coco/carts/game.ccc", false);    // did not load
    render(m);
    TEST_ASSERT_FALSE(shown("Pak in slot"));
    m.setCart("/coco/carts/game.ccc", "/coco/carts/game.ccc", true);
    render(m);
    TEST_ASSERT_TRUE(shown("Pak in slot: no FDC"));
    m.key(MenuKey::Esc, true);                                           // out and in again
    openTile(m, MenuTile::Disks);
    render(m);
    TEST_ASSERT_TRUE(shown("Pak in slot: no FDC"));
    browse(m, "/");
    TEST_ASSERT_TRUE(enterOn(m, "R.DSK") == MenuAct::Mount);
    m.hideList();                                                        // after a mount
    render(m);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Disks);
    TEST_ASSERT_TRUE(shown("Pak in slot: no FDC"));
}

void test_cartridge_screen_rows_and_the_name()
{
    MenuModel m;
    openTile(m, MenuTile::Cartridge);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Cartridge);
    render(m);
    TEST_ASSERT_TRUE(shown("Cartridge"));
    TEST_ASSERT_TRUE(shown("Load cartridge..."));
    TEST_ASSERT_TRUE(shown("Unload cartridge"));
    TEST_ASSERT_EQUAL_STRING("None", cartValue(m).c_str());
    m.setCart("/coco/carts/game.ccc", "/coco/carts/game.ccc", true);    // it runs
    TEST_ASSERT_EQUAL_STRING("game.ccc", cartValue(m).c_str());
    m.setCart("/coco/carts/other.rom", "/coco/carts/game.ccc", true);   // saved for the next boot
    TEST_ASSERT_EQUAL_STRING("other.rom (restart)", cartValue(m).c_str());
    m.setCart("", "/coco/carts/game.ccc", true);
    TEST_ASSERT_EQUAL_STRING("None (restart)", cartValue(m).c_str());
    m.setCart("/coco/carts/game.ccc", "/coco/carts/game.ccc", false);   // this boot could not load it
    TEST_ASSERT_EQUAL_STRING("game.ccc (not loaded)", cartValue(m).c_str());
    m.setCart("", "/coco/carts/game.ccc", false);                       // unloaded: none runs either
    TEST_ASSERT_EQUAL_STRING("None", cartValue(m).c_str());
    // Esc goes back to the tile.
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
    TEST_ASSERT_EQUAL_INT(int(MenuTile::Cartridge), m.tile());
}

void test_cartridge_name_at_its_widest_fits_the_row()
{
    MenuModel m;
    openTile(m, MenuTile::Cartridge);
    const std::string path = "/" + std::string(60, 'N') + ".ccc";
    m.setCart(path.c_str(), path.c_str(), false);
    const std::string v = cartValue(m);
    TEST_ASSERT_EQUAL_STRING((std::string(31, 'N') + "~ (not loaded)").c_str(), v.c_str());
    const int y = m.rowY(int(CartRow::Name));
    const Text* label = nullptr;
    const Text* value = nullptr;
    for (const Text& t : g_canvas.texts)
        if (onRowBand(t, y)) (t.s == "Cartridge" ? label : value) = &t;
    TEST_ASSERT_NOT_NULL(label);
    TEST_ASSERT_NOT_NULL(value);
    TEST_ASSERT_TRUE(label->x + g_canvas.textWidth(label->s.c_str()) + 16 <= value->x);
    TEST_ASSERT_EQUAL_INT(UI_ROW_RX, value->x + g_canvas.textWidth(value->s.c_str()));      // right-aligned
}

// Load opens the Disks browser on /coco/carts/ (or the card's root, sv_cart.cpp), listing
// .ccc and .rom; Esc there is back on Load, and the Disks browser keeps its own folder.
static void openCartBrowser(MenuModel& m)
{
    openTile(m, MenuTile::Cartridge);
    m.key(MenuKey::Down, true);                 // Load cartridge...
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListCarts);
    TEST_ASSERT_EQUAL_INT(kMenuCartSlot, m.actDrive());
    m.readFolder(g_root, g_block, sizeof g_block);
    m.showList(m.actDrive());
}

void test_cartridge_browser_starts_in_coco_carts_or_the_root()
{
    makeDir("/coco");
    makeDir("/coco/carts");
    touch(volumePath("/coco/carts").c_str(), "game.ccc");
    touch(volumePath("/coco/carts").c_str(), "disk.dsk");
    touch(g_root, "top.rom");
    MenuModel m;
    m.setFolder("/coco/disks/");                // where the Disks browser was
    openCartBrowser(m);
    TEST_ASSERT_TRUE(m.inList());
    TEST_ASSERT_EQUAL_STRING("/coco/carts/", m.folder());
    TEST_ASSERT_EQUAL_INT(2, m.list().size());  // .. and game.ccc
    TEST_ASSERT_TRUE(has(m.list(), "game.ccc"));
    render(m);
    TEST_ASSERT_EQUAL_INT(UI_WY + 4, find("Cartridge")->y);            // the title
    TEST_ASSERT_EQUAL_INT(UI_WY + 7, find("/coco/carts/")->y);         // the path chip
    TEST_ASSERT_TRUE(enterOn(m, "..") == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_STRING("/coco/", m.folder());
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::CloseList);
    m.hideList();
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Cartridge);
    TEST_ASSERT_EQUAL_INT(int(CartRow::Load), m.row());
    TEST_ASSERT_EQUAL_STRING("/coco/disks/", m.folder());   // the Disks one, back
    openCartBrowser(m);
    TEST_ASSERT_EQUAL_STRING("/coco/", m.folder());         // the cartridge one, kept
    m.hideList();

    // No /coco/carts on the card: the root.
    removeDir(volumePath("/coco/carts").c_str());
    MenuModel n;
    openCartBrowser(n);
    TEST_ASSERT_EQUAL_STRING("/", n.folder());
    TEST_ASSERT_TRUE(has(n.list(), "top.rom"));
    TEST_ASSERT_TRUE(n.statusText()[0] == 0);
}

void test_cartridge_pick_asks_restart_now()
{
    makeDir("/coco");
    makeDir("/coco/carts");
    touch(volumePath("/coco/carts").c_str(), "game.ccc");
    MenuModel m;
    openCartBrowser(m);
    TEST_ASSERT_TRUE(enterOn(m, "game.ccc") == MenuAct::CartPick);
    // Refused, the list stays.
    TEST_ASSERT_TRUE(m.cartPicked(0) == MenuAct::None);
    TEST_ASSERT_TRUE(m.inList());
    TEST_ASSERT_EQUAL_STRING("Empty file: not a cartridge", m.statusText());
    TEST_ASSERT_TRUE(m.cartPicked(0x20001) == MenuAct::None);
    TEST_ASSERT_TRUE(m.inList());
    TEST_ASSERT_EQUAL_STRING("Over 128 KB: not a cartridge", m.statusText());
    TEST_ASSERT_TRUE(m.cartPicked(-1) == MenuAct::None);
    TEST_ASSERT_TRUE(m.inList());
    // Taken: Restart now? over the Cartridge screen, No first.
    TEST_ASSERT_TRUE(m.cartPicked(0x20000) == MenuAct::None);
    TEST_ASSERT_FALSE(m.inList());
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Cartridge);
    TEST_ASSERT_EQUAL_STRING("/coco/carts/game.ccc", m.cartTarget());
    render(m);
    TEST_ASSERT_TRUE(shown("Load cartridge"));
    TEST_ASSERT_TRUE(shown("game.ccc, 128 KB banked"));
    TEST_ASSERT_TRUE(said("Restart the CoCo now to start it?"));
    TEST_ASSERT_TRUE(highlighted("No"));
    TEST_ASSERT_TRUE(shown("on next restart"));
    TEST_ASSERT_TRUE(shown("restart now"));
    // Esc drops the change.
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_FALSE(shown("Restart the CoCo now to start it?"));
    // No: saved for the next boot.
    openCartBrowser(m);
    enterOn(m, "game.ccc");
    m.cartPicked(0x2000);
    render(m);
    TEST_ASSERT_TRUE(shown("game.ccc, 8 KB"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::CartSave);
    m.setCart("/coco/carts/game.ccc", "", false);
    m.cartSaveResult(true);
    TEST_ASSERT_EQUAL_STRING("Applies after restart", m.statusText());
    TEST_ASSERT_EQUAL_STRING("game.ccc (restart)", cartValue(m).c_str());
    // Yes: saved, and the board restarts.
    openCartBrowser(m);
    enterOn(m, "game.ccc");
    m.cartPicked(0x4000);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::CartRestart);
    m.cartSaveResult(false);
    TEST_ASSERT_EQUAL_STRING("Cannot write machine.cfg", m.statusText());
}

// Back to what this boot runs: saved at once, no question (sv_cart.cpp choose_target).
void test_cartridge_back_to_what_runs_needs_no_restart()
{
    makeDir("/coco");
    makeDir("/coco/carts");
    touch(volumePath("/coco/carts").c_str(), "game.ccc");
    MenuModel m;
    m.setCart("", "/coco/carts/game.ccc", true);
    openCartBrowser(m);
    enterOn(m, "game.ccc");
    TEST_ASSERT_TRUE(m.cartPicked(0x2000) == MenuAct::CartSave);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Cartridge);
    m.setCart("/coco/carts/game.ccc", "/coco/carts/game.ccc", true);
    m.cartSaveResult(true);
    TEST_ASSERT_EQUAL_STRING("", m.statusText());
    render(m);
    TEST_ASSERT_FALSE(shown("Restart the CoCo now to start it?"));
}

void test_cartridge_unload()
{
    MenuModel m;
    openTile(m, MenuTile::Cartridge);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Down, true);                 // Unload cartridge
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_EQUAL_STRING("No cartridge loaded", m.statusText());
    m.setCart("/coco/carts/game.ccc", "/coco/carts/game.ccc", true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(shown("Unload cartridge"));
    TEST_ASSERT_TRUE(said("The cartridge is removed after a restart."));
    TEST_ASSERT_TRUE(shown("Restart the CoCo now?"));
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::CartSave);
    TEST_ASSERT_EQUAL_STRING("", m.cartTarget());
    // Saved but not yet running (picked with No): unloaded with no question.
    m.setCart("/coco/carts/game.ccc", "", false);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::CartSave);
}

void test_cartridge_screen_and_popup_paint_inside_the_box()
{
    g_nonMidnight = 0;
    for (int s = 0; s < 3; s++) {
        memset(g_fb, kUntouched, sizeof g_fb);
        MenuModel m;
        const std::string path = "/" + std::string(70, 'W') + ".rom";
        m.setCart(path.c_str(), "", false);
        openTile(m, MenuTile::Cartridge);
        if (s == 1) {
            m.key(MenuKey::Down, true);
            m.key(MenuKey::Down, true);
            m.key(MenuKey::Enter, true);        // Unload's popup
        }
        render(m);
        if (s == 2) {
            makeDir("/coco");
            makeDir("/coco/carts");
            touch(volumePath("/coco/carts").c_str(), (std::string(80, 'W') + ".rom").c_str());
            openCartBrowser(m);
            render(m);
            m.key(MenuKey::Down, true);
            const std::string name = std::string(80, 'W') + ".rom";
            enterOn(m, name.c_str());
            m.cartPicked(0x1F000);
            render(m);
        }
        assertPaintedInside(m, std::to_string(s).c_str());
        if (s == 2) assertDialogClean(m, ("cart " + std::to_string(s)).c_str());   // Restart now?
    }
    TEST_ASSERT_EQUAL_MESSAGE(0, g_nonMidnight, "a colour that is not a Midnight base colour");
}

void test_cart_icons_stay_in_their_slot()
{
    for (int sel = 0; sel < 2; sel++) {
        memset(g_fb, kUntouched, sizeof g_fb);
        g_canvas.drawIcon(row_icon(ROW_ICON_CART), 100, 100, sel ? MC_K : theme().icon_shadow);
        int painted = 0;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                if (px(x, y) == kUntouched) continue;
                painted++;
                TEST_ASSERT_TRUE(x >= 100 && x < 132 && y >= 100 && y < 112);
            }
        TEST_ASSERT_TRUE(painted > 60);
    }
}
void test_debug_and_cartridge_paint_inside_the_box()
{
    g_nonMidnight = 0;
    for (int s = 0; s < 6; s++) {
        memset(g_fb, kUntouched, sizeof g_fb);
        MenuModel m;
        openTile(m, s == 5 ? MenuTile::Cartridge : MenuTile::Debug);
        DumpView v;
        snprintf(v.name, sizeof v.name, "DUMP999");
        v.ramKB = 2048;
        v.total = 100;
        v.done = 100;
        v.kb[0] = v.kb[1] = 99999;
        snprintf(v.error, sizeof v.error, "%s", std::string(40, 'E').c_str());
        if (s >= 2 && s <= 4) {
            m.key(MenuKey::Left, true);
            v.phase = s == 2 ? DumpPhase::Idle : s == 3 ? DumpPhase::Running : DumpPhase::Failed;
        }
        if (s == 1) m.key(MenuKey::Right, true);
        m.debug().setState(sampleState(true));
        m.debug().setDump(v);
        m.debug().setNote(std::string(40, 'N').c_str());
        render(m);
        assertPaintedInside(m, std::to_string(s).c_str());
    }
    TEST_ASSERT_EQUAL_MESSAGE(0, g_nonMidnight, "a colour that is not a Midnight base colour");
}
// --- Phase 3: the list screens in the Midnight style ------------------------------------

// Each list screen in scope, opened on a fresh model, with its cursor on row `row`.
enum class ListScr { Setup, Machine, Keyboard, Network, Serial, Cartridge, Disks, Count };
static void openList(MenuModel& m, ListScr s)
{
    switch (s) {
    case ListScr::Setup:     openTile(m, MenuTile::Setup); break;
    case ListScr::Machine:   openMachine(m); break;
    case ListScr::Keyboard:  openKeyboardRow(m, KeyboardRow::Mode); break;
    case ListScr::Network:   openNetworkRow(m, NetworkRow::Network); break;
    case ListScr::Serial:    openSerialRow(m, SerialRow::Port); break;
    case ListScr::Cartridge: openTile(m, MenuTile::Cartridge); break;
    default:                 openTile(m, MenuTile::Disks); break;
    }
}
static int listRows(ListScr s)
{
    static const int kRows[] = {int(SetupRow::Count), int(MachineRow::Count), int(KeyboardRow::Count),
                                int(NetworkRow::Count), int(SerialRow::Count), int(CartRow::Count), int(DisksRow::Count)};
    static_assert(sizeof kRows / sizeof kRows[0] == size_t(ListScr::Count), "a count a screen");
    return kRows[int(s)];
}
// A model with values in every row: two drives, a pak, the WiFi connected, the debug server.
static void fillValues(MenuModel& m)
{
    m.setNetwork(true, true);
    m.setWifi("192.168.8.190", WifiState::Connected);
    m.setDebugText("http://192.168.8.190");
    m.setDrive(0, "GAME.DSK");
    m.setDrive(kMenuHardDisk0, "NITROS9.VHD");
    m.setCart("/coco/carts/game.ccc", "/coco/carts/game.ccc", true);
    m.setMappedCount(2);
}

// Every list screen, WiFi's views and DriveWire paint their whole frame: black outside the
// window, every colour a Midnight base colour, and every colour drawn with one too.
void test_list_screens_paint_the_window_in_midnight_colours_only()
{
    for (int s = 0; s < int(ListScr::Count) + 6; s++) {
        memset(g_fb, kUntouched, sizeof g_fb);
        g_nonMidnight = 0;
        MenuModel m;
        fillValues(m);
        if (s < int(ListScr::Count)) {
            openList(m, ListScr(s));
            toRow(m, listRows(ListScr(s)) - 1);
        } else {
            switch (s - int(ListScr::Count)) {
            case 0: openWifiScreen(m); break;
            case 1: openWifiScreen(m, false); break;
            case 2: openWifiScreen(m); m.key(MenuKey::Enter, true); break;    // scanning
            case 3: openWifiScreen(m); scanTo(m, kWifiNetsMax); m.key(MenuKey::Down, true); break;
            case 4: openWifiScreen(m); scanTo(m, 0); break;
            default: openDwScreen(m); m.setDwPanel("Connected", 10, 20); break;
            }
        }
        m.setStatus("A status line");
        render(m);
        const std::string what = "screen " + std::to_string(s);
        assertMidnightFrame(what.c_str());
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_nonMidnight, what.c_str());
        // WiFi with Network Off, and Scanning: one line and no status, as before.
        if (s == int(ListScr::Count) + 1 || s == int(ListScr::Count) + 2) continue;
        TEST_ASSERT_TRUE_MESSAGE(shown("A status line"), what.c_str());
        TEST_ASSERT_EQUAL_INT_MESSAGE(UI_STATUS_Y, find("A status line")->y, what.c_str());
    }
}

// A move repaints the two rows (each footprint holds its ring) and the help panel, nothing
// else, and leaves the screen as a whole repaint would.
void test_a_list_move_touches_only_two_rows_and_the_help()
{
    TEST_ASSERT_TRUE(ui_row_rect(ui_row_y(0)).y + ui_row_rect(ui_row_y(0)).h <= ui_row_rect(ui_row_y(1)).y);
    for (int s = 0; s < int(ListScr::Count); s++) {
        MenuModel m;
        fillValues(m);
        openList(m, ListScr(s));
        render(m);
        const int n = listRows(ListScr(s));
        for (int r = 1; r < n; r++) {
            const std::string what = "screen " + std::to_string(s) + " row " + std::to_string(r);
            memcpy(g_before, g_fb, sizeof g_fb);
            m.key(MenuKey::Down, true);
            renderChanges(m);
            // Disks: its cards and rows, no help panel.
            const UiRect help = ListScr(s) == ListScr::Disks ? m.rowRect(r) : ui_help_rect(n);
            assertChangesOnlyIn({r4(m.rowRect(r - 1)), r4(m.rowRect(r)), r4(help)}, what.c_str());
            memcpy(g_before, g_fb, sizeof g_fb);
            render(m);
            TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g_before, g_fb, sizeof g_fb, what.c_str());
        }
    }
    // WiFi's and DriveWire's rows: the two rows only.
    MenuModel w;
    openWifiScreen(w);
    render(w);
    memcpy(g_before, g_fb, sizeof g_fb);
    w.key(MenuKey::Down, true);
    renderChanges(w);
    assertChangesOnlyIn({r4(ui_row_rect(ui_row_y(0, WIFI_LIST_Y))), r4(ui_row_rect(ui_row_y(1, WIFI_LIST_Y)))}, "wifi");
    MenuModel d;
    openDwScreen(d);
    render(d);
    memcpy(g_before, g_fb, sizeof g_fb);
    d.key(MenuKey::Down, true);
    renderChanges(d);
    assertChangesOnlyIn({r4(ui_row_rect(ui_row_y(0, WIFI_LIST_Y))), r4(ui_row_rect(ui_row_y(1, WIFI_LIST_Y)))}, "dw");
}

// A value that changes on its own (menuPoll, a mount) repaints its row or panel alone, as a
// whole repaint would have it.
void test_a_live_value_touches_only_its_row()
{
    auto same = [](MenuModel& m, const char* what) {
        memcpy(g_before, g_fb, sizeof g_fb);
        render(m);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g_before, g_fb, sizeof g_fb, what);
    };
    MenuModel m;
    fillValues(m);
    openTile(m, MenuTile::Disks);
    render(m);
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setDrive(1, "ZAXXON.DSK");
    renderChanges(m);
    assertChangesOnlyIn({r4(m.rowRect(1))}, "drive name");
    same(m, "drive name");
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setDrive(0, nullptr);                     // the cursor's card: empty, its icon too
    renderChanges(m);
    assertChangesOnlyIn({r4(m.rowRect(0))}, "eject");
    same(m, "eject");

    MenuModel n;
    fillValues(n);
    openNetworkRow(n, NetworkRow::Network);
    render(n);
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(n.setWifi("10.0.0.1", WifiState::Connected));      // still connected: no glyph change
    renderChanges(n);
    assertChangesOnlyIn({r4(ui_row_rect(n.rowY(int(NetworkRow::Wifi))))}, "wifi row");
    same(n, "wifi row");
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(n.setDebugText("On (failed)"));
    renderChanges(n);
    assertChangesOnlyIn({r4(ui_row_rect(n.rowY(int(NetworkRow::Debug))))}, "debug row");
    same(n, "debug row");
    // A change of the connection: the WiFi row and the header's glyph.
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(n.setWifi("Connecting", WifiState::Connecting));
    renderChanges(n);
    assertChangesOnlyIn({r4(ui_row_rect(n.rowY(int(NetworkRow::Wifi)))), kHeaderWifi}, "wifi drops");
    same(n, "wifi drops");

    MenuModel d;
    openDwScreen(d);
    render(d);
    memcpy(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_TRUE(d.setDwPanel("Connected", 1234, 5678));
    renderChanges(d);
    assertChangesOnlyIn({{UI_ROW_X, WIFI_PANEL_Y, UI_ROW_W, WIFI_PANEL_H}}, "dw panel");
    same(d, "dw panel");
}

// Every ROW_ICON_* has its icon (STYLE_GUIDE 6.3), and the Disks rows show the floppy or the
// hard disk, the empty one when the drive is.
void test_row_icon_table_is_complete()
{
    for (int i = 0; i < ROW_ICON_COUNT; i++) {
        const MenuIcon* ic = row_icon(i);
        TEST_ASSERT_NOT_NULL_MESSAGE(ic, std::to_string(i).c_str());
        TEST_ASSERT_EQUAL_INT(16, ic->w);
        TEST_ASSERT_EQUAL_INT(12, ic->h);
    }
    TEST_ASSERT_NULL(row_icon(ROW_ICON_COUNT));
    TEST_ASSERT_NULL(row_icon(-1));
    TEST_ASSERT_TRUE(row_icon(ROW_ICON_FLOPPY) == &RICON_FLOPPY);
    TEST_ASSERT_TRUE(row_icon(ROW_ICON_FLOPPY_EMPTY) == &RICON_FLOPPY_EMPTY);
    TEST_ASSERT_TRUE(row_icon(ROW_ICON_HARDDISK_EMPTY) == &RICON_HARDDISK_EMPTY);
    MenuModel m;
    m.setDrive(0, "GAME.DSK");
    m.setDrive(kMenuHardDisk0 + 1, "OS9.VHD");
    openTile(m, MenuTile::Disks);
    toRow(m, int(DisksRow::Eject));
    render(m);
    // The drive cards' icons (Phase 4): at (+6, +9) on the card.
    const MenuIcon* const want[4] = {&RICON_FLOPPY, &RICON_FLOPPY_EMPTY, &RICON_HARDDISK_EMPTY, &RICON_HARDDISK};
    for (int d = 0; d < 4; d++) {
        memcpy(g_before, g_fb, sizeof g_fb);
        g_canvas.drawIcon(want[d], UI_BODY_X + 6, m.rowY(d) + 9, theme().icon_shadow);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g_before, g_fb, sizeof g_fb, std::to_string(d).c_str());
    }
}

// STYLE_GUIDE 7.3: the control of each row.
enum class Kind { None, Text, Pill, Toggle, Seg, Status };
static Kind controlAt(int y, const char* label)
{
    const uint8_t mark = px(UI_ROW_RX - 3, y + 7);
    if (toggleAt(y) >= 0) return Kind::Toggle;
    if (!segmentAt(y).empty()) return Kind::Seg;
    for (const Text& t : g_canvas.texts)
        if (onRowBand(t, y) && t.s == "\x10" && t.x == UI_ROW_RX - 8 && t.fg == theme().dim) return Kind::Status;
    if (mark == raw(theme().chip_bg)) return Kind::Pill;
    return valueAt(y, label).empty() ? Kind::None : Kind::Text;
}
void test_each_row_has_the_control_the_style_guide_gives_it()
{
    struct Want {
        ListScr s;
        const char* label;
        Kind kind;
    };
    static const Want kWant[] = {
        {ListScr::Setup, "Mouse stick", Kind::Seg},      {ListScr::Setup, "Key stick", Kind::Seg},
        {ListScr::Setup, "Keyboard", Kind::Pill},
        {ListScr::Setup, "Perf overlay", Kind::Toggle},  {ListScr::Setup, "Machine", Kind::Pill},
        {ListScr::Setup, "Serial port", Kind::Pill},
        {ListScr::Serial, "Port", Kind::Seg},            {ListScr::Serial, "Mode", Kind::Seg},
        {ListScr::Serial, "Baud", Kind::Pill},
        {ListScr::Machine, "Memory", Kind::Seg},         {ListScr::Machine, "CPU", Kind::Seg},
        {ListScr::Machine, "Monitor", Kind::Seg},        {ListScr::Machine, "COMPOSITE-RGB Artifact", Kind::Seg},
        {ListScr::Keyboard, "Keyboard Mode", Kind::Pill}, {ListScr::Keyboard, "Keyboard Language", Kind::Pill},
        {ListScr::Keyboard, "Key Mapper", Kind::Pill},
        {ListScr::Network, "Network", Kind::Toggle},     {ListScr::Network, "WiFi", Kind::Status},
        {ListScr::Network, "DriveWire", Kind::Pill},     {ListScr::Network, "Debug Server", Kind::Status},
        {ListScr::Cartridge, "Cartridge", Kind::Text},   {ListScr::Cartridge, "Load cartridge...", Kind::None},
        {ListScr::Cartridge, "Unload cartridge", Kind::None},
        {ListScr::Disks, "Eject", Kind::Pill},           {ListScr::Disks, "New blank disk", Kind::Pill},
    };
    for (const Want& w : kWant) {
        for (bool hl : {false, true}) {
            MenuModel m;
            fillValues(m);
            openList(m, w.s);
            int row = -1;
            render(m);
            for (int r = 0; r < listRows(w.s) && row < 0; r++)
                if (onRow(w.label, m.rowY(r))) row = r;
            TEST_ASSERT_TRUE_MESSAGE(row >= 0, w.label);
            toRow(m, hl ? row : (row + 1) % listRows(w.s));
            render(m);
            const std::string what = std::string(w.label) + (hl ? " (selected)" : "");
            TEST_ASSERT_EQUAL_INT_MESSAGE(int(w.kind), int(controlAt(m.rowY(row), w.label)), what.c_str());
        }
    }
    // The segment of the row with the focus is YELLOW, the others accent.
    MenuModel m;
    openMachine(m);
    render(m);
    const int seg = UI_ROW_RX - (int(strlen("2048K")) * 8 + 12) + 2;     // 512K is current: left of 2048K
    TEST_ASSERT_EQUAL_HEX8(raw(MC_YELLOW), px(seg - (4 * 8 + 12), m.rowY(0) + 3));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().accent), px(UI_ROW_RX - (4 * 8 + 12) - (4 * 8 + 12) + 2, m.rowY(1) + 3));
    // Network's (restart) in warn when the saved setting is not what runs; the WiFi dot GREEN
    // while connected.
    MenuModel n;
    fillValues(n);
    n.setNetwork(false, true);
    openNetworkRow(n, NetworkRow::Wifi);
    render(n);
    TEST_ASSERT_TRUE(onRow("(restart)", n.rowY(0)));
    TEST_ASSERT_EQUAL_UINT16(theme().warn, find("(restart)")->fg);
    TEST_ASSERT_EQUAL_UINT16(MC_GREEN, find("192.168.8.190")->fg);
}

// Lists key bar (STYLE_GUIDE 5.5): only the keys that work. Left/Right change nothing on
// Cartridge, so its bar has no Change.
void test_the_key_bar_lists_only_the_keys_that_work()
{
    for (int s = 0; s < int(ListScr::Count); s++) {
        MenuModel m;
        openList(m, ListScr(s));
        render(m);
        const bool cart = ListScr(s) == ListScr::Cartridge;
        TEST_ASSERT_EQUAL_MESSAGE(!cart, shown("Change"), std::to_string(s).c_str());
        TEST_ASSERT_EQUAL_MESSAGE(!cart, shown("\x1b\x1a"), std::to_string(s).c_str());
        for (const char* k : {"\x18\x19", "Select", "ENTER", "Open", "ESC", "Back"}) TEST_ASSERT_TRUE_MESSAGE(shown(k), k);
        for (const Text& t : g_canvas.texts)
            if (t.s == "ENTER") TEST_ASSERT_EQUAL_INT(UI_KEYBAR_Y + 1, t.y);
    }
    // Cartridge: Left and Right do nothing on any row.
    MenuModel c;
    c.setCart("/coco/carts/game.ccc", "", false);
    openTile(c, MenuTile::Cartridge);
    for (int r = 0; r < int(CartRow::Count); r++) {
        toRow(c, r);
        TEST_ASSERT_TRUE(c.key(MenuKey::Left, true) == MenuAct::None);
        TEST_ASSERT_TRUE(c.key(MenuKey::Right, true) == MenuAct::None);
        TEST_ASSERT_TRUE(c.screen() == MenuScreen::Cartridge && c.popup() == MenuPopup::None);
    }
}

// The help panel (STYLE_GUIDE 5.3): a pair of lines for every row, 6 px under the last row,
// none cut (the panel holds 68 columns), and it follows the cursor.
void test_every_row_has_its_help()
{
    for (int s = 0; s < int(ListScr::Count); s++) {
        if (ListScr(s) == ListScr::Disks) continue;     // Phase 4: drive cards, no room for a panel
        MenuModel m;
        openList(m, ListScr(s));
        const int n = listRows(ListScr(s));
        const UiRect h = ui_help_rect(n);
        TEST_ASSERT_EQUAL_INT(m.rowY(n - 1) + UI_ROW_H + 6, h.y);
        std::string last;
        for (int r = 0; r < n; r++) {
            toRow(m, r);
            render(m);
            const Text* a = nullptr;
            const Text* b = nullptr;
            for (const Text& t : g_canvas.texts) {
                if (t.y == h.y + 3 && t.x == h.x + 24) a = &t;
                if (t.y == h.y + 12 && t.x == h.x + 24) b = &t;
            }
            const std::string what = "screen " + std::to_string(s) + " row " + std::to_string(r);
            TEST_ASSERT_NOT_NULL_MESSAGE(a, what.c_str());
            TEST_ASSERT_NOT_NULL_MESSAGE(b, what.c_str());
            TEST_ASSERT_TRUE_MESSAGE(a->s.size() >= 10 && a->s.size() <= 68, what.c_str());
            TEST_ASSERT_TRUE_MESSAGE(b->s.size() >= 10 && b->s.size() <= 68, what.c_str());
            TEST_ASSERT_EQUAL_UINT16(theme().text, a->fg);
            TEST_ASSERT_EQUAL_UINT16(theme().dim, b->fg);
            TEST_ASSERT_TRUE_MESSAGE(a->s + b->s != last, what.c_str());      // its own
            last = a->s + b->s;
            TEST_ASSERT_EQUAL_HEX8(raw(theme().panel), px(h.x + h.w - 5, h.y + 11));
        }
    }
}

// A list screen, then About and the Key Mapper, then back: each paints its window over the last
// one's, as a whole paint of it would leave the buffer.
void test_a_list_screen_to_an_old_screen_and_back_paints_cleanly()
{
    touch(g_root, "A.DSK");
    memset(g_fb, kUntouched, sizeof g_fb);
    MenuModel m;
    openTile(m, MenuTile::Disks);
    renderChanges(m);
    assertMidnightFrame("disks");
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    browse(m, "/");
    renderChanges(m);
    assertMidnightFrame("browser");         // Phase 4: the Browser is a Midnight screen too
    auto fresh = [&m](const char* what) {
        memcpy(g_before, g_fb, sizeof g_fb);
        render(m);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g_before, g_fb, sizeof g_fb, what);      // as a fresh whole paint
    };
    fresh("browser");
    m.hideList();
    renderChanges(m);
    assertMidnightFrame("disks again");
    fresh("disks again");
    // Disks, the main menu, About (old), back to Disks and the Browser.
    m.key(MenuKey::Esc, true);
    openTile(m, MenuTile::About);
    renderChanges(m);
    assertMidnightFrame("about");
    fresh("about");
    m.key(MenuKey::Esc, true);
    openTile(m, MenuTile::Disks);
    renderChanges(m);
    assertMidnightFrame("disks after about");
    fresh("disks after about");
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    browse(m, "/");
    renderChanges(m);
    assertMidnightFrame("browser after about");
    fresh("browser after about");
    m.hideList();
    // The Keyboard screen and the Key Mapper.
    m.key(MenuKey::Esc, true);
    openKeyboardRow(m, KeyboardRow::KeyMapper);
    renderChanges(m);
    assertMidnightFrame("keyboard");
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::KeyMapper);
    renderChanges(m);
    assertMidnightFrame("key mapper");
    fresh("key mapper");
    m.key(MenuKey::Esc, true);
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Keyboard);
    renderChanges(m);
    assertMidnightFrame("keyboard again");
}

// Fix round: a long value on the WiFi and DriveWire rows (a 63-character host, a 32-character
// saved SSID) is cut to the room right of its label; the panels' values start after their
// longest label and stay inside the card.
void test_long_values_stay_right_of_their_labels()
{
    auto check = [](const char* label, int y, const char* what) {
        const Text* l = nullptr;
        const Text* v = nullptr;
        for (const Text& t : g_canvas.texts)
            if (onRowBand(t, y)) (t.s == label ? l : v) = &t;
        TEST_ASSERT_NOT_NULL_MESSAGE(l, what);
        TEST_ASSERT_NOT_NULL_MESSAGE(v, what);
        TEST_ASSERT_TRUE_MESSAGE(l->x + g_canvas.textWidth(l->s.c_str()) + 16 <= v->x, what);
        TEST_ASSERT_EQUAL_INT_MESSAGE(UI_ROW_RX, v->x + g_canvas.textWidth(v->s.c_str()), what);
        TEST_ASSERT_EQUAL_MESSAGE('~', v->s.back(), what);
    };
    MenuModel d;
    openDwScreen(d);
    d.setDwSaved(true, dwOf(std::string(63, 'h').c_str(), 6800));
    d.setDwPanel(std::string(63, 'x').c_str(), 4294967295u, 4294967295u);
    for (bool hl : {false, true}) {
        toDwRow(d, hl ? DwRow::Server : DwRow::Enable);
        render(d);
        check("Server", ui_row_y(int(DwRow::Server), WIFI_LIST_Y), "dw host");
    }
    // DriveWire's panel: "Link" and "Bytes", their values after them, inside the card.
    for (const char* label : {"Link", "Bytes"}) {
        const Text* l = find(label);
        TEST_ASSERT_NOT_NULL(l);
        for (const Text& t : g_canvas.texts)
            if (t.y == l->y && &t != l) {
                TEST_ASSERT_TRUE(l->x + g_canvas.textWidth(label) + 8 <= t.x);
                TEST_ASSERT_TRUE(t.x + g_canvas.textWidth(t.s.c_str()) <= UI_ROW_X + UI_ROW_W - 8);
            }
    }
    MenuModel w;
    openWifiScreen(w);
    w.setWifiSaved(std::string(32, 'S').c_str());
    WifiPanel p = {"Connected", "", "255.255.255.255"};
    snprintf(p.ssid, sizeof p.ssid, "%s", std::string(32, 'Q').c_str());
    snprintf(p.dw, sizeof p.dw, "%s", std::string(63, 'D').c_str());
    w.setWifiPanel(p);
    w.key(MenuKey::Down, true);                 // onto Connect (saved)
    TEST_ASSERT_EQUAL_INT(int(WifiRow::Connect), w.wifiRow());
    render(w);
    const std::string saved = valueAt(ui_row_y(int(WifiRow::Connect), WIFI_LIST_Y), "Connect (saved)");
    TEST_ASSERT_TRUE(saved.size() == 32 || saved.back() == '~');
    const Text* l = nullptr;
    for (const Text& t : g_canvas.texts)
        if (t.s == "Connect (saved)") l = &t;
    for (const Text& t : g_canvas.texts)
        if (t.s == saved) TEST_ASSERT_TRUE(l->x + g_canvas.textWidth(l->s.c_str()) + 16 <= t.x);
    // WiFi's panel: every value right of the longest label ("DriveWire") and inside the card.
    const Text* dwl = find("DriveWire");
    for (const Text& t : g_canvas.texts)
        if (t.y >= WIFI_PANEL_Y && t.y < WIFI_PANEL_Y + WIFI_PANEL_H && t.x > dwl->x && t.fg == theme().text) {
            TEST_ASSERT_TRUE(dwl->x + g_canvas.textWidth("DriveWire") + 8 <= t.x);
            TEST_ASSERT_TRUE(t.x + g_canvas.textWidth(t.s.c_str()) <= UI_ROW_X + UI_ROW_W - 8);
        }
    TEST_ASSERT_NOT_NULL(find("DDDDDDDD~"));
}

// Fix round: the selected row's icon sits on a card_lo well (the light WiFi arcs on sel).
void test_selected_row_icon_has_a_dark_well()
{
    MenuModel m;
    openNetworkRow(m, NetworkRow::Wifi);
    render(m);
    const int y = m.rowY(int(NetworkRow::Wifi));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().card_lo), px(UI_ROW_X + 5, y + 7));     // the well, left of the icon
    TEST_ASSERT_EQUAL_HEX8(raw(theme().sel), px(UI_ROW_X + 41, y + 7));        // the face after it
    const int other = m.rowY(int(NetworkRow::DriveWire));
    TEST_ASSERT_EQUAL_HEX8(raw(theme().win), px(UI_ROW_X + 5, other + 7));     // not on other rows
}

// Task 63: what a paint writes to the menu buffer (every byte can stall the VGA interrupt's
// PSRAM reads): the bytes written and those written twice in one paint, from the canvas's
// host-only counter. The budgets are the measured values plus a little.
static uint8_t g_seen[W * H];
struct Cost {
    long bytes, twice;
};
static Cost paintCost(MenuModel& m)
{
    g_canvas.c.countWrites(g_seen);
    renderChanges(m);
    const Cost c{g_canvas.c.written(), g_canvas.c.overdrawn()};
    g_canvas.c.countWrites(nullptr);
    return c;
}
static void assertCost(Cost c, long maxBytes, long maxTwice, const std::string& what)
{
    char msg[160];
    snprintf(msg, sizeof msg, "%s: %ld bytes, %ld twice", what.c_str(), c.bytes, c.twice);
    TEST_ASSERT_TRUE_MESSAGE(c.bytes <= maxBytes && c.twice <= maxTwice, msg);
}
void test_paints_stay_in_their_write_budget()
{
    const long row = long(ui_row_rect(0).w) * ui_row_rect(0).h;        // 9894: a row's footprint
    MenuModel m;
    fillValues(m);
    m.reopen();
    assertCost(paintCost(m), W * H + 1500, 1500, "main, first paint");      // the screen once
    for (MenuKey k : {MenuKey::Right, MenuKey::Down, MenuKey::Left, MenuKey::Up}) {
        m.key(k, true);
        // Two tiles and the description line; twice: the selected label's bold copy.
        assertCost(paintCost(m), 25000, 600, "main move");
    }
    m.key(MenuKey::Enter, true);                 // the tile at the top left: Disks
    assertCost(paintCost(m), 143000, 2000, "list entry");      // the window's area, about once
    m.key(MenuKey::Esc, true);
    assertCost(paintCost(m), 143000, 1500, "main from a list");
    const long card = long(ui_drive_card_rect(0).w) * ui_drive_card_rect(0).h;     // 19856: a drive card's
    for (int s = 0; s < int(ListScr::Count); s++) {
        MenuModel l;
        fillValues(l);
        openList(l, ListScr(s));
        render(l);
        for (int r = 1; r < listRows(ListScr(s)); r++) {
            l.key(MenuKey::Down, true);
            // Two rows and the help's lines (at most 2 x 68 cells of 8x8), each byte once. Disks:
            // two drive cards (or a card and a row, or two rows), no help.
            const long most = ListScr(s) == ListScr::Disks ? (r < kMenuDrives ? 2 * card : r == kMenuDrives ? card + row : 2 * row)
                                                           : 2 * row + 2 * 68 * 64;
            assertCost(paintCost(l), most, 0, "list move, screen " + std::to_string(s) + " row " + std::to_string(r));
        }
    }
    MenuModel d;
    fillValues(d);
    openTile(d, MenuTile::Disks);
    render(d);
    d.setDrive(1, "ZAXXON.DSK");
    assertCost(paintCost(d), card, 0, "live value");          // its card
    d.key(MenuKey::Down, true);
    d.key(MenuKey::Down, true);
    d.key(MenuKey::Down, true);
    d.key(MenuKey::Down, true);
    paintCost(d);
    d.key(MenuKey::Right, true);                    // Eject's drive
    assertCost(paintCost(d), row, 0, "live value, a row");
    MenuModel w;
    openWifiScreen(w);
    render(w);
    w.key(MenuKey::Down, true);
    assertCost(paintCost(w), 2 * row, 0, "wifi move");
    MenuModel p;
    p.reopen();
    render(p);
    openTile(p, MenuTile::Reset);
    assertCost(paintCost(p), 42500, 2500, "popup");                 // the dialog, about once
    p.key(MenuKey::Down, true);
    assertCost(paintCost(p), 11500, 400, "popup move");             // two option rows sharing a row
}

// --- Phase 4: Disks and the Browser in the Midnight style ---------------------------------

// A Browser of drive d (kMenuCartSlot: the cartridge one) on folder of the test's volume.
static void browseFor(MenuModel& m, const char* folder, int d)
{
    m.setFolder(folder);
    m.showList(d);                              // readFolder lists what drive_ asks for
    m.readFolder(g_root, g_block, sizeof g_block);
    m.showList(d);
}
// The row of the page that shows this name, or -1.
static int fileRow(const char* name)
{
    for (const Text& t : g_canvas.texts)
        if (t.s == name && t.x == UI_FL_X + UI_FL_NAME_DX)
            for (int k = 0; k < UI_FL_ROWS; k++)
                if (t.y == ui_fl_row_y(k) + 2) return k;
    return -1;
}
// The badges drawn on row k, left to right.
static std::vector<const Text*> badgesOn(int k)
{
    std::vector<const Text*> out;
    for (const Text& t : g_canvas.texts)
        if (t.y == ui_fl_row_y(k) + 2 && t.fg == MC_BADGE_TEXT) out.push_back(&t);
    return out;
}
// Nothing outside the window and its shadow changed from kUntouched.
static void assertOnlyInWindow(const char* what)
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const bool outside = x < UI_WX || x >= UI_WX + UI_WW + 2 || y < UI_WY || y >= UI_WY + UI_WH + 2;
            if (outside && px(x, y) != kUntouched) {
                char msg[96];
                snprintf(msg, sizeof msg, "%s: pixel (%d, %d) outside the window", what, x, y);
                TEST_FAIL_MESSAGE(msg);
            }
        }
}
static void untouchOutsideTheWindow()
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (x < UI_WX || x >= UI_WX + UI_WW + 2 || y < UI_WY || y >= UI_WY + UI_WH + 2) g_fb[y * W + (x ^ 2)] = kUntouched;
}

// Disks and the Browser (drives, hard disks, cartridges) paint their whole frame in the
// Midnight colours only, and entered from another Midnight screen they paint only the window.
void test_disks_and_browser_paint_the_window_in_midnight_colours_only()
{
    makeDir("/a/sub");
    touch(g_a, "GAME.DSK");
    touch(g_a, "OS9.VHD");
    touch(g_a, "PAK.CCC");
    touch(g_a, "PAK2.ROM");
    for (int s = 0; s < 4; s++) {
        memset(g_fb, kUntouched, sizeof g_fb);
        g_nonMidnight = 0;
        MenuModel m;
        fillValues(m);
        m.reopen();
        render(m);                              // the main menu, black around it
        openTile(m, MenuTile::Disks);
        toRow(m, int(DisksRow::Hard1));
        if (s > 0) browseFor(m, "/a/", s == 1 ? 0 : s == 2 ? kMenuHardDisk0 : kMenuCartSlot);
        m.setStatus("A status line");
        untouchOutsideTheWindow();
        renderChanges(m);
        const std::string what = "screen " + std::to_string(s);
        assertOnlyInWindow(what.c_str());
        render(m);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                if (px(x, y) == kUntouched) g_fb[y * W + (x ^ 2)] = raw(MC_K);
        assertMidnightFrame(what.c_str());
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_nonMidnight, what.c_str());
        TEST_ASSERT_EQUAL_INT_MESSAGE(UI_STATUS_Y, find("A status line")->y, what.c_str());
    }
}

// STYLE_GUIDE 7.2: a card per drive, its icon (the empty one when empty), the LED GREEN
// mounted or D empty, the selected card sel with its sel_ring ring 2 px out, the others card.
void test_drive_cards_show_empty_and_mounted()
{
    MenuModel m;
    m.setDrive(0, "GAME.DSK");
    m.setDrive(kMenuHardDisk0, "NITROS9.VHD");
    openTile(m, MenuTile::Disks);
    toRow(m, int(DisksRow::Drive1));
    render(m);
    const bool mounted[4] = {true, false, true, false};
    for (int d = 0; d < 4; d++) {
        const int y = m.rowY(d);
        TEST_ASSERT_EQUAL_INT(UI_BODY_Y + d * UI_CARD_PITCH, y);
        const UiRect led = ui_drive_led_rect(y);
        TEST_ASSERT_EQUAL_HEX8(raw(MC_K), px(led.x, led.y));
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(raw(mounted[d] ? MC_LED_MOUNTED : MC_LED_EMPTY), px(led.x + 3, led.y + 3),
                                       std::to_string(d).c_str());
        const bool sel = d == 1;
        TEST_ASSERT_EQUAL_HEX8(raw(sel ? theme().sel : theme().card), px(UI_BODY_X + 40, y + 20));
        TEST_ASSERT_EQUAL_HEX8(raw(sel ? theme().sel_ring : theme().win), px(UI_BODY_X + 100, y - 2));
    }
    TEST_ASSERT_TRUE(onCard("- empty -", m.rowY(1), 17));
    TEST_ASSERT_TRUE(onCard("- empty -", m.rowY(3), 17));
    // A mount repaints its card alone, as a whole repaint would.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setDrive(1, "ZAXXON.DSK");
    renderChanges(m);
    assertChangesOnlyIn({r4(m.rowRect(1))}, "mount");
    TEST_ASSERT_EQUAL_HEX8(raw(MC_LED_MOUNTED), px(ui_drive_led_rect(m.rowY(1)).x + 3, ui_drive_led_rect(m.rowY(1)).y + 3));
    memcpy(g_before, g_fb, sizeof g_fb);
    render(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    // The Eject and New blank disk rows under the cards keep their pills.
    TEST_ASSERT_TRUE(onRow("Eject", m.rowY(int(DisksRow::Eject))));
    TEST_ASSERT_TRUE(onRow("New blank disk", m.rowY(int(DisksRow::NewBlank))));
    TEST_ASSERT_TRUE(m.rowRect(kMenuDrives - 1).y + m.rowRect(kMenuDrives - 1).h <= m.rowRect(int(DisksRow::Eject)).y);
    TEST_ASSERT_TRUE(m.rowRect(int(DisksRow::NewBlank)).y + UI_ROW_PITCH <= ui_status_line_rect().y);
}

// The type icon of each row (STYLE_GUIDE 7.2), folder names YELLOW, files in text, the cursor's
// row on sel with label_sel; the Browser key bar.
void test_browser_type_icons_and_colours()
{
    makeDir("/a/sub");
    touch(g_a, "GAME.DSK");
    touch(g_a, "OS9.VHD");
    touch(g_a, "PAK.CCC");
    touch(g_a, "PAK2.ROM");
    struct Want {
        int drive;
        const char* name;
        const MenuIcon* icon;
    };
    static const Want kWant[] = {
        {0, "..", &RICON_UP},          {0, "sub", &RICON_FOLDER},           {0, "GAME.DSK", &RICON_FLOPPY},
        {kMenuHardDisk0, "OS9.VHD", &RICON_HARDDISK}, {kMenuCartSlot, "PAK.CCC", &RICON_CART}, {kMenuCartSlot, "PAK2.ROM", &RICON_CART},
    };
    for (const Want& w : kWant) {
        MenuModel m;
        browseFor(m, "/a/", w.drive);
        m.key(MenuKey::End, true);              // the cursor on the last row, not these
        if (std::string(w.name) == m.list().name(m.listCursor())) m.key(MenuKey::Home, true);
        render(m);
        const int k = fileRow(w.name);
        TEST_ASSERT_TRUE_MESSAGE(k >= 0, w.name);
        memcpy(g_before, g_fb, sizeof g_fb);
        g_canvas.drawIcon(w.icon, UI_FL_X + 6, ui_fl_row_y(k), theme().icon_shadow);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g_before, g_fb, sizeof g_fb, w.name);
        const bool folder = w.icon == &RICON_UP || w.icon == &RICON_FOLDER;
        TEST_ASSERT_EQUAL_UINT16_MESSAGE(folder ? MC_FOLDER : theme().text, find(w.name)->fg, w.name);
        TEST_ASSERT_FALSE(highlighted(w.name));
        // The key bar: Mount, or Load for a pak.
        TEST_ASSERT_TRUE(shown(w.drive == kMenuCartSlot ? "Load" : "Mount"));
        for (const char* key : {"\x18\x19", "Select", "PgUp/PgDn", "Page", "Home/End", "ENTER", "ESC", "Back"})
            TEST_ASSERT_TRUE_MESSAGE(shown(key), key);
    }
    MenuModel m;
    browseFor(m, "/a/", 0);
    moveCursorTo(m, "sub");
    render(m);
    TEST_ASSERT_TRUE(highlighted("sub"));
    TEST_ASSERT_EQUAL_UINT16(theme().label_sel, find("sub")->fg);
    TEST_ASSERT_EQUAL_UINT16(theme().label_sel, find("<DIR>")->fg);
}

// Mount badges (STYLE_GUIDE 3.2, 7.2): after a mounted name, D0 / D1 GREEN, HD0 / HD1 ORANGE,
// K text, one a drive, in drive order; none on a pak's list. A mount repaints those rows alone.
void test_browser_mount_badges()
{
    touch(g_a, "GAME.DSK");
    touch(g_a, "OTHER.DSK");
    touch(g_a, "OS9.VHD");
    touch(g_a, "NITROS9.VHD");
    MenuModel m;
    m.setDrive(0, "GAME.DSK");
    m.setDrive(1, "GAME.DSK");
    m.setDrive(kMenuHardDisk0, "OS9.VHD");
    m.setDrive(kMenuHardDisk0 + 1, "OS9.VHD");
    browseFor(m, "/a/", 0);
    render(m);
    int k = fileRow("GAME.DSK");
    TEST_ASSERT_TRUE(k >= 0);
    std::vector<const Text*> b = badgesOn(k);
    TEST_ASSERT_EQUAL_INT(2, int(b.size()));
    TEST_ASSERT_EQUAL_STRING("D0", b[0]->s.c_str());
    TEST_ASSERT_EQUAL_STRING("D1", b[1]->s.c_str());
    TEST_ASSERT_EQUAL_INT(UI_FL_X + UI_FL_NAME_DX + 8 * 8 + 6 + 2, b[0]->x);     // 6 px after the name, pad 2
    TEST_ASSERT_TRUE(b[1]->x > b[0]->x + 16);
    for (const Text* t : b) TEST_ASSERT_EQUAL_HEX8(raw(MC_BADGE_FLOPPY), px(t->x - 1, t->y + 3));
    TEST_ASSERT_EQUAL_INT(0, int(badgesOn(fileRow("OTHER.DSK")).size()));
    // D1 moves to OTHER.DSK: only those two rows change, as a whole repaint would have them.
    memcpy(g_before, g_fb, sizeof g_fb);
    m.setDrive(1, "OTHER.DSK");
    renderChanges(m);
    const int other = fileRow("OTHER.DSK");
    assertChangesOnlyIn({r4(ui_fl_row_rect(k)), r4(ui_fl_row_rect(other))}, "remount");
    TEST_ASSERT_EQUAL_INT(1, int(badgesOn(other).size()));
    memcpy(g_before, g_fb, sizeof g_fb);
    render(m);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_fb, sizeof g_fb);
    TEST_ASSERT_EQUAL_INT(1, int(badgesOn(k).size()));

    MenuModel h;
    h.setDrive(kMenuHardDisk0, "OS9.VHD");
    h.setDrive(kMenuHardDisk0 + 1, "OS9.VHD");
    browseFor(h, "/a/", kMenuHardDisk0 + 1);
    moveCursorTo(h, "OS9.VHD");                 // on the selected row too
    render(h);
    b = badgesOn(fileRow("OS9.VHD"));
    TEST_ASSERT_EQUAL_INT(2, int(b.size()));
    TEST_ASSERT_EQUAL_STRING("HD0", b[0]->s.c_str());
    TEST_ASSERT_EQUAL_STRING("HD1", b[1]->s.c_str());
    for (const Text* t : b) TEST_ASSERT_EQUAL_HEX8(raw(MC_BADGE_HD), px(t->x - 1, t->y + 3));
    TEST_ASSERT_TRUE(highlighted("OS9.VHD"));
    TEST_ASSERT_EQUAL_INT(0, int(badgesOn(fileRow("NITROS9.VHD")).size()));

    // A pak's list has no drives.
    touch(g_a, "GAME.CCC");
    MenuModel c;
    c.setDrive(0, "GAME.CCC");
    browseFor(c, "/a/", kMenuCartSlot);
    render(c);
    TEST_ASSERT_EQUAL_INT(0, int(badgesOn(fileRow("GAME.CCC")).size()));
}

// A name longer than 36 characters is cut with a ~ (as the drive keeps it), and its badges come
// after the cut name, not over it.
void test_a_long_file_name_is_cut_before_its_badges()
{
    const std::string name = std::string(50, 'L') + ".dsk";
    touch(g_a, name);
    MenuModel m;
    m.setDrive(0, name.c_str());
    m.setDrive(1, name.c_str());
    browseFor(m, "/a/", 0);
    render(m);
    const std::string cut = std::string(35, 'L') + "~";
    const int k = fileRow(cut.c_str());
    TEST_ASSERT_TRUE(k >= 0);
    const std::vector<const Text*> b = badgesOn(k);
    TEST_ASSERT_EQUAL_INT(2, int(b.size()));
    TEST_ASSERT_TRUE(b[0]->x >= UI_FL_X + UI_FL_NAME_DX + 36 * 8 + 6);
    TEST_ASSERT_TRUE(b[1]->x + 2 * 8 + 2 <= ui_fl_row_rect(k).x + ui_fl_row_rect(k).w);
}

// The scrollbar: a card track, an accent thumb that follows the page; none on a short list.
void test_browser_scrollbar_follows_the_page()
{
    MenuModel m;
    fill(m, 60);
    m.showList(0);
    render(m);
    const UiRect sb = ui_fl_scrollbar_rect();
    TEST_ASSERT_EQUAL_HEX8(raw(theme().accent), px(sb.x + 1, sb.y));               // at the top
    TEST_ASSERT_EQUAL_HEX8(raw(theme().card), px(sb.x + 1, sb.y + sb.h - 1));
    for (int i = 0; i < 3; i++) m.key(MenuKey::PageDown, true);
    renderChanges(m);
    TEST_ASSERT_EQUAL_HEX8(raw(theme().card), px(sb.x + 1, sb.y));                 // mid-list
    TEST_ASSERT_EQUAL_HEX8(raw(theme().card), px(sb.x + 1, sb.y + sb.h - 1));
    int thumb = 0;
    for (int y = sb.y; y < sb.y + sb.h; y++) thumb += px(sb.x + 1, y) == raw(theme().accent);
    TEST_ASSERT_EQUAL_INT(sb.h * UI_FL_ROWS / 60, thumb);
    TEST_ASSERT_TRUE(shown("31/60"));
    MenuModel s;
    for (const char* n : {"x.dsk", "y.dsk", "z.dsk"}) touch(g_b, n);
    TEST_ASSERT_TRUE(load(s.list(), g_b));
    s.showList(0);
    render(s);
    for (int y = sb.y; y < sb.y + sb.h; y++) TEST_ASSERT_EQUAL_HEX8(raw(theme().card), px(sb.x + 1, y));
}

// Task 64: the Browser's and Disks' paints, in bytes written and written twice.
void test_disks_and_browser_stay_in_their_write_budget()
{
    const long frow = long(ui_fl_row_rect(0).w) * ui_fl_row_rect(0).h;               // 7994
    const long pos = long(ui_fl_position_rect().w) * ui_fl_position_rect().h;        // 512
    const long sb = long(ui_fl_scrollbar_rect().w) * ui_fl_scrollbar_rect().h;        // 420
    const long card = long(ui_drive_card_rect(0).w) * ui_drive_card_rect(0).h;
    char name[32];
    for (int i = 0; i < 40; i++) {
        snprintf(name, sizeof name, "f%03d.dsk", i);
        touch(g_a, name);
    }
    makeDir("/a/sub");
    MenuModel m;
    fillValues(m);
    m.setDrive(0, "f001.dsk");
    m.reopen();
    paintCost(m);
    openTile(m, MenuTile::Disks);
    assertCost(paintCost(m), 143000, 2000, "disks entry");
    m.key(MenuKey::Down, true);
    assertCost(paintCost(m), 2 * card, 0, "disks move");
    m.key(MenuKey::Up, true);
    paintCost(m);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    browseFor(m, "/a/", 0);
    assertCost(paintCost(m), 143000, 2000, "browser entry");
    m.key(MenuKey::Down, true);
    assertCost(paintCost(m), 2 * frow + pos, 0, "browser move");
    m.key(MenuKey::PageDown, true);
    m.key(MenuKey::PageDown, true);
    assertCost(paintCost(m), UI_FL_ROWS * frow + sb + pos, 0, "browser page");
    m.setDrive(1, "f015.dsk");             // on the page: its row alone
    assertCost(paintCost(m), frow, 0, "browser badge");
    TEST_ASSERT_TRUE(enterOn(m, "..") == MenuAct::ReadFolder);
    // The header (its wordmark and title faux bold: written twice), the rows, the scrollbar, the
    // position.
    assertCost(paintCost(m), 594L * 20 + 1500 + UI_FL_ROWS * frow + sb + pos, 1500, "browser folder");
}

// --- Phase 5: About, the Key Mapper and Debug in the Midnight style ------------------------

// Every screen, as a place to go from the main menu.
enum class Scr { Main, Disks, Browser, Cartridge, Setup, Machine, Keyboard, Network, Wifi, DriveWire, About,
                 KmList, KmTest, KmCapture, DbgStatus, DbgMemory, DbgDump, Count };
static void debugPage(MenuModel& m, DebugPage p)
{
    for (int i = 0; i < 3 && m.debug().page() != p; i++) m.key(MenuKey::Right, true);
    TEST_ASSERT_TRUE(m.debug().page() == p);
}
// From wherever m is to the main menu, as Esc (and menu.cpp's CloseList) takes it.
static void toMain(MenuModel& m)
{
    for (int i = 0; i < 10 && m.screen() != MenuScreen::Main; i++)
        if (m.key(MenuKey::Esc, true) == MenuAct::CloseList) m.hideList();
    TEST_ASSERT_TRUE(m.screen() == MenuScreen::Main);
}
// From the main menu to s, with something on show; nothing painted on the way.
static void openScr(MenuModel& m, emu::KeyRemap& remap, Scr s)
{
    switch (s) {
    case Scr::Main:      break;
    case Scr::Disks:     openTile(m, MenuTile::Disks); break;
    case Scr::Browser:
        openTile(m, MenuTile::Disks);
        TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
        browse(m, "/");
        break;
    case Scr::Cartridge: openTile(m, MenuTile::Cartridge); break;
    case Scr::Setup:     openTile(m, MenuTile::Setup); break;
    case Scr::Machine:   openMachine(m); break;
    case Scr::Keyboard:  openKeyboardRow(m, KeyboardRow::Mode); break;
    case Scr::Network:   openNetworkRow(m, NetworkRow::Network); break;
    case Scr::Wifi:      openWifiScreen(m); break;
    case Scr::DriveWire: openDwScreen(m); break;
    case Scr::About:     openTile(m, MenuTile::About); break;
    case Scr::KmList:
    case Scr::KmTest:
    case Scr::KmCapture:
        openKeyMapper(m, remap);
        if (s == Scr::KmTest) {
            m.key(MenuKey::KeyT, true);
            m.rawKey(0x1C, 20, true, "A", "A");
            m.rawKey(0x21, 77, true, "F7", "x");
        } else if (s == Scr::KmCapture) {
            goToKey(m, "@");
            m.key(MenuKey::Enter, true);
        } else {
            goToKey(m, ";");
        }
        break;
    default: {
        openTile(m, MenuTile::Debug);
        const DebugPage p = s == Scr::DbgStatus ? DebugPage::Status : s == Scr::DbgMemory ? DebugPage::Memory : DebugPage::DumpRam;
        debugPage(m, p);
        m.debug().setState(sampleState(true));
        DebugWindow w;
        w.addr = m.debug().addr();
        for (int i = 0; i < kDbgDumpBytes; i++) w.bytes[i] = uint8_t(i * 7);
        m.debug().setWindow(w);
        DumpView v;
        snprintf(v.name, sizeof v.name, "DUMP001");
        m.debug().setDump(v);
        break;
    }
    }
}

// Every screen to every other: the second paints over the first exactly what a whole paint of
// it leaves (nothing of the first shows through), in the Midnight colours only, black outside.
void test_every_screen_to_every_other_paints_cleanly()
{
    touch(g_root, "A.DSK");
    memset(g_fb, kUntouched, sizeof g_fb);
    g_nonMidnight = 0;
    MenuModel m;
    emu::KeyRemap remap;
    remap.set(15, 0x21, 77);
    fillValues(m);
    render(m);
    for (int a = 0; a < int(Scr::Count); a++)
        for (int b = 0; b < int(Scr::Count); b++) {
            const std::string what = std::to_string(a) + " -> " + std::to_string(b);
            toMain(m);
            openScr(m, remap, Scr(a));
            renderChanges(m);
            toMain(m);
            openScr(m, remap, Scr(b));
            renderChanges(m);
            assertMidnightFrame(what.c_str());
            memcpy(g_before, g_fb, sizeof g_fb);
            render(m);
            TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g_before, g_fb, sizeof g_fb, what.c_str());
        }
    TEST_ASSERT_EQUAL_MESSAGE(0, g_nonMidnight, "a colour that is not a Midnight base colour");
}

// The Key Mapper's views and the Debug pages after a change paint as a whole paint would: a
// move, a popup closing, the capture cancelled, the test view's lines, a page change, a dump.
void test_key_mapper_and_debug_changes_paint_cleanly()
{
    memset(g_fb, kUntouched, sizeof g_fb);
    MenuModel m;
    emu::KeyRemap remap;
    remap.set(13, 0x21, 77);
    openKeyMapper(m, remap);
    render(m);
    auto fresh = [&m](const char* what) {
        assertMidnightFrame(what);
        memcpy(g_before, g_fb, sizeof g_fb);
        render(m);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g_before, g_fb, sizeof g_fb, what);
    };
    for (MenuKey k : {MenuKey::Right, MenuKey::Down, MenuKey::Down, MenuKey::Left, MenuKey::Up}) {
        m.key(k, true);
        renderChanges(m);
        fresh("km move");
    }
    goToKey(m, ";");
    m.key(MenuKey::Enter, true);                // Choose
    renderChanges(m);
    m.key(MenuKey::Down, true);
    renderChanges(m);
    m.key(MenuKey::Esc, true);                  // closed: the keyboard back
    renderChanges(m);
    fresh("km popup closed");
    goToKey(m, "@");
    m.key(MenuKey::Enter, true);                // Capture
    renderChanges(m);
    fresh("km capture");
    m.key(MenuKey::Esc, true);
    renderChanges(m);
    fresh("km capture cancelled");
    m.key(MenuKey::KeyT, true);                 // Test
    renderChanges(m);
    fresh("km test");
    m.rawKey(0x1C, 20, true, "A", "A");
    renderChanges(m);
    fresh("km test, a key");
    m.rawKey(0x32, 21, true, std::string(30, 'B').c_str(), "SHIFT+B");
    renderChanges(m);
    fresh("km test, a longer one");
    m.rawKey(0x12, 30, false, "X", "X");
    renderChanges(m);
    fresh("km test, a shorter one");
    m.key(MenuKey::Esc, true);
    renderChanges(m);
    fresh("km back to the list");
    // Debug: each page, and back round.
    toMain(m);
    openTile(m, MenuTile::Debug);
    m.debug().setState(sampleState(true));
    renderChanges(m);
    fresh("debug");
    for (int i = 0; i < 4; i++) {
        m.key(MenuKey::Right, true);
        DebugWindow w;
        w.addr = m.debug().addr();
        m.debug().setWindow(w);
        renderChanges(m);
        fresh(("debug page " + std::to_string(i)).c_str());
    }
    m.debug().setState(sampleState(false));
    renderChanges(m);
    fresh("debug new state");
}

// What the Phase 5 screens write (Task 63's counter): an entry about the window's area once
// (the header's faux bold twice), a Key Mapper move its two keys and the info lines, a test-view
// key its two lines, a Debug update the lines that changed.
void test_phase5_screens_stay_in_their_write_budget()
{
    const long win = 143000;
    MenuModel m;
    fillValues(m);
    m.reopen();
    paintCost(m);
    openTile(m, MenuTile::About);
    assertCost(paintCost(m), win, 2500, "about from main");
    m.key(MenuKey::Esc, true);
    paintCost(m);
    openTile(m, MenuTile::Debug);
    m.debug().setState(sampleState(true));
    // Twice: the header's faux bold, a long title here ("CPU / GIME Status").
    assertCost(paintCost(m), win, 2500, "debug from main");
    // A new snapshot with one value changed: that cell (2 cells of 8x8), not the line (60).
    DebugState s = sampleState(true);
    s.r.a = 0x99;
    m.debug().setState(s);
    assertCost(paintCost(m), 2 * 64, 0, "debug status update");
    // And the next: that cell again (its accent goes), nothing else.
    m.debug().setState(s);
    assertCost(paintCost(m), 2 * 64, 0, "debug status, accent cleared");
    // A running machine: the PC and the cycles (4 + 20 cells).
    s.r.pc++;
    s.cycles += 1000;
    m.debug().setState(s);
    assertCost(paintCost(m), 24 * 64, 0, "debug status, running");
    m.debug().setState(s);
    paintCost(m);
    m.debug().setState(s);
    assertCost(paintCost(m), 0, 0, "debug status, the same");
    m.key(MenuKey::Right, true);                // Memory
    DebugWindow w;
    m.debug().setWindow(w);
    assertCost(paintCost(m), win, 2500, "debug page change");
    // A digit: the field (7 cells), the 8 addresses (5 cells each) and the 128 bytes (2 cells
    // each); the table's rules are not written.
    m.key(MenuKey::Key1, true);
    w.addr = m.debug().addr();
    m.debug().setWindow(w);
    assertCost(paintCost(m), 7 * 64 + 8 * 5 * 64 + kDbgDumpBytes * 2 * 64, 0, "debug address digit");
    // A new read at the same address with one byte changed: that cell (2 cells of 8x8), accent;
    // the next read that cell again (its accent goes); then nothing.
    w.bytes[42] ^= 0x5A;
    m.debug().setWindow(w);
    assertCost(paintCost(m), 2 * 64, 0, "debug memory update");
    m.debug().setWindow(w);
    assertCost(paintCost(m), 2 * 64, 0, "debug memory, accent cleared");
    m.debug().setWindow(w);
    assertCost(paintCost(m), 0, 0, "debug memory, the same");
    m.key(MenuKey::Right, true);                // the dump
    DumpView v;
    snprintf(v.name, sizeof v.name, "DUMP001");
    m.debug().setDump(v);
    paintCost(m);
    v.phase = DumpPhase::Running;
    v.total = 1000;
    v.done = 0;
    m.debug().setDump(v);
    paintCost(m);
    v.done = 10;
    m.debug().setDump(v);
    // The first step: only its part of the bar (1% of 396, 8 high) and the percentage.
    assertCost(paintCost(m), 3 * 8 + 4 * 64, 0, "dump first step");
    v.done = 100;
    m.debug().setDump(v);
    paintCost(m);
    v.done = 200;
    m.debug().setDump(v);
    // The bar's new part (10% of 396, 8 high) and the percentage (4 cells).
    assertCost(paintCost(m), 40 * 8 + 4 * 64, 0, "dump step");
    // The Key Mapper.
    MenuModel k;
    emu::KeyRemap remap;
    openKeyMapper(k, remap);
    paintCost(k);
    k.key(MenuKey::Esc, true);
    paintCost(k);
    k.key(MenuKey::Enter, true);
    assertCost(paintCost(k), win, 2500, "key mapper from keyboard");
    long keys = 0;
    for (int i = 0; i < kKb.count; i++) keys = std::max(keys, long(kKb.keys[i].w) * KB_KEY_H);
    for (MenuKey key : {MenuKey::Right, MenuKey::Down, MenuKey::Down, MenuKey::Right, MenuKey::Up}) {
        k.key(key, true);
        assertCost(paintCost(k), 2 * keys + 2 * KB_INFO_COLS * 64, 0, "key mapper move");
    }
    k.key(MenuKey::KeyT, true);
    assertCost(paintCost(k), win, 2500, "key mapper test");
    k.rawKey(0x1C, 20, true, "A", "A");
    const long band = long(km_test_line_rect(0).w) * km_test_line_rect(0).h;
    assertCost(paintCost(k), 2 * band, 0, "test key");
    assertCost(paintCost(k), 0, 0, "test, nothing new");
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_display_name_truncation);
    RUN_TEST(test_display_name_of_exactly_36_is_whole);
    RUN_TEST(test_display_name_of_37_is_cut);
    RUN_TEST(test_is_disk_name);
    RUN_TEST(test_hidden_names);
    RUN_TEST(test_join_path_within_and_past_the_limit);
    RUN_TEST(test_parent_folder_keeps_what_it_left);
    RUN_TEST(test_folder_is_shortened_from_the_left);
    RUN_TEST(test_list_sorts_ignoring_case_and_filters);
    RUN_TEST(test_up_then_folders_then_disks_each_sorted);
    RUN_TEST(test_no_up_row_when_not_asked);
    RUN_TEST(test_hidden_folders_and_files_do_not_list);
    RUN_TEST(test_list_of_a_missing_folder_fails_and_is_empty);
    RUN_TEST(test_list_stops_at_the_cap_and_says_so);
    RUN_TEST(test_exactly_the_cap_is_not_full);
    RUN_TEST(test_folders_survive_the_cap);
    RUN_TEST(test_folders_survive_a_small_block);
    RUN_TEST(test_list_stops_when_the_block_is_used_up);
    RUN_TEST(test_without_a_block_only_up_shows_and_it_says_so);
    RUN_TEST(test_every_name_is_inside_the_block);
    RUN_TEST(test_a_list_costs_two_bytes_more_than_its_names);
    RUN_TEST(test_clear_gives_the_block_back);
    RUN_TEST(test_a_failed_load_still_gives_its_block_back);
    RUN_TEST(test_starts_in_coco);
    RUN_TEST(test_going_in_and_up_builds_the_paths);
    RUN_TEST(test_a_disk_at_the_root_has_one_slash);
    RUN_TEST(test_same_name_in_two_folders_gives_two_paths);
    RUN_TEST(test_cursor_returns_to_the_folder_it_came_from);
    RUN_TEST(test_a_new_folder_starts_at_the_top);
    RUN_TEST(test_the_folder_is_remembered_between_lists);
    RUN_TEST(test_a_start_folder_that_is_not_there_falls_back_quietly);
    RUN_TEST(test_a_folder_that_cannot_be_read_says_so_and_stays_usable);
    RUN_TEST(test_a_card_that_cannot_be_read_says_so_and_esc_leaves);
    RUN_TEST(test_the_card_failing_on_open_is_on_the_status_line);
    RUN_TEST(test_a_folder_too_long_is_refused_and_nothing_moves);
    RUN_TEST(test_the_longest_folder_that_fits_goes_in);
    RUN_TEST(test_a_disk_path_too_long_is_refused_and_the_list_stays);
    RUN_TEST(test_a_folder_at_the_limit_shows_shortened_from_the_left);
    RUN_TEST(test_blank_name_skips_what_exists);
    RUN_TEST(test_main_menu_shows_eight_tiles_on_disks);
    RUN_TEST(test_grid_moves_stop_at_the_edges);
    RUN_TEST(test_enter_on_each_tile);
    RUN_TEST(test_esc_goes_back_to_the_tile_that_opened_the_screen);
    RUN_TEST(test_enter_on_about_goes_back_too);
    RUN_TEST(test_f3_closes_from_every_state);
    RUN_TEST(test_held_keys_only_move_the_cursor);
    RUN_TEST(test_function_keys_work_from_any_screen);
    RUN_TEST(test_reopen_starts_on_main_on_the_last_tile);
    RUN_TEST(test_reset_requests_hard_wins_over_soft);
    RUN_TEST(test_reset_popup_soft_hard_cancel);
    RUN_TEST(test_memory_picker_marks_the_current_size);
    RUN_TEST(test_memory_picker_confirms_with_no_first);
    RUN_TEST(test_memory_picker_yes_gives_the_memory_act);
    RUN_TEST(test_cpu_picker_yes_gives_the_cpu_act);
    RUN_TEST(test_picker_esc_steps_back_one);
    RUN_TEST(test_machine_rows_show_the_machine);
    RUN_TEST(test_monitor_brings_the_artifact_mode_it_implies);
    RUN_TEST(test_artifact_cycles_both_ways);
    RUN_TEST(test_machine_artifact_label);
    RUN_TEST(test_setup_rows_toggle_live);
    RUN_TEST(test_setup_has_six_rows_in_order);
    RUN_TEST(test_keyboard_machine_and_network_screens_open_and_esc_back);
    RUN_TEST(test_setup_key_stick_seeded_from_outside);
    RUN_TEST(test_keyboard_and_machine_rows_show_a_summary);
    RUN_TEST(test_network_tile_has_the_wifi_badge_setup_none);
    RUN_TEST(test_setup_machine_summary_widest_fits_the_row);
    RUN_TEST(test_serial_screen_rows_and_keys);
    RUN_TEST(test_serial_settings_seeded_from_outside);
    RUN_TEST(test_setup_serial_summary_widest_fits_the_row);
    RUN_TEST(test_setup_debug_row);
    RUN_TEST(test_language_cycles_both_ways_and_wraps);
    RUN_TEST(test_language_in_positional_mode_says_so);
    RUN_TEST(test_key_mapper_row_value_and_opening);
    RUN_TEST(test_disks_rows_and_their_values);
    RUN_TEST(test_drive_rows_ask_for_the_list);
    RUN_TEST(test_eject_steps_through_all_four_drives);
    RUN_TEST(test_eject_only_with_something_in_the_drive);
    RUN_TEST(test_new_blank_targets_either_drive);
    RUN_TEST(test_status_line_shows_one_line_and_clears_on_a_key);
    RUN_TEST(test_scrolling_reaches_the_last_of_150_files);
    RUN_TEST(test_paging_and_ends);
    RUN_TEST(test_enter_mounts_the_entry_under_the_cursor);
    RUN_TEST(test_esc_leaves_the_list_for_the_drive_row);
    RUN_TEST(test_truncated_names_show_with_a_tilde_and_stay_apart_by_cursor);
    RUN_TEST(test_same_name_in_two_folders_is_told_apart_by_the_folder_line);
    RUN_TEST(test_folder_rows_say_dir_and_disk_rows_do_not);
    RUN_TEST(test_full_list_says_so);
    RUN_TEST(test_empty_root_says_so_and_enter_does_nothing);
    RUN_TEST(test_empty_folder_says_so_and_up_still_works);
    RUN_TEST(test_vhd_names);
    RUN_TEST(test_hard_disk_list_shows_only_vhd_files);
    RUN_TEST(test_empty_hard_disk_list_says_no_vhd);
    RUN_TEST(test_every_screen_and_popup_paints_inside_the_box);
    RUN_TEST(test_a_tile_move_repaints_only_the_two_tiles);
    RUN_TEST(test_main_menu_frame_badges_and_strip);
    RUN_TEST(test_main_menu_repaints_a_badge_or_a_drive_alone);
    RUN_TEST(test_dialogs_fit_and_titles_are_cut);
    RUN_TEST(test_about_after_the_main_menu_paints_its_window);
    RUN_TEST(test_a_row_move_repaints_only_the_two_rows);
    RUN_TEST(test_a_value_change_repaints_only_its_row);
    RUN_TEST(test_perf_row_has_the_speedometer_icon);
    RUN_TEST(test_the_status_line_repaints_on_its_own);
    RUN_TEST(test_a_file_list_move_repaints_two_rows_and_the_position);
    RUN_TEST(test_a_popup_paints_over_and_closing_repaints_underneath);
    RUN_TEST(test_about_shows_the_credits_and_the_version_badge);
    RUN_TEST(test_build_date_reads_as_dd_mm_yyyy);
    RUN_TEST(test_the_coco3_keyboard_has_57_keys);
    RUN_TEST(test_key_mapper_opens_on_the_first_key_and_esc_goes_back_to_keyboard);
    RUN_TEST(test_the_arrows_move_across_the_rows);
    RUN_TEST(test_enter_on_a_key_chooses_captures_or_does_nothing);
    RUN_TEST(test_capture_then_yes_sets_the_slot);
    RUN_TEST(test_capture_delete_escape_and_unbindable_keys);
    RUN_TEST(test_c_asks_and_yes_clears_all);
    RUN_TEST(test_the_test_screen_keeps_the_last_two_lines);
    RUN_TEST(test_the_info_lines_under_the_keyboard);
    RUN_TEST(test_the_keyboard_is_painted_with_its_colours);
    RUN_TEST(test_a_key_mapper_move_repaints_two_keys_and_the_info);
    RUN_TEST(test_every_key_mapper_screen_paints_inside_the_box);
    RUN_TEST(test_the_capture_window_names_the_key_and_what_it_has);
    RUN_TEST(test_a_failed_save_shows_on_the_key_mapper_until_the_next_key);
    RUN_TEST(test_network_row_off_asks_then_restarts);
    RUN_TEST(test_network_row_on_asks_then_restarts);
    RUN_TEST(test_network_popup_says_what_happens);
    RUN_TEST(test_network_row_back_to_what_runs_saves_at_once);
    RUN_TEST(test_network_failed_save_puts_back_the_saved_value);
    RUN_TEST(test_network_cfg_parse);
    RUN_TEST(test_network_cfg_serialize_keeps_other_lines);
    RUN_TEST(test_network_cfg_off_turns_the_debug_server_off);
    RUN_TEST(test_network_cfg_file_round_trip);
    RUN_TEST(test_repeats_of_the_captured_key_do_not_move_the_popup);
    RUN_TEST(test_wifi_row_shows_the_state_and_repaints_alone);
    RUN_TEST(test_network_cfg_wifi_keys);
    RUN_TEST(test_network_cfg_save_keeps_the_wifi_keys);
    RUN_TEST(test_network_cfg_drivewire_keys);
    RUN_TEST(test_network_cfg_dw_rom_variant);
    RUN_TEST(test_network_cfg_saves_keep_the_drivewire_keys);
    RUN_TEST(test_dw_link_states_and_texts);
    RUN_TEST(test_dw_link_backoff);
    RUN_TEST(test_dw_link_server_lost);
    RUN_TEST(test_dw_state_names);
    RUN_TEST(test_dw_pacer_idle_and_active);
    RUN_TEST(test_dw_resync_quiet_period);
    RUN_TEST(test_dw_replay_request_lengths);
    RUN_TEST(test_dw_replay_after_drop);
    RUN_TEST(test_dw_replay_whole_writes_and_rereads);
    RUN_TEST(test_dw_replay_skips_what_is_not_one_whole_request);
    RUN_TEST(test_dw_replay_start_of_a_request_whose_rest_is_queued);
    RUN_TEST(test_dw_replay_not_with_the_timeout_rom);
    RUN_TEST(test_dw_replay_too_old_is_dropped);
    RUN_TEST(test_dw_local_port_fallback);
    RUN_TEST(test_dw_local_port_open_order);
    RUN_TEST(test_dw_port_return_rule);
    RUN_TEST(test_dw_port_return_waits_for_quiet_and_running);
    RUN_TEST(test_dw_replay_start_skipped_after_its_tries);
    RUN_TEST(test_dw_replay_cleared_by_a_reply_or_a_reset);
    RUN_TEST(test_dw_replay_overflow_keeps_nothing);
    RUN_TEST(test_dw_replay_without_a_buffer_keeps_nothing);
    RUN_TEST(test_dw_replay_and_the_chunk_send_each_byte_once);
    RUN_TEST(test_dw_replay_nothing_queued_past_the_request);
    RUN_TEST(test_dw_replay_skip_sends_no_fragment_and_no_duplicate);
    RUN_TEST(test_dw_chunk_refill_and_top_up);
    RUN_TEST(test_wifi_link_states_and_texts);
    RUN_TEST(test_wifi_link_backoff);
    RUN_TEST(test_wifi_link_heap_report_once_10_s_after_the_first_ip);
    RUN_TEST(test_wifi_screen_with_network_off_has_one_line);
    RUN_TEST(test_wifi_screen_actions_in_ttgo_order);
    RUN_TEST(test_wifi_forget_asks_with_no_first);
    RUN_TEST(test_wifi_config_scans_and_lists_the_networks);
    RUN_TEST(test_wifi_long_list_scrolls);
    RUN_TEST(test_wifi_secured_network_asks_for_the_password);
    RUN_TEST(test_wifi_open_network_connects_at_once);
    RUN_TEST(test_wifi_other_network_asks_the_name_first);
    RUN_TEST(test_wifi_text_entry_limits_repeats_and_blanks);
    RUN_TEST(test_wifi_entry_shows_the_last_39_characters_and_a_cursor);
    RUN_TEST(test_wifi_panel_repaints_alone_and_shows_a_note);
    RUN_TEST(test_wifi_panel_shows_the_drivewire_line);
    RUN_TEST(test_every_wifi_view_paints_inside_the_box);
    RUN_TEST(test_wifi_scan_list_merges_sorts_and_limits);
    RUN_TEST(test_network_cfg_serialize_wifi_keeps_other_lines);
    RUN_TEST(test_network_cfg_wifi_file_round_trip);
    RUN_TEST(test_netcfg_debug);
    RUN_TEST(test_netcfg_dw_serialize);
    RUN_TEST(test_netcfg_dw_serialize_writes_only_the_field_changed);
    RUN_TEST(test_netcfg_dw_file_keeps_bad_values);
    RUN_TEST(test_menu_route_text_entry_and_the_key_mapper);
    RUN_TEST(test_wifi_link_stop_and_its_leave_event);
    RUN_TEST(test_wifi_link_leave_event_expires);
    RUN_TEST(test_wifi_entry_field_stays_in_the_popup_with_wide_glyphs);
    RUN_TEST(test_netcfg_dw_saved_keeps_the_host_when_off);
    RUN_TEST(test_setup_reaches_the_drivewire_row_and_its_values);
    RUN_TEST(test_dw_screen_rows_and_toggle);
    RUN_TEST(test_dw_server_entry_accept_cancel_reject);
    RUN_TEST(test_dw_port_entry_digits_only_and_range);
    RUN_TEST(test_dw_restart_to_apply_only_when_saved_differs);
    RUN_TEST(test_dw_restart_mark_with_a_bad_file);
    RUN_TEST(test_dw_rows_show_bad_saved_values);
    RUN_TEST(test_dw_restart_now_asks_first);
    RUN_TEST(test_every_dw_view_paints_inside_the_box);
    RUN_TEST(test_menu_key_hex_digits);
    RUN_TEST(test_debug_address_rolls_in);
    RUN_TEST(test_debug_row_and_line_formats);
    RUN_TEST(test_debug_status_lines);
    RUN_TEST(test_debug_status_values);
    RUN_TEST(test_debug_dump_names);
    RUN_TEST(test_hex_dump_file_commit_and_abandon);
    RUN_TEST(test_dump_reset_watch_and_discard);
    RUN_TEST(test_dump_page_without_card);
    RUN_TEST(test_hex_dump_file_rename_failure_flag);
    RUN_TEST(test_hex_keys_leave_status_outside_debug);
    RUN_TEST(test_debug_pages_and_back);
    RUN_TEST(test_debug_memory_page_address_keys);
    RUN_TEST(test_debug_keys_while_dumping);
    RUN_TEST(test_debug_status_page_shows_the_snapshot);
    RUN_TEST(test_debug_line_classes);
    RUN_TEST(test_debug_memory_page_repaints_only_the_text);
    RUN_TEST(test_debug_dump_page_phases);
    RUN_TEST(test_cart_config_parse);
    RUN_TEST(test_cart_config_serialize_keeps_the_other_lines);
    RUN_TEST(test_cart_file_names_and_list);
    RUN_TEST(test_disks_screen_says_a_pak_has_no_fdc);
    RUN_TEST(test_cartridge_screen_rows_and_the_name);
    RUN_TEST(test_cartridge_name_at_its_widest_fits_the_row);
    RUN_TEST(test_cartridge_browser_starts_in_coco_carts_or_the_root);
    RUN_TEST(test_cartridge_pick_asks_restart_now);
    RUN_TEST(test_cartridge_back_to_what_runs_needs_no_restart);
    RUN_TEST(test_cartridge_unload);
    RUN_TEST(test_cartridge_screen_and_popup_paint_inside_the_box);
    RUN_TEST(test_cart_icons_stay_in_their_slot);
    RUN_TEST(test_debug_and_cartridge_paint_inside_the_box);
    RUN_TEST(test_list_screens_paint_the_window_in_midnight_colours_only);
    RUN_TEST(test_a_list_move_touches_only_two_rows_and_the_help);
    RUN_TEST(test_a_live_value_touches_only_its_row);
    RUN_TEST(test_row_icon_table_is_complete);
    RUN_TEST(test_each_row_has_the_control_the_style_guide_gives_it);
    RUN_TEST(test_the_key_bar_lists_only_the_keys_that_work);
    RUN_TEST(test_every_row_has_its_help);
    RUN_TEST(test_a_list_screen_to_an_old_screen_and_back_paints_cleanly);
    RUN_TEST(test_long_values_stay_right_of_their_labels);
    RUN_TEST(test_selected_row_icon_has_a_dark_well);
    RUN_TEST(test_paints_stay_in_their_write_budget);
    RUN_TEST(test_disks_and_browser_paint_the_window_in_midnight_colours_only);
    RUN_TEST(test_drive_cards_show_empty_and_mounted);
    RUN_TEST(test_browser_type_icons_and_colours);
    RUN_TEST(test_browser_mount_badges);
    RUN_TEST(test_a_long_file_name_is_cut_before_its_badges);
    RUN_TEST(test_browser_scrollbar_follows_the_page);
    RUN_TEST(test_disks_and_browser_stay_in_their_write_budget);
    RUN_TEST(test_every_screen_to_every_other_paints_cleanly);
    RUN_TEST(test_key_mapper_and_debug_changes_paint_cleanly);
    RUN_TEST(test_phase5_screens_stay_in_their_write_budget);
    return UNITY_END();
}
