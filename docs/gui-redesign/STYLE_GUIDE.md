# F3 menu: Midnight style guide

The visual spec for the redesigned F3 menu. Every number is in **physical buffer pixels** at
640x240 unless it says "logical". It is adapted from the source repo's style guide (640x200);
the mockups in [`poc/`](poc/) and the renderer in `tools/gui_poc/` are the approved look. Where
this guide moves things for the taller screen or for this menu's own screens, this guide wins.

Companion documents: [REDESIGN_PLAN.md](REDESIGN_PLAN.md) (what to build, in which order)
and [`../menu.md`](../menu.md) (how the menu works today).

---

## 1. Hardware facts (do not design past these)

| Fact | Value | Consequence |
|---|---|---|
| Resolution | **640x240**, the menu's pixel overlay (`vgaPixelBuffer()`), shown in the emulator's 640x240 VGA mode | 240 rows: 40 more than the source, used for taller tiles and a longer file list |
| Colour | **RGB222, 64 colours**, one byte a pixel after REDESIGN_PLAN Phase 0. Code passes RGB565 and `MenuCanvas` keeps the top 2 bits a channel, as FabGL does | Only levels 0/85/170/255 a channel. Use the tokens in §3 |
| Pixel shape | about **2x taller than wide** on a 4:3 monitor (the source: 2.4x) | Horizontal measures are doubled. Icons use 2-px-wide logical pixels; round corners use asymmetric insets (§5.1) |
| Fonts | FabGL `FONT_6x8` (0), `FONT_8x8` (1), `FONT_8x14` (2), CP437, from `menu_fonts.cpp` | No proportional or anti-aliased text. CP437 gives ▲▼◄► and arrows (§4) |
| Behind the window | Nothing: while the menu is open the VGA interrupt draws only the buffer | The area outside the window is black (§2) |
| Memory | Icons in flash (`const`), no new RAM buffers | Icons are 4 bpp indexed (§6.4) |

---

## 2. Screen frame

```
x:0    22                                                    618  640
   ┌────┬───────────────────────────────────────────────────────┬────┐ y:0
   │black  ╭ window 596x232 at (22,4), radius 3, 1-px rim ─────╮ black│
   │       │ HEADER  rows 5..23, accent line at y 24            │      │
   │       │ BODY    y 30 ..                                    │      │
   │       │ ...                                                │      │
   │       │ FOOTER  key bar at y 220, separator at y 214       │      │
   │       ╰────────────────────────────────────────────────────╯      │ y:239
```

| Element | Spec |
|---|---|
| Outside the window | Black, painted once on open. (Option, Phase 5: a dimmed snapshot of the paused picture: odd pixels `(x+y)&1` black, even pixels each channel stepped down, 3→1, 2→1, 1→0) |
| Window | `WX,WY,WW,WH = 22,4,596,232`. Drop shadow: `K` round-rect r3 offset (+2,+2). Rim: `line` round-rect r3. Fill: `win` round-rect r3 inset 1 px |
| Body origin | `y = WY+26 = 30`, `x = WX+8 = 30`, usable width `WW-16 = 580` |
| Footer | Separator: 1-px `card` line at `WY+WH-22 = 214` (`WY+WH-36 = 200` on the main menu, which also has the status bar). Key bar top at `WY+WH-16 = 220` |

### 2.1 Header (all screens)

