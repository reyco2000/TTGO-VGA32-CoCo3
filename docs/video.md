# Video

How a CoCo 3 picture reaches the VGA monitor: what core 1 records, what the VGA interrupt
on core 0 draws, how the overlays and screenshots fit in, and every FabGL function the
firmware calls. The GIME side (registers, modes, timing, colours) is in [gime.md](gime.md);
measured costs are in [perf.md](perf.md).

| File | What it holds |
|---|---|
| `src/emu/gime.cpp` | `recordLine`, `advanceVideoLine`, `newFrame`: the per-line video state |
| `src/emu/video_state.h` | `LineState` and `VideoFrame`, the double-buffered frame |
| `src/emu/render.h`, `render.cpp` | `renderLine`: one `LineState` + RAM to 640 pixels |
| `src/emu/palette.cpp` | `buildLut`: GIME colour to device pixel, RGB or composite |
| `src/platform/vga_out.cpp` | FabGL set-up, the scanline callback, overlays, screenshots |
| `src/platform/menu_canvas.h` | The F3 menu's pixel buffer and how it is expanded to the screen |
| `src/platform/perf.cpp` | The F11 text overlay |

## The path

```
core 1 (emuTask)                               core 0 (VGA interrupt, level 1, IRAM)
---------------------------------------------  ---------------------------------------------
runFrame(), per scanline 0-239:                 FabGL calls drawScanline every 4 VGA lines:
  gime.recordLine()   -> back[line]             frame = video.frontLines()   (acquire)
  gime.advanceVideoLine()                       drawLine(frame, line)      -> VGA lines y, y+1
end of frame:                                   drawLine(frame, line + 1)  -> VGA lines y+2, y+3
  gime.newFrame()                                 renderLine() or the menu overlay
  video.publish()     (release)                   F11 text overlay on top
                                                  word swap into FabGL's line buffer
```

### What core 1 records

For each of the 240 visible CoCo lines, `Gime::recordLine` fills a `LineState`
(`video_state.h`): the row start address and 512K bank, `$FF98`, `$FF99`, `$FF9A` (border),
`$FF9F` (horizontal offset), the line within a text row, the VDG mode bits (PIA1 PB7-3 and
SAM V0-V2), the CoCo-compatible flag, the border flag, the blink phase and a copy of the 16
palette entries. Register state is therefore exact per line, however a program changes it
mid-frame.

`VideoFrame` holds two arrays of `LineState`s and an atomic front index. `publish()` flips
the index with a release store; the callback loads it with acquire once per callback. No
locks: a publish halfway down the screen moves the picture to the new frame at a line
boundary.

### What core 0 draws

FabGL's `VGADirectController` raises its interrupt every **4 VGA lines** and calls
`drawScanline(arg, dest, scanLine)` with the buffer of the first of those 4 lines. Each CoCo
line is two VGA lines, so one callback draws **two CoCo lines**:

1. **Flash cache check.** If `spi_flash_cache_enabled()` is false (a flash write on either
   core), it fills both line buffers with black from internal RAM and returns, touching no
   PSRAM and no flash. A flash write shows as a few black lines, never a crash.
