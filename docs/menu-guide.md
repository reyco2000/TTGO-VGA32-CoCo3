# Keys and the F3 menu: user guide

The hotkeys and every screen of the F3 menu, from the user's side. For how the menu is built
(where it runs, painting, saved settings), see [menu.md](menu.md).

## Keys

| Key | |
|---|---|
| F3 | Menu (the supervisor): disks, cartridge (ROM paks), setup (mouse and keyboard joysticks, perf overlay, and the Keyboard and Machine menus: RAM size, CPU, monitor, artifact colours), network (WiFi, DriveWire, debug server), reset, debug (CPU and GIME state, memory, RAM dump to the card), about |
| F11 | Performance overlay |
| F12 | Reset (soft) |
| Ctrl+F12 | Hard reset (power cycle) |

## The main menu

The menu opens on eight tiles in a 4x2 grid (Disks, Cartridge, Setup, Network; Reset, Debug,
About, Resume: the order of the supervisor of
[TTGO-VGA32-COCO](https://github.com/reyco2000/TTGO-VGA32-COCO), with Network in its WiFi
place), drawn in the new Midnight style: a header with the CPU and RAM in use, badges for the
mounted drives, a running cartridge and the WiFi (`ON` on the Network tile while connected),
and a status bar with the four drives. The
popups have the same style, and so do the lists (Setup, Machine, Keyboard, Network, Cartridge)
and the WiFi and DriveWire screens: icon rows with their values as switches, choices and
buttons, and a help line for the row under the cursor. Disks shows the drives as cards, and the
file list has type icons, the folder in a path chip and a badge after each mounted image. About,
the Key Mapper (its keyboard picture kept) and Debug (its dense pages kept) have the same window,
header and key bar. Arrows move
over the tiles and up and down the lists; Left/Right change a value; Enter opens or applies;
Esc goes back one level (on the tiles it closes); F3 closes from anywhere. Disks lists drives 0 and 1 and hard disks 0 and 1 (Enter opens the
file list, `.dsk` or `.vhd`, with PgUp/PgDn/Home/End), Eject and New blank disk.

## Setup

Setup has six rows: Mouse stick, Key stick, Keyboard, Perf overlay, Machine and Serial port. Mouse stick
picks the joystick the mouse moves (Right or Left). Key stick turns the keyboard joystick Off or
puts it on the Right or Left stick: the arrows move it (back to centre on release), Right Ctrl
is fire 1 and Right Alt fire 2, and while it is on those keys reach only the stick, not the
CoCo (Left Alt is still ALT). It is saved as `kjoy=` in `/coco/keyboard.cfg`. The two can share
a stick: it follows whichever moved last, and both press its buttons. On a non-US layout Right
Alt is AltGr, and holding it as fire 2 can change what other keys type. Keyboard, Machine and
Serial port open menus of their own with Enter (Esc comes back to their row); Setup's row shows a
summary of each (`Symbol, English (US)`; `512K 6809 RGB`: the RAM, the CPU and the monitor;
`Off`, `Console 600 Prn`, `File 600 Prn` or `Both 9600 Term`; `File full 600 Prn` when the
print folder has 999 files).

- **Setup > Keyboard**: Keyboard Mode (Symbol or Positional), Keyboard Language and Key
  Mapper. Key Mapper shows the CoCo 3 keyboard: Enter on a key binds a PC key to it (Delete
  clears, Esc cancels), T tests what keys type, C clears all; bindings are saved on the card.
  Keyboard Language picks the PC keyboard's layout (Symbol mode; Positional mode always uses
  US positions). The language and the bindings are kept in `/coco/keyboard.cfg` on the card.
- **Setup > Machine**: Memory (512K or 2048K), CPU (6809 or 6309), Monitor (RGB or Composite)
  and COMPOSITE-RGB Artifact. Memory and CPU open a picker with the current choice marked;
  picking the other asks No/Yes and on Yes hard-resets the CoCo with it. The Artifact row picks
  the artifact colours (Off, A, B); changing Monitor sets it to what that monitor shows.