| Item | Spec |
|---|---|
| Band | `head` fill: rows `WY+1..WY+19`, inset 4 px on the first two rows, which follows the r3 corner. 1-px `line` accent at `WY+20` |
| Wordmark | "CoCo" in FONT_8x14 **faux-bold** (drawn twice, x and x+1), 9-px letter pitch, colours `MRED, GOLD, GREEN, SKY`, at `(WX+6, WY+4)` |
| Title | FONT_8x14 faux-bold at `WX+50`, 10-px letter pitch (8 + 1 bold + 1 gap). `MENU` on the main menu; the screen's name elsewhere (`DISKS`, `CARTRIDGE`, `SETUP`, `MACHINE`, ...) |
| Status chips (main menu, Setup, Machine) | `CoCo 3` · `6309` or `6809` · `512K` or `2048K`. FONT_8x8, round-rect r1, height 11, padding 5, gap 4, `chip_bg`/`chip_fg`, top at `WY+6`. Right edge 84 px before the window edge |
| Status glyphs | SD row icon at `WX+WW-76`, WiFi row icon at `WX+WW-42` (dim when WiFi is off), y `WY+5` |
| Path chip (Browser) | Round-rect r1, height 14, `chip_bg`. SD icon at +4, path in FONT_8x8 `chip_fg` at +38. Right-aligned to `WX+WW-8` |

---

## 3. Colour tokens

### 3.1 Base palette (RGB222 → RGB565 to use in code)

| Name | RGB | RGB565 | | Name | RGB | RGB565 |
|---|---|---|---|---|---|---|
| K | 0,0,0 | `0x0000` | | RED | 255,85,85 | `0xFAAA` |
| D | 85,85,85 | `0x52AA` | | MRED | 255,0,0 | `0xF800` |
| G | 170,170,170 | `0xAD55` | | DRED | 170,0,0 | `0xA800` |
| W | 255,255,255 | `0xFFFF` | | DBROWN | 85,0,0 | `0x5000` |
| NAVY | 0,0,85 | `0x000A` | | BROWN | 170,85,0 | `0xAAA0` |
| BLUE | 0,0,170 | `0x0015` | | ORANGE | 255,170,0 | `0xFD40` |
| INK | 0,85,170 | `0x02B5` | | GOLD | 255,255,0 | `0xFFE0` |
| BBLUE | 0,85,255 | `0x02BF` | | YELLOW | 255,255,85 | `0xFFEA` |
| SKY | 0,170,255 | `0x055F` | | CREAM | 255,255,170 | `0xFFF5` |
| CYAN | 85,255,255 | `0x57FF` | | DGREEN | 0,85,0 | `0x02A0` |
| DTEAL | 0,85,85 | `0x02AA` | | MGREEN | 0,170,0 | `0x0540` |
| TEAL | 0,170,170 | `0x0555` | | GREEN | 85,255,85 | `0x57EA` |
| SLATE | 85,85,170 | `0x52B5` | | LIME | 170,255,85 | `0xAFEA` |
| LSLATE | 170,170,255 | `0xAD5F` | | PURPLE | 170,85,255 | `0xAABF` |

GREEN here is `85,255,85`, not today's `SVW_GREEN` (`0x07E0`, pure green).

### 3.2 Midnight tokens (`MenuTheme`)

| Token | Use | Midnight |
|---|---|---|
| `win` | Window fill | NAVY |
| `head` | Header band | K |
| `line` | Window rim, header accent line | SKY |
| `card` | Card face, separators, scrollbar track | SLATE |
| `card_hi` | Card top highlight | LSLATE |
| `card_lo` | Card shadow, list-panel fill, zebra rows | NAVY |
| `sel` | Selected card/row fill | BBLUE |
| `sel_ring` | Focus ring | CYAN |
| `label_sel` | Text on `sel` | W |
| `text` | Primary text | W |
| `dim` | Secondary text, key-bar actions, sizes | G |
| `faint` | Column headers, "- empty -" | LSLATE |
| `accent` | Drive ids, scrollbar thumb, level bar, segment fill | CYAN |
| `warn` | Dialog rim and warnings | ORANGE |
| `chip_bg` / `chip_fg` | Chips and pills | DTEAL / CYAN |
| `foot` | Main-menu status bar fill | K |
| `panel` | Help panel fill | BLUE |
| `icon_shadow` | Replaces NAVY in icon bitmaps | NAVY |

Fixed meanings:

