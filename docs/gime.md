# The GIME on the TTGO-VGA32

This document covers how the emulator models the CoCo 3's GIME (Graphics Interrupt Memory
Enhancer), and what changed to make it run at full speed on an ESP32 driving 640×480
VGA. The model is derived from MAME's `trs/gime.cpp`, `video/mc6847.cpp` and the
artifacter; comments in the code name the MAME function each piece follows.

| File | What it holds |
|---|---|
| `src/emu/gime.h`, `gime.cpp` | Registers, MMU, SAM bits, timer, interrupts, video position |
| `src/emu/video_state.h` | `LineState`, the per-line snapshot, and the double-buffered frame |
| `src/emu/render.cpp` | `LineState` + RAM → 640 pixels: text, graphics, VDG modes, artifacts |
| `src/emu/palette.cpp` | RGB and composite colour tables |
| `src/emu/coco3.cpp` | `runFrame`: the per-scanline loop that drives the GIME |
| `src/platform/vga_out.cpp` | FabGL VGA callback on core 0, line doubling, F3 overlay |
| `src/platform/ram_alloc.cpp` | Where the 512K or 2 MB of CoCo RAM lives |

The VGA side, from `LineState` to the pins, and the FabGL calls are in [video.md](video.md).

## What the GIME does

The GIME is one chip that replaced the CoCo 2's SAM and VDG. It provides:

- **MMU:** 512K arranged as 64 blocks of 8K, mapped into the 6809's 64K through two task
  register sets. The F3 menu can make it 2 MB, 256 blocks, as MAME's 2M RAM option: see
  Memory placement.
- **Video:** CoCo 2 (VDG-compatible) modes plus its own text and graphics modes, 64-colour
  palette, borders, scrolling.
- **Interrupts:** IRQ and FIRQ from the timer, horizontal and vertical border, keyboard and
  cartridge.
- **Timer:** a 12-bit countdown, also used for the text blink.
- **SAM compatibility:** the `$FFC0-$FFDF` bit pairs, including the CPU speed bits.

### Registers (`Gime::read` / `write`)

| Address | Role in the emulator |
|---|---|
| `$FF90` INIT0 | Bit 7 CoCo-compatible video (latched per frame), bit 6 MMU on, bits 5/4 let IRQ/FIRQ reach the CPU, bit 3 constant page at `$FE00`, bit 2 spare chip select `$FF40-$FF5F`, bits 1-0 ROM mode |
| `$FF91` INIT1 | Bit 5 timer source (279 ns or one tick per line), bit 0 task select |
| `$FF92` / `$FF93` | IRQ / FIRQ enables. Reading returns and clears the latched sources. Disabling a source also acknowledges it |
| `$FF94` / `$FF95` | Timer count. A write to `$FF94` restarts it; `$FF95` waits for the next reload |
| `$FF98` / `$FF99` | Video mode and resolution |
| `$FF9A` | Border colour |
| `$FF9C` | Vertical scroll: the starting line within a text row |
| `$FF9D` / `$FF9E` | Screen start address |
| `$FF9F` | Horizontal offset; bit 7 makes each row 256 bytes wide |
| `$FFA0-$FFAF` | MMU: two sets of eight block numbers. A write to the set not in use changes nothing |
| `$FFB0-$FFBF` | Palette: sixteen 6-bit colours |
| `$FFC0-$FFDF` | SAM bits: even address clears, odd sets. V0-V2, F0-F6 (video offset), R0/R1 (speed), TY (all-RAM) |

Write-only registers read back as the floating bus, as in MAME: the last byte the CPU
fetched. The MMU and palette read back with their top two bits floating. `$FFE0-$FFFF`
always come from internal ROM, whatever the MMU and TY say.

A change to the MMU, the task select, the ROM mode or TY calls `remap()`, which rebuilds the
page tables the CPU uses. Remaps happen only when something changes, never per access.

### CPU speed

`POKE 65497,0` (`$FFD9`) sets SAM R1. **Either** R0 or R1 selects 1.79 MHz, as in MAME's
`update_cpu_clock()`. `runFrame` gives the CPU 56.875 cycles per scanline at 0.89 MHz and
113.75 in fast mode, as 16.16 fixed-point values, so the fraction carries over between
lines and no cycle is ever lost.