- **Setup > Serial port**: Port (Off or On), Output (Console, File or Both), Mode (Printer or
  Terminal) and Baud (300 to 9600; Left and Right step through them). Each change applies at
  once and is saved in `/coco/serial.cfg`. Output Console puts the CoCo's serial port on the
  TTGO's USB console, and the firmware's log lines stop there (read them at `/api/log`).
  Output File writes each print job (`LLIST`, `PRINT #-2`) to a new file,
  `/coco/print/PRINT001.TXT`, `PRINT002.TXT` and so on, closed 5 s after the last byte; the log
  stays on the console. Both does the two. See [serial.md](serial.md).

## Network

Network has four rows: Network (Off/On), WiFi, DriveWire and Debug Server. Network is kept in
`/coco/network.cfg` and picks the memory layout at boot, so a change needs a restart: the menu
asks first. Yes saves the setting and restarts the board; No or Esc changes nothing. Off turns
off WiFi and the debug server, and saves Debug Server as Off: turn it on again yourself after
you set Network back On. With Network On the WiFi row shows
the station's state (`Off`, `No SSID`, `Connecting`, the IP, `Failed (201)` with the reason
code, `Failed (retry)`, `Disconnected`, or `Not started` if WiFi could not be brought up).
Enter on it opens the WiFi screen: a status panel (state, SSID, IP, DriveWire) and Config
WiFi (scan, pick a network, type its password; `Other network...` asks for the name first;
R rescans), Connect (the saved network), Stop / Disconnect (until Connect or the next boot)
and Forget Credentials (asks first). A picked network is saved to `network.cfg`; if that
fails it is joined anyway for this boot and the panel says `Not saved: <reason>`. With
Network Off the screen only says `Set Network On and restart`. Typing uses the keyboard
language. DriveWire opens the DriveWire screen ([drivewire.md](drivewire.md)), and Debug Server turns the debug
API on or off.

## Cartridge

Cartridge has three rows. Cartridge shows the pak saved for the next boot (`None` for none),
with ` (restart)` when that is not the one running, or ` (not loaded)` when this boot could
not load it (the boot's `rom:` line says why). Load cartridge... opens the file list on
`/coco/carts/` (the card's root if there is no such folder), listing `.ccc` and `.rom` files;
Unload cartridge empties the slot. Either asks Restart now? with the pak's name and size: No
saves it for the next boot, Yes saves it and restarts the board (which loads the new slot),
Esc drops the change. Going back to the pak that runs is saved with no question.

## Reset

Reset asks Soft reset, Hard reset or Cancel. Mounts and the other settings are not saved across power cycles.

## Debug

Debug has three pages, Left/Right between them (Esc back to the tiles), the machine held
paused as everywhere in the menu:

- **CPU / GIME Status**: the registers (PC S U X Y A B DP CC, and W V MD on the HD6309), the
  CPU cycles, $FF90-$FF9F, the MMU (on/off and the task), the video mode, resolution and
  vertical offset, and both MMU tasks' registers. Enter prints the same lines and the palette
  to Serial; moving between pages never does.
- **Memory Hex Dump**: 128 bytes as the CPU sees them (the MMU applied), 8 rows of 16.
  0-9 and A-F roll a digit into the address from the right, Up/Down move 128 bytes, Enter
  prints the window to Serial. The I/O page $FF00-$FFDF shows `--`: reading it would act on
  the PIAs, the disk controller, the Becker port and the GIME's interrupt flags (the debug
  API's `/api/mem` does read it, with those effects). $FFE0-$FFFF show the ROM vectors.
- **Dump RAM to SD**: Enter writes two hex-text files to `/coco/dumps/` on the card,
  `DUMPnnn-CPU.txt` (the CPU's 64K as on the Memory page) and `DUMPnnn-RAM.txt` (all of the
  RAM, 512K or 2 MB, by physical address), nnn the first number with neither file there. Each
  line is `AAAAA: 16 bytes |ASCII|` (a 4-digit address for the CPU file, 5 for 512K, 6 for
  2 MB). A bar shows the progress (2 MB is about 10 MB of text); Esc cancels. A file is
  written as `.tmp` and renamed when whole, so a failed write leaves no half file. Every
  cancel (Esc, F3, or a soft or hard reset from the menu, the debug API or Ctrl+F12) removes
  the file being written and the finished CPU file too: the card never keeps half a dump.
  The page then says "Cancelled." or "Cancelled: machine reset". If the card has no `/coco`
  or `/coco/dumps` folder, the first save creates it.

---

[← Back to the README](../README.md)