| Meaning | Colours |
|---|---|
| LED activity | GREEN |
| LED mounted, idle | DGREEN |
| LED empty | D |
| Floppy mount badge `D0`/`D1` | GREEN with K text |
| Hard-disk mount badge `HD0`/`HD1` | ORANGE with K text |
| Destructive button | MRED with a RED highlight line |
| Folder names | YELLOW |
| Errors in the status line | RED |

### 3.3 Phosphor (Phase 5 option only)

For reference, the source's second theme: `win` K, `head` DGREEN, `line` GREEN, `card` DGREEN,
`card_hi` MGREEN, `card_lo` K, `sel` GREEN, `sel_ring` LIME, `label_sel` K, `text` LIME,
`dim` MGREEN, `faint` MGREEN, `accent` GREEN, `warn` ORANGE, `chip_bg`/`chip_fg` K/LIME,
`foot` DGREEN, `panel` DGREEN, `icon_shadow` K.

---

## 4. Typography

| Role | Font | Colour |
|---|---|---|
| Screen title, tile labels, list-row labels | 8x14 | `text`, or `label_sel` when selected |
| Selected tile label (main menu only) | 8x14 faux-bold | `label_sel` |
| Chips, pills, keycaps, file list, drive cards, status bar, description line, help text | 8x8 | By context |
| Dense hints (dialog key hint, captions) | 6x8 | G / ORANGE |

Rules:
- No faux-bold inside lists: it smears at 8 px.
- At most 72 columns of 8x8 across the body (580 px).
- Drive cards fit about 13 characters of file name (`8.3` names fit).
- Do not uppercase file names from the card.

CP437 glyphs: `0x10` ► (pills, description prefix), `0x18` `0x19` ↑ ↓ and `0x1A` `0x1B` → ←
(keycaps).

---

## 5. Components

### 5.1 Rounded corners (tall-pixel aware)

Corners are per-row horizontal insets, not circles:

| Radius | Insets for the top rows (mirrored at the bottom) |
|---|---|
| r1 | `{2}` |
| r2 | `{4,1}` |
| r3 | `{6,2,1}` |

`fillRoundRect` fills each row with its inset. `drawRoundRect` draws the top and bottom rows,
then for each side row a span long enough to join the inset steps.

### 5.2 Card (tiles, drive cards)

| State | Drawing |
|---|---|
| Normal | Shadow: `card_lo` r2 offset (+1,+2). Face: `card` r2. Highlight: 1-px `card_hi` line on row 0, inset 4 px |
| Selected | Ring: `sel_ring` r3 outline 2 px outside the card. Face: `sel` r2. No shadow |

### 5.3 List row (Setup, Machine, Keyboard, Network, Cartridge, Disks' action rows, ...)

| Item | Spec |
|---|---|
| Row | Pitch 17, height 15, x `WX+8`, width `WW-16`, first row at y 30. Even rows get a `card_lo` r1 zebra band |
| Selected | `sel` r2 fill and a `sel_ring` r2 ring 1 px outside |
| Icon | Row icon (16x12 logical, 32x12 on screen) at `(x+6, y+2)` |
| Label | 8x14 at `(x+44, y+1)` |
| Control | Right-aligned to `x+width-8` (§5.4) |
| Help panel | 6 px below the last row: `panel` r2, height 22. A FONT_8x14 faux-bold CYAN `i`, then two 8x8 lines (`text`, then `dim`) describing the selected row |

### 5.4 Inline controls

| Control | Spec |
|---|---|
| **Pill** (opens a screen or popup) | `"value ►"`, 8x8 `chip_fg` on `chip_bg` r1, height 11, padding 5 |
| **Toggle** (On/Off) | Track 26x10 r1: MGREEN (on) or D (off). Knob 10x8 W r1 at x+14 (on) or x+2 (off) |
| **Segmented** (`Right` / `Left`, ...) | Black r1 tray, height 13. Each segment `len*8+12` wide. Active segment: YELLOW when the row has focus, otherwise `accent`, with K text. Inactive: G text |
| **Level bar** (1..10) | Ten bars 8 px wide at pitch 10, height `3 + i/2`, bottom-aligned. Filled `accent`, empty D. Value in 8x8 `dim` on the left. (No row uses it today; kept for later) |
| **Status** | 6x4 dot (GREEN connected, ORANGE connecting, D off), label in the same colour 8x8, then `►` in `dim` |
| **Badge** | r1, height 10, 8x8 K text: count (GREEN), `ON` (DGREEN fill, GREEN text), mount badges (§3.2) |

