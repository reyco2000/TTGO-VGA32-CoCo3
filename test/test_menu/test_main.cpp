// license:BSD-3-Clause
// copyright-holders:reyco
// The part of the F3 menu that knows nothing of the board: the listing and what each key
// does. What it does to the machine is checked on the board: docs/perf.md.
#include <unity.h>
#include <atomic>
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
alignas(4) static uint8_t g_block[16 * 1024];   // what menu.cpp gets from internal RAM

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
    // vgaSetOverlay(..., opaque) relies on this: the picture under the menu is not rendered.
    for (int i = 0; i < kMenuCols * kMenuRows; i++) TEST_ASSERT_NOT_EQUAL_UINT8(0, g_cells[i]);
}
// The first row on the screen holding this text, or -1.
static int findRow(const char* text)
{
    for (int r = 0; r < kMenuRows; r++)
        if (row(r).find(text) != std::string::npos) return r;
    return -1;
}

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
void test_folder_is_shortened_from_the_left()
{
    char out[kMenuCols + 1];
    menuShortFolder("/coco/", out);
    TEST_ASSERT_EQUAL_STRING("/coco/", out);
    const std::string exact = "/" + std::string(38, 'x') + "/";
    menuShortFolder(exact.c_str(), out);
    TEST_ASSERT_EQUAL_STRING(exact.c_str(), out);
    const std::string more = "/first/" + std::string(50, 'y') + "/end/";
    menuShortFolder(more.c_str(), out);
    TEST_ASSERT_EQUAL_size_t(kMenuCols, strlen(out));
    TEST_ASSERT_EQUAL_CHAR('~', out[0]);
    TEST_ASSERT_EQUAL_STRING(more.c_str() + more.size() - (kMenuCols - 1), out + 1);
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
    TEST_ASSERT_TRUE(inverse(findRow("f30/")));     // and on the screen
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
    TEST_ASSERT_TRUE(inverse(findRow("..")));
}
void test_the_folder_is_remembered_between_lists()
{
    MenuModel m;
    browse(m, "/");
    enterOn(m, "b");
    m.key(MenuKey::Esc, true);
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
    TEST_ASSERT_EQUAL_INT(-1, findRow("Cannot"));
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
    TEST_ASSERT_TRUE(findRow("Cannot read gone") >= 0);
    TEST_ASSERT_TRUE(findRow("here.dsk") >= 0);
    TEST_ASSERT_TRUE(enterOn(m, "here.dsk") == MenuAct::Mount);
}
void test_a_card_that_cannot_be_read_says_so_and_esc_leaves()
{
    MenuModel m;
    m.setFolder("/");
    m.readFolder("/tmp/no/such/card", g_block, sizeof g_block);
    m.showList(0);
    render(m);
    TEST_ASSERT_TRUE(findRow("Cannot read the card") >= 0);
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
    TEST_ASSERT_TRUE(findRow("Cannot read the card") >= 0);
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
    TEST_ASSERT_TRUE(findRow("Folder path too long") >= 0);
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
    TEST_ASSERT_TRUE(findRow("Path too long") >= 0);
}
void test_a_folder_at_the_limit_shows_shortened_from_the_left()
{
    const std::string f = "/" + std::string(40, 'x') + "/end/";
    makeDir(("/" + std::string(40, 'x')).c_str());
    makeDir(f.c_str());
    MenuModel m;
    browse(m, f.c_str());
    render(m);
    TEST_ASSERT_EQUAL_CHAR('~', row(1)[0]);
    TEST_ASSERT_TRUE(trimmed(1).size() == kMenuCols && trimmed(1).find("/end/") == kMenuCols - 5);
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
    for (const char* t : {"0: (empty)", "1: (empty)", "Hard disk 0: (empty)", "Hard disk 1: (empty)", "Eject drive 0",
                          "New blank disk", "Joystick: Right",
                          "Keyboard: Symbol", "Monitor: RGB", "Artifact: Off", "Memory: 512K", "Soft reset", "Hard reset", "Perf overlay: Off"})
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
    moveTo(m, MenuItem::Eject);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(findRow("Drive 1 is empty") >= 0);
    m.setDrive(1, "GAME.DSK");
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
// The row shows what the machine has until stepped; only Enter applies, with a hard reset.
void test_memory_starts_at_512k()
{
    MenuModel m;
    TEST_ASSERT_FALSE(m.settings().ram2M);
    render(m);
    TEST_ASSERT_TRUE(findRow("Memory: 512K") >= 0);
}
void test_memory_steps_without_resetting()
{
    MenuModel m;
    moveTo(m, MenuItem::Memory);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.settings().ram2M);
    render(m);
    TEST_ASSERT_TRUE(findRow("Memory: 2M") >= 0);
    TEST_ASSERT_TRUE(findRow("Enter: hard reset") >= 0);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::None);
    TEST_ASSERT_FALSE(m.settings().ram2M);
    render(m);
    TEST_ASSERT_TRUE(findRow("Memory: 512K") >= 0);
    TEST_ASSERT_TRUE(findRow("Enter: hard reset") < 0);
}
void test_memory_enter_applies_a_change_once()
{
    MenuModel m;
    moveTo(m, MenuItem::Memory);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Memory);
    TEST_ASSERT_TRUE(m.settings().ram2M);
    // Applied: the same Enter again is no change, so no reset.
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(findRow("already 2M") >= 0);
    m.key(MenuKey::Left, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Memory);
    TEST_ASSERT_FALSE(m.settings().ram2M);
}
void test_memory_enter_without_a_change_does_not_reset()
{
    MenuModel m;
    moveTo(m, MenuItem::Memory);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(findRow("already 512K") >= 0);
    // There and back is no change either.
    m.key(MenuKey::Right, true);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    TEST_ASSERT_FALSE(m.settings().ram2M);
}
void test_memory_reopened_shows_what_the_machine_has()
{
    MenuModel m;
    moveTo(m, MenuItem::Memory);
    m.key(MenuKey::Right, true);    // stepped, never applied
    m.setRam2M(false);              // what menu.cpp does on open
    TEST_ASSERT_FALSE(m.settings().ram2M);
    m.setRam2M(true);
    render(m);
    TEST_ASSERT_TRUE(findRow("Memory: 2M") >= 0);
    TEST_ASSERT_TRUE(findRow("Enter: hard reset") < 0);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
}
// The CPU row: the Memory row's pattern.
void test_cpu_row_sits_under_memory_and_starts_at_6809()
{
    MenuModel m;
    TEST_ASSERT_FALSE(m.settings().cpu6309);
    render(m);
    TEST_ASSERT_EQUAL_INT(findRow("Memory: 512K") + 1, findRow("CPU: 6809"));
    TEST_ASSERT_EQUAL_INT(findRow("CPU: 6809") + 1, findRow("Soft reset"));
    moveTo(m, MenuItem::Cpu);
    render(m);
    TEST_ASSERT_TRUE(inverse(findRow("CPU: 6809")));
    for (size_t i = 0; i < sizeof g_cells; i++) TEST_ASSERT_NOT_EQUAL(0, g_cells[i]);
}
void test_cpu_steps_without_resetting()
{
    MenuModel m;
    moveTo(m, MenuItem::Cpu);
    TEST_ASSERT_TRUE(m.key(MenuKey::Right, true) == MenuAct::None);
    TEST_ASSERT_TRUE(m.settings().cpu6309);
    render(m);
    TEST_ASSERT_TRUE(findRow("CPU: 6309  (Enter: hard reset)") >= 0);
    TEST_ASSERT_TRUE(findRow("Enter resets the CoCo with 6309") >= 0);
    TEST_ASSERT_TRUE(m.key(MenuKey::Left, true) == MenuAct::None);
    TEST_ASSERT_FALSE(m.settings().cpu6309);
    render(m);
    TEST_ASSERT_TRUE(findRow("CPU: 6809") >= 0);
    TEST_ASSERT_TRUE(findRow("Enter: hard reset") < 0);
    TEST_ASSERT_TRUE(findRow("Enter resets") < 0);
}
void test_cpu_enter_applies_a_change_once()
{
    MenuModel m;
    moveTo(m, MenuItem::Cpu);
    m.key(MenuKey::Right, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Cpu);
    TEST_ASSERT_TRUE(m.settings().cpu6309);
    TEST_ASSERT_FALSE(m.settings().ram2M);
    render(m);
    TEST_ASSERT_TRUE(findRow("CPU: 6309") >= 0);
    TEST_ASSERT_TRUE(findRow("Enter: hard reset") < 0);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    m.key(MenuKey::Left, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Cpu);
    TEST_ASSERT_FALSE(m.settings().cpu6309);
}
// Enter with nothing to apply says how to change it, on both rows.
void test_enter_without_a_change_gives_the_how_to()
{
    MenuModel m;
    moveTo(m, MenuItem::Cpu);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(findRow("CPU is already 6809: <- -> then Enter") >= 0);
    m.setCpu6309(true);
    m.key(MenuKey::Enter, true);
    render(m);
    TEST_ASSERT_TRUE(findRow("CPU is already 6309: <- -> then Enter") >= 0);
    m.key(MenuKey::Up, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(findRow("Memory is already 512K: <- -> then Enter") >= 0);
    TEST_ASSERT_EQUAL_size_t(40, trimmed(findRow("Memory is already 512K")).size());   // the whole of it fits
    m.setRam2M(true);
    m.key(MenuKey::Enter, true);
    render(m);
    TEST_ASSERT_TRUE(findRow("Memory is already 2M: <- -> then Enter") >= 0);
}
void test_cpu_reopened_shows_what_the_machine_has()
{
    MenuModel m;
    moveTo(m, MenuItem::Cpu);
    m.key(MenuKey::Right, true);    // stepped, never applied
    m.setCpu6309(false);            // what menu.cpp does on open
    TEST_ASSERT_FALSE(m.settings().cpu6309);
    render(m);
    TEST_ASSERT_TRUE(findRow("CPU: 6809") >= 0);
    TEST_ASSERT_TRUE(findRow("Enter: hard reset") < 0);
    m.setCpu6309(true);
    render(m);
    TEST_ASSERT_TRUE(findRow("CPU: 6309") >= 0);
    TEST_ASSERT_TRUE(findRow("Enter: hard reset") < 0);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
}
// Both rows changed: one hard reset gives both, from either row, as the status says.
void test_memory_and_cpu_pending_together_apply_together()
{
    MenuModel m;
    moveTo(m, MenuItem::Memory);
    m.key(MenuKey::Right, true);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Right, true);
    render(m);
    TEST_ASSERT_TRUE(findRow("Memory: 2M  (Enter: hard reset)") >= 0);
    TEST_ASSERT_TRUE(findRow("CPU: 6309  (Enter: hard reset)") >= 0);
    TEST_ASSERT_TRUE(findRow("Enter resets the CoCo with 2M and 6309") >= 0);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Cpu);
    TEST_ASSERT_TRUE(m.settings().ram2M);
    TEST_ASSERT_TRUE(m.settings().cpu6309);
    render(m);
    TEST_ASSERT_TRUE(findRow("Enter: hard reset") < 0);
    m.key(MenuKey::Up, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);     // the Memory row's went too

    // From the Memory row, with the CPU's waiting; undoing one leaves the other's status.
    m.key(MenuKey::Left, true);
    m.key(MenuKey::Down, true);
    m.key(MenuKey::Left, true);
    render(m);
    TEST_ASSERT_TRUE(findRow("Enter resets the CoCo with 512K and 6809") >= 0);
    m.key(MenuKey::Up, true);
    m.key(MenuKey::Right, true);    // Memory back to what it has
    render(m);
    TEST_ASSERT_TRUE(findRow("Enter resets the CoCo with 6809") >= 0);
    m.key(MenuKey::Left, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Memory);
    TEST_ASSERT_FALSE(m.settings().ram2M);
    TEST_ASSERT_FALSE(m.settings().cpu6309);
    // Enter on a row with no change of its own doesn't apply the other's.
    m.key(MenuKey::Right, true);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(findRow("Memory: 2M  (Enter: hard reset)") >= 0);
}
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
    TEST_ASSERT_TRUE(load(m.list(), g_a));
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
    load(m.list(), g_a);
    m.showList(0);
    render(m);
    TEST_ASSERT_EQUAL_CHAR('~', row(2)[35]);
    TEST_ASSERT_EQUAL_CHAR('~', row(3)[35]);
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(base + "TWO.dsk" == m.list().name(m.listCursor()));
}
void test_same_name_in_two_folders_is_told_apart_by_the_folder_row()
{
    touch(g_a, "GAME.DSK");
    touch(g_b, "GAME.DSK");
    MenuModel m;
    browse(m, "/a/");
    render(m);
    const std::string inA = row(findRow("GAME.DSK"));
    TEST_ASSERT_TRUE(findRow("/a/") == 1);
    browse(m, "/b/");
    render(m);
    TEST_ASSERT_TRUE(findRow("/b/") == 1);
    TEST_ASSERT_TRUE(inA == row(findRow("GAME.DSK")));  // nothing on the row itself: no tag
    TEST_ASSERT_EQUAL_CHAR(' ', inA[kMenuCols - 1]);
}
void test_folder_rows_end_in_a_slash_and_disk_rows_do_not()
{
    makeDir("/a/sub");
    touch(g_a, "x.dsk");
    MenuModel m;
    browse(m, "/a/");
    render(m);
    TEST_ASSERT_TRUE(findRow("..") >= 0);
    TEST_ASSERT_EQUAL_STRING("sub/", trimmed(findRow("sub")).c_str());
    TEST_ASSERT_EQUAL_STRING("x.dsk", trimmed(findRow("x.dsk")).c_str());
}
void test_a_long_folder_name_keeps_its_slash()
{
    const std::string n(50, 'n');
    makeDir(("/a/" + n).c_str());
    MenuModel m;
    browse(m, "/a/");
    render(m);
    const std::string r = trimmed(findRow("nnnn"));
    TEST_ASSERT_EQUAL_size_t(kMenuNameCols + 1, r.size());
    TEST_ASSERT_EQUAL_CHAR('~', r[kMenuNameCols - 1]);
    TEST_ASSERT_EQUAL_CHAR('/', r[kMenuNameCols]);
}
void test_mounted_drive_shows_the_name_and_no_folder_note()
{
    MenuModel m;
    m.setDrive(0, "GAME.DSK");
    m.setDrive(1, "GAME.DSK");
    render(m);
    TEST_ASSERT_EQUAL_STRING("0: GAME.DSK", trimmed(findRow("0: GAME.DSK")).c_str());
    TEST_ASSERT_EQUAL_STRING("1: GAME.DSK", trimmed(findRow("1: GAME.DSK")).c_str());
    TEST_ASSERT_EQUAL_INT(-1, findRow("/coco/"));
    m.setDrive(0, nullptr);
    TEST_ASSERT_TRUE(m.driveEmpty(0));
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
    TEST_ASSERT_TRUE(findRow("List full") >= 0);
}
void test_empty_root_says_so_and_enter_does_nothing()
{
    MenuModel m;
    load(m.list(), g_a);
    m.showList(0);
    render(m);
    TEST_ASSERT_TRUE(findRow("No .dsk files") >= 0);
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
    TEST_ASSERT_TRUE(findRow("No .dsk files") >= 0);
    TEST_ASSERT_TRUE(inverse(findRow("..")));
    TEST_ASSERT_TRUE(enterOn(m, "..") == MenuAct::ReadFolder);
    TEST_ASSERT_EQUAL_STRING("/", m.folder());
}
void test_odd_characters_cannot_reach_the_overlay_as_codes()
{
    touch(g_a, "caf\xC3\xA9.dsk");
    MenuModel m;
    load(m.list(), g_a);
    m.showList(0);
    render(m);
    TEST_ASSERT_EQUAL_CHAR('?', row(2)[3]);
    for (int c = 0; c < kMenuCols; c++) {
        const uint8_t v = g_cells[2 * kMenuCols + c] & 0x7F;
        TEST_ASSERT_TRUE(v >= 0x20 && v < 0x7F);
    }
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
// Twenty rows: the items end on row 16, the status line is 17, then the note and the help.
void test_main_screen_fits_with_the_hard_disk_rows()
{
    MenuModel m;
    render(m);
    TEST_ASSERT_EQUAL_INT(2, findRow("0: (empty)"));
    TEST_ASSERT_EQUAL_INT(4, findRow("Hard disk 0: (empty)"));
    TEST_ASSERT_EQUAL_INT(5, findRow("Hard disk 1: (empty)"));
    TEST_ASSERT_EQUAL_INT(16, findRow("Perf overlay"));
    TEST_ASSERT_EQUAL_INT(kMenuRows - 1, findRow("Esc or F3 close"));
    m.setDrive(kMenuHardDisk0, "NITROS9.VHD");
    m.setDrive(kMenuHardDisk0 + 1, nullptr);
    render(m);
    TEST_ASSERT_EQUAL_STRING("Hard disk 0: NITROS9.VHD", trimmed(findRow("Hard disk 0:")).c_str());
    TEST_ASSERT_TRUE(m.driveEmpty(kMenuHardDisk0 + 1));
    TEST_ASSERT_FALSE(m.driveEmpty(kMenuHardDisk0));
}
void test_hard_disk_rows_ask_for_the_list()
{
    MenuModel m;
    moveTo(m, MenuItem::Hard0);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    TEST_ASSERT_EQUAL_INT(kMenuHardDisk0, m.actDrive());
    m.key(MenuKey::Down, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    TEST_ASSERT_EQUAL_INT(kMenuHardDisk0 + 1, m.actDrive());
}
void test_eject_steps_through_all_four_drives()
{
    MenuModel m;
    moveTo(m, MenuItem::Eject);
    const char* const rows[] = {"Eject drive 0", "Eject drive 1", "Eject hard disk 0", "Eject hard disk 1"};
    for (int i = 0; i < 5; i++) {
        render(m);
        TEST_ASSERT_TRUE_MESSAGE(findRow(rows[i % 4]) >= 0, rows[i % 4]);
        TEST_ASSERT_TRUE(inverse(findRow(rows[i % 4])));
        m.key(MenuKey::Right, true);
    }
    m.key(MenuKey::Left, true);
    m.key(MenuKey::Left, true);                     // back round to hard disk 1
    render(m);
    TEST_ASSERT_TRUE(findRow("Eject hard disk 1") >= 0);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::None);
    render(m);
    TEST_ASSERT_TRUE(findRow("Hard disk 1 is empty") >= 0);
    m.setDrive(kMenuHardDisk0 + 1, "OS9.VHD");
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::Eject);
    TEST_ASSERT_EQUAL_INT(kMenuHardDisk0 + 1, m.actDrive());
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
    moveTo(m, MenuItem::Hard1);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    m.readFolder(g_root, g_block, sizeof g_block);
    m.showList(m.actDrive());
    TEST_ASSERT_TRUE(has(m.list(), "nitros9.vhd"));
    TEST_ASSERT_TRUE(has(m.list(), "BIG.VHD"));
    TEST_ASSERT_FALSE(has(m.list(), "game.dsk"));
    TEST_ASSERT_FALSE(has(m.list(), "._BIG.VHD"));
    render(m);
    TEST_ASSERT_TRUE(findRow("Hard disk 1: pick a .vhd") == 0);
    TEST_ASSERT_TRUE(enterOn(m, "nitros9.vhd") == MenuAct::Mount);
    TEST_ASSERT_EQUAL_INT(kMenuHardDisk0 + 1, m.actDrive());
    char path[kMenuPathSize];
    TEST_ASSERT_TRUE(m.diskPath(path, sizeof path));
    TEST_ASSERT_EQUAL_STRING("/a/nitros9.vhd", path);

    m.hideList();
    m.key(MenuKey::Home, true);
    TEST_ASSERT_TRUE(m.key(MenuKey::Enter, true) == MenuAct::ListDisks);
    m.readFolder(g_root, g_block, sizeof g_block);
    m.showList(m.actDrive());
    TEST_ASSERT_TRUE(has(m.list(), "game.dsk"));
    TEST_ASSERT_FALSE(has(m.list(), "nitros9.vhd"));
    render(m);
    TEST_ASSERT_TRUE(findRow("Drive 0: pick a disk") == 0);
}
void test_empty_hard_disk_list_says_no_vhd()
{
    touch(g_a, "game.dsk");
    MenuModel m;
    m.setFolder("/a/");
    moveTo(m, MenuItem::Hard0);
    m.key(MenuKey::Enter, true);
    m.readFolder(g_root, g_block, sizeof g_block);
    m.showList(m.actDrive());
    render(m);
    TEST_ASSERT_TRUE(findRow("No .vhd files") >= 0);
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
    RUN_TEST(test_memory_starts_at_512k);
    RUN_TEST(test_memory_steps_without_resetting);
    RUN_TEST(test_memory_enter_applies_a_change_once);
    RUN_TEST(test_memory_enter_without_a_change_does_not_reset);
    RUN_TEST(test_memory_reopened_shows_what_the_machine_has);
    RUN_TEST(test_cpu_row_sits_under_memory_and_starts_at_6809);
    RUN_TEST(test_cpu_steps_without_resetting);
    RUN_TEST(test_cpu_enter_applies_a_change_once);
    RUN_TEST(test_enter_without_a_change_gives_the_how_to);
    RUN_TEST(test_cpu_reopened_shows_what_the_machine_has);
    RUN_TEST(test_memory_and_cpu_pending_together_apply_together);
    RUN_TEST(test_reset_requests_hard_wins_over_soft);
    RUN_TEST(test_resets_ask_for_themselves);
    RUN_TEST(test_function_keys_work_from_any_screen);
    RUN_TEST(test_status_line_shows_one_line_and_clears_on_a_key);
    RUN_TEST(test_scrolling_reaches_the_last_of_150_files);
    RUN_TEST(test_paging_and_ends);
    RUN_TEST(test_enter_mounts_the_entry_under_the_cursor);
    RUN_TEST(test_esc_leaves_the_list_and_keeps_the_place_on_main);
    RUN_TEST(test_truncated_names_show_with_a_tilde_and_stay_apart_by_cursor);
    RUN_TEST(test_same_name_in_two_folders_is_told_apart_by_the_folder_row);
    RUN_TEST(test_folder_rows_end_in_a_slash_and_disk_rows_do_not);
    RUN_TEST(test_a_long_folder_name_keeps_its_slash);
    RUN_TEST(test_mounted_drive_shows_the_name_and_no_folder_note);
    RUN_TEST(test_full_list_says_so);
    RUN_TEST(test_empty_root_says_so_and_enter_does_nothing);
    RUN_TEST(test_empty_folder_says_so_and_up_still_works);
    RUN_TEST(test_odd_characters_cannot_reach_the_overlay_as_codes);
    RUN_TEST(test_vhd_names);
    RUN_TEST(test_main_screen_fits_with_the_hard_disk_rows);
    RUN_TEST(test_hard_disk_rows_ask_for_the_list);
    RUN_TEST(test_eject_steps_through_all_four_drives);
    RUN_TEST(test_hard_disk_list_shows_only_vhd_files);
    RUN_TEST(test_empty_hard_disk_list_says_no_vhd);
    return UNITY_END();
}
