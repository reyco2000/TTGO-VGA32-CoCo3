# CoCo 3 Emulator for TTGO-VGA32 (ESP32) — Design

Date: 2026-10-29
Status: Draft for approval
Reference repo: MAME at `/home/reyco/proyectos/mame`

## 1. Intent

Build a standalone Tandy Color Computer 3 emulator that runs on the LilyGO TTGO-VGA32
board (ESP32, VGA out, two PS/2 ports, microSD, audio jack). Power on → Disk Extended
Color BASIC `OK` prompt on a VGA monitor. Press **F3** to pick a `.dsk` image from the SD
card, then `DIR` / `LOAD` / `RUN` programs as on real hardware.

MAME (`/home/reyco/proyectos/mame`) is the behavioral reference. Logic is reused from
MAME as much as possible, but rewritten into lean C/C++ that does not depend on MAME's
device/emu framework, which is too heavy for the ESP32.

## 2. Goals (v1)

1. Boot CoCo 3 with Disk Extended Color BASIC from user-supplied ROMs.
2. 512K RAM CoCo 3 (OS-9 Level 2 capable memory map); 2 MB selectable in the F3 menu (added after acceptance, Task 23).
   HD6309 selectable in the F3 menu (6809 at power-on), with native mode at full speed (added after acceptance, Tasks 24-27).
3. Always full speed, 60 FPS, in both normal (0.89 MHz) and fast (1.79 MHz, `$FFD9`) modes.
4. VGA video for all GIME text and graphics modes plus CoCo 1/2 compatible (VDG-style) modes, 64-color palette.
5. PS/2 keyboard mapped to the CoCo keyboard matrix.
6. F3 on-screen menu to mount `.dsk` images into drives 0/1.
7. Floppy disk read **and write** through WD1793 (FD-502 style controller) emulation.
8. Sound: 6-bit DAC + 1-bit sound, through the board's audio jack.
9. Joystick emulation using a PS/2 mouse (second PS/2 port).
10. Dual-core FreeRTOS architecture: one core dedicated to emulation.
11. **OS-9 Level 2 boots to a shell** from a `.dsk` image (user decision).

### 2.1 Acceptance tests *(my call — user did not name titles)*

- Cold boot to Disk Extended Color BASIC `OK`; `DIR`, `LOAD`, `RUN`, `SAVE`, `DSKINI` on mounted images.
- A BASIC loop with `POKE 65497,0` (fast mode) runs at exactly 2× normal speed; perf overlay
  shows ≥ 100% real time in both modes.
- `WIDTH 40` / `WIDTH 80`, `HSCREEN 2` graphics, `PALETTE` changes render correctly.
- OS-9 Level 2 boots from a double-sided 40-track image to a shell; `dir`, `mdir`, and a
  80-column window work; system clock keeps time.
- DAC sound from a BASIC `PLAY`/`SOUND` program is clean, without clicks.
- Mouse moves the joystick read by `JOYSTK(0)/JOYSTK(1)` across 0–63; buttons read correctly.

## 3. Non-goals (v1)

