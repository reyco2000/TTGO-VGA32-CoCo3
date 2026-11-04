# Acceptance on hardware (Task 22)

These are the acceptance tests from spec §2.1, run on the real board, 2026-10-31 to
2026-11-02. A person ran the hands-on checks at the board. The serial counters, audio
captures and measurements were analysed on the PC.

| | |
|---|---|
| Board | TTGO-VGA32, ESP32-PICO-D4 rev 1.1, 240 MHz, 4 MB flash, 4 MB PSRAM |
| Display | 640×480 VGA, 64 colours |
| Input | PS/2 keyboard (Spanish LatAm layout) and PS/2 mouse |
| Sound | GPIO25 into an external speaker; captures through a USB audio interface at 48 kHz |
| Firmware at the end | `4857bb7` (sound accepted on `20c5cc2`, which behaves the same; see D) |

## Summary

| # | Test (spec §2.1) | Result |
|---|---|---|
| A | Cold boot to Disk Extended Color BASIC; `DIR`, `LOAD`, `RUN`, `SAVE`, `DSKINI` | **Pass** |
| B | Fast mode runs exactly 2×; full speed in both modes | **Pass** |
| C | `WIDTH 40`, `WIDTH 80`, `HSCREEN 2`, `PALETTE` | **Pass** |
| D | `PLAY` / `SOUND` clean, without clicks | **Pass after two fixes** (9e45a11, 20c5cc2 + 4857bb7) |
| E | Mouse as joystick, `JOYSTK(0)` / `JOYSTK(1)`, buttons | **Pass** |
| F | OS-9 Level 2 boots; `dir`, `mdir`, 80 columns, clock | **Pass**, with notes |
| — | Load check: mouse moving with tone, fast clock, 80 columns | **Pass** |
| — | F3 menu (Tasks 21 and 21a): browse the whole card, mount, New blank | **Pass** |
| — | HD6309 (Tasks 24-26): CPU detect program, a 2 MB 6309 game | **Pass** |
| — | Hard disk (Task 28): NitrOS-9 6309 Level 2 boots fully from a `.vhd` at 2 MB, fast clock, full speed | **Pass** |
| — | Hard disk writes under NitrOS-9 survive eject and remount | **Pass** |
| — | Supervisor F3 menu (Tasks 30-32): tiles, submenus, popups, About | **Pass** |

## A. Disk BASIC

- A cold boot reaches `DISK EXTENDED COLOR BASIC` `OK`.
- On images mounted from the F3 menu, `DSKINI0`, `SAVE`, `LOAD`, `RUN` and `DIR` work.
- A file saved before a power cycle loads afterwards.

**Note:** after a power cycle the drives are empty, and the disk has to be mounted again
from F3. This is by design in v1: no mount list is stored. Remembering mounts could be
added later.

## B. Speed

The test program loops 1000 times and ends with `NEXT I:PRINT TIMER`:

| Run | Normal (0.89 MHz) | Fast (`POKE 65497,0`) |
|---|---|---|
| 1 | 126 | 63 |
| 2 | 125 | 62 |
| 3 | 125 | 63 |

The ratio is exactly 2×, and 125 / 62-63 matches the PC build. A single early reading of
66 in fast mode was not seen again.

The perf overlay showed `MHZ 0.893 FRM 16683` at normal speed and `MHZ 1.786 FRM 16683` in
fast mode: real speed at 60 frames a second in both. It stayed the same while sound played.
The 69% / 66% figures first reported were the overlay's **IDLE** value (CPU time left
over), not speed.

## C. Video

`WIDTH 40`, `WIDTH 80`, `HSCREEN 2` and `PALETTE` changes all rendered as expected.

## D. Sound

**First report:** steady small tics on every note at normal speed, in `SOUND` and `PLAY`.
Fast mode was clean, and the speaker was quiet when nothing played. Moving the mouse and
disk access added nothing.

It took two fixes. The details are in [`coco3-audio.md`](coco3-audio.md).

1. **`9e45a11`: the sound level is averaged over each scanline.** Before, the emulator
   took one point sample per line, which moved tone edges onto the line grid. That made
   the PC builds clean, but the board still ticked.
2. **`20c5cc2`, corrected in `4857bb7`: the audio task no longer refills the DMA buffer
   being played.** Part of each 4 ms buffer used to come out 16 ms late. That was half a
   tone period out of step at normal speed, and almost in step in fast mode, which is why
   only normal speed ticked.

