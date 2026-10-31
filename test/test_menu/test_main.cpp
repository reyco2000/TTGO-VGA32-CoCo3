// license:BSD-3-Clause
// copyright-holders:reyco
// The part of the F3 menu that knows nothing of the board: the listing and what each key
// does. What it does to the machine is checked on the board: docs/perf.md.
#include <unity.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "platform/menu_logic.h"

static char g_root[64], g_a[96], g_b[96];
static uint8_t g_cells[kMenuCols * kMenuRows];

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
}
void tearDown() { removeDir(g_root); }

static std::string row(int r)
{
    std::string s;
    for (int c = 0; c < kMenuCols; c++) s += char(g_cells[r * kMenuCols + c] & 0x7F);
    return s;
}
static bool inverse(int r) { return g_cells[r * kMenuCols] & 0x80; }
static std::string trimmed(int r)
{
    std::string s = row(r);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}
static void render(const MenuModel& m)
{
    memset(g_cells, 0, sizeof g_cells);
    m.render(g_cells);
}
// The first row on the screen holding this text, or -1.
static int findRow(const char* text)
{
    for (int r = 0; r < kMenuRows; r++)
        if (row(r).find(text) != std::string::npos) return r;
    return -1;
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

// --- listing ----------------------------------------------------------------

void test_list_sorts_ignoring_case_and_filters()
{
    for (const char* n : {"zeta.dsk", "ALPHA.DSK", "beta.Dsk", "notes.txt", "Gamma.dsk", "._ALPHA.DSK"}) touch(g_a, n);
    char sub[128];
    snprintf(sub, sizeof sub, "%s/folder.dsk", g_a);
    mkdir(sub, 0700);

    std::vector<std::string> v;
    TEST_ASSERT_TRUE(listDisks(g_a, v));
    TEST_ASSERT_EQUAL_size_t(4, v.size());
    TEST_ASSERT_EQUAL_STRING("ALPHA.DSK", v[0].c_str());
    TEST_ASSERT_EQUAL_STRING("beta.Dsk", v[1].c_str());
    TEST_ASSERT_EQUAL_STRING("Gamma.dsk", v[2].c_str());
    TEST_ASSERT_EQUAL_STRING("zeta.dsk", v[3].c_str());
}
void test_list_of_a_missing_folder_is_empty()
{
    std::vector<std::string> v{"stale"};
    TEST_ASSERT_TRUE(listDisks("/tmp/no/such/folder", v));
    TEST_ASSERT_EQUAL_size_t(0, v.size());
}
void test_list_stops_at_the_cap_and_says_so()
{
    char n[32];
    for (int i = 0; i < 1000; i++) {
        snprintf(n, sizeof n, "f%04d.dsk", i);
        touch(g_a, n);
    }
    std::vector<std::string> v;
    TEST_ASSERT_FALSE(listDisks(g_a, v, 256));
    TEST_ASSERT_EQUAL_size_t(256, v.size());
}
void test_list_stops_when_names_would_cost_too_much_heap()
{
    char n[80];
    for (int i = 0; i < 20; i++) {
        snprintf(n, sizeof n, "a_name_long_enough_to_need_the_heap_%04d.dsk", i);
        touch(g_a, n);
    }
    std::vector<std::string> v;
    size_t budget = 300;
    TEST_ASSERT_FALSE(listDisks(g_a, v, 256, &budget));
    TEST_ASSERT_TRUE(v.size() > 0 && v.size() < 20);
    TEST_ASSERT_TRUE(budget < 300);
}
void test_short_names_cost_no_budget()
{
    for (int i = 0; i < 20; i++) touch(g_a, "s" + std::to_string(i) + ".dsk");
    std::vector<std::string> v;
    size_t budget = 0;
    TEST_ASSERT_TRUE(listDisks(g_a, v, 256, &budget));
    TEST_ASSERT_EQUAL_size_t(20, v.size());
}

void test_two_folders_merge_in_order_and_keep_their_paths()
{
    touch(g_a, "MIDDLE.DSK");
    touch(g_a, "same.dsk");
    touch(g_b, "first.dsk");
    touch(g_b, "same.dsk");
    touch(g_b, "zlast.dsk");
    DiskList l;
    TEST_ASSERT_TRUE(l.load(g_a, g_b));
    TEST_ASSERT_EQUAL_INT(5, l.size());
    TEST_ASSERT_EQUAL_STRING("first.dsk", l.name(0));
    TEST_ASSERT_EQUAL_INT(1, l.folder(0));
    TEST_ASSERT_EQUAL_STRING("MIDDLE.DSK", l.name(1));
    TEST_ASSERT_EQUAL_INT(0, l.folder(1));
    TEST_ASSERT_EQUAL_STRING("same.dsk", l.name(2));
    TEST_ASSERT_EQUAL_INT(0, l.folder(2));
    TEST_ASSERT_EQUAL_STRING("same.dsk", l.name(3));
    TEST_ASSERT_EQUAL_INT(1, l.folder(3));
    TEST_ASSERT_EQUAL_STRING("zlast.dsk", l.name(4));
}
void test_cap_covers_both_folders_and_the_first_folder_comes_first()
{
    for (int i = 0; i < 10; i++) touch(g_a, "a" + std::to_string(i) + ".dsk");
    for (int i = 0; i < 10; i++) touch(g_b, "b" + std::to_string(i) + ".dsk");
    DiskList l;
    TEST_ASSERT_FALSE(l.load(g_a, g_b, 15));
    TEST_ASSERT_EQUAL_INT(15, l.size());
    int fromA = 0;
    for (int i = 0; i < l.size(); i++) fromA += l.folder(i) == 0;
    TEST_ASSERT_EQUAL_INT(10, fromA);
}
void test_clear_gives_the_memory_back()
{
    touch(g_a, "a.dsk");
    DiskList l;
    l.load(g_a, g_b);
    l.clear();
    TEST_ASSERT_EQUAL_INT(0, l.size());
    TEST_ASSERT_EQUAL_size_t(0, l.capacity());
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

// --- the main screen --------------------------------------------------------

void test_main_screen_lists_every_item_within_the_overlay()
{
    MenuModel m;
    render(m);
    for (const char* t : {"0: (empty)", "1: (empty)", "Eject drive 0", "Eject drive 1", "New blank disk", "Joystick: Right",
                          "Keyboard: Symbol", "Monitor: RGB", "Artifact: Off", "Soft reset", "Hard reset", "Perf overlay: Off"})
        TEST_ASSERT_TRUE_MESSAGE(findRow(t) >= 0, t);
    for (size_t i = 0; i < sizeof g_cells; i++) TEST_ASSERT_NOT_EQUAL(0, g_cells[i]);  // no see-through cell
}
void test_cursor_moves_inverts_and_wraps()
{
    MenuModel m;
    render(m);
    TEST_ASSERT_TRUE(inverse(findRow("0: (empty)")));
    TEST_ASSERT_FALSE(inverse(findRow("1: (empty)")));
    m.key(MenuKey::Down, true);
    render(m);
    TEST_ASSERT_FALSE(inverse(findRow("0: (empty)")));
    TEST_ASSERT_TRUE(inverse(findRow("1: (empty)")));
    m.key(MenuKey::Up, true);
    m.key(MenuKey::Up, true);
    render(m);
    TEST_ASSERT_TRUE(inverse(findRow("Perf overlay")));
    m.key(MenuKey::Down, true);
    render(m);
    TEST_ASSERT_TRUE(inverse(findRow("0: (empty)")));
}
static void moveTo(MenuModel& m, MenuItem item)
{
    for (int i = 0; i < int(item); i++) m.key(MenuKey::Down, true);
}
void test_esc_and_f3_close_from_main()
{
    MenuModel m;
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::Close);
    TEST_ASSERT_TRUE(m.key(MenuKey::F3, true) == MenuAct::Close);
}
void test_held_keys_only_move_the_cursor()
{
    MenuModel m;
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, false) == MenuAct::None);
    TEST_ASSERT_TRUE(m.key(MenuKey::F3, false) == MenuAct::None);
    TEST_ASSERT_TRUE(m.key(MenuKey::F11, false) == MenuAct::None);
    TEST_ASSERT_TRUE(m.key(MenuKey::F12, false) == MenuAct::None);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, false) == MenuAct::None);
    m.key(MenuKey::Down, false);
    render(m);
    TEST_ASSERT_TRUE(inverse(findRow("1: (empty)")));
}
void test_drive_items_ask_for_the_list()
{
    MenuModel m;
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    TEST_ASSERT_EQUAL_INT(0, m.actDrive());
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    TEST_ASSERT_EQUAL_INT(1, m.actDrive());
}
void test_eject_only_with_something_in_the_drive()
{
    MenuModel m;
    moveTo(m, MenuItem::Eject1);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(findRow("Drive 1 is empty") >= 0);
    m.setDrive(1, "GAME.DSK", 0);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Eject);
    TEST_ASSERT_EQUAL_INT(1, m.actDrive());
}
void test_new_blank_targets_either_drive()
{
    MenuModel m;
    moveTo(m, MenuItem::NewBlank);
    render(m);
    TEST_ASSERT_TRUE(findRow("drive 0") >= 0);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::NewBlank);
    TEST_ASSERT_EQUAL_INT(0, m.actDrive());
    m.key(MenuKey::Right, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::NewBlank);
    TEST_ASSERT_EQUAL_INT(1, m.actDrive());
    m.key(MenuKey::Left, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::NewBlank);
    TEST_ASSERT_EQUAL_INT(0, m.actDrive());
}
void test_toggles_report_and_show_their_state()
{
    MenuModel m;
    moveTo(m, MenuItem::Joystick);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Joystick);
    TEST_ASSERT_TRUE(m.settings().joyLeft);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::Keyboard);
    TEST_ASSERT_TRUE(m.settings().positional);
    render(m);
    TEST_ASSERT_TRUE(findRow("Joystick: Left") >= 0);
    TEST_ASSERT_TRUE(findRow("Keyboard: Positional") >= 0);
}
void test_artifact_cycles_both_ways()
{
    MenuModel m;
    moveTo(m, MenuItem::Artifact);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Artifact);
    TEST_ASSERT_EQUAL_UINT8(1, m.settings().artifact);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_EQUAL_UINT8(2, m.settings().artifact);
    render(m);
    TEST_ASSERT_TRUE(findRow("Artifact: B") >= 0);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_EQUAL_UINT8(0, m.settings().artifact);
    m.key(MenuKey::Left, true);
    TEST_ASSERT_EQUAL_UINT8(2, m.settings().artifact);
}
// Boots with artifacts off on RGB: an RGB monitor shows none. A composite one always does.
void test_monitor_brings_the_artifact_mode_it_implies()
{
    MenuModel m;
    moveTo(m, MenuItem::Monitor);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Monitor);
    TEST_ASSERT_TRUE(m.settings().composite);
    TEST_ASSERT_EQUAL_UINT8(1, m.settings().artifact);
    m.key(MenuKey::Enter, true);
    TEST_ASSERT_FALSE(m.settings().composite);
    TEST_ASSERT_EQUAL_UINT8(0, m.settings().artifact);
}
void test_resets_ask_for_themselves()
{
    MenuModel m;
    moveTo(m, MenuItem::SoftReset);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::SoftReset);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::HardReset);
}
void test_function_keys_work_from_any_screen()
{
    MenuModel m;
    TEST_ASSERT_TRUE(m.key(MenuKey::F11, true) == MenuAct::Perf);
    TEST_ASSERT_TRUE(m.settings().perfOn);
    render(m);
    TEST_ASSERT_TRUE(findRow("Perf overlay: On") >= 0);
    TEST_ASSERT_TRUE(m.key(MenuKey::F12, true) == MenuAct::SoftReset);
    TEST_ASSERT_TRUE(m.key(MenuKey::CtrlF12, true) == MenuAct::HardReset);
    m.key(MenuKey::Enter, true);
    m.showList(0);
    TEST_ASSERT_TRUE(m.key(MenuKey::F11, true) == MenuAct::Perf);
    TEST_ASSERT_FALSE(m.settings().perfOn);
    TEST_ASSERT_TRUE(m.key(MenuKey::F12, true) == MenuAct::SoftReset);
    TEST_ASSERT_TRUE(m.key(MenuKey::F3, true) == MenuAct::Close);
}
void test_status_line_shows_one_line_and_clears_on_a_key()
{
    MenuModel m;
    m.setStatus("Bad disk image: bad size");
    render(m);
    TEST_ASSERT_TRUE(findRow("Bad disk image: bad size") >= 0);
    m.key(MenuKey::Down, true);
    render(m);
    TEST_ASSERT_EQUAL_INT(-1, findRow("Bad disk image"));
    m.setStatus(std::string(100, 'x').c_str());     // stays inside the row
    render(m);
    TEST_ASSERT_EQUAL_size_t(40, trimmed(findRow("xxxx")).size());
}