Cassette, serial/RS-232/Becker port, cartridge ROM packs (`.ccc`), save states,
real joysticks, Hi-Res joystick interface, CoCo 3 mouse-as-mouse (e.g. hi-res interface),
hard disk / VHD (added after acceptance as MAME's `coco_vhd`, Task 28), networking. The design must not block adding real joysticks or
cartridges later.

## 4. Anti-goals (failure even if it "works")

- Emulation that runs below real speed or drops to <60 FPS under normal software.
- Sound that clicks/stutters or stalls the CPU emulation.
- Disk writes that corrupt the `.dsk` on the SD card.
- An architecture where core 1 (emulation) ever waits on SD, VGA, or PS/2 I/O.

## 5. Constraints

- **Hardware:** TTGO-VGA32 **v1.4, ESP32-PICO-D4 with 4 MB PSRAM** (the user first said WROVER; the chip reports PICO-D4 rev 1.1), 240 MHz dual core.
- **Project location:** `~/proyectos/coco3-esp32-mame` (new repo, separate from MAME).
  VGA uses 2 bits per channel (R/G/B) = 64 colors, matching the CoCo 3 palette directly.
- **Toolchain:** PlatformIO, Arduino framework for ESP32, FabGL library (VGA, PS/2 keyboard
  and mouse, audio). FreeRTOS task pinning via `xTaskCreatePinnedToCore`.
- **SD card layout:**
  - ROMs: `/coco/roms/` (user supplies; see §8.1)
  - Disk images: any folder; the F3 menu browses the card, starting in `/coco/`. New blank disks go in `/coco/disks/`.
- **Internal SRAM:** ~300 KB usable, shared with FabGL/VGA. 512K CoCo RAM cannot fit;
  PSRAM is required.

## 6. Architecture

### 6.1 Core assignment

**Core 1 — Emulation task (highest priority, never blocks)**
- 6809 CPU, GIME (MMU, timers, interrupts, video registers), PIA0/PIA1, SAM-compatible
  bits, WD1793 register/state logic, joystick comparator, sound sampling.
- Runs in scanline slices: 262 lines/frame, ~57 CPU cycles/line at 0.89 MHz,
  ~114 cycles/line at 1.79 MHz.
- Per scanline: run CPU for line budget, tick GIME timer, raise HSYNC/VSYNC IRQ/FIRQ as
  programmed, latch video state for that line, take one audio sample.
- Per frame: sync to the VGA vertical blank / microsecond timer (`esp_timer_get_time`).
  Early → yield; late → catch up over subsequent frames (never skip emulated time).

**Core 0 — I/O tasks**
- **Video:** FabGL `VGADirectController` scanline callback renders each VGA line on demand
  from CoCo RAM + the per-line GIME state snapshot. No full frame buffer.
- **Input task:** PS/2 keyboard → CoCo key matrix (shared, lock-free byte array read directly
  by PIA0 reads). PS/2 mouse → joystick X/Y (0–63) + button. F3 → menu.
- **Disk task:** services sector read/write requests from the WD1793 via a FreeRTOS queue;
  sector cache; writes flushed to SD.
- **Audio:** drains the sample ring buffer to I2S/internal DAC (GPIO25).
- **Menu:** F3 overlay (pauses emulation, mutes audio).

### 6.2 Inter-core communication

| Channel | Direction | Mechanism |
|---|---|---|
| Key matrix | core0 → core1 | 8-byte shared array, volatile, written atomically per byte |
| Joystick X/Y/button | core0 → core1 | shared volatile bytes |
| Video line state | core1 → core0 | double-buffered per-frame array of per-line GIME snapshots |
| Audio samples | core1 → core0 | lock-free SPSC ring buffer (~2 frames) |
| Disk sector I/O | core1 ↔ core0 | FreeRTOS queues; WD1793 stays in BUSY until reply arrives (as real drive latency) |
| Pause/resume (menu) | core0 → core1 | flag checked at frame boundary |

### 6.3 Memory

- Full 512K in PSRAM, 64 blocks × 8K.
- Hot blocks in internal SRAM: top 64K (blocks `$38–$3F`, BASIC/ROM copy area).
  Additional internal caching of the active video page is optional, decided after profiling.
- ROMs (Color BASIC/Extended/Super Extended combined 32K CoCo 3 ROM, Disk BASIC 8K) in
  internal SRAM.
- MMU: 8-entry `uint8_t*` pointer table (one per 8K CPU page), rebuilt only on writes to
  MMU/INIT0/ROM-map registers (`$FF90`, `$FFA0–$FFAF`, `$FFDE/$FFDF`).
- Memory access fast path: `addr < $FF00` → `page[addr>>13][addr&0x1FFF]`;
  `$FF00–$FFFF` → I/O decode. Writes to ROM-mapped pages are ignored via a write-pointer
  table pointing at a scratch block.
- Constant page `$FE00–$FEFF` handling (GIME `$FF90` bit 3) per MAME `gime.cpp`.

### 6.4 Video

- GIME modes: text 32/40/80 columns, graphics 320/640/256/160 widths, 2/4/16 colors,
  plus VDG-compatible CoCo 1/2 modes (text, semigraphics, PMODE), palette `$FFB0–$FFBF`,
  border `$FF9A`, vertical/horizontal offset, scroll registers.
- CoCo 3 palette value (6-bit RGB, `RGBRGB` interleaved) maps to the board's 2-bit-per-channel
  output via a 64-entry lookup table. Composite-mode color mapping: optional, off by default.
- VGA output: 640×480@60 (or FabGL's closest), each CoCo line doubled vertically;
  225/192-line CoCo frame centered with border.
- Mid-frame changes (palette, mode) are visible because core 1 records state per scanline.

### 6.5 Sound

- Sources per MAME `coco.cpp` / `mc14529b.cpp`: 6-bit DAC (PIA1 PA2–7), 1-bit sound
  (PIA1 PB1), sound enable (PIA1 CB2), analog mux select (PIA0 CA2/CB2).
- Sampled once per scanline (~15.7 kHz), so output is locked to emulated time in either CPU speed.
- Output at matching rate via I2S → internal DAC GPIO25. Underrun → repeat last sample.

### 6.6 Joystick (mouse)

- PS/2 mouse on the second port. Mouse movement updates an absolute 0–63 X/Y position
  (scaled, clamped). Left button = fire button 1, right button = fire button 2.
- Emulated as the **right** joystick by default; menu option to switch to left
  *(my call)*.
- Comparator emulation per MAME `coco.cpp`: PIA0 PA7 = (DAC value ≥ selected axis value),
  axis selected by mux (PIA0 CA2/CB2). Fire buttons pull PIA0 PA0/PA1 low.

### 6.7 Disk

- Controller: FD-502 style (`coco_fdc.cpp`): `$FF40` drive-select/motor/density latch,
  WD1793 at `$FF48–$FF4B`, HALT/NMI behavior used by Disk BASIC.
- WD1793 logic ported from MAME `wd_fdc.cpp`, simplified to sector-level (no raw MFM bitstream).
- Image format: JVC `.dsk` (optional header, 35/40/80 tracks, 18 sectors × 256 bytes,
  1 or 2 sides), per MAME `jvc_dsk.cpp`. `.os9`/`.vdk` deferred.
- Two drives (0 and 1). Writes go through the sector cache and are flushed to SD promptly
  (and on unmount/menu open) so power-off loses at most the last few writes.

### 6.8 F3 menu

- Pauses emulation at frame boundary, mutes audio, draws a text overlay.
- Browses the card's folders for `.dsk`; select → mount to drive 0 or 1; eject; reset (soft/hard);
  toggle joystick left/right; show performance overlay. Esc closes.

## 7. MAME reuse map

| Emulator part | MAME reference |
|---|---|
| 6809 CPU | `devices/cpu/m6809/m6809.lst`, `base6x09.lst`, `m6809inl.h`, `m6809.cpp` (flags, addressing, interrupts, cycle counts). Consider adapting `m6809make.py` to generate a flat switch-based core rather than hand-porting. |
| GIME | `mame/trs/gime.cpp/.h` (MMU, timers, IRQ/FIRQ, video modes, palette) |
| CoCo 3 machine | `mame/trs/coco3.cpp`, `coco3_m.cpp`, `coco.cpp` (PIA wiring, keyboard matrix, sound mux, joystick) |
| PIA | `devices/machine/6821pia.cpp` |
| SAM bits | `devices/machine/6883sam.cpp` (CoCo 3 subset: clock rate `$FFD8/$FFD9`, ROM/RAM `$FFDE/$FFDF`) |
| Sound mux | `devices/sound/mc14529b.cpp` |
| Floppy controller | `devices/bus/coco/coco_fdc.cpp`, `devices/machine/wd_fdc.cpp` |
| Disk format | `lib/formats/jvc_dsk.cpp` |

MAME is GPL-2.0+ / BSD-3 per file; the new project must keep compatible licensing and
attribution for any ported code.

## 8. Details

### 8.1 ROM files (in `/coco/roms/`)

- CoCo 3 system ROM: `coco3.rom` (32K)
- Disk BASIC: `disk11.rom` (8K, Disk BASIC 1.1)
- GIME character font: **built into the firmware** (user decision), taken from XRoar's `font_gime` table (GPL-3.0+, so the combined firmware is GPL-3.0+). No font ROM file.
Exact filenames *(my call)*; missing ROM → error screen naming the expected file.

### 8.2 Performance plan

- Budget at 1.79 MHz: ~134 ESP32 cycles per emulated cycle. Core 0's video renderer also reads
  RAM, and it shares PSRAM bandwidth with core 1.
- Hot path (`cpu_run`, memory read/write, GIME tick) in IRAM (`IRAM_ATTR`), `-O2`, no virtual calls.
- Built-in overlay: emulated MHz, frame time, core 1 idle %.
- Optimization ladder if short: flag lookup tables → hot opcode hand-tuning →
  move more blocks to internal SRAM → profile PSRAM cache misses.

- **Speed beats visual accuracy** (user decision: "always full speed"). If 1.79 MHz cannot hold
  real time, give up in this order: mid-frame/per-line video effects (fall back to per-frame
  GIME state) → video renderer reading from internal SRAM copies only → GIME timer/IRQ
  precision. Never give up emulated time or sound continuity.
- A throughput spike (CPU core + PSRAM-backed RAM running a BASIC loop in fast mode) happens at
  milestone 2, not at the end *(my call)*.
- GIME timer: the fast (279 ns) timer is approximated with a fractional per-scanline
  accumulator; the slow (HSYNC-clocked) timer is exact. Interrupt *sources* update at scanline
  granularity, but the CPU samples IRQ/FIRQ/NMI lines **before every instruction**, and
  GIME interrupt enable/status registers (`$FF92/$FF93`) follow `gime.cpp` exactly, which
  OS-9 Level 2 depends on *(my call)*.

### 8.3 Keyboard mapping *(my call)*

- US PC layout, **mapped by symbol** (typing `"` on the PC produces `"` on the CoCo, faking or
  suppressing Shift in the matrix as needed). Position mapping available as a menu toggle for games.
- Esc = BREAK, Home = CLEAR, Left Alt = ALT, Left Ctrl = CTRL, F1/F2 = F1/F2, Backspace =
  left arrow, arrows = arrows. F3 = menu. F12 = reset (soft), Ctrl+F12 = hard reset.

### 8.4 Disk write scope *(my call)*

- Write Sector (single and multi-sector) and **Write Track parsed back into sectors**, so
  `DSKINI` works.
- Images never change size except when `DSKINI` formats a fresh image created from the menu.
- JVC header preserved as read. F3 menu can create a blank 35-track single-sided image.
- Double-sided and 40/80-track JVC images supported for reading and writing.

### 8.5 Monitor / color mode *(my call)*

- Default RGB monitor palette. Menu toggle for composite colors, including NTSC artifact colors
  in PMODE 4 (two artifact phases), done through a lookup table so the renderer's per-pixel
  cost stays the same.

### 8.6 Milestones (suggested order)

1. PlatformIO skeleton, FabGL VGA test pattern, task pinning, perf overlay.
2. 6809 core + memory/MMU + ROM boot to Color BASIC prompt (text mode).
3. Keyboard. 4. GIME graphics modes + palette. 5. Sound. 6. WD1793 + JVC + F3 menu.
7. Mouse joystick. 8. Fast mode verification, performance tuning, OS-9 L2 boot test.

## 9. Left to the builder

- Exact FabGL API choices, buffer sizes, task priorities/stack sizes.
- Whether to hand-port or generate the 6809 core.
- Internal struct layout, file/module breakdown, test strategy (host-side unit tests of
  CPU core against known test vectors recommended).