`SOUND 100,100` at normal speed, captured from the board at 48 kHz:

| | Period | Autocorrelation | Worst line below the tone |
|---|---|---|---|
| Board, before fix 2 | 3930.5 µs | 0.514 | −6.2 dB |
| **Board, after fix 2** | **3623.2 µs** | **0.939** | **−20.7 dB** |
| PC build | 3623.8 µs | 0.967 | −28.5 dB |
| MAME | 3604.6 µs | 0.966 | −28.6 dB |

The person's verdict on the board: **"sound is perfect now"**. Fast mode still raises the
pitch an octave, as on a real CoCo 3.

## E. Mouse as joystick

- Both axes follow the mouse.
- In the button reading, left click gives 254 and right click 251. The value also changes
  between 255 and 127 as the mouse moves: that is bit 7, the joystick comparator, as on
  real hardware.
- The F3 menu chooses the left or right joystick.

## F. OS-9 Level 2

- **OS-9 Level 2 (first image):** boots to a shell; `date`, `dir` and `mdir` work.
- **OS-9 Level 2 2.00.01:** `shell i=/w1&` then CLEAR (PC Home, or keypad 7) switches
  windows and back.
- **OS-9 3.00.02:** boots straight into 80 columns and works. This is the 80-column pass.

**Notes:**
- The clock was checked with `date`, not timed over a minute.
- On 2.00.01, `/w1` opened as a small yellow window rather than a full 80-column screen. It
  was not diagnosed; 3.00.02 shows that 80-column windows work.

## Load check: mouse at full rate

The heaviest case: a `VGA_STATS` build, `WIDTH 80`, fast clock, `SOUND 100,255` in a loop.
24 s with the mouse still, then 72 s with it moving (34-64 mouse reports a second).

| | Still | Moving | Limit |
|---|---|---|---|
| Frame time | 16682-16683 µs | 16682-16683 µs | 16683 µs |
| Emulation per frame | 11662-11677 µs | 11686-11727 µs | 16683 µs |
| Worst VGA callback (cycles) | 20845 | 21331 | 28000 |
| Worst first line (cycles) | 10759 | 11144 | about 16500 |
| Core 0 load | 57.8% | 59.1% | — |
| Mouse handling | 0.07% | 0.47% | — |
| Late lines, overruns, backlog caps, audio underruns, late refills | 0 | 0 | — |

Entry delay of the VGA interrupt: bin 4 went from 1.09% to 1.46% of callbacks, and nothing
reached bin 5. The display keeps 24% headroom with the mouse moving.

## F3 menu

The person checked the Task 21 menu and the Task 21a folder browser by hand:

- browsing outside `/coco`;
- mounting from nested folders;
- New blank disk.

All reported good.

Tasks 30-32 replaced it with a supervisor-style menu: six icon tiles (Disks, Machine, Setup,
Reset, About, Resume), icon-row submenus, picker popups for Memory and CPU, a Soft/Hard/Cancel
reset popup and an About screen. The person walked every tile on the board (VGA_STATS c00c3d2,
then 07c823d), mounted a `.dsk` and a `.vhd`, changed CPU and memory through the hard-reset
confirm, and checked the About screen: "all looks good, no flickering". Video cost with the
menu open is in perf.md.

## Key Mapper and keyboard languages (Tasks 34-36)

The person checked the build of 9b96d0f on the board, 2026-11-04:

- the Key Mapper screen, which draws the CoCo 3 keyboard as TTGO-VGA32-COCO does;
- a key bound in the Key Mapper types its CoCo key in BASIC and is still bound after a power
  cycle (`/coco/keyboard.cfg`);
- the languages type the CoCo symbols correctly in Symbol mode, and French digits type without
  Shift.

All reported good. Portuguese (Brazil ABNT2) is not tested on a real ABNT2 keyboard; its table
is in `src/platform/kbd_layouts.cpp`.

## Known limits carried into v1

- Drives are not remounted after a power cycle.
- The Brazil ABNT2 layout is untested on hardware.
- Pitch and timing run 0.19% slow, because the emulated frame is locked to VGA's 59.94 Hz.
- On OS-9 2.00.01, `/w1` opens as a small window (not diagnosed).
- Cassette audio and the cartridge sound line are not emulated (spec §3).