### 5.5 Keycap and key bar

| Item | Spec |
|---|---|
| Keycap | Width `len*8+8`. Face G r1 height 10. Top highlight 1 px W inset 2. Side D r1 height 11 (1 px lower). Label 8x8 K at (+4,+1) |
| Key bar | Pairs of keycap + action word (8x8 `dim`, 4 px after the cap), 14 px between pairs, centred in the window |
| Sets | Main menu: `↑↓←→ Move · ENTER Open · ESC Close · F3 Resume`<br>Lists: `↑↓ Select · ←→ Change · ENTER Open · ESC Back`<br>Browser: `↑↓ Select · PgUp/PgDn Page · ENTER Mount · ESC Back`<br>Screens with their own keys (Key Mapper, WiFi, Debug, DriveWire) list today's hint keys as keycaps |

### 5.6 Modal dialog

| Item | Spec |
|---|---|
| Behind | The screen under it stays as it is (no repaint); the dialog's shadow separates it |
| Box | 340x112, centred at (150,64); taller when a popup has more options (option rows at pitch 16). Shadow K r3 offset (+3,+3). Rim `warn` r3. Fill `win`. A 3-px `warn` band across the top |
| Glyph | The 34x28 warning or info glyph at (+10,+12) |
| Title | 8x14 faux-bold, 10-px letter pitch, at (+80,+12) |
| Message | Up to 3 lines of 8x8 G at +32/+42/+52, at most 31 characters each |
| Buttons | Bottom row at `y+DH-34`, height 16. Secondary: D fill + G r2 outline, 84 wide. Primary: 88 wide; destructive uses MRED with a RED highlight line. The focused button gets a W r3 ring 2 px outside |
| Option popups (Memory, Cpu, Reset kind, Cart) | The same box; the options as list rows (§5.3) at pitch 16 in place of the buttons |
| Text entry (WiFi, DriveWire host/port) | The same box; the field is a `card_lo` r1 box with a `sel_ring` outline and the cursor in `accent` |
| Hint | 6x8 G centred at `y+DH-10`: `←→ choose  ENTER confirm  ESC cancel` |
| Default focus | **Cancel** for destructive actions |

---

## 6. Icons

### 6.1 Sizes

| Set | Logical | On screen | Slot |
|---|---|---|---|
| Large (tiles, dialog glyphs) | **34x28** | 68x28 | Tile icon at (tile.x+34, tile.y+6) |
| Row | **16x12** | 32x12 | Row x+6, y+2 |

One logical pixel is **2x1** physical pixels. On this screen's pixels (2x tall) a 34x28 icon is
slightly wider than square; keep the source's shapes as they are.

### 6.2 Drawing rules

- Light comes from the top-left: lighter step on the top and left edges, darker or `K` on the
  right and bottom.
- A 1-px K outline around every icon.
- A 1-px drop shadow at (+1,+1) in NAVY, the only NAVY in any icon; the blitter swaps it for
  `icon_shadow` (K on a selected tile).
- At most 16 colours an icon, transparent included.
- One or two W glint pixels on glossy round shapes.

### 6.3 Catalogue

**Large icons** (the tile order of `MenuTile`)