// --- the file list ----------------------------------------------------------

static void fill(MenuModel& m, int n)
{
    char name[32];
    for (int i = 0; i < n; i++) {
        snprintf(name, sizeof name, "f%03d.dsk", i);
        touch(g_a, name);
    }
    TEST_ASSERT_TRUE(m.list().load(g_a, g_b));
}
void test_scrolling_reaches_the_last_of_150_files()
{
    MenuModel m;
    fill(m, 150);
    m.showList(0);
    render(m);
    TEST_ASSERT_TRUE(findRow("f000.dsk") >= 0);
    TEST_ASSERT_TRUE(row(0).find("1/150") != std::string::npos);
    for (int i = 0; i < 149; i++) {
        m.key(MenuKey::Down, false);
        render(m);
        char want[16];
        snprintf(want, sizeof want, "f%03d.dsk", i + 1);
        const int r = findRow(want);
        TEST_ASSERT_TRUE_MESSAGE(r >= 1, want);
        TEST_ASSERT_TRUE_MESSAGE(inverse(r), want);
    }
    TEST_ASSERT_TRUE(row(0).find("150/150") != std::string::npos);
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
    TEST_ASSERT_TRUE(inverse(findRow("f149.dsk")));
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
void test_esc_leaves_the_list_and_keeps_the_place_on_main()
{
    MenuModel m;
    fill(m, 3);
    m.key(MenuKey::Down, true);
    m.showList(1);
    TEST_ASSERT_TRUE(m.key(MenuKey::Esc, true) == MenuAct::CloseList);
    m.hideList();
    render(m);
    TEST_ASSERT_TRUE(inverse(findRow("1: (empty)")));
}
void test_truncated_names_show_with_a_tilde_and_stay_apart_by_cursor()
{
    const std::string base = "a_name_well_over_thirty_six_characters_long_";
    touch(g_a, base + "ONE.dsk");
    touch(g_a, base + "TWO.dsk");
    MenuModel m;
    m.list().load(g_a, g_b);
    m.showList(0);
    render(m);
    TEST_ASSERT_EQUAL_CHAR('~', row(1)[35]);
    TEST_ASSERT_EQUAL_CHAR('~', row(2)[35]);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(base + "TWO.dsk" == m.list().name(m.listCursor()));
}
void test_same_name_in_both_folders_is_told_apart_on_screen()
{
    touch(g_a, "GAME.DSK");
    touch(g_b, "GAME.DSK");
    MenuModel m;
    m.list().load(g_a, g_b);
    m.showList(0);
    render(m);
    TEST_ASSERT_TRUE(row(1) != row(2));
    TEST_ASSERT_TRUE(row(1).find("GAME.DSK") == 0);
    TEST_ASSERT_TRUE(row(2).find("GAME.DSK") == 0);
    TEST_ASSERT_TRUE(findRow("D = /coco/disks/") >= 0);
    TEST_ASSERT_EQUAL_CHAR(' ', row(1)[kMenuCols - 1]);
    TEST_ASSERT_EQUAL_CHAR('D', row(2)[kMenuCols - 1]);
}
void test_mounted_drive_shows_its_folder_too()
{
    MenuModel m;
    m.setDrive(0, "GAME.DSK", 1);
    m.setDrive(1, "GAME.DSK", 0);
    render(m);
    TEST_ASSERT_EQUAL_CHAR('D', row(findRow("0: GAME.DSK"))[kMenuCols - 1]);
    TEST_ASSERT_EQUAL_CHAR(' ', row(findRow("1: GAME.DSK"))[kMenuCols - 1]);
}
void test_full_list_says_so()
{
    char n[32];
    for (int i = 0; i < 20; i++) {
        snprintf(n, sizeof n, "f%04d.dsk", i);
        touch(g_a, n);
    }
    MenuModel m;
    TEST_ASSERT_FALSE(m.list().load(g_a, g_b, 10));
    m.showList(0);
    render(m);
    TEST_ASSERT_TRUE(findRow("List full") >= 0);
}
void test_empty_list_says_so_and_enter_does_nothing()
{
    MenuModel m;
    m.list().load(g_a, g_b);
    m.showList(0);
    render(m);
    TEST_ASSERT_TRUE(findRow("No .dsk files") >= 0);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::End, true);
    TEST_ASSERT_EQUAL_INT(0, m.listCursor());
}
void test_odd_characters_cannot_reach_the_overlay_as_codes()
{
    touch(g_a, "caf\xC3\xA9.dsk");
    MenuModel m;
    m.list().load(g_a, g_b);
    m.showList(0);
    render(m);
    TEST_ASSERT_EQUAL_CHAR('?', row(1)[3]);
    for (int c = 0; c < kMenuCols; c++) {
        const uint8_t v = g_cells[kMenuCols + c] & 0x7F;
        TEST_ASSERT_TRUE(v >= 0x20 && v < 0x7F);
    }
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_display_name_truncation);
    RUN_TEST(test_display_name_of_exactly_36_is_whole);
    RUN_TEST(test_display_name_of_37_is_cut);
    RUN_TEST(test_is_disk_name);
    RUN_TEST(test_list_sorts_ignoring_case_and_filters);
    RUN_TEST(test_list_of_a_missing_folder_is_empty);
    RUN_TEST(test_list_stops_at_the_cap_and_says_so);
    RUN_TEST(test_list_stops_when_names_would_cost_too_much_heap);
    RUN_TEST(test_short_names_cost_no_budget);
    RUN_TEST(test_two_folders_merge_in_order_and_keep_their_paths);
    RUN_TEST(test_cap_covers_both_folders_and_the_first_folder_comes_first);
    RUN_TEST(test_clear_gives_the_memory_back);
    RUN_TEST(test_blank_name_skips_what_exists);
    RUN_TEST(test_main_screen_lists_every_item_within_the_overlay);
    RUN_TEST(test_cursor_moves_inverts_and_wraps);
    RUN_TEST(test_esc_and_f3_close_from_main);
    RUN_TEST(test_held_keys_only_move_the_cursor);
    RUN_TEST(test_drive_items_ask_for_the_list);
    RUN_TEST(test_eject_only_with_something_in_the_drive);
    RUN_TEST(test_new_blank_targets_either_drive);
    RUN_TEST(test_toggles_report_and_show_their_state);
    RUN_TEST(test_artifact_cycles_both_ways);
    RUN_TEST(test_monitor_brings_the_artifact_mode_it_implies);
    RUN_TEST(test_resets_ask_for_themselves);
    RUN_TEST(test_function_keys_work_from_any_screen);
    RUN_TEST(test_status_line_shows_one_line_and_clears_on_a_key);
    RUN_TEST(test_scrolling_reaches_the_last_of_150_files);
    RUN_TEST(test_paging_and_ends);
    RUN_TEST(test_enter_mounts_the_entry_under_the_cursor);
    RUN_TEST(test_esc_leaves_the_list_and_keeps_the_place_on_main);
    RUN_TEST(test_truncated_names_show_with_a_tilde_and_stay_apart_by_cursor);
    RUN_TEST(test_same_name_in_both_folders_is_told_apart_on_screen);
    RUN_TEST(test_mounted_drive_shows_its_folder_too);
    RUN_TEST(test_full_list_says_so);
    RUN_TEST(test_empty_list_says_so_and_enter_does_nothing);
    RUN_TEST(test_odd_characters_cannot_reach_the_overlay_as_codes);
    return UNITY_END();
}
