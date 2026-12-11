# F3 menu redesign (Midnight): implementation plan

**Status:** implemented, Phases 0 to 5 (branch `feat/menu-8bpp`, 2026-12-03/04). The design was
approved in the source repo from the mockups in [`poc/`](poc/). See "Progress" below for what
was built and where it differs from this plan.
**Visual spec:** [STYLE_GUIDE.md](STYLE_GUIDE.md). Read it first: it holds every colour,
metric and component.
**Today's behaviour:** [`../menu.md`](../menu.md).

A fresh session can implement this from the documents alone. Work phase by phase, and keep
every phase shippable: it builds, the host tests pass, and the menu works on the board.

## Progress

| Phase | Commits | Notes |
|---|---|---|
| 0: 8 bpp buffer | 460c0e2 | Board gate failed the strict rule (peak 29774, 4 overruns), invisible; the owner accepted it |
| 1: groundwork | c0d624b | Theme, round rects, 29 icons (`menu_icons.h`), `ui_*` helpers |
| 2: main menu, dialogs | 56a9ce3, a301bfc | Dialogs keep today's default selections (owner: Reset stays on Soft reset); title letter pitch 10 |
| 3: list screens | c83c169, 1111808 | Also gave WiFi and DriveWire the new frame and rows (they share the row code), ahead of Phase 5. Network's Debug Server row is a status control (STYLE_GUIDE §7.3), not a toggle |
| (cost) write-less painting | a4704b9, f7d5205 | Every pixel written once per paint; a paced-write variant (c6f11e0) doubled the overruns and was reverted (de25c5b). See `docs/perf.md`, Task 63 |
| 4: Disks, Browser | 9823f26, 494225d, 55914fa | Cards 30 high at pitch 34, Browser page stays 10 rows, no SIZE column (no sizes in the list); mounted LED GREEN (owner) |
| 5: About, Key Mapper, Debug | 12796a8, 39e0356, a194eab, 5dcef80 | Old frame code deleted. Debug's Memory and Status pages drawn as outlined tables (owner's request). Items 2 (dimmed snapshot) and 3 (Phosphor): **not done**, the owner chose black and Midnight only |
| Task 67: menu reshuffle | a60c729, 8489633 | Network is a main tile in Machine's slot (the source's WiFi tile, `ICON_NETWORK`, plain arcs in the small WiFi icon's style (8489633)), with the WiFi `ON` badge; Machine is Setup's last row, its summary `512K 6809 RGB` |

Board (VGA_STATS, menu open, moving around): Phase 3 had 39 overruns in about 2.5 minutes;
Phase 5 had 13 in 376 one-second samples (peak 33689), none visible on the screen.

---

## 0. Ground rules

1. **No behaviour changes.**
   - `MenuModel` (`menu_logic.h`) keeps its screens (`MenuScreen`), popups (`MenuPopup`),
     rows (`DisksRow`, `MachineRow`, ...), keys and `MenuAct`s.
   - `menu.cpp` (the effects) does not change, except Phase 0's buffer and the open path.
   - Only drawing changes, plus the optional extras in Phase 5.
2. **Keep the dirty-row repaint.** A key that moves the cursor repaints the old and the new
   tile or row (`dirtyRows_`), never the whole window. Full paints happen only on a change of
   screen, a popup closing, or `invalidate()`.
3. **Exact palette.** Use only the RGB565 constants of STYLE_GUIDE §3. With the 8 bpp buffer
   every one of them is drawn exactly.
4. **Assets in flash.** Icons are `const` 4 bpp indexed data. No new heap or static RAM
   buffers, apart from the Phase 0 pixel buffer in PSRAM.
5. **`menu_draw.h`, `menu_canvas.h` and `menu_logic.h` stay free of Arduino and ESP headers**:
   the host tests build them (CLAUDE.md).
6. **Core 1 is never touched.** The menu runs on `inputTask` (core 0) with the machine paused.
7. **Pixel reference.** `tools/gui_poc/screens.py` holds every coordinate of the mockups
   (functions `main_menu`, `disk_manager`, `settings`, `reset_dialog`, `card`, `header`,
   `footer_keys`, `drive_bar`). It draws at 640x200; STYLE_GUIDE §2 gives the 640x240 frame
   this menu uses.
