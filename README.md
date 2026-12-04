<div align="center">

# CoCo 3 on the TTGO-VGA32

**A Tandy Color Computer 3 emulator for the LilyGO TTGO-VGA32, ported from MAME**

![ESP32](https://img.shields.io/badge/ESP32-PICO--D4-E7352C?logo=espressif&logoColor=white)
![PlatformIO](https://img.shields.io/badge/build-PlatformIO-F5822A?logo=platformio&logoColor=white)
![CPU](https://img.shields.io/badge/CPU-MC6809%20%7C%20HD6309-6E40C9)
![Host tests](https://img.shields.io/badge/host%20tests-874%20passing-2EA44F)
![License](https://img.shields.io/badge/license-GPL--3.0--or--later-blue)

![CoCo 3 on the TTGO-VGA32](docs/images/TTGOVGACOCO.png)

[Features](#features) · [Screenshots](#screenshots) · [Hardware](#hardware) ·
[Quick start](#quick-start) · [DriveWire & FujiNet](#drivewire-fujinet) ·
[Keys & menu](#keys) · [Building](#building) ·
[How it is built](#how-it-is-built) · [Documentation](#documentation)

</div>

---

Plug a **VGA monitor**, a **PS/2 keyboard and mouse** and a **microSD card** into a
LilyGO TTGO-VGA32 board, and it boots straight into Color BASIC 3. The board becomes a
CoCo 3: 512K or 2 MB of RAM, an MC6809 or HD6309 CPU, every GIME video mode at full speed,
floppy and hard disks, ROM paks, sound, joysticks, and DriveWire over WiFi.

[MAME](https://www.mamedev.org/) is the reference. The CPU, GIME, PIAs, floppy controller and
hard disk are ported from MAME's sources and checked against it, then rewritten in plain C++
small and fast enough for an ESP32. One core runs the CoCo and nothing else; the other runs
the VGA output, sound, keyboard, SD card and the F3 menu.

<a id="features"></a>

## ✨ Features

### The machine
- **CoCo 3, 512K or 2 MB of RAM**, chosen in the F3 menu.
- **MC6809 or HD6309.** The Hitachi CPU has its native mode, extra registers and traps, and
  is checked against traces from MAME's `coco3h`.
- **Full speed** at 60 frames a second, at both the normal 0.89 MHz and the fast 1.79 MHz
  clock.
- **Runs the real software:** Disk Extended Color BASIC, OS-9 Level 2, NitrOS-9 6309 Level 2
  from a hard disk, and games ([acceptance results](docs/acceptance.md)).

### Video and sound
- **Every GIME text and graphics mode**, plus the CoCo 1/2 modes, in 64 colours on 640×480
  VGA.
- **RGB or composite monitor**, with artifact colours (Off, A, B).
- **Sound** from the 6-bit DAC and the 1-bit sound output, on the board's audio jack.

### Storage
- **Four floppy drives** of `.dsk` (JVC) images, read and write, through an emulated WD1793
  (FD-502).
- **Two virtual hard disks** of `.vhd` images (MAME's `coco_vhd`), as NitrOS-9 uses them.
- **ROM paks:** `.ccc` or `.rom` cartridges of up to 128 KB, bank-switched past 32 KB, started
  by BASIC as on a real CoCo.
- **DriveWire and FujiNet over WiFi:** a Becker port at `$FF41/$FF42` and a DriveWire TCP client,
  with HDB-DOS in the slot. It works with pyDriveWire, DW4, lwwire and FujiNet-PC. See
  [DriveWire & FujiNet](docs/drivewire.md).

### Input
- **PS/2 keyboard** in English (US), Spanish (Latin America), Portuguese (Brazil ABNT2), French
  or Italian, with Symbol or Positional mapping.
- **Key Mapper:** bind any PC key to a CoCo key on a picture of the CoCo 3 keyboard.
- **Mouse joystick:** the PS/2 mouse as the right or left stick.
- **Keyboard joystick:** the arrows plus Right Ctrl and Right Alt as fire, on the right or
  left stick. Turn it on in Setup > Key stick.

### The F3 menu and tools
- **A full on-screen menu** in the Midnight style: icon tiles, drive cards, a file browser, and
  settings for the machine, keyboard, joysticks and network. Debug pages show the CPU and GIME
  registers, a memory dump, and a RAM dump to the card.
- **Performance overlay** (F11): live performance counters over the CoCo's picture.
- **HTTP debug API over WiFi:** registers, memory, key presses, disk mounts, screenshots and a
  DriveWire trace, from curl or an MCP bridge ([docs/debug-api.md](docs/debug-api.md)).

**Not emulated:** the cassette and serial ports, save states, real joysticks, the hi-res
joystick interface, and cartridges other than ROM paks. There is no Multi-Pak, so a pak and
the disk controller are never in the slot at the same time.

<a id="screenshots"></a>

## 📸 Screenshots

<!--
  Space for photos taken from the F3 menu. Put the pictures in docs/images/ with the names
  below (or change the names here), then replace each placeholder line with:
    ![Main menu](docs/images/menu-main.png)
-->

| | |
|:---:|:---:|
| *Main menu: picture coming soon*<br>`docs/images/menu-main.png` | *Disks and the file browser: picture coming soon*<br>`docs/images/menu-disks.png` |
| *Setup: picture coming soon*<br>`docs/images/menu-setup.png` | *Machine: picture coming soon*<br>`docs/images/menu-machine.png` |
| *Key Mapper: picture coming soon*<br>`docs/images/menu-keymapper.png` | *Debug pages: picture coming soon*<br>`docs/images/menu-debug.png` |
| *WiFi and DriveWire: picture coming soon*<br>`docs/images/menu-network.png` | *A game or NitrOS-9 running: picture coming soon*<br>`docs/images/running.png` |

<a id="hardware"></a>

## 🔌 Hardware

| | |
|---|---|
| Board | LilyGO TTGO-VGA32 v1.4 (ESP32-PICO-D4, 240 MHz, 4 MB flash, 4 MB PSRAM) |
| Display | Any VGA monitor (640×480 at 60 Hz, 64 colours) |
| Keyboard, mouse | PS/2, on the board's two PS/2 ports |
| Sound | The board's audio jack (GPIO25) |
| Storage | microSD card, FAT |

No wiring is needed: everything plugs into the board.

<a id="quick-start"></a>

## 🚀 Quick start

1. **Flash the board** with PlatformIO: `pio run -e ttgo -t upload` (see [Building](#building)).
2. **Format a microSD card** as FAT32 and copy your ROMs into `/coco/roms/`:
   `coco3.rom` (32 KB, required) and `disk11.rom` (8 KB, for floppy disks).
3. **Put your disk images** in `/coco/disks/` and ROM paks in `/coco/carts/`.
4. **Connect** the VGA monitor, PS/2 keyboard (and mouse), and power the board. It boots into
   BASIC. Press **F3** for the menu.
5. **Optional:** for WiFi, DriveWire or the debug API, add `/coco/network.cfg` (below).

<a id="sd-card"></a>

## 💾 SD card

```
/coco/roms/coco3.rom    Color BASIC 3 / Extended BASIC, 32 KB  (required)
/coco/roms/disk11.rom   Disk BASIC 1.1, 8 KB                    (for disks)
/coco/roms/hdbdw3bc3.rom  HDB-DOS 1.4 for the CoCo 3 Becker port, 8 KB  (for DriveWire)
/coco/roms/hdbdw3bc3t.rom the same with a 2 s DriveWire timeout, 8 KB   (optional)
/coco/disks/            a good place for .dsk and .vhd images; new blank disks go here
/coco/carts/            a good place for ROM paks (.ccc, .rom); the cartridge browser opens here
/coco/network.cfg       the Network setting and the WiFi network (optional)
/coco/machine.cfg       the ROM pak in the slot, cart=<path> (optional; the menu writes it)
```

With no card, or one that is not FAT (FAT32), the emulator stops at boot on a screen with
a warning triangle and an SD card: insert a FAT card and restart. With the card but a
required ROM missing or the wrong size (`coco3.rom` always, `disk11.rom` unless a ROM pak
or the DriveWire HDB-DOS is in the slot), it stops on a screen with a ROM chip that lists
every such file (`disk11.rom (bad size)` for a wrong size): copy them into `/coco/roms/`
and restart. The serial port (115200) shows the same lines, each ROM's reason and the size
it should be, every 5 s.

`network.cfg` is plain text, a `key=value` a line, for example:

```
network=on
ssid=MyHomeNetwork
password=my secret passphrase
```

With `network=on` the board joins that network at boot (WPA2, or an open network with no
`password=` line or an empty one) and Setup > Network > WiFi shows `Connecting`, the IP address, or
`Failed (reason)`; it retries on its own. The SSID is up to 32 bytes, the password 8 to 63.
A value is everything after the first `=`, with spaces at both ends trimmed, so a password
can hold `=` but cannot start or end with a space. The Network row changes only the
`network=` line, the WiFi screen only `ssid=` and `password=`; other lines are kept. If only a cut-short `network.cfg.tmp` is on
the card (a save interrupted by a power cut), a save from the menu fails rather than lose
its lines: fix the file on a PC. The password is never printed on the serial port or shown
on the screen (except as you type it on the WiFi screen).

`debug=on|off` (default off) turns on the HTTP debug API; Setup > Network > Debug Server sets it. It
needs `network=on` and a WiFi connection. See [docs/debug-api.md](docs/debug-api.md): with it
you can read and write registers and memory, press keys, mount disks, take screenshots,
check the video registers and trace the DriveWire port from a PC, with curl or an MCP bridge.
`GET /api/video` returns the GIME video registers (`$FF90-$FF9F` as last written; the chip
itself cannot be read back), the palette, the monitor and artifact setting, the colour table
the VGA uses, and the mode and border of a few lines. A `VGA_STATS` build adds the VGA timing
counters: overruns, the worst lines, and core 0 load.

You supply the ROMs. The GIME character font is built in. The F3 menu can browse the
whole card, so images can sit in any folder.

<a id="drivewire-fujinet"></a>

## 🌐 DriveWire & FujiNet

The board can be a DriveWire client over WiFi. HDB-DOS (or NitrOS-9 built for the Becker port)
talks through the emulated Becker port at `$FF41/$FF42`, and the board carries the bytes over
TCP to a DriveWire server on your network: [pyDriveWire](https://github.com/n6il/pyDriveWire),
DW4, lwwire or [FujiNet-PC](https://github.com/FujiNetWIFI/fujinet-firmware). The disks are
then the server's.

```
network=on
ssid=MyHomeNetwork
password=my secret passphrase
drivewire=on
dw_host=192.168.1.20
dw_port=65504
dw_rom=standard
```

Add those lines to `network.cfg`, or set them in **F3 > Setup > Network > DriveWire**, then
restart. While DriveWire is on, HDB-DOS takes Disk BASIC's place in the slot.

➡️ **[Full DriveWire & FujiNet guide](docs/drivewire.md)** covers the HDB-DOS ROMs, every
`network.cfg` key, FujiNet-PC (with its read-timeout patch), recovery from dropped connections,
single-connection servers, the link status line and the DriveWire screen.

<a id="rom-paks"></a>

## 🕹️ ROM paks

Menu > Cartridge picks a ROM pak for the slot. The pak is read at boot, so it is saved in
`/coco/machine.cfg` as `cart=/coco/carts/game.ccc` (a path from the card's root; the file's
other lines are kept) and takes the slot from the next boot:

- **It replaces Disk BASIC, and HDB-DOS on a DriveWire boot.** With a pak in the slot there
  is no disk controller (the CoCo 3 has one slot, as MAME's): the floppy drives can still be
  mounted from the menu, but the CoCo does not see them. The hard disks at `$FF80` and the
  Becker port at `$FF41/$FF42` stay as they are (MAME takes `$FF41/$FF42` before the
  cartridge). Unload gives back the normal choice at the next boot.
- **The kind of pak goes by the file's size.** Up to 32 KB is a plain pak (MAME's `coco_pak`):
  a file under 32 KB is repeated to fill 32 KB, and in the GIME's 32K-external ROM mode its
  second 16 KB shows at `$8000` and its first at `$C000`, as MAME maps it. From 32 KB to 128 KB
  it is a bank-switched pak (MAME's `banked_16k`): 16 KB at a time at `$C000` (and at `$8000`
  too in the 32K-external mode), the bank chosen by a write to `$FF40`, bank 0 after a reset.
  Empty files and files over 128 KB are refused. MAME picks the kind from its software list
  instead; the one difference known is *Mind-Roll*, a 32 KB pak that MAME runs as `banked_16k`:
  here it is a plain pak, and may not run.
- **BASIC starts it** as it does on a real CoCo: the pak ties the cartridge's CART line to the
  Q clock, which interrupts through PIA1's CB1 (the FIRQ that jumps to `$C000`). As in MAME the
  line moves a few times at each reset and at each write to `$FF20`-`$FF2F`, not on every clock.
- **At boot**, the pak comes ahead of `disk11.rom` and HDB-DOS. A pak that is missing, empty,
  over 128 KB or does not fit in memory is a `rom:` line on Serial and the boot goes on with
  the normal choice. The `ROMs loaded:` line names the pak (`cartridge game.ccc (ROM pak, 8192
  bytes, plain)`), and the debug API's `/api/bus` `cart_rom` too. The pak lives in PSRAM: 32 KB
  for a plain one, the file's size for a banked one of whole 16 KB banks, 128 KB otherwise.

<a id="keys"></a>

## ⌨️ Keys and the F3 menu

| Key | |
|---|---|
| F3 | Menu (the supervisor): disks, cartridge (ROM paks), setup (mouse and keyboard joysticks, perf overlay, and the Keyboard and Network menus), machine (RAM size, CPU, monitor, artifact colours), reset, debug (CPU and GIME state, memory, RAM dump to the card), about |
| F11 | Performance overlay |
| F12 | Reset (soft) |
| Ctrl+F12 | Hard reset (power cycle) |

The menu opens on eight tiles in a 4x2 grid (Disks, Cartridge, Setup, Machine; Reset, Debug,
About, Resume: the order of the supervisor of
[TTGO-VGA32-COCO](https://github.com/reyco2000/TTGO-VGA32-COCO), with Machine in its WiFi
place), drawn in the new Midnight style: a header with the CPU and RAM in use, badges for the
mounted drives, a running cartridge and the WiFi, and a status bar with the four drives. The
popups have the same style, and so do the lists (Setup, Machine, Keyboard, Network, Cartridge)
and the WiFi and DriveWire screens: icon rows with their values as switches, choices and
buttons, and a help line for the row under the cursor. Disks shows the drives as cards, and the
file list has type icons, the folder in a path chip and a badge after each mounted image. About,
the Key Mapper (its keyboard picture kept) and Debug (its dense pages kept) have the same window,
header and key bar. Arrows move
over the tiles and up and down the lists; Left/Right change a value; Enter opens or applies;
Esc goes back one level (on the tiles it closes); F3 closes from anywhere. Disks lists drives 0 and 1 and hard disks 0 and 1 (Enter opens the
file list, `.dsk` or `.vhd`, with PgUp/PgDn/Home/End), Eject and New blank disk. Memory and
CPU open a picker with the current choice marked; picking the other asks No/Yes and on Yes
hard-resets the CoCo with it. Machine's COMPOSITE-RGB Artifact row picks the artifact colours
(Off, A, B); changing Monitor sets it to what that monitor shows.

Setup has five rows: Mouse stick, Key stick, Keyboard, Perf overlay and Network. Mouse stick
picks the joystick the mouse moves (Right or Left). Key stick turns the keyboard joystick Off or
puts it on the Right or Left stick: the arrows move it (back to centre on release), Right Ctrl
is fire 1 and Right Alt fire 2, and while it is on those keys reach only the stick, not the
CoCo (Left Alt is still ALT). It is saved as `kjoy=` in `/coco/keyboard.cfg`. The two can share
a stick: it follows whichever moved last, and both press its buttons. On a non-US layout Right
Alt is AltGr, and holding it as fire 2 can change what other keys type. Keyboard and Network open
menus of their own (Esc comes back to their row); Setup's row shows a summary of each
(`Symbol, English (US)`; for Network what runs: `On 192.168.8.190` when connected,
`On (connecting)`, `On` or `Off`, then ` (restart)` when the saved setting differs).

- **Setup > Keyboard**: Keyboard Mode (Symbol or Positional), Keyboard Language and Key
  Mapper. Key Mapper shows the CoCo 3 keyboard: Enter on a key binds a PC key to it (Delete
  clears, Esc cancels), T tests what keys type, C clears all; bindings are saved on the card.
  Keyboard Language picks the PC keyboard's layout (Symbol mode; Positional mode always uses
  US positions). The language and the bindings are kept in `/coco/keyboard.cfg` on the card.
- **Setup > Network**: Network (Off/On), WiFi, DriveWire and Debug Server. Network is kept in
  `/coco/network.cfg` and picks the memory layout at the next boot (`On (restart)` means
  saved, not yet in use; restart the board to apply it). With Network On the WiFi row shows
  the station's state (`Off`, `No SSID`, `Connecting`, the IP, `Failed (201)` with the reason
  code, `Failed (retry)`, `Disconnected`, or `Not started` if WiFi could not be brought up).
  Enter on it opens the WiFi screen: a status panel (state, SSID, IP, DriveWire) and Config
  WiFi (scan, pick a network, type its password; `Other network...` asks for the name first;
  R rescans), Connect (the saved network), Stop / Disconnect (until Connect or the next boot)
  and Forget Credentials (asks first). A picked network is saved to `network.cfg`; if that
  fails it is joined anyway for this boot and the panel says `Not saved: <reason>`. With
  Network Off the screen only says `Set Network On and restart`. Typing uses the keyboard
  language. DriveWire opens the DriveWire screen ([docs/drivewire.md](docs/drivewire.md)), and Debug Server turns the debug
  API on or off.

Cartridge has three rows. Cartridge shows the pak saved for the next boot (`None` for none),
with ` (restart)` when that is not the one running, or ` (not loaded)` when this boot could
not load it (the boot's `rom:` line says why). Load cartridge... opens the file list on
`/coco/carts/` (the card's root if there is no such folder), listing `.ccc` and `.rom` files;
Unload cartridge empties the slot. Either asks Restart now? with the pak's name and size: No
saves it for the next boot, Yes saves it and restarts the board (which loads the new slot),
Esc drops the change. Going back to the pak that runs is saved with no question.

Reset asks Soft reset, Hard reset or Cancel. Mounts and the other settings are not saved across power cycles.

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

<a id="building"></a>

## 🛠 Building

The project is built with [PlatformIO](https://platformio.org/). It uses the Arduino
framework, `espressif32@6.4.0` and FabGL 1.0.9.

```sh
pio run -e ttgo -t upload                          # build and flash the board
PLATFORMIO_BUILD_FLAGS="-DVGA_STATS" pio run -e ttgo -t upload   # with timing counters on serial
COCO_ROMS=/path/to/roms pio test -e native         # host tests (about 870)
```

Host tests that need real ROMs read them from `COCO_ROMS`; without it they are skipped.
The serial console runs at 115200 baud. With `VGA_STATS` it prints frame, video, audio,
disk and stack counters every second.

<a id="how-it-is-built"></a>

## 🧩 How it is built

The short version is below; [docs/architecture.md](docs/architecture.md) has the full one.

- **Core 1** runs only the emulation, one scanline at a time, 262 lines a frame.
- **Core 0** runs everything else:
  - the VGA scanline interrupt;
  - audio;
  - PS/2;
  - the SD card;
  - the menu.
- **Memory:**
  - the hot code is in IRAM;
  - the CoCo RAM is in PSRAM, except, with Network Off (the default), the 64K the power-on
    map uses, which is internal so the VGA interrupt reads the screen fast (the ROM is in
    PSRAM in both layouts);
    Network On puts all of it in PSRAM to leave the internal RAM for WiFi. The setting is
    read at boot.

| Folder | |
|---|---|
| `src/emu/` | The machine, free of Arduino and ESP headers: 6809/6309 CPU, GIME, PIAs, memory and MMU, renderer, WD1793, JVC disks, VHD, keyboard, audio ring |
| `src/platform/` | The ESP32 side: VGA output, audio, PS/2 input, SD disk service, menu, task setup |
| `test/` | Unity host tests, one folder per unit |
| `tools/mame6309/` | Scripts that record HD6309 reference traces from MAME's `coco3h` |

<a id="documentation"></a>

## 📚 Documentation

| | |
|---|---|
| [docs/architecture.md](docs/architecture.md) | How the project is built: the two halves of the code, tasks and cores, a frame, memory, boot, build |
| [docs/gime.md](docs/gime.md) | The GIME: registers, MMU, video modes, timing, renderer optimisations, and how it maps onto the board |
| [docs/video.md](docs/video.md) | The video path from core 1 to the VGA pins, overlays, screenshots, and every FabGL call |
| [docs/drivewire.md](docs/drivewire.md) | DriveWire and FujiNet: the HDB-DOS ROMs, network.cfg keys, FujiNet-PC and its patch, reconnects, the DriveWire screen |
| [docs/debug-api.md](docs/debug-api.md) | The HTTP debug API: registers, memory, keys, disks, screenshots, video registers, the DriveWire trace |
| [docs/menu.md](docs/menu.md) | How the F3 menu works: where it runs, keys, model and actions, painting, saved settings |
| [docs/coco3-audio.md](docs/coco3-audio.md) | The sound path from the PIAs to the DAC, and the fixes that made it clean |
| [docs/hard-disk.md](docs/hard-disk.md) | The virtual hard disk: registers, and how it differs from MAME |
| [docs/cpu6309.md](docs/cpu6309.md) | The HD6309: what comes from MAME, how one interpreter runs both CPUs, where it differs |
| [docs/perf.md](docs/perf.md) | Timing budgets, measurements and what they cost |
| [docs/acceptance.md](docs/acceptance.md) | Acceptance results on the real board |

## ⚠️ Vibe Coding Alert

Full transparency: this project was built by an ESP32 hobbyist working with AI coding assistants, not a professional embedded/C++ developer. If you're an experienced embedded engineer, you might look at this codebase and wince. That's okay.

The goal here was to scratch an itch — get a CoCo 3 emulator, ported from MAME, running on cheap VGA32 hardware — and learn along the way. The code works, but it's likely missing patterns, optimizations, or elegance that only years of embedded/C++ experience can provide.

This is where you come in. If you see something that makes you cringe, please consider contributing rather than just closing the tab. This is open source specifically because human expertise is irreplaceable. Whether it's refactoring, better error handling, cycle-accuracy fixes, or architectural guidance — PRs and issues are welcome.

Think of it as a chance to mentor an AI-assisted developer through code review. We all benefit when experienced developers share their knowledge.

## 🙏 Credits

- **Reinaldo Torres / CoCo Byte Club** — ESP32 port and hardware design — [reyco2000@cocobyte.club](mailto:reyco2000@cocobyte.club)
- **The [MAME](https://www.mamedev.org/) team** — the reference this emulator is ported from: the CoCo 3, GIME, 6809/6309, PIA, floppy and hard disk sources (Nathan Woods, Aaron Giles, Olivier Galibert, Dirk Best and others)
- **Ciaran Anscomb** — [XRoar](http://www.6809.org.uk/xroar/) CoCo/Dragon emulator (the GIME font)
- **Claude Code (Anthropic)** — co-development of the ESP32 port
- **Fabrizio Di Vittorio** — [FabGL](http://www.fabgl.com/) VGA / PS/2 library

## 📄 License

The firmware as a whole is distributed under **GPL-3.0-or-later**: see [COPYING.GPL](COPYING.GPL).

- Code ported from MAME keeps MAME's BSD-3-Clause licence and copyright-holder lines.
- The project's own files are BSD-3-Clause; see [LICENSE](LICENSE).
- The GIME font in `src/emu/font_gime.*` comes from XRoar and is GPL-3.0-or-later.