| Tile | Design |
|---|---|
| Disks | 5.25" diskette: D jacket, G bevel, white label with an MRED stripe and two SKY lines, G hub with a W glint, index hole, head slot with BROWN/ORANGE media, write-protect notch (`icons.floppy`) |
| Cartridge | Program pak: D shell, grip ribs, CREAM label with an MRED band, DGREEN neck with GOLD fingers (`icons.cartridge`) |
| Setup | 8-tooth gear, D body with a G upper-left, SKY/K bearing with a CYAN glint (`icons.gear`) |
| **Machine** | **New, this menu only:** a CoCo 3 from the front: G case with a W top edge, D keyboard well with W key dots and a K space bar, MRED/GREEN/SKY badge stripe on the right, K outline. Same 34x28, same light rules |
| Reset | ORANGE clockwise arrow with a YELLOW highlight (`icons.reset`) |
| Debug | Ladybird under a magnifier (`icons.debug`) |
| About | Glossy BBLUE disc with a white `i` (`icons.about`) |
| Resume | Glossy MGREEN disc with a W play triangle (`icons.resume`) |
| Warning (dialog) | YELLOW triangle, ORANGE rim, K `!` (`icons.warning`) |
| Info (dialog) | The About disc |

**Row icons**: `ROW_ICON_*` today → master

| `ROW_ICON_` | Master |
|---|---|
| `MACHINE` | `s_monitor` |
| `KEYBOARD` | `s_keyboard` |
| `JOYSTICK` | `s_joystick` |
| `WIFI` | `s_wifi` |
| `CHIP` | `s_chip` |
| `PAGE` | `s_page` |
| `SD` | `s_sd` |
| `CHECK` | `s_check` |
| `FOLDER` | `s_folder` |
| `HARDDISK` | `s_harddisk` (new `HARDDISK_EMPTY`: D body, K LED) |
| `CART` | `s_cart` |
| new `FLOPPY`, `FLOPPY_EMPTY` | `s_floppy` (empty: label in G/D, no media colour) |
| `LANGUAGE` | **new master**: SKY globe with GREEN land and a W glint |
| `KEYCAP` | **new master**: one G key with a W top edge and a K letter |
| `STOP` | **new master**: MRED square with a RED top edge |
| `CROSS` | **new master**: MRED X with a K outline |
| `SPEEDO` | **new master**: W dial, G rim, MRED needle, K hub |

`s_drivewire` (DriveWire row and screen), `s_bug` (Debug pages) and `s_arrows` are free for use.

### 6.4 Asset format and pipeline

1. **Masters:** `tools/icons/large/<name>.png` (34x28), `tools/icons/small/<name>.png` (16x12),
   logical size, RGBA, alpha 0 transparent. Seed them from `tools/gui_poc/icons.py` (each
   function returns an `Icon` whose `.img` is the image); draw the new ones in the same style.
2. **Generator** `tools/gen_icons.py`: snaps to RGB222, builds a per-icon palette of at most 15
   colours (index 0 transparent), packs 4 bpp high nibble first, and writes
   `src/platform/menu_icons.h`:
   ```c
   struct MenuIcon { uint8_t w, h, ncolors; const uint16_t* pal565; const uint8_t* px; };
   extern const MenuIcon ICON_DISKS, ICON_CART, ICON_SETUP, ICON_MACHINE, ...;   // large
   extern const MenuIcon RICON_FLOPPY, RICON_FLOPPY_EMPTY, RICON_HARDDISK, ...;   // row
   ```
   The header is committed, so a build never needs Python. No board headers in it.
3. **Blit:** `MenuCanvas::drawIcon(const MenuIcon*, int x, int y, uint16_t shadow565)`: each
   logical pixel a 2x1 run, same-colour runs on a row merged into one fill, NAVY swapped for
   `shadow565`.
4. **Budget:** large icon 476 B + palette, row icon 96 B + palette, about **6 KB** in all.

---

## 7. Screen specs

Positions are the source's (`tools/gui_poc/screens.py`) moved to the 640x240 frame of §2.

### 7.1 Main menu (`MenuScreen::Main`): `poc/01`