8. **Update the docs in the phase that changes a screen**: `docs/menu.md`, and in Phase 0
   `docs/video.md`, `docs/perf.md` and `docs/architecture.md` (the buffer's size).
9. **Project process** (CLAUDE.local.md): a brief per phase, a fresh implementer, one commit
   per phase, a review, a fix round. The controller flashes; the owner does the visual checks.
   After any change to `vga_out.cpp`, report `.iram0.text` and IRAM free for the plain and the
   `VGA_STATS` builds.

---

## 1. Inventory: what draws what today

| File | Draws | Redesign touch |
|---|---|---|
| `src/platform/menu_canvas.h` | `MenuCanvas`: 4 bpp buffer, `kMenuPalette` (16 entries), `rgb565to222`, `menuColourIndex`, `fill`, `line`, `fillEllipse`, `drawString`; `menuBuildPairLut`, `menuExpandLine` for the VGA side | Phase 0: 8 bpp. Phase 1: `fillRoundRect`, `drawRoundRect`, `drawIcon` |
| `src/platform/vga_out.cpp` | `s_pixelBuffer` (`ps_malloc`, line 441), `s_menuPairLut`, the overlay branch of `drawLine` (line 265), `vgaSetPixelOverlay` | Phase 0: 8 bpp line copy, buffer size |
| `src/platform/menu_draw.h` | `SVW_*` colours and box geometry; `sv_render_wide_frame`, `sv_render_wide_clear`, `sv_render_wide_row`; `sv_render_popup`, `sv_render_popup_row(_w)`; `draw_icon` (large, code-drawn), `draw_tile`; `draw_row_icon` (`ROW_ICON_*`, code-drawn); WiFi `draw_signal`, `draw_lock`; file list `FB_*`, `draw_tiny_*`, `draw_list_scrollbar`; `draw_status`; `about_render` and the logo; Key Mapper `kb_*`, `km_draw_test` | Theme, frame, header, key bar, cards, rows, controls, dialog, icon blits |
| `src/platform/menu_logic.h` | `MenuModel::render`, `paintTile` (labels at line 2456), `paintRow` (each list's labels, values and icons), the popups (Memory, Cpu, Reset, Cart, Restart, Forget, text entry, DriveWire host/port, Key Mapper capture) | Row tables gain a control type and a help string; tile descriptions; badges |
| `src/platform/menu_debug.h` | The Debug screen's three pages | Frame and colours only |
| `src/platform/menu.cpp` | Open/close, `syncDrives`, the model's inputs | Phase 0 buffer hookup only |

Find every call site with:

```
grep -n "sv_render_\|draw_row_icon\|draw_icon\|draw_tile\|draw_tiny_\|SVW_\|ROW_ICON_" src/platform/*.h src/platform/*.cpp
```

Host tests that pin today's drawing: `test/test_menu_canvas` (palette mapping, pixel layout,
the VGA expansion, shapes, text) and `test/test_menu` (screens, keys, painting inside the box).
Each phase updates the expectations it changes, and keeps the tests that check behaviour.

---

## 2. Phases

### Phase 0: 8 bpp pixel buffer, with a board gate

The owner chose full 64 colours. Today's buffer holds 4 bits a pixel because the 8-bit copy
of Task 31 was too slow for the VGA interrupt (docs/perf.md: maxCallback 18-28k, peak 30408,
6 late lines and 14 overruns, none visible). Task 32's 4 bpp brought the peak to ~16k. This
phase brings 8 bpp back **with today's look**, so its cost is measured on its own.

1. **Buffer:** 640x240 bytes = 153.6 KB, PSRAM (`ps_malloc` in `vgaBegin`). PSRAM free is
   about 3.7 MB. Each byte is the **device pixel** (`s_raw[rgb222]`), stored in the I2S FIFO's
   order (pixel x at byte `x ^ 2`), so `drawLine` copies a line with no table.
2. **`MenuCanvas`:** writes one byte a pixel. `index()` becomes `raw[rgb565to222(c)]`, with the
   64-entry `raw` table passed in at construction (the host tests pass an identity table).
   `fill` writes runs with 32-bit stores where it can. `kMenuPalette` and `menuColourIndex` go;
   `menuPixel` returns the RRGGBB value for the tests.
3. **`drawLine`:** a 32-bit word copy of 640 bytes (160 words) from PSRAM into the output
   line, inlined, in IRAM, no calls. `s_menuPairLut` and `menuExpandLine` go.
4. **Gate (the controller flashes `VGA_STATS`; the owner opens the menu and moves around):**
   pass = maxCallback ≤ 28000 in every window, no late lines, no overruns, no audio
   underruns, menu visibly clean. If it fails, try in order:
   1. Lines outside the window (`WY`..`WY+WH`) are not read: the ISR writes black for them.
   2. Prefetch: read the line's 20 cache lines in order before the copy loop.
   3. Stop and ask the owner. The fallback is 4 bpp with two palettes chosen by line band
      (window chrome vs icon rows). It needs a new style-guide palette.
5. Docs: perf.md (the board numbers), video.md ("Overlays"), architecture.md (the memory table).

**Done when:** the host tests pass with the new layout tests, the menu looks exactly as today
on the board, the gate passes, and the IRAM numbers are reported.

### Phase 1: groundwork (no visual change)

1. **`MenuTheme`** in `menu_draw.h`: `win, head, line, card, card_hi, card_lo, sel, sel_ring,
   label_sel, text, dim, faint, accent, warn, chip_bg, chip_fg, foot, panel, icon_shadow`
   (`uint16_t` RGB565), and the base colours of STYLE_GUIDE §3.1 as `constexpr`.
   Midnight only: `constexpr MenuTheme kMidnight`, used as `theme()`. No setting, no saved key.
2. **Primitives** in `MenuCanvas`: `fillRoundRect(x,y,w,h,r,c)` and `drawRoundRect(...)` with
   the inset tables of STYLE_GUIDE §5.1.
3. **Icon pipeline:**
   - `tools/gen_icons.py` (spec in STYLE_GUIDE §6.4).
   - Masters in `tools/icons/{large,small}/*.png`, exported from `tools/gui_poc/icons.py`,
     plus new masters for this menu (STYLE_GUIDE §6.3: Machine, and the row icons this menu
     has and the source does not: language, keycap, stop, cross, speedometer).
   - Generate and commit `src/platform/menu_icons.h` (flash `const` data, no board headers).
   - `MenuCanvas::drawIcon(const MenuIcon*, x, y, shadow565)`: each logical pixel a 2x1 run,
     same-colour runs on a row merged into one fill, NAVY swapped for `shadow565`.
4. **Helpers** in `menu_draw.h`, all theme-driven: `ui_window`, `ui_header(title, chips)`,
   `ui_keybar(keys, n, y)`, `ui_card(x,y,w,h,selected)`, `ui_chip`, `ui_pill`, `ui_toggle`,
   `ui_segmented`, `ui_levelbar`, `ui_badge`, `ui_status`, `ui_help_panel`, `ui_dialog`.
5. **Tests** (`test_menu_canvas`): round-rect insets, icon blit (runs, transparency, shadow
   swap, clipping), one test per helper that paints inside its box.

**Done when:** it builds, the tests pass, `menu_icons.h` compiles, and nothing on screen has
changed (the helpers are not called yet). Report the flash size before and after.

### Phase 2: main menu and dialogs

1. Main menu (`MenuScreen::Main`), as `poc/01` with this menu's tiles:
   - The window and the header: the `CoCo` wordmark, the title `MENU`, chips
     `CoCo 3` · CPU (`6809`/`6309`) · RAM (`512K`/`2048K`), and the SD and WiFi glyphs.
   - The 4x2 card grid: Disks, Cartridge, Setup, **Machine**, Reset, Debug, About, Resume,
     each with its large icon.
   - Badges: Disks shows the number of mounted drives; Cartridge shows `ON` when a pak is set;
     Setup shows `ON` when WiFi is connected.
   - A description line under the grid: one string per tile, in `paintTile`'s table.
   - The status bar with the drive LEDs (D0, D1, HD0, HD1 from `driveName_`), and the key bar.
2. Keep the incremental repaint: a selection change repaints the old and new tiles and the
   description line.
3. Replace the code-drawn `draw_icon()` switch with `drawIcon(&ICON_xxx)`, then delete it.
4. Dialogs: every `sv_render_popup` user moves to the modal style of `poc/05` (STYLE_GUIDE
   §5.6). That is the Reset, Memory, Cpu and Cart popups, the Restart, Forget, text-entry,
   DriveWire host/port and Key Mapper capture boxes. The options use the list-row style at
   pitch 16. Destructive actions (Reset, Forget, Restart) default to **Cancel**.
5. The scrim: the CoCo picture is not drawn while the menu is open (`drawLine` shows only the
   buffer), so the area outside the window is black. A dimmed snapshot of the paused picture
   is a Phase 5 option.

**Done when:** the main menu matches `poc/01` (with Machine for WiFi); Esc, F3 and every tile
behave as before; the dialogs match `poc/05`; the tests pass.

### Phase 3: all list screens

1. Restyle `sv_render_wide_row()` as STYLE_GUIDE §5.3. This one change restyles Setup,
   Machine, Keyboard, Network and Cartridge, and the list parts of Disks, WiFi and DriveWire.
2. Replace `draw_row_icon()` with `drawIcon(&RICON_xxx)` and delete the code-drawn version.
   Keep the `ROW_ICON_*` enum as an index into a `const MenuIcon*` table, so call sites don't
   change. Add `ROW_ICON_FLOPPY`, `ROW_ICON_FLOPPY_EMPTY` and `ROW_ICON_HARDDISK_EMPTY`.
3. Inline controls. Today each row has a value string; map each row to a control
   (STYLE_GUIDE §7.3 has the full table):

   | Control | Rows |
   |---|---|
   | toggle | Setup: Perf overlay. Network: Network, Debug Server |
   | segmented | Setup: Joystick (`Right` / `Left`). Machine: Monitor (`RGB` / `Composite`), Artifact (`Off` / `A` / `B`), Memory (`512K` / `2048K`), CPU (`6809` / `6309`) |
   | pill | Rows that open a screen or a popup: Setup: Keyboard, Network. Keyboard: Mode, Language, Key Mapper. Cartridge: Load. Network: DriveWire |
   | status | Network: WiFi (dot and state); DriveWire status on its screen |

   Memory and CPU keep their popups (the control shows the value; Enter still opens the
   popup). Rows whose value changes live (`menuPoll`) keep repainting only that row.
4. Help panel: add one help string per row to the `paintRow` tables. Every list here has at
   most 6 rows, so the rows and the 22-row panel fit the 240-row window with no scrolling.

**Done when:** every list screen uses the new rows; values still update live; no screen
draws outside the window (the `test_menu` box test).

### Phase 4: Disks and the file browser

The source has one two-column Disk Manager. This menu keeps its two screens (the
**Disks** list, then the **Browser**), restyled after `poc/03` and `poc/03b`:

1. **Disks** (`MenuScreen::Disks`): Drive 0, Drive 1, Hard disk 0, Hard disk 1 drawn as drive
   cards (STYLE_GUIDE §7.2): the floppy or hard-disk icon (dimmed when empty), `DRIVE n` /
   `HARD DISK n`, the image name or `- empty -`, a status LED. Eject and New blank disk stay
   list rows below the cards, with a pill control for their drive.
2. **Browser** (`MenuScreen::Browser`, disks and paks): the file list across the window:
   header `NAME` / `SIZE`, rows at pitch 14, type icons (folder, up, floppy, hard disk for
   `.vhd`, cart for `.ccc/.rom`), the `sel` bar, the scrollbar. Mount badges after mounted
   names: `D0`/`D1` (GREEN) and `HD0`/`HD1` (ORANGE), compared with `driveName_`.
   A path chip in the header. Sizes only if `FolderList` already has them; otherwise none.
3. **Navigation is unchanged.** Enter on `.vhd` still offers only HD0/HD1, other images
   D0/D1. The Browser keeps its PgUp/PgDn/Home/End paging.
4. **Redraw:** moving the cursor repaints 2 rows and the scrollbar; a mount repaints the
   card and the badges.

**Done when:** Disks and the Browser match the look of `poc/03` and `poc/03b`, and mounting
offers the same drives as before.

### Phase 5: the remaining screens and extras

1. Restyle only: About (keep the logo, new frame and icon), the WiFi screen (status panel,
   network list with `draw_signal` and `draw_lock` in the new colours), DriveWire, the Key
   Mapper frame (keep its keyboard art), the Debug pages (keep their dense layout, change the
   frame and colours).
2. Optional, ask the owner first: a dimmed snapshot of the paused CoCo picture behind the
   window (render one frame into the buffer on open, STYLE_GUIDE §2 scrim).
3. Optional, ask the owner first: a Phosphor theme (STYLE_GUIDE §3.3). Midnight stays the
   default.
4. Update `docs/menu.md` ("Painting", the palette paragraph) and the README screenshots if the
   owner supplies photos.

---

## 3. Risks and how to check them

| Risk | Check / mitigation |
|---|---|
| 8 bpp copy is too slow for the VGA interrupt (Task 31 again) | Phase 0 gate on the board before any visual work; mitigations listed there |
| IRAM | The copy loop replaces `menuExpandLine`; report `.iram0.text` and IRAM free for both builds after Phase 0 |
| PSRAM | +76.8 KB, once, from ~3.7 MB free; logged at boot |
| Repaint time on `inputTask` | One byte a pixel is twice the bytes of today's fills; time a full paint of Main on the board (Serial) and keep it under ~50 ms |
| Too many fills per icon | Run merging; if slow, write the row's bytes straight into the buffer |
| Flicker on selection change | Never clear the window after entry; repaint only changed cards and rows |
| Text overflow | Truncate names to the column width; never cross card edges. The test box check covers it |
| Flash size | About +6 KB of icons, minus the code-drawn icon routines; compare before and after Phase 2 |
| Colour mismatch | Use only STYLE_GUIDE constants. `SVW_GREEN` (`0x07E0`) is not the new GREEN (`0x57EA`) |

---

## 4. Regenerating the mockups

```bash
pip install pillow
GUI_POC_OUT=/some/scratch/dir python3 tools/gui_poc/screens.py
```

Set `GUI_POC_OUT` so it does not overwrite `docs/gui-redesign/poc/`. The renderer downloads
the FabGL fonts on first run into `tools/gui_poc/.fonts/` (git-ignored). It draws the source's
640x200 screens and tiles; adapting it to 640x240 and the Machine tile is optional.

| Image | Content |
|---|---|
| `00_before_after.png` | The source's old supervisor next to the new main menu |
| `01_main_menu_midnight.png` | Main menu |
| `03_disk_manager.png` | Disk Manager with the hard disks |
| `03b_disk_manager_no_vhd.png` | Disk Manager without the hard disks |
| `04_settings.png` | A list with inline controls and the help panel |
| `05_reset_dialog.png` | Modal confirmation |
| `06_icon_sheet.png` | Every icon and the 64-colour palette |

---

## 5. Starting the work in a new session

Suggested prompt:

> Implement Phase 0 of `docs/gui-redesign/REDESIGN_PLAN.md` (the 8 bpp menu buffer and its
> board gate). Keep the menu's look and behaviour unchanged, follow the project process,
> and report the IRAM numbers.

After the gate passes: "Phase 1 and 2", then "Phase 3", and so on.

### Decisions (all taken by the owner, 2026-12-03)

1. Colour: **8 bpp, 64 colours**, VGA cost accepted.
2. Theme: **Midnight only**; no Phosphor.
3. Window: **596x232 at (22,4)**, using the 240 rows instead of centring the source's 196.
4. Header chips and the main-menu drive status bar: **kept**.
5. Disks: **the Disks list + Browser flow kept**, restyled; no single two-column screen.
6. Behind the window: **black**; no dimmed snapshot.
7. A `W` write-protect key: **not added**; ask the owner first (it needs disk-layer support).
8. Reset dialog default: **Soft reset** (as before). Cartridge tile `ON` badge: **only for a
   running pak**.
