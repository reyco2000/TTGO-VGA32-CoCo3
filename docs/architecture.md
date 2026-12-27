# Architecture

How the CoCo 3 emulator is put together on the TTGO-VGA32: the two halves of the code, the
tasks on the ESP32's two cores, how a frame is made, where memory goes, and how it is built.
The details of each part are in the documents listed at the end.

## Two halves

| Folder | What it is | Rules |
|---|---|---|
| `src/emu/` | The machine: CPU, GIME, PIAs, memory and MMU, renderer, floppy controller, hard disk, Becker port, keyboard matrix, audio ring | No Arduino or ESP headers. The host tests build it natively. Hot functions carry `EMU_HOT` (`IRAM_ATTR` on the board, nothing on the host) |
| `src/platform/` | The ESP32 side: boot, tasks, VGA, audio, PS/2, SD card, F3 menu, WiFi, DriveWire client, debug server | Arduino framework, ESP-IDF 4.4 (`espressif32@6.4.0`), FabGL 1.0.9 |

Logic that the tests should cover but that lives on the platform side is kept in headers with
no board dependency (`*_logic.h`, `menu_draw.h`, `menu_canvas.h`, `menu_debug.h`), and the
`.cpp` next to it does only the board work. `menu_logic.h` is the menu's behaviour,
`menu.cpp` its effects on the machine and the card, for example.

Two more folders round out the tree: `test/` holds the Unity host tests, one folder per unit;
`tools/mame6309/` holds the scripts that record HD6309 reference traces from MAME's `coco3h`,
see [cpu6309.md](cpu6309.md).

### The machine (`src/emu/`)

MAME is the reference: each file names the MAME source it follows and keeps MAME's
`license:BSD-3-Clause` and `copyright-holders` lines.

| File | MAME source | Role |
|---|---|---|
| `coco3.h`, `coco3.cpp` | `trs/coco3.cpp`, `coco3_m.cpp`, `coco.cpp` | `Coco3`: the bus decode, device wiring, `runFrame()` |
| `cpu6809.h`, `cpu6809_tables.h` | `cpu/m6809/` (`m6809.lst`, `base6x09.lst`, `m6809inl.h`) | One interpreter for the MC6809 and the HD6309, see [cpu6309.md](cpu6309.md) |
| `gime.h`, `gime.cpp` | `trs/gime.cpp` | Registers, MMU, SAM bits, timer, interrupts, the video position, see [gime.md](gime.md) |
| `memory.h`, `memory.cpp` | `gime.cpp update_memory()` | 8 KB blocks, the CPU's page tables, ROM and cartridge |
| `render.h`, `render.cpp` | `gime.cpp render_scanline()`, `mc6847`, artifacter | `LineState` + RAM to 640 pixels, see [video.md](video.md) |
| `palette.h`, `palette.cpp` | `gime.cpp update_rgb_palette()`, `get_rgb_color()`, `get_composite_color()` | RGB and composite colour tables |
| `video_state.h` | | `LineState` and the double-buffered frame |
| `pia6821.*` | `devices/machine/6821pia.cpp` | The two PIAs |
| `keyboard.*`, `keymap.*`, `joystick.h` | `coco.cpp refresh_keyboard_matrix()` | The key matrix, PC key to CoCo key, the mouse as a joystick |
| `wd1793.*`, `jvc.*`, `disk_backend.h` | `devices/machine/wd_fdc.cpp`, `bus/coco/coco_fdc.cpp`, `lib/formats/jvc_dsk.cpp` | FD-502 floppy controller and `.dsk` (JVC) images |
| `vhd.*` | `trs/coco_vhd.cpp` | Virtual hard disks, see [hard-disk.md](hard-disk.md) |
| `becker.*` | `bus/coco/coco_dwsock.cpp` | The Becker port at `$FF41/$FF42` |
| `cart_pak.h` | `bus/coco/coco_pak.cpp` | ROM paks |
| `audio_ring.h`, `audio_feed.h` | | The sound samples from core 1 to the DAC, see [coco3-audio.md](coco3-audio.md) |
| `font_gime.*` | XRoar | The GIME character font (GPL-3.0-or-later) |
| `clear_pacer.h` | | Paces a hard reset's RAM clear so the VGA interrupt keeps its PSRAM time |
| `trace_ring.h`, `video_trace.h` | | Traces for the debug API and the `GIME_TRACE` build |