| Item | Spec |
|---|---|
| Tiles | 4x2 grid. Tile 136x66, gap 8 horizontal and 6 vertical, origin (36,30): rows at y 30 and 102 |
| Tile content | Icon at (+34,+6); label 8x14 centred at +44 |
| Badges | Top-right of a tile, 4 px in. Disks: mounted-drive count (GREEN). Cartridge: `ON` when a pak is set. Setup: `ON` when WiFi is connected |
| Description line | 8x8 `dim`, centred at y 178, prefixed `► `. One string a tile, e.g. Disks "Mount and eject .DSK and .VHD images", Machine "Memory, CPU, monitor and artifact colours" |
| Status bar | Separator at y 200, `foot` fill y 201..234. Drive strip at y 205: four columns of `(WW-16)/4` for D0, D1, HD0, HD1, each a 7x6 LED, the id in `accent`, the image name or `- empty -` in `faint` |
| Key bar | y 220 |

### 7.2 Disks (`MenuScreen::Disks`) and Browser (`MenuScreen::Browser`): `poc/03`, `poc/03b`

**Disks**: the four drives as cards (§5.2), width 580, height 30, pitch 34, from y 30
(32/36 would put the last row on the status line at y 202):

- Icon: floppy for Drive 0/1, hard disk for Hard disk 0/1; the empty variant when empty.
- Line 1 (8x8): `DRIVE n` / `HARD DISK n` in `accent`, and a status LED on the right.
- Line 2 (8x8): the image name in `text`, or `- empty -` in `faint`.
- Below the cards, from y 166: the `Eject` and `New blank disk` rows (§5.3) with a pill for
  their drive. No help panel on this screen: there is no room for it.

**Browser** (disks and paks), x 30 to 610, y 30 to 208:

- Header row: `NAME` and the position `n/m` (8x8 `faint`; the folder list has no sizes, so no
  `SIZE` column), a hairline at +13.
- Rows at pitch 14 from +16 (10 rows: the page size PgUp/PgDn use). Icon at +6; name at +40
  (folders YELLOW, `<DIR>` on the right).
- Type icons: folder, up, floppy (`.dsk`), hard disk (`.vhd`), cart (`.ccc`, `.rom`).
- Mount badges after mounted names: `D0`/`D1` GREEN, `HD0`/`HD1` ORANGE.
- Selection bar: `sel` r1, height 14. Scrollbar: track 3 px `card`, thumb `accent`.
- Header: the path chip (§2.1).

### 7.3 List screens: `poc/04`

Rows as §5.3, with the controls of §5.4 and the help panel.

| Screen | Row | Control |
|---|---|---|
| Setup | Joystick | segmented `Right` / `Left` |
| | Keyboard | pill (`Symbol, English (US)`) |
| | Perf overlay | toggle |
| | Network | status (`On`, `Off`, `(restart)`) + ► |
| Machine | Memory | segmented `512K` / `2048K` (Enter opens the popup as today) |
| | CPU | segmented `6809` / `6309` (Enter opens the popup) |
| | Monitor | segmented `RGB` / `Composite` |
| | COMPOSITE-RGB Artifact | segmented `Off` / `A` / `B` |
| Keyboard | Keyboard Mode, Keyboard Language | pill |
| | Key Mapper | pill (`n mapped`) |
| Network | Network | toggle (with `(restart)` in `warn` when saved ≠ running) |
| | WiFi | status |
| | DriveWire | pill (today's text) |
| | Debug Server | status (address when on) |
| Cartridge | Cartridge | the pak's name in `text` |
| | Load cartridge..., Unload cartridge | no control |

### 7.4 Dialogs and popups: `poc/05`

§5.6 for every popup: Memory, Cpu, Reset, Cart (restart now), Restart, Forget credentials,
the WiFi name and password entry, the DriveWire host and port entry, and the Key Mapper's
capture box.

### 7.5 Restyle-only screens

About (the logo and text on the new window, the About icon top-left), WiFi (status panel as a
card, network list rows at pitch 14 with today's signal and lock glyphs in `accent`/`dim`),
DriveWire, Key Mapper (keep the keyboard art; new window, header and key bar), Debug (keep the
dense pages; new window, header and colours: labels `dim`, values `text`, changes `accent`).