### Interrupts

- **HBORD:** every scanline.
- **VBORD:** at the line where the bottom border starts: 217, 223 or 233, depending on the
  `$FF99` line count (192, 200 or 225). The fourth setting never reaches a bottom border,
  so it never fires.
- **EI1:** keyboard, from the PIA0 key matrix.
- **TMR:** timer expiry.

A source sets its bit in the IRQ and/or FIRQ latch if enabled there. The CPU only sees the
line if `$FF90` bit 5 (IRQ) or bit 4 (FIRQ) is set too.

### Timer

`lineTick` runs the timer once per scanline, in half-ticks:

- **`$FF91` bit 5 set** (the 279 ns source): 455 half-ticks per line, which is
  1820 / 8 = 227.5 ticks.
- **Bit 5 clear:** one tick per line. MAME counts 1824 master clocks against a 1820-clock
  line; the emulator rounds that difference away.

The model is the 1986 GIME, which MAME builds by default: it counts two more than the
value programmed. A short count can expire several times within one line, and every
expiry is counted. Each expiry also toggles the text blink phase. MAME's special case is
kept: with the timer stopped, changing the TMR enable bit pulses the source.

## Video: how a frame is built

### The frame

A frame is 262 scanlines. Of those, CoCo lines 0-239 are shown, each doubled to two VGA
lines, giving 480. Line 0 is the first top-border line.

| `$FF99` lines | Top border | Body | Bottom border shown |
|---|---|---|---|
| 192 | 25 | 192 | 23 |
| 200 | 23 | 200 | 17 |
| 225 | 8 | 225 | 7 |

As in MAME's `set_geometry()`, a change to `$FF99` takes effect from the next line on.

### Core 1: one snapshot per line

`runFrame` runs the CPU for one line's cycles. Then, for each visible line:

1. `gime.recordLine()` stores a **`LineState`** in the back buffer: the row's start
   address, `$FF98`, `$FF99`, `$FF9F`, the border colour, the line within the text row,
   the VDG mode bits (PIA1 PB7-3 + SAM V0-V2), the CoCo-compatible flag, the border flag,
   the blink phase, and a copy of the 16-entry palette.
2. `gime.advanceVideoLine()` moves to the next line. At the end of a text row (or every
   1-3 lines in graphics modes), it adds the row pitch to the address. It also steps
   through top border, body and bottom border.

At the end of the frame, `gime.newFrame()` latches `$FF90` bit 7, reloads the start
address and scroll line, and `video.publish()` swaps the buffers with a release store.

The row start address follows MAME's `get_video_base()`:

- **CoCo-compatible video:** the SAM offset (F0-F6), plus `$FF9D` masked to its top 3 bits
  and `$FF9E` masked to its low 6 bits.
- **GIME video:** `$FF9D:$FF9E` × 8 alone.

### Core 0: drawing from the snapshot

The VGA callback reads the front buffer and calls `renderLine()` for each CoCo line. That
picks one of these renderers:

| Mode | Renderer | MAME source |
|---|---|---|
| Border line | Solid fill | `update_border()` |
| CoCo-compatible text / semigraphics | `renderVdgText` | `mc6847` character map (T1 behaviour, as the GIME has) |
| CoCo-compatible graphics (PMODE) | `renderVdgGraphics` | `emit_mc6847_samples()` |
| PMODE 4 with artifacts on | `renderArtifacted` | `artifacter::process_artifacts()` |
| GIME text, 32/40/64/80 columns with attributes | `renderGimeText` | `emit_gime_text_samples()` |
| GIME graphics, 16-160 bytes per line, 2/4/16 colours | `renderGimeGraphics` | `emit_gime_graphics_samples()`, `update_screen()` |

The 40/80-column and wide graphics modes fill all 640 pixels. The 32/64-column and
CoCo-compatible modes are 512 pixels wide, centred between 64-pixel borders.

The register state is exact per line, because it was recorded at the line. **Pixel data is
not**: the callback reads video RAM directly while core 1 runs the next frame, unlocked.
The worst result is a line that shows the next frame's bytes, a tear, never a crash: every
field value is valid input to the renderer.

### Colours

