# The F3 menu

How the F3 menu (the supervisor) works inside: where it runs, how it pauses the machine,
how keys reach it, how it decides and paints what is on screen, and how its choices reach
the machine and the card. What each screen offers the user is in the README, "Keys".

The look is a port of the supervisor of
[TTGO-VGA32-COCO](https://github.com/reyco2000/TTGO-VGA32-COCO): the same green box, tiles,
icons, list rows and popups, with the same constants and shapes in the same order.

## Files

| File | Role | Board headers |
|---|---|---|
| `src/platform/menu_logic.h` | `MenuModel`: the screens, the cursor, what each key does, what to repaint. `FolderList`: a folder's names for the file list | none (host-tested) |
| `src/platform/menu_draw.h` | The supervisor's drawing code (`sv_render`, `sv_menu`, the About logo), ported: frame, tiles, icons, rows, popups, status line | none |
| `src/platform/menu_canvas.h` | `MenuCanvas`: the drawing surface (the source's `OSDCanvas` API) on the 8-bit pixel buffer of device pixels | none |
| `src/platform/menu_debug.h` | The Debug screen's three pages and the RAM dump's file format | none |
| `src/platform/menu_keys.h` | `MenuKey`, the keys the menu takes | none |
| `src/platform/menu.cpp` | The effects: pause, mounts, saves, WiFi calls, resets, the dump; the glue between the model and the board | Arduino, ESP-IDF |
| `src/platform/menu_fonts.cpp` | FabGL's `FONT_6x8`, `FONT_8x8` and `FONT_8x14` as `MenuFont`s | FabGL |
| `src/platform/input_ps2.cpp` | Opens the menu on F3 and routes keys to it | FabGL |

Host tests: `test/test_menu` (the model, keys, screens, the folder list) and
`test/test_menu_canvas` (pixel placement, clipping, shapes, text, the RGB565 to
device pixel mapping and the line order the VGA side copies).

## Where it runs

The menu runs on **`inputTask`** (core 0, priority 2), the task that reads the PS/2
keyboard. Opening, every key and every repaint happen there. This keeps it:

- **off core 1**, which only runs the emulation;
- **under VGA and audio**: the VGA interrupt and `audioTask` (priority 6) go on while the menu
  reads the card or waits for WiFi;
- **owner of the keys**: `KeyFeed` and the Key Mapper belong to `inputTask`, so the menu and
  the CoCo never both see a key.

A slow step (reading a large folder, writing a dump) holds up keys and the mouse for its
duration, but nothing else. The RAM dump writes one step per pass of the task's loop, so
keys still get through between steps.

## Open and close

`menuOpen()` (on F3 when the menu is closed):

1. On the first open, takes the pixel buffer `vgaBegin` allocated (`vgaPixelBuffer()`, 640×240
   at one byte a pixel in PSRAM) and wraps a `MenuCanvas` around it with the device pixel map
   (`vgaRawMap()`) and the three fonts. With
   no buffer the menu does not open and says so on Serial.
2. **Pauses the machine**: `pauseHold(PauseOwner::Menu, true)`, then waits for `emuTask` to
   report `g_paused`. Core 1 stops at a frame boundary; it still serves resets, disk answers
   and the debug slots while paused.
3. **Mutes the sound** (`audioMute(true)`).
4. **Flushes the disks** (`diskFlushAll`, up to 3 s, in case a mount from the debug API holds
   the disk layer) and reads which images are mounted (`syncDrives`).
5. Hides the F11 overlay, and loads the model with the current settings: RAM size, CPU,
   keyboard language, Network saved and running, the cartridge, the DriveWire keys, the WiFi
   state, the debug server, the Key Mapper bindings, the heap numbers and the build date.
6. `reopen()`: the main tiles, on the tile last used. Paints the whole screen into the
   buffer, **then** puts it on the screen with `vgaSetPixelOverlay(buffer, true)`, so the
   first frame shown is complete.

`close()` (F3 from anywhere, Esc on the tiles, Resume, or an action that ends the menu):
cancels a dump in progress, frees the file and network lists, takes the overlay off the
screen, gives the F11 overlay back, drops the menu's pause and waits for the machine to run
again, and unmutes the sound unless the debug API also holds a pause. A reset from the menu
closes it too.

While the pixel overlay is on, the VGA interrupt draws only the menu: the CoCo picture is
not rendered at all, so the menu costs the interrupt less than the emulator's own screens.
See [video.md](video.md), "Overlays".

## Keys

`inputTask` gets each key from FabGL (`getNextVirtualKey`) and calls `handleKey`:

- **Menu closed:** keys go to the CoCo. F3 opens the menu (and releases every CoCo key held,
  so none stays down), F11 toggles the perf overlay, F12 is a soft reset and Ctrl+F12 a hard
  reset.
- **Menu open:** every press goes to the menu. `menuRoute()` (`input_logic.h`) picks one of:
  - **Menu**: `toMenuKey` turns the FabGL key into a `MenuKey` (arrows, PgUp/PgDn, Home/End,
    Enter, Esc, Delete, F3, F11, F12, Ctrl+F12, the hex digits, T, C, R; the keypad too) and
    calls `menuKey(key, first)`. `first` is false for a typematic repeat: only Up, Down, PgUp
    and PgDn repeat.
  - **Text**: when a text box is open (WiFi name and password, DriveWire host and port),
    `menuTextKey` gets the key's ASCII from the keyboard layout, repeats included. Only F3
    still closes the menu.
  - **Raw**: on the Key Mapper's capture and test screens, `menuRawKey` gets the key itself,
    once per press, with its FabGL name and what it types on the CoCo. Esc, Delete and F3
    keep their menu meaning.
  - **Drop**: repeats of a raw key.
- The **mouse** does not move the joystick while the menu is open; its buttons still follow,
  so a release is never lost.
- Keys from the debug API (`/api/key`) take the same path, so a script can drive the menu.

## Model and actions

`MenuModel` (menu_logic.h) knows nothing of the board. `key()` updates the model's state and
returns a **`MenuAct`**, what the board must do next. `menu.cpp`'s `apply(act)` does it and
then repaints:

| `MenuAct` | What `apply` does |
|---|---|
| `Close` | `close()` |
| `ListDisks`, `ListCarts`, `ReadFolder`, `CloseList` | Reads a folder of the card into the file list (PSRAM block of 10 KB, internal RAM as a fallback above a 20 KB floor), or frees it |
| `Mount`, `Eject`, `NewBlank` | Mounts, ejects or creates a disk image through the disk service (`diskMount`, `vhdMount`, ...) |
| `CartPick`, `CartSave`, `CartRestart` | Checks the pak's size, saves `cart=` to `machine.cfg`, restarts the board |
| `Joystick`, `Keyboard`, `Language`, `KeymapChanged` | Mouse side, Symbol/Positional, layout, bindings; saved to `keyboard.cfg` |
| `Monitor`, `Artifact` | `vgaSetMonitor` and `setArtifactMode`: live, no reset |
| `Memory`, `Cpu` | Stores the new RAM size and CPU in `g_ramBlocks` and `g_cpuModel`, then asks for a hard reset; core 1 applies them |
| `Network`, `DebugToggle`, `DwToggle`, `DwSave`, `DwRestart` | Writes the key changed to `network.cfg`, every other line kept; restarts on request |
| `WifiScan`, `WifiConnectNew`, `WifiConnectSaved`, `WifiDisconnect`, `WifiForget`, ... | WiFi station calls (`wifi_sta.cpp`) |
| `Perf` | Toggles the F11 overlay |
| `SoftReset`, `HardReset` | `menuRequestReset`, then `close()` |
| `DebugRead`, `DebugPrint` | Reads the CPU, GIME and MMU state or a memory window **on core 1** (`debugRunOnCore1`, up to 500 ms), shows it or prints it to Serial |
| `DumpStart`, `DumpCancel` | The RAM dump to `/coco/dumps/` |

Nothing in the menu touches the machine directly. Settings that need core 1 go through
atomics read at the next reset (`g_ramBlocks`, `g_cpuModel`, `g_resetRequest`), and reads of
the machine's state go through the debug slots that core 1 serves at a frame boundary or a
pause tick. Live video settings only rewrite tables the VGA interrupt reads, which is safe:
at worst one frame shows a mix.

## Screens

`MenuScreen`: `Main` (8 tiles, 4×2), the list screens `Disks`, `Cartridge`, `Setup`,
`Machine`, `Keyboard`, `Network`, the file list `Browser` (for disks and for paks), the full
screens `KeyMapper`, `Wifi`, `DriveWire`, `Debug`, and `About`. Popups over a screen
(`MenuPopup`): `Memory`, `Cpu`, `Reset`, `Cart`.

```
Main
├── Disks ──── Browser (.dsk / .vhd)
├── Cartridge ─ Browser (.ccc / .rom), Cart popup (Restart now?)
├── Setup
│   ├── Keyboard ── KeyMapper
│   └── Network ─── Wifi, DriveWire
├── Machine ── Memory popup, Cpu popup
├── Reset popup
├── Debug (CPU / GIME, Memory, Dump RAM)
├── About
└── Resume
```

Esc goes back one level (on the tiles it closes); F3 closes from anywhere. Every list fits
its window, so no list but the file list scrolls.

## Painting

`MenuModel::render(canvas)` paints into the pixel buffer while it is on screen. A change can
tear for one frame at most.

- **Whole screen** after a change of screen, a popup closing or `invalidate()`.
- Otherwise **only what changed**: the tiles or rows marked dirty (`dirtyRows_`, one bit per
  row), the old and new cursor rows, the file list's rows or page, and the status line when
  its text changed. A key that moves the cursor repaints two rows, not the screen.
- `menuPoll()`, called on every pass of `inputTask`'s loop, looks every 250 ms at what
  changes by itself (the WiFi state, the debug server, the DriveWire link and byte counts
  on its own screen, a drive list that was busy at open) and repaints only if one changed.
  It also runs the RAM dump a step at a time.

`MenuCanvas` (menu_canvas.h) draws in RGB565 colours, as the source did, reduced to RRGGBB
like FabGL does, and then to its device pixel through the 64-entry map `vgaRawMap()`
(the identity in the host tests), so every one of the 64 colours can be drawn. Its
lines, rectangles and ellipses follow FabGL's algorithms (Bresenham lines, FabGL's
`drawRectangle` corners, McIlroy's filled ellipse), so the port draws the same shapes as the
original supervisor. Each byte of the buffer is one device pixel, pixel x of a line at
byte x ^ 2 (the I2S FIFO's order), so the interrupt copies a line as it is.

## Memory

| What | Where | Lifetime |
|---|---|---|
| Pixel buffer, 153.6 KB | PSRAM | From `vgaBegin`, never freed |
| File list, 256 names | PSRAM (10 KB), else internal RAM if 20 KB stays free | While the file list is on screen |
| WiFi network list | PSRAM | From a scan's end until the WiFi screen is done with it |
| Model, canvas | `.bss` | Always |

A password typed on the WiFi screen is wiped from the model when the menu closes
(`wipeText`).

## Saved settings

| File on the card | Keys the menu writes |
|---|---|
| `/coco/keyboard.cfg` | Keyboard language, Key Mapper bindings |
| `/coco/network.cfg` | `network=`, `ssid=`, `password=`, `debug=`, `drivewire=`, `dw_host=`, `dw_port=` |
| `/coco/machine.cfg` | `cart=` |
| `/coco/dumps/` | `DUMPnnn-CPU.txt`, `DUMPnnn-RAM.txt` |

Each save writes only the key changed and keeps every other line. RAM size, CPU, monitor,
artifacts, joystick side and mounts are not saved across power cycles.
