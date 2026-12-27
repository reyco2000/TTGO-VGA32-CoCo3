<div align="center">

# CoCo 3 on the TTGO-VGA32

**A Tandy Color Computer 3 emulator for the LilyGO TTGO-VGA32, ported from MAME**

![ESP32](https://img.shields.io/badge/ESP32-PICO--D4-E7352C?logo=espressif&logoColor=white)
![PlatformIO](https://img.shields.io/badge/build-PlatformIO-F5822A?logo=platformio&logoColor=white)
![CPU](https://img.shields.io/badge/CPU-MC6809%20%7C%20HD6309-6E40C9)
![License](https://img.shields.io/badge/license-GPL--3.0--or--later-blue)

![CoCo 3 on the TTGO-VGA32](docs/images/NewCoCo3-Pose.png)

[Ready to CoCo?](#ready-to-coco) · [Features](#features) · [Screenshots](#screenshots) ·
[Hardware](#hardware) · [Quick start](#quick-start) · [DriveWire & FujiNet](#drivewire-fujinet) ·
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

<a id="ready-to-coco"></a>

## Ready to CoCo?

Already have the board in hand? Two ways to get the emulator onto it:

- **Flash the ready-built firmware (fastest, no toolchain):** grab the latest
  `coco3-ttgovga-<version>-<sha>-firmware.bin` from the
  [Releases page](https://github.com/reyco2000/TTGO-VGA32-CoCo3/releases/latest) and flash it
  with a browser-based web flasher — steps below.
- **Build it yourself:** clone the repo and build with PlatformIO — see [Building](#building).

### Flashing the downloaded firmware with a web flasher

1. Plug the TTGO-VGA32 into your computer with a USB cable.
2. Open [esptool-js](https://espressif.github.io/esptool-js/) in **Chrome or Edge** (Web
   Serial/WebUSB flashing needs one of those; it does not work in Safari or Firefox).
3. Click **Connect**, pick the board's serial port, and pick a baud rate (460800 or 921600 is fine).
4. Add the downloaded `firmware.bin` at flash address **0x0**.
5. Tick **Erase all** for a clean flash (recommended, especially the first time).
6. Click **Program**, wait for it to finish, then power-cycle the board.

It boots straight into Color BASIC 3. Continue at [Quick start](#quick-start) to set up the SD
card and ROMs.

<a id="features"></a>

## Features

### The machine
- **CoCo 3, 512K or 2 MB of RAM**, chosen in the F3 menu.
- **MC6809 or HD6309.** The Hitachi CPU has its native mode, extra registers and traps, and
  is checked against traces from MAME's `coco3h`.
- **Full speed** at 60 frames a second, at both the normal 0.89 MHz and the fast 1.79 MHz
  clock.
- **Runs the real software:** Disk Extended Color BASIC, OS-9 Level 2, NitrOS-9 6309 Level 2
  from a hard disk, and games.

### Video and sound
- **Every GIME text and graphics mode**, plus the CoCo 1/2 modes, in 64 colours on 640×480
  VGA.
- **RGB or composite monitor**, with artifact colours (Off, A, B).
- **Sound** from the 6-bit DAC and the 1-bit sound output, on the board's audio jack.

### Storage
- **Two floppy drives** of `.dsk` (JVC) images, read and write, through an emulated WD1793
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
- **Serial port (bitbanger)** on the TTGO's USB console: `LLIST` and `PRINT#-2` go out to a
  terminal on the PC (Printer mode), and in Terminal mode the PC's keys come back in. 300 to
  9600 baud on the CoCo side. Or print to files on the card: one a job,
  `/coco/print/PRINT001.TXT` and on ([docs/serial.md](docs/serial.md)).
  **The default is 600 baud**, BASIC's speed at power-on. If the CoCo software changes the
  speed (for example `POKE 150,41` for 1200 in BASIC, or a terminal program's own setting),
  set the same baud in Setup > Serial port (or `baud=` in `serial.cfg`). If the two differ,
  the text comes out garbled and the `ferr` counter in `/api/status` goes up.

### The F3 menu and tools
- **A full on-screen menu** in the Midnight style: icon tiles, drive cards, a file browser, and
  settings for the machine, keyboard, joysticks and network. Debug pages show the CPU and GIME
  registers, a memory dump, and a RAM dump to the card.
- **Performance overlay** (F11): live performance counters over the CoCo's picture.
- **HTTP debug API over WiFi:** registers, memory, key presses, disk mounts, screenshots and a
  DriveWire trace, from curl or an MCP bridge ([docs/debug-api.md](docs/debug-api.md)).

**Not emulated:** the cassette port, the RS-232 Pak, save states, real joysticks, the hi-res
joystick interface, and cartridges other than ROM paks. There is no Multi-Pak, so a pak and
the disk controller are never in the slot at the same time.

<a id="screenshots"></a>

## Screenshots

| | |
|:---:|:---:|
| ![Main menu](docs/images/new-menu.jpeg)<br>*Main menu* | ![Disks and the file browser](docs/images/menu-disks.jpg)<br>*Disks and the file browser* |
| ![Walking through the F3 menu](docs/images/menus.gif)<br>*Walking through the F3 menu* | ![FujiNet on the CoCo 3 emulator](docs/images/fuji.gif)<br>*FujiNet on the CoCo 3 emulator* |
| ![Key Mapper](docs/images/menu-keymapper.jpg)<br>*Key Mapper* | ![Debug pages](docs/images/menu-debug.jpg)<br>*Debug pages* |
| ![Mounting a disk from the menu and starting CoCo Max III](docs/images/cocomax3.gif)<br>*Mounting a disk and starting CoCo Max III* | ![NitrOS-9 EOU booting to the GSHELL desktop on the board](docs/images/nitros-boot.gif)<br>*NitrOS-9 EOU booting to GSHELL, HD6309 mode (sped up)* |

<div align="center">

<img src="docs/images/apidemo.gif" alt="CoCo 3 API demo: curl commands in a terminal drive the emulator over WiFi" width="100%"><br>
<em>CoCo 3 API</em>

</div>

<a id="hardware"></a>

## Hardware

| | |
|---|---|
| Board | LilyGO TTGO-VGA32 v1.4 (ESP32-PICO-D4, 240 MHz, 4 MB flash, 4 MB PSRAM) |
| Display | Any VGA monitor (640×480 at 60 Hz, 64 colours) |
| Keyboard, mouse | PS/2, on the board's two PS/2 ports |
| Sound | The board's audio jack (GPIO25) |
| Storage | microSD card, FAT |

No wiring is needed: everything plugs into the board.

<a id="quick-start"></a>

## Quick start

1. **Flash the board** with PlatformIO: `pio run -e ttgo -t upload` (see [Building](#building)).
2. **Format a microSD card** as FAT32 and copy your ROMs into `/coco/roms/`:
   `coco3.rom` (32 KB, required) and `disk11.rom` (8 KB, for floppy disks).
3. **Put your disk images** in `/coco/disks/` and ROM paks in `/coco/carts/`.
4. **Connect** the VGA monitor, PS/2 keyboard (and mouse), and power the board. It boots into
   BASIC. Press **F3** for the menu.
5. **Optional:** for WiFi, DriveWire or the debug API, add `/coco/network.cfg` (below).

<div align="center">

<img src="docs/images/setup-guide.jpeg" alt="Setting up the CoCo 3 emulator on the TTGO-VGA32: format the card, copy the ROMs, add disks, connect, power on" width="100%"><br>
<em>Setting up the board, step by step</em>

</div>

<a id="sd-card"></a>

## SD card

A FAT32 microSD card holds the ROMs, disk images, ROM paks and settings:

```
/coco/roms/coco3.rom      Color BASIC 3 / Extended BASIC, 32 KB   (required)
/coco/roms/disk11.rom     Disk BASIC 1.1, 8 KB                     (for disks)
/coco/roms/hdbdw3bc3.rom  HDB-DOS for the Becker port, 8 KB        (for DriveWire)
/coco/disks/              .dsk and .vhd images
/coco/carts/              ROM paks (.ccc, .rom)
/coco/network.cfg         WiFi, DriveWire and the debug API         (optional)
```

You supply the ROMs. If the card or a required ROM is missing, the board stops on a screen
that says which. WiFi is three lines in `network.cfg`:

```
network=on
ssid=MyHomeNetwork
password=my secret passphrase
```

➡️ **[SD card guide](docs/sd-card.md)** covers every file, the boot error screens, all the
`network.cfg` rules, and the debug API setting.

<a id="drivewire-fujinet"></a>

## DriveWire & FujiNet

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

Add those lines to `network.cfg`, or set them in **F3 > Network > DriveWire**, then
restart. While DriveWire is on, HDB-DOS takes Disk BASIC's place in the slot.

➡️ **[Full DriveWire & FujiNet guide](docs/drivewire.md)** covers the HDB-DOS ROMs, every
`network.cfg` key, FujiNet-PC (with its read-timeout patch), recovery from dropped connections,
single-connection servers, the link status line and the DriveWire screen.

📖 **New to DriveWire?** Read the illustrated manual, written for beginners:
**[Using DriveWire-Fujinet (PDF)](docs/manual/Using-DriveWire-Fujinet-illustrated.pdf)**.

<a id="rom-paks"></a>

## ROM paks

**F3 > Cartridge** picks a `.ccc` or `.rom` cartridge of up to 128 KB. It is saved in
`/coco/machine.cfg` and goes into the slot at the next boot, and BASIC starts it as on a real
CoCo. Paks up to 32 KB are plain; larger ones are bank-switched (MAME's `banked_16k`). A pak
replaces Disk BASIC (and HDB-DOS), because the CoCo 3 has one slot. **Unload** gives the
disks back at the next boot.

➡️ **[ROM pak guide](docs/rom-paks.md)** covers how the size picks the kind of pak, how BASIC
starts it, and what the boot does with a bad file.

<a id="keys"></a>

## Keys and the F3 menu

| Key | |
|---|---|
| **F3** | The menu: disks, cartridge, setup, machine, reset, debug, about |
| **F11** | Performance overlay |
| **F12** | Soft reset |
| **Ctrl+F12** | Hard reset (power cycle) |

The menu opens on eight tiles: **Disks**, **Cartridge**, **Setup**, **Network**, **Reset**,
**Debug**, **About** and **Resume**. The arrows move, Left/Right change a value, Enter opens or
applies, Esc goes back one level, and F3 closes from anywhere. The CoCo stays paused while the
menu is open.

- **Disks:** mount `.dsk` floppies in drives 0-1 and `.vhd` hard disks 0-1, eject, make a blank disk.
- **Setup:** the mouse and keyboard joysticks, the perf overlay, and the Keyboard (mode,
  language, Key Mapper) and Machine (512K or 2 MB, MC6809 or HD6309, RGB or composite
  monitor, artifact colours) screens, and the Serial port (Off or On; output to the
  console, a file or both; Printer or Terminal; the baud).
- **Network:** Network on or off, WiFi, DriveWire and the debug server.
- **Debug:** CPU and GIME registers, a memory hex dump, and a RAM dump to the card.

➡️ **[Menu user guide](docs/menu-guide.md)** walks through every screen and setting.

<a id="building"></a>

## Building

The project is built with [PlatformIO](https://platformio.org/). It uses the Arduino
framework, `espressif32@6.4.0` and FabGL 1.0.9.

```sh
pio run -e ttgo -t upload                          # build and flash the board
PLATFORMIO_BUILD_FLAGS="-DVGA_STATS" pio run -e ttgo -t upload   # with timing counters on serial
tools/build_firmware.sh bootloader                 # SD-card package for ESP32_Bootloader (below)
COCO_ROMS=/path/to/roms pio test -e native         # host tests (about 870)
```

Host tests that need real ROMs read them from `COCO_ROMS`; without it they are skipped.
The serial console runs at 115200 baud. With `VGA_STATS` it prints frame, video, audio,
disk and stack counters every second.

<a id="esp32-bootloader"></a>

### Running under ESP32_Bootloader

The emulator can also be one entry of [ESP32_Bootloader](https://github.com/ESP-WORKS/ESP32_Bootloader)'s
SD-card menu, so one TTGO-VGA32 can hold several emulators and you pick one at power-up instead
of reflashing over USB. There are two builds of the same source:

| | Standalone (the default) | Bootloader |
|---|---|---|
| PlatformIO env | `ttgo` | `ttgo_bootloader` (`ttgo` plus `-DBUILD_TARGET=1`) |
| Installed by | USB | ESP32_Bootloader, from the SD card |
| About and `/api/status` say | `Standalone` | `Bootloader` |

#### 1. Build

```sh
tools/build_firmware.sh                # both builds
tools/build_firmware.sh standalone     # the USB image only
tools/build_firmware.sh bootloader     # the SD-card package only
```

The script needs Linux, or WSL on Windows: it uses the GNU forms of `stat` and `sed`, so it
does not run on macOS. On a fresh PlatformIO install, run `pio run -e ttgo` once first. The
script checks for the ESP32 toolchain before it builds anything, and that first build is what
downloads it.

The script writes to `dist/` (git ignores it) and checks every image before it stages it:

```
dist/coco3-ttgovga-<version>-<sha>-firmware.bin   standalone: one merged image, flash at 0x0
dist/sdcard/CoCo3/firmware.bin                    bootloader: the bare app image
dist/sdcard/CoCo3/version.txt                     <version>-<sha>
```

The script never flashes, opens a serial port or writes to the card. To flash the
standalone image yourself:

```sh
esptool.py --chip esp32 -p /dev/ttyACM0 write_flash 0x0 dist/coco3-ttgovga-<version>-<sha>-firmware.bin
```

#### 2. Flash ESP32_Bootloader (once)

Flash the bootloader itself with its [web flasher](https://alternativebits.com/esp32), or build
it from [its repository](https://github.com/ESP-WORKS/ESP32_Bootloader) with `pio run -t upload`.
This replaces the partition table, so whatever the board ran before is gone (the settings and
disks on the SD card are not touched).

#### 3. Prepare the SD card

Copy the `dist/sdcard/CoCo3` folder to the card's root, beside the emulator's usual `coco/`
folder (ROMs, disks, settings):

```
/CoCo3/firmware.bin     the bootloader build (NOT the merged standalone image)
/CoCo3/version.txt
/coco/roms/...          as always, see the SD card section above
```

Do not put `firmware.bin` and `version.txt` in the card's root: the bootloader then skips its
menu and boots that one directly.

#### 4. Use it

- Power up: the bootloader menu lists **CoCo3** (and any other emulators on the card). Pick it
  with the arrows and Enter.
- The first time, and whenever `version.txt` changes, the bootloader flashes the emulator, then
  boots it. Otherwise it boots it straight away.
- Every power cycle goes back to the menu.
- To update, build again and copy the new `CoCo3` folder over the old one. `version.txt` holds
  the commit, so a new commit always reflashes.

To go back to standalone, flash over USB as usual (`pio run -e ttgo -t upload`, or the merged
image at 0x0). That writes the normal partition table again.

➡️ **[ESP32_Bootloader guide](docs/esp32-bootloader.md)** has the details: why the build erases
`otadata` at boot, the partition layouts, the script's checks, and sharing the card with
TTGO-VGA32-COCO.

<a id="how-it-is-built"></a>

## How it is built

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

## Documentation

| | |
|---|---|
| [docs/architecture.md](docs/architecture.md) | How the project is built: the two halves of the code, tasks and cores, a frame, memory, boot, build |
| [docs/gime.md](docs/gime.md) | The GIME: registers, MMU, video modes, timing, renderer optimisations, and how it maps onto the board |
| [docs/video.md](docs/video.md) | The video path from core 1 to the VGA pins, overlays, screenshots, and every FabGL call |
| [docs/drivewire.md](docs/drivewire.md) | DriveWire and FujiNet: the HDB-DOS ROMs, network.cfg keys, FujiNet-PC and its patch, reconnects, the DriveWire screen |
| [Using DriveWire-Fujinet (PDF)](docs/manual/Using-DriveWire-Fujinet-illustrated.pdf) | An illustrated beginner's manual: pick a server, install HDB-DOS, set up WiFi, use FujiNet, fix a dropped link |
| [docs/debug-api.md](docs/debug-api.md) | The HTTP debug API: registers, memory, keys, disks, screenshots, video registers, the DriveWire trace |
| [docs/sd-card.md](docs/sd-card.md) | The SD card: files, boot error screens, network.cfg, the debug API setting |
| [docs/esp32-bootloader.md](docs/esp32-bootloader.md) | Running under ESP32_Bootloader: the two builds, tools/build_firmware.sh, the SD-card folder |
| [docs/rom-paks.md](docs/rom-paks.md) | ROM paks: plain and bank-switched, how BASIC starts them, boot behaviour |
| [docs/serial.md](docs/serial.md) | The serial port (bitbanger) on the USB console or to files: settings, serial.cfg, LLIST, printing to a file, a terminal on the PC, logs at /api/log |
| [docs/menu-guide.md](docs/menu-guide.md) | User guide to the keys and every F3 menu screen |
| [docs/menu.md](docs/menu.md) | How the F3 menu works: where it runs, keys, model and actions, painting, saved settings |
| [docs/coco3-audio.md](docs/coco3-audio.md) | The sound path from the PIAs to the DAC, and the fixes that made it clean |
| [docs/hard-disk.md](docs/hard-disk.md) | The virtual hard disk: registers, and how it differs from MAME |
| [docs/cpu6309.md](docs/cpu6309.md) | The HD6309: what comes from MAME, how one interpreter runs both CPUs, where it differs |
| [docs/perf.md](docs/perf.md) | Timing budgets, measurements and what they cost |

## ⚠️ Vibe Coding Alert

Full transparency: this project was built by an ESP32 hobbyist working with AI coding assistants, not a professional embedded/C++ developer. If you're an experienced embedded engineer, you might look at this codebase and wince. That's okay.

The goal here was to scratch an itch — get a CoCo 3 emulator, ported from MAME, running on cheap VGA32 hardware — and learn along the way. The code works, but it's likely missing patterns, optimizations, or elegance that only years of embedded/C++ experience can provide.

This is where you come in. If you see something that makes you cringe, please consider contributing rather than just closing the tab. This is open source specifically because human expertise is irreplaceable. Whether it's refactoring, better error handling, cycle-accuracy fixes, or architectural guidance — PRs and issues are welcome.

Think of it as a chance to mentor an AI-assisted developer through code review. We all benefit when experienced developers share their knowledge.

## Credits

- **Reinaldo Torres / CoCo Byte Club** — ESP32 port and hardware design — [reyco2000@cocobyte.club](mailto:reyco2000@cocobyte.club)
- **The [MAME](https://www.mamedev.org/) team** — the reference this emulator is ported from: the CoCo 3, GIME, 6809/6309, PIA, floppy and hard disk sources (Nathan Woods, Aaron Giles, Olivier Galibert, Dirk Best and others)
- **Ciaran Anscomb** — [XRoar](http://www.6809.org.uk/xroar/) CoCo/Dragon emulator (the GIME font)
- **Claude Code (Anthropic)** — co-development of the ESP32 port
- **Fabrizio Di Vittorio** — [FabGL](http://www.fabgl.com/) VGA / PS/2 library

## License

The firmware as a whole is distributed under **GPL-3.0-or-later**: see [COPYING.GPL](COPYING.GPL).

- Code ported from MAME keeps MAME's BSD-3-Clause licence and copyright-holder lines.
- The project's own files are BSD-3-Clause; see [LICENSE](LICENSE).
- The GIME font in `src/emu/font_gime.*` comes from XRoar and is GPL-3.0-or-later.