The GIME palette is 6 bits, `R1 G1 B1 R0 G0 B0`. The board's VGA output is also 6 bits,
two per channel. On an RGB monitor the mapping is **exact**: all 64 GIME colours are the
64 VGA colours.

- `buildLut()` makes a 64-entry table from GIME colour to VGA pixel, which already includes
  FabGL's sync bits.
- **RGB monitor:** `gimeColorRgb()`, which is MAME's `get_rgb_color()`.
- **Composite monitor:** MAME's composite table, `get_composite_color()`, put on the 64
  2-bit colours by `compositeCells()`. The plain nearest colour keeps only 37 of the 64
  apart, and it turns both 0x2d2d2d and 0x747474 into 0x555555, so NitrOS-9 gshell's
  frame lines (palette 0/16/32/48) vanish. The rule instead:
  - The grey ramp 0/16/32/48 takes the four greys by rank: 000000, 555555, AAAAAA, FFFFFF.
  - The other colours go one at a time, the one nearest to its cell first. Each takes the
    nearest cell that holds no colour 12% of 255 or more away from it in Rec.601 luma. A
    free cell wins if it is at most 25 levels further than a shared one.
  - Result: 46 distinct colours. Colours that share a cell are at most 5% apart in luma.
    0x747474 moves furthest (94 levels, to AAAAAA); no other colour is more than 75 levels
    from its cell, and no moved colour shifts hue by more than 30 degrees
    (measured in the Python prototype; no host test checks it).
  - A bijection onto all 64 cells was tried and rejected: it moves colours up to 190 levels
    and swaps hues (pink to green).
  - The artifact mixer still mixes in the true composite RGB and reduces each mixed colour
    to its nearest 2-bit colour; only its two end colours come from this table.

Both are chosen in the F3 menu, and the picture changes live.

### Artifact colours (PMODE 4)

This uses MAME's artifacter: the 14 mixed colours and the 128-entry correction table.

- It has three modes: off, phase A ("Standard") and phase B ("Reverse").
- It goes straight from the screen bytes, instead of rewriting a finished line as MAME
  does.
- Its 6-pixel window reaches into the border on both sides.
- The mixed colours are only recomputed when the two PMODE colours, the mode or the
  monitor change.

The board starts with artifacts **off**, as is right for an RGB monitor; the F3 menu turns
them on.

## Adjustments for the TTGO board

### Two cores, one frame apart

| Core 1 | Core 0 |
|---|---|
| Only `emuTask`, at the highest priority: CPU, GIME registers, PIAs, `LineState` per line | VGA callback (level 1 interrupt, IRAM), audio, PS/2, SD, F3 menu |

The two cores share only the frame buffer of `LineState`s and the CoCo RAM. There are no
locks: one atomic front index, written with release and read with acquire, carries the
whole frame across. The callback picks up the front buffer once per callback. A publish
in the middle of the screen moves the picture to the next frame at a line boundary.

### Frame timing locked to VGA

The emulated frame is **16683 µs**, the 640×480 VGA frame (59.94 Hz), so each VGA frame
shows exactly one CoCo frame and nothing is dropped or repeated.

- `emuTask` runs a frame, then waits until `start + n × 16683 µs`, counted from the start
  each time so rounding never adds up.
- If it falls behind, it doesn't wait and works off the backlog at full speed, up to two
  frames. Past that it forgives the debt.
- Lines are therefore 63.67 µs instead of the real 63.56 µs: 0.19% slow, the same 3 cents
  of pitch as the audio, which is paced by the same frame.
- At 0.89 MHz emulation takes about 5 ms of each 16.7 ms frame (69% idle). Fast mode
  takes about 9 ms (45% idle). The perf overlay shows these numbers (`MHZ`, `FRM`, `EMU`,
  `IDLE`).

### VGA output through FabGL

`VGADirectController`, 640×480 at 60 Hz, with **4 VGA lines per callback**.

- **Line doubling is free:** each odd VGA line points at the even line's buffer, so one
  render covers two VGA lines. One callback therefore draws two CoCo lines.