### The board (`src/platform/`)

| File | Role |
|---|---|
| `main.cpp` | `setup()`, `sysTask` (boot, then the once-a-second work), `emuTask` (the frame loop), resets and pauses |
| `vga_out.cpp` | FabGL `VGADirectController`, the scanline callback, the overlays, screenshots |
| `audio_out.cpp` | I2S0 driving the built-in DAC on GPIO25 by DMA, polled by `audioTask` |
| `input_ps2.cpp`, `input_logic.h`, `kbd_layouts.*`, `kbd_config.cpp` | FabGL PS/2 keyboard and mouse, `inputTask`, layouts and the Key Mapper's bindings |
| `menu.cpp`, `menu_logic.h`, `menu_draw.h`, `menu_canvas.h`, `menu_debug.h`, `menu_keys.h`, `menu_fonts.cpp` | The F3 menu, see [menu.md](menu.md) |
| `sd_disk.cpp`, `sd_backend.h`, `sector_cache.h` | `diskTask`: sector I/O for the floppies and hard disks |
| `rom_loader.cpp` | SD mount, ROM and ROM pak loading, `fatalHalt` |
| `boot_halt.cpp`, `halt_logic.h` | The no-card and missing-ROM halt screens |
| `ram_alloc.cpp` | The 2 MB of CoCo RAM and the ROM buffers |
| `net_config.*`, `sd_config.cpp`, `cart_config.*` | `network.cfg`, `keyboard.cfg`, `machine.cfg` |
| `wifi_sta.cpp`, `wifi_logic.h` | The WiFi station, with no Arduino `WiFi` class |
| `dw_client.cpp`, `dw_logic.h` | `dwTask`: the DriveWire TCP client behind the Becker port |
| `debug_server.cpp`, `debug_logic.h` | The HTTP debug API, see [debug-api.md](debug-api.md) |
| `perf.cpp` | Frame timing, the F11 overlay, the `VGA_STATS` counters |
| `task_pin.cpp` | Puts every task created with no core on core 0 |
| `platform.h` | What the platform files share: globals, and each file's entry points |

## Two cores

**Core 1 is emulation only and never blocks on the SD card, VGA or PS/2.** Everything else
runs on core 0.

| Core | Task or interrupt | Priority | What it does |
|---|---|---|---|
| 1 | `emuTask` | top (`configMAX_PRIORITIES - 1`) | `runFrame()`, then waits for the frame's deadline; resets, pauses and the core-1 side of disk and debug requests between frames |
| 1 | FabGL's PS/2 RTC interrupt | | One short IRAM handler per PS/2 byte (FabGL puts it there; the one exception) |
| 0 | VGA scanline callback | level 1 interrupt, IRAM | Draws two CoCo lines every 4 VGA lines |
| 0 | `audioTask` | 6 | Refills the DAC's DMA buffers from the audio ring |
| 0 | FabGL's keyboard and mouse tasks | 5 | PS/2 decoding |
| 0 | `diskTask` | 3 | Card reads and writes for the drives |
| 0 | `inputTask` | 2 | Keys and mouse to the machine; runs the F3 menu |
| 0 | `sysTask` | 1 | Boot; then every second: serial counters, WiFi, DriveWire, debug server, perf overlay |
| 0 | `dwTask` | 1 | DriveWire TCP |
| 0 | debug HTTP server | 0 | The debug API |

How the cores are chosen without patching any library:

