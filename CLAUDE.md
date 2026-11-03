# CoCo 3 emulator for the TTGO-VGA32: notes for Claude

Read README.md first. Then read the private file CLAUDE.local.md if it exists (it is
gitignored): it has the working state, the process and the board rules.

## Project rules
- MAME is the reference. Port its code where possible and keep its `// license:BSD-3-Clause` and
  `copyright-holders` lines. When behaviour is in doubt, follow MAME.
- `src/emu/` must compile with no Arduino or ESP headers, because the host tests build it natively.
  Hot functions use `EMU_HOT` (IRAM on the ESP32).
- Core 1 is emulation only and never blocks on SD, VGA or PS/2. Everything else runs on core 0.
- Speed beats visual accuracy, but never drop emulated time or break sound continuity.
- IRAM is tight. After any change to hot code, report `.iram0.text` and IRAM free
  (`0x400A0000 - _iram_end` from the map file) for the plain and the `VGA_STATS` builds.

## Commands
- Host tests: `COCO_ROMS=/home/reyco/roms pio test -e native`
- Board: `pio run -e ttgo -t upload --upload-port /dev/ttyACM0`. For the stats build, add
  `PLATFORMIO_BUILD_FLAGS="-DVGA_STATS"`.
- If another pio process is using `.pio/` (a test run, say), use a separate build dir:
  `PLATFORMIO_BUILD_DIR=/some/scratch/dir`. Two pio processes in one `.pio/` break each other.