- After rendering, each 32-bit word has its halves swapped, because the I2S FIFO sends
  them in the other order (FabGL's `VGA_PIXELINROW`).
- The F3 menu and the perf overlay are drawn into the same line buffer after the CoCo
  picture. The emulation never sees them.

### The callback budget

The callback is an interrupt on core 0 and must finish before the DMA reaches the lines it
is drawing. These are the measured limits, in 240 MHz cycles (see `docs/perf.md`, Task 17):

| Limit | Value | Worst measured |
|---|---|---|
| Whole callback (2 lines): the last point where none were lost; by 29000 they were | 28000 | 24841 (WIDTH 80, full-screen overlay) |
| First line done, by the DMA register | about 16500 | 12353 |

Everything the callback touches had to be made fast and safe to use from an interrupt:

- **No flash access.** The font, artifact tables, colour LUT and line buffer are copied
  to internal RAM at start-up, and all render code is `IRAM_ATTR`. The code avoids
  `switch` (its jump table would land in flash) and floating point (libgcc's soft float
  is in flash); the artifact mixing is integer arithmetic.
- **Word writes.** Pixels are built and written 4 at a time. Writing byte by byte took
  callbacks past their deadline.
- **No per-byte block lookup.** `lineBytes()` returns a direct pointer when a line's bytes
  sit inside one 8K block, which is almost always the case. Only a line crossing a block
  boundary is copied, with `memcpy`, and only the bytes shown (257 when there is a
  horizontal offset). This took HSCREEN 2 with a full overlay from 27476 to 20567 cycles.
- **A flash write costs blank lines, never a crash.** Video RAM is mostly in PSRAM, which is
  reached through the flash cache. While a flash write or erase has the cache off, only IRAM
  interrupts run, and one that touches PSRAM or flash panics ("Cache disabled but cached memory
  region accessed"). So the VGA callback (vga_out.cpp `drawScanline`) first asks
  `spi_flash_cache_enabled()` (IRAM): with the cache off it fills its two line buffers with black
  from internal RAM and returns, touching no PSRAM and no flash (checked by disassembly; VGA_STATS
  counts them as `cacheOff=` on the `vga` line). A flash write shows as a few blank lines and maybe
  an audio gap. The known case is WiFi's first-use write: on a board with no PHY calibration or
  NVS data yet, the first connect after `vgaBegin` stores them (the Task 43b boot loop on c523460:
  each panic cut the write short, so it came back every boot). SD writes go over another SPI bus
  and leave the cache on.
  - Core 1 during a flash op: IDF parks the other core in an IRAM spin (the IPC task, top
    priority), so emuTask just stops for the write's few ms. Its frame loop then catches up from
    its schedule (no frame dropped; past 2 frames of backlog the schedule restarts, losing
    wall-clock time only, main.cpp). The audio ring is neither filled nor drained meanwhile and
    the DMA repeats its buffer: an underrun or a short repeat is the only audible effect.
  - The other IRAM interrupts: FabGL's `VGADirectController::ISRHandler` (the only one this
    firmware or FabGL installs with `ESP_INTR_FLAG_IRAM`) reads the I2S1 registers, its own
    statics (DRAM) and the controller object, which is internal (static_assert on its size
    against `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL`), then calls `drawScanline`. Audio has no
    interrupt (audioTask polls the DMA). FabGL's PS/2 (RTC, level 2), the UART and the SD's SPI
    bus are installed without `ESP_INTR_FLAG_IRAM`, so IDF holds them off while the cache is off.
    The rest (WiFi, esp_timer, FreeRTOS, IPC) are IDF's own, IRAM-safe by design.
  - Still kept, harmless and right: WiFi (Network On) starts in sysTask before emuTask and
    `vgaBegin`, waiting for `WIFI_EVENT_STA_START` (5 s at most, else WiFi off), with NVS off and
    RAM storage. After `vgaBegin` nothing calls `esp_wifi_stop`/`start`/`init`/`deinit`/`set_mode`
    or turns power save on: the menu's WiFi screen (Task 43b) only uses `esp_wifi_set_config`
    (RAM storage), `esp_wifi_connect`, `esp_wifi_disconnect` and the scan calls
    (src/platform/wifi_sta.cpp). Fewer flash writes, fewer blank lines.

### Memory placement

The 32K ROM, the 16K cartridge and the 8K ROM-write scratch (`emu::RomBuffers`, 56 KB) are not in
`Memory`: the platform allocates them on the heap at boot (`allocateRomBuffers()`, Task 40) and
attaches them with `Memory::attachRomBuffers()`, so they are not in static DRAM. They are in
PSRAM in both layouts since the Task 43a fix: linking WiFi takes 20.6 KB of static DRAM, and
with Network Off they no longer fit internal; the board showed no cost to the CPU from it. Host tests
attach a static one.

All 2 MB is allocated at boot, 256 blocks of 8K (`ram_alloc.cpp`), whatever size is in use.
Where they go is the Network setting in `/coco/network.cfg`, read at boot before anything is
allocated and fixed until the next boot (a hard reset does not reallocate; Task 42):

| Network | Blocks `$38-$3F` | The other 248 blocks | `RomBuffers` |
|---|---|---|---|
| Off (default, also with no card, no file or a bad one) | internal RAM | PSRAM | PSRAM |
| On | PSRAM | PSRAM | PSRAM |

Off is the placement before Task 39. Blocks `$38-$3F` are the 64K the power-on map uses, and
at 512K the screen NitrOS-9's gshell draws its graphics in. The VGA interrupt reads the
displayed screen line by line, and from PSRAM a 160-byte line costs it about 500 cycles of
cache misses: with those blocks in PSRAM gshell's graphics screen took the callback past its
budget (about 450 overruns a second and flicker on the lower two thirds, against about 3 a
second with them internal). Half of them internal was not enough, as the screen spans both
halves. On frees that 64K for WiFi (about 67.5 KB of internal RAM). See docs/perf.md,
"Network boot layout (Task 42)".

That cost was later found to come mostly from the pixel loop, not from PSRAM: gshell's mode
(`$FF99` = `$35`, 2 bits per pixel doubled) went through the generic loop. Since Task 56d
(Renderer optimisations, below) gshell shows no overruns with Network On either; see
docs/perf.md, "The real cause: a slow pixel loop (Tasks 56c, 56d)".

Both the CPU and the callback reach any block through the same 256-entry pointer
table, masking the block number with `Memory::blockMask()`: `$3F` at 512K (the power-on size,
MAME's default), `$FF` at 2 MB. That mask is MAME's `memory_pointer()`, the address mod the
RAM size: at 512K the MMU's bits 7-6 and `$FF9B` fold away. At 2 MB the MMU uses all 8 bits
(MMU registers read back all 8 bits above 512K since Task 38, as in VCC and XRoar), ROM shows wherever the block's low 6 bits are `$3C-$3F`,
and `$FF9B` bits 1-0 pick the 512K bank the video reads (`LineState::bank`, ORed into the
address per line as `record_scanline_res()` does; bits 3-2 and 5-4 are past 2 MB and wrap
away). The F3 menu's Memory row changes the size with a hard reset, applied on core 1, which
clears only the size now in use. That clear is paced in real time (`Coco3::ClearMode::Spread`,
`emu/clear_pacer.h`): emuTask clears 256 bytes (about 17 us of saturated PSRAM) then waits at
least 50 us, in its slack before each frame's deadline, with the CPU held until the last byte.
That is about a quarter of PSRAM's time, spread over the frame; 2 MB takes about 38 frames
(0.63 s) and 512K about 10 (0.17 s). One 2 MB memset took 142 ms and starved the VGA
interrupt of PSRAM (Task 27: ~430 late lines); a bound per emulated line would not have
helped, since held lines cost nothing and a frame's share would still go out in one burst.
The boot's first reset, before VGA starts, still clears at once.

### Renderer optimisations

Everything the renderer does to fit the callback budget, in one list. The items above (no
flash access, word writes, no per-byte block lookup, the cache-off check) are repeated here
briefly.

**Build and placement**

- All render code is `EMU_HOT` (`IRAM_ATTR`). `extra_script_fast_render.py` compiles
  `render.cpp` and `vga_out.cpp` with `-O2` instead of the framework's `-Os`, without
  `-fstack-protector` (a guard check in every call from the interrupt), and with
  `-fno-jump-tables -fno-tree-switch-conversion`, so no `switch` turns into a table in
  flash. The code avoids `switch` and floating point anyway.
- `renderInit()` copies the GIME font, the artifact mixing factors and the 128-entry
  artifact correction table to internal RAM, and builds the font masks there. The colour
  table, the output line and the render scratch are internal too.
- `emitGraphics` is `noinline`: its two callers (GIME and VDG graphics) share one copy in
  IRAM.

**Reading video RAM**

- `lineBytes()` returns a pointer into the 8 KB block when the line's bytes are all in it,
  and copies (with `memcpy`, which is in IRAM) only a line that crosses a block, and only the
  bytes the mode shows: the full 257-byte window only with a horizontal offset.
- The `$FF9B` 512K bank is ORed into the block number and the RAM-size mask does the modulo:
  no branch on the RAM size.
- Each caller has its own `RenderScratch` (the line copy and the artifact colours), so the
  interrupt and a screenshot task on the same core never share one.
- With Network Off, blocks `$38-$3F` are in internal RAM (Memory placement, above).

**Writing pixels**

- Every run of pixels starts and ends on a word, and pixels are stored 4 at a time through a
  `may_alias` word type. Borders and border lines are word fills.
- Text, GIME and VDG: a font row becomes 2 or 4 words with masks built at `renderInit()`
  (`s_mask2` for doubled pixels, `s_mask1` for single ones): `bg ^ (diff & mask)`, no branch
  per pixel. The F11 overlay is drawn the same way.
- Graphics (`emitGraphics`, Task 56d): every (bits per pixel, x scale) pair a mode can
  produce has a loop with no branch per pixel.
  - 4 bpp ×2 (160-byte modes) and 2 bpp ×1: each byte makes one output word straight from
    the 16 or 4 colours.
  - The rest: a per-line table of whole output words (16 entries at most, and only those the
    mode uses) built by pairing entries until one fills a word, then `emitWords<Bits, Reps>`
    stores one or more aligned words per 1, 2 or 4 bits of each byte. gshell's 2 bpp ×2 is
    one of these. The output is byte-identical to the generic loop it replaced (host tests
    check it against a copy of that loop). On the board gshell went from about 630 overruns
    a second to none.
- PMODE 4 artifacts: the 14 mixed colours are cached in the caller's scratch under a key of
  (mode, colour-space generation, c0, c1), so they are mixed again only when one of those
  changes; the mixing is integer arithmetic. The 6-pixel window is built from the bytes as it
  goes, two output pixels per lookup.

**On core 1**

- The CPU reads and writes through two 8-entry page tables (`Memory::rd_`, `wr_`, one per
  8 KB of the 64K), rebuilt by `remap()` only when the MMU, task, ROM mode or TY change.
- The CPU's cycles per line are 16.16 fixed point; the line loop has no floating point.
- `recordLine()` copies only what the renderer needs, one `LineState` per visible line.

**In the VGA callback** (vga_out.cpp, see [video.md](video.md))

- Odd VGA lines share the even line's buffer: doubling costs nothing.
- The menu's pixel overlay is already in output order and expands through a 256-entry table:
  no render while the menu is open.
- With the flash cache off, two black lines from internal RAM and nothing else.

### Optional build flags

- **`VGA_STATS`:** callback cycle counts, late and overrun counts, per-line worst times,
  the DMA entry histogram, and (Task 56c) the fetch/pixel split of the worst lines, core 1's
  share, the pending interrupts and the `exp` experiments of `POST /api/video?exp=N`,
  printed once a second and served by `GET /api/video`. It is used for the measurements in
  `docs/perf.md`.
- **`GIME_TRACE`:** a trace of the GIME and SAM writes that decide the picture, with the PC,
  frame and line, drained to Serial by `sysTask`.
- **`VIDEO_PER_FRAME_STATE`:** renders every line with line 0's mode and palette, and takes
  only the address, scroll and border from the line itself. It is a fallback, not in
  normal use.

## Known limits and open items

- Composite: `$FF98`'s phase-invert and monochrome bits are not modelled.
- Only the 1986 GIME is modelled (timer +2), as in MAME's default build.
- With `$FF91` bit 5 clear, the timer runs at one tick per line, not MAME's 1824/1820.
- Pixel data is read live, so a screen being redrawn mid-frame can tear for one frame.
- On OS-9 Level 2 version 2.00.01, `/w1` opened as a small yellow window instead of 80
  columns. This is not diagnosed. OS-9 3.00.02 boots in 80 columns and works.