- `-DCONFIG_ESP32_WIFI_TASK_PINNED_TO_CORE_1=1` (platformio.ini) is read by FabGL's
  `fabglconf.h` to put its video interrupt on core 0; `wifi_sta.cpp` sets the WiFi task's own
  core back to 0.
- `-Wl,--wrap=xTaskCreatePinnedToCore` sends every task creation through `task_pin.cpp`,
  which turns "any core" into core 0. FabGL's mouse and keyboard tasks are created that way.
  The boot prints the tasks it moved (`tasks asked for no core:`).
- `fabgl::CoreUsage::setBusiestCore(1)` after `VGADirectController::run()`, so FabGL keeps
  its other work off core 1.
- Serial and the card are started from `sysTask` on core 0, since an ESP32 interrupt stays
  on the core that installed it.

### What the cores share

- **The frame of `LineState`s** (`video_state.h`): core 1 writes one per visible line into
  the back buffer; at the end of the frame `video.publish()` swaps buffers with a release
  store. The VGA callback reads the front buffer with an acquire load once per callback.
- **The CoCo RAM**: the callback reads video RAM directly, unlocked. The worst result is a
  line torn between two frames, never a crash.
- **The key matrix and the joystick**: `inputTask` is their only writer.
- **The audio ring**: core 1 pushes a sample a line, `audioTask` drains it.
- **Request slots** for the disks (`diskCore1Service`), the debug API and the menu
  (`debugCore1Service`, `menuStateOnCore1`): core 0 asks, core 1 does the work at its next
  frame boundary or pause tick, so nothing else ever touches the machine while it runs.
- **Pause and reset flags** (`g_pauseRequest`, `g_paused`, `g_resetRequest`): the menu and
  the debug API each hold their own pause (`pauseHold`), and the machine pauses while
  either holds it.

## A frame

A frame is 262 scanlines and lasts **16683 µs**, the 640×480 VGA frame (59.94 Hz), so each
VGA frame shows exactly one CoCo frame.

1. `emuTask` calls `Coco3::runFrame()`. For each scanline it:
   - gives the CPU 56.875 cycles (113.75 at the fast clock), as 16.16 fixed point, so the
     fraction carries to the next line and no cycle is lost;
   - for lines 0-239, records the line's `LineState` (`Gime::recordLine`) and steps the
     video address (`Gime::advanceVideoLine`);
   - ticks the GIME timer and interrupts, the PIA's horizontal and field syncs, the
     keyboard inputs, the floppy controller;
   - pushes one audio sample.
2. At the end of the frame it publishes the `LineState`s.
3. It then waits until `start + n × 16683 µs` (counted from the start, so rounding never
   adds up). If it is behind it does not wait; past two frames of backlog the debt is
   forgiven, losing wall-clock time but never emulated time.
4. Meanwhile, on core 0, the VGA callback draws the published frame, two CoCo lines at a
   time, each doubled to two VGA lines.

At the normal clock a frame takes about 5 ms of the 16.7 ms. See [perf.md](perf.md).

## Memory