2. **Front buffer.** One acquire load of the published frame.
3. **`drawLine` for each of the two lines:**
   - If the **menu's pixel overlay** is on, the line comes from it alone (below) and the
     CoCo picture is not rendered.
   - Otherwise **`renderLine`** turns the `LineState` and video RAM into 640 device pixels
     in `s_out640` (internal RAM): a border line, VDG text or graphics, PMODE 4 artifacts,
     GIME text or GIME graphics, see [gime.md](gime.md).
   - The **F11 text overlay** (40×20 cells of 12 lines, white on dark blue) is drawn over
     it when on. A zero cell lets the picture through.
   - Each 32-bit word is copied to FabGL's line buffer with its halves swapped, because the
     I2S FIFO sends half-words in the other order (FabGL's `VGA_PIXELINROW`).

**Line doubling costs nothing:** at start-up every odd VGA line's buffer pointer is set to
the even line's buffer (`setScanlineBuffer`), so one render feeds two VGA lines.

### The callback budget

The callback must finish before the DMA reaches the lines it is drawing. In 240 MHz cycles:
the whole callback (two lines) stays clean up to 28000, and the first line has to be done
by about 16500. `VGA_STATS` builds count `late` lines and `overrun` callbacks against these
limits; see [gime.md](gime.md), "The callback budget", and [perf.md](perf.md).

## Colours

The board's VGA DAC is 6 bits, 2 per channel (RGB222), which is also the GIME's palette
width. `buildLut` (`palette.cpp`) makes a 64-entry table from GIME colour to **device
pixel**, the byte FabGL sends to the pins, which already holds the sync bits:

- `vgaBegin` asks FabGL for the device pixel of each of the 64 RGB222 colours with
  `createRawPixel(RGB222(r, g, b))`, after `setResolution` (the sync levels depend on the
  mode).
- **RGB monitor:** MAME's `get_rgb_color()`, an exact mapping of the 64 colours.
- **Composite monitor:** MAME's `get_composite_color()` reduced to the 64 cells, as
  [gime.md](gime.md) describes.

`vgaSetMonitor` rebuilds the table from the F3 menu while the picture runs; a frame can
show a mix of the two tables at most.

## Overlays

| Overlay | Set with | Buffer | What it is |
|---|---|---|---|
| Text (F11 perf) | `vgaSetOverlay(rows, on)` | 40×20 cells, internal RAM | Drawn over the picture with the GIME font, 4 pixels a word |
| Pixel (F3 menu) | `vgaSetPixelOverlay(fb, on)` | 640×240, 4 bits a pixel, PSRAM | Replaces the whole picture |

The pixel overlay is laid out for the interrupt (`menu_canvas.h`): a byte is two pixels,
each an index into the 16-colour menu palette, already in output order. At `vgaBegin` a
256-entry table (`menuBuildPairLut`) maps each byte to its two device pixels, so
`menuExpandLine` turns each 32-bit word of 8 pixels into two output words with four table
loads and no rendering. The buffer is allocated once in PSRAM by `vgaBegin` and never
freed, since the interrupt may read it at any time once it is set. The menu draws into it
from `inputTask`; see [menu.md](menu.md).

## Screenshots

The debug API's screenshot pauses the machine and calls `vgaRenderFrame`, which renders the
240 lines again from the front buffer with `renderLine`, on the HTTP task, into a PSRAM
frame buffer (without one it stays paused and renders a row at a time with
`vgaRenderLine` as it sends). It has its own
`RenderScratch` (`s_shot`), since the interrupt can preempt it on the same core.
`vgaPngPalette` gives the 64 colours for the indexed PNG (`png_indexed.h`). The scratch is
taken from PSRAM and kept; if PSRAM has none it comes from internal RAM and is given back
after each shot (`vgaShotDone`).

## Speed measures in the video path

- All render code is `IRAM_ATTR` (`EMU_HOT`), and `extra_script_fast_render.py` builds
  `render.cpp` and `vga_out.cpp` with `-O2`, no stack protector and no jump tables, so no
  `switch` table lands in flash.
- No floating point and no `switch` in the interrupt; the font, artifact tables, colour
  table, line buffer and scratch are copied to internal RAM at start-up.
- Pixels are built and stored 4 at a time.
- A line inside one 8 KB block is read in place; only a line that crosses a block is copied,
  and only the bytes it shows.
- Every GIME graphics mode has a loop with no branch per pixel (Task 56d), see
  [gime.md](gime.md), "Renderer optimisations".
- With Network Off, the 64K of blocks `$38-$3F` are in internal RAM, so the screens that live
  there are read without PSRAM cache misses.

## FabGL functions used

FabGL 1.0.9, pinned in `platformio.ini`: `extra_script_iram.py`, `task_pin.cpp` and the core
choice depend on its internals. The firmware uses FabGL for VGA timing, PS/2, the SD mount,
fonts and the fatal-error screen. It does **not** use FabGL's canvas, its
`BitmappedDisplayController` drawing or its `SoundGenerator`; `extra_script_iram.py` moves
that code out of IRAM.

### VGA (`vga_out.cpp`, `vgaBegin`)

| Call | What for |
|---|---|
| `new fabgl::VGADirectController(false)` | The controller with no frame buffer: every line comes from our callback. `false` means no auto-run, so the set-up below happens first. A `static_assert` checks the object is small enough to land in internal RAM, as the interrupt reads it |
| `begin()` | FabGL's default 64-colour pins, which are the TTGO-VGA32's (VSYNC is GPIO15) |
| `setScanlinesPerCallBack(4)` | One interrupt every 4 VGA lines: two CoCo lines |
| `setDrawScanlineCallback(drawScanline)` | The line renderer, an IRAM function |
| `setResolution(VGA_640x480_60Hz)` | 640×480 at 59.94 Hz; the emulated frame is locked to it |
| `createRawPixel(RGB222(r, g, b))` | The device pixel, sync bits included, of each of the 64 colours |
| `getDefaultScanlineBuffer(y)` | FabGL's buffer for line `y`: cleared to black, and the even lines' buffers reused for the odd ones |
| `setScanlineBuffer(y, buf)` | Points each odd VGA line at the even line's buffer: line doubling with no copy |
| `run()` | Starts the DMA and the interrupt |
| `fabgl::CoreUsage::setBusiestCore(1)` | Tells FabGL core 1 is the busy one, so its other work stays on core 0 |

The callback's signature is FabGL's: `void drawScanline(void* arg, uint8_t* dest, int scanLine)`.
The word swap in `drawLine` follows FabGL's `VGA_PIXELINROW` macro; the code does not call it.

### Fatal-error screen (`rom_loader.cpp`, `fatalHalt`)

Built only when the boot cannot go on, so the normal path never holds its I2S1, DMA memory
or CPU time.

| Call | What for |
|---|---|
| `new fabgl::VGATextController`, `begin()`, `setResolution()` | A text-mode VGA output |
| `new fabgl::Terminal`, `begin(vga)`, `enableCursor(false)`, `write(msg)` | Puts the message on the screen |

### SD card (`rom_loader.cpp`, `sdMount`)

| Call | What for |
|---|---|
| `fabgl::FileBrowser::setSDCardMaxFreqKHz(20000)` | FabGL's default of 19000 leaves the card at 400 kHz |
| `fabgl::FileBrowser::mountSDCard(false, "/sdcard", 4, 16 * 1024, 2, 12, 14, 13)` | FAT on SPI: MISO 2, MOSI 12, CLK 14, CS 13; at most 4 open files |

### PS/2 keyboard and mouse (`input_ps2.cpp`, `kbd_layouts.cpp`)

| Call | What for |
|---|---|
| `fabgl::PS2Controller::begin(PS2Preset::KeyboardPort0_MousePort1)` | Keyboard on port 0, mouse on port 1 |
| `PS2Controller::keyboard()`, `PS2Controller::mouse()` | The two devices |
| `Keyboard::isKeyboardAvailable()`, `Mouse::isMouseAvailable()` | Logged at boot |
| `Keyboard::setLayout(layout)` | The language from the menu; US in Positional mode |
| `Keyboard::getNextVirtualKey(&item, 8)` | `inputTask`'s wait: one key event, or 8 ms |
| `Keyboard::virtualKeyToString(vk)` | Key names in the Key Mapper |
| `fabgl::virtualKeyToASCII(item, &CodePage437)` | The ASCII of a key injected by the debug API |
| `Mouse::deltaAvailable()`, `Mouse::getNextDelta(&d, 0, false)` | Mouse moves and buttons for the joystick |
| `fabgl::KeyboardLayout`, `USLayout`, `SpanishLayout`, `FrenchLayout`, `ItalianLayout` | Bases of the Latin American, Brazilian, French and Italian layouts (no dead keys) |
| `fabgl::VirtualKey`, `VirtualKeyItem`, `MouseDelta`, `VK_*` | Types and key codes; `static_assert`s pin the `VK_*` numbers the debug API uses |

FabGL's mouse and keyboard tasks are created with no core; `task_pin.cpp` puts them on
core 0. FabGL places its PS/2 RTC interrupt on core 1, a short IRAM handler per byte.

### Fonts (`menu_fonts.cpp`)

| Data | What for |
|---|---|
| `fabgl::FONT_6x8`, `FONT_8x8`, `FONT_8x14` (`FontInfo`) | The F3 menu's three fonts, drawn by `MenuCanvas` |

Sound does not use FabGL: `audio_out.cpp` drives I2S0 and the built-in DAC on GPIO25
itself, with the same DAC setting as FabGL's `SoundGenerator` (see
[coco3-audio.md](coco3-audio.md)).

## Build flags

| Flag | Effect on video |
|---|---|
| `VGA_STATS` | Cycle counts per callback and per line, `late`, `overrun`, `cacheOff`, the DMA entry histogram, the fetch/pixel split of the worst lines, and `POST /api/video?exp=N` experiments; printed each second and served by `GET /api/video` |
| `VIDEO_PER_FRAME_STATE` | Renders each line with line 0's mode and palette (a fallback, not normally used) |
| `GIME_TRACE` | Traces the writes that decide the picture, with the PC, frame and line |
