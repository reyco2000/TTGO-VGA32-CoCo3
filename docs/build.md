# Building

How to get the source, compile it, and flash the board, for both the standalone firmware and
the ESP32_Bootloader package. For how the build itself works (scripts, flags, IRAM budget),
see [docs/architecture.md](architecture.md#build); for ESP32_Bootloader's own details (why the
build erases `otadata`, the SD card layout, installing it, day-to-day use), see
[docs/esp32-bootloader.md](esp32-bootloader.md).

## What you need

- **[PlatformIO](https://platformio.org/)**: either the CLI (`pip install platformio`, or its
  installer script) or the VS Code extension. Either way you get the `pio` command used below.
- **Git**, to clone the repository: `git clone https://github.com/reyco2000/TTGO-VGA32-CoCo3.git`
- **A USB cable** to the TTGO-VGA32, and its USB-serial driver (CP210x or CH340, depending on
  the board revision) installed on your computer.
- Nothing else to fetch by hand: the first `pio run` downloads the ESP32 toolchain, the Arduino
  framework and FabGL 1.0.9 (pinned in `platformio.ini`) into PlatformIO's own cache. This
  first run needs a network connection and takes a few minutes; later builds are offline and
  fast.

ROMs are not part of the build. They are only needed to run the emulator (see the README's
[SD card](../README.md#sd-card) section) and, optionally, to run the host tests below.

## Compiling

```sh
pio run -e ttgo
```

Builds the firmware without touching the board. The binaries land under `.pio/build/ttgo/`.

## Uploading (flashing the board)

```sh
pio run -e ttgo -t upload
```

PlatformIO picks the serial port automatically if only one board is attached; otherwise add
`--upload-port /dev/ttyACM0` (or the board's `COMn` port on Windows). The serial console runs
at 115200 baud (`pio device monitor`, or any terminal program).

To print frame, video, audio, disk and stack counters on Serial once a second, add the
`VGA_STATS` build flag:

```sh
PLATFORMIO_BUILD_FLAGS="-DVGA_STATS" pio run -e ttgo -t upload
```

## Host tests

```sh
COCO_ROMS=/path/to/roms pio test -e native
```

Builds and runs the Unity tests of `src/emu/` and the board-free logic headers natively (no
board involved), about 870 of them. Tests that need real ROMs read them from `COCO_ROMS`;
without it they are skipped.

## Building for ESP32_Bootloader

The same source also builds as a bare app image for
[ESP32_Bootloader](https://github.com/ESP-WORKS/ESP32_Bootloader)'s SD-card menu:

```sh
tools/build_firmware.sh              # both the standalone image and the bootloader package
tools/build_firmware.sh bootloader   # the SD-card package only
```

This writes to `dist/` (git-ignored):

```
dist/coco3-ttgovga-<version>-<sha>-firmware.bin   standalone: one merged image, flash at 0x0
dist/sdcard/CoCo3/firmware.bin                    bootloader: the bare app image
dist/sdcard/CoCo3/version.txt                     <version>-<sha>
```

The script never flashes, opens a serial port or writes to the card — it only builds and
checks. For flashing ESP32_Bootloader itself, copying `dist/sdcard/CoCo3` to the card, and
using it day to day, see the [ESP32_Bootloader guide](esp32-bootloader.md).

---

[← Back to the README](../README.md)