| What | Where | Why |
|---|---|---|
| Hot code: CPU, bus, GIME, renderer, VGA callback | IRAM | Fast, and safe while the flash cache is off |
| Font, artifact tables, colour LUT, line buffers, render scratch | internal DRAM | The VGA interrupt reads them |
| CoCo RAM, 256 blocks of 8 KB (2 MB), all allocated at boot | PSRAM; with Network Off the 64K of blocks `$38-$3F` (the power-on map, and gshell's screen at 512K) internal | The internal 64K makes the screen fast to read; Network On gives it to WiFi |
| ROM, cartridge, ROM-write scratch (56 KB) | PSRAM | Linking WiFi took the static DRAM they used to fit in |
| ROM paks | PSRAM | Up to 128 KB |
| Menu pixel overlay (640×240, one byte a pixel) | PSRAM | 153.6 KB, allocated once and never freed |

The Network setting is read from `/coco/network.cfg` before anything is allocated, and the
layout stays as it is until the next boot. IRAM is tight: `extra_script_iram.py` moves FabGL
drawing code and some libc objects that never run from an interrupt out of IRAM to make
room for WiFi. See [perf.md](perf.md), "IRAM for WiFi (Task 41)".

## Boot

`setup()` starts `sysTask` on core 0 and deletes itself (Arduino's loop task sits on core 1).
`sysTask` then, in order:

1. starts Serial and prints the chip, PSRAM and heap;
2. reads `network.cfg` (Network, WiFi, DriveWire, debug server);
3. allocates the ROM buffers and the CoCo RAM in the layout the Network setting picks;
4. reads `machine.cfg` and loads `coco3.rom`, then a ROM pak, HDB-DOS (DriveWire boots) or
   `disk11.rom`;
5. starts the disk service, attaches a pak if there is one, and hard-resets the machine;
6. starts WiFi (before VGA: its first start may write flash), the DriveWire client and the
   debug server setting;
7. starts `emuTask` on core 1 and waits for its first frame;
8. starts VGA (`vgaBegin`), then audio, then PS/2 input (slowest when a device is missing);
9. loops once a second over the counters and the network services.

Anything fatal before VGA starts goes to a halt that never returns. No card (or one FAT can't
mount) and missing ROMs (step 4 names every required ROM that is missing or the wrong size,
not just the first) go to `bootHalt`'s screens: a warning triangle and an SD card or ROM chip
icon, then the lines in colour (README, "SD card"). Everything else (no PSRAM, out of
memory, a task that won't start) goes to `fatalHalt`'s one plain line. Both use FabGL's text
controller (640x480, 80 x 34 cells), which `bootHalt` gives a font copy with the icons as
glyphs: no bitmap controller, whose frame buffer would need 48 KB or more of internal RAM and
whose interrupt handler would need IRAM. Both repeat their lines on Serial every 5 s.

## Build

PlatformIO, two environments:

| Environment | Command | What |
|---|---|---|
| `ttgo` | `pio run -e ttgo -t upload` | The firmware: Arduino, `espressif32@6.4.0`, FabGL 1.0.9, `-O2 -std=gnu++17`, PSRAM with the cache workaround |
| `native` | `COCO_ROMS=/path/to/roms pio test -e native` | Unity host tests of `src/emu/` and the board-free headers, one folder per unit under `test/` |

Build scripts:

| Script | What it does |
|---|---|
| `extra_script_fast_render.py` | Compiles `render.cpp` and `vga_out.cpp` with `-O2`, no stack protector, and no jump tables (a `switch` table would be in flash, read from the VGA interrupt) |
| `extra_script_iram.py` | Moves FabGL code and libc objects that never run from an interrupt out of IRAM; fails the build if FabGL's code is not what it expects |
| `extra_script_build_date.py` | The build date shown in About |

Build flags:

| Flag | What it adds |
|---|---|
| `VGA_STATS` | VGA, audio, disk, input and stack counters on Serial each second, and `/api/video` timing; used for all measurements in [perf.md](perf.md) |
| `GIME_TRACE` | A trace of GIME and SAM writes, drained to Serial |
| `VIDEO_PER_FRAME_STATE` | Fallback renderer that uses line 0's mode and palette for the whole frame |

After a change to hot code, check `.iram0.text` and the IRAM left
(`0x400A0000 - _iram_end` in the map file) in the plain and the `VGA_STATS` builds.

## More detail

| Document | |
|---|---|
| [gime.md](gime.md) | The GIME model, video timing and the board adjustments |
| [video.md](video.md) | The video path from `LineState` to the VGA pins, and every FabGL call |
| [menu.md](menu.md) | How the F3 menu works |
| [cpu6309.md](cpu6309.md) | The 6809/6309 interpreter |
| [coco3-audio.md](coco3-audio.md) | Sound |
| [hard-disk.md](hard-disk.md) | Virtual hard disks |
| [debug-api.md](debug-api.md) | The HTTP debug API |
| [perf.md](perf.md) | Budgets and measurements |
