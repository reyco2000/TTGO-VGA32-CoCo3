# ESP32_Bootloader Support

How to get the emulator onto [ESP32_Bootloader](https://github.com/ESP-WORKS/ESP32_Bootloader),
[ESP-WORKS](https://github.com/ESP-WORKS)'s multi-emulator environment for the ESP32: the
SD-card menu that holds several emulators on one TTGO-VGA32, and how that build differs from
the normal one. The design is the one TTGO-VGA32-COCO uses (v0.9.0 and later).

## Two flavours, one source

| | Standalone | Bootloader |
|---|---|---|
| PlatformIO env | `ttgo` | `ttgo_bootloader` (`ttgo` plus `-DBUILD_TARGET=1`) |
| Installed by | USB (`pio run -e ttgo -t upload`, or the merged image at 0x0) | ESP32_Bootloader, from the SD card |
| Runs from | `app0` of the esp32dev table (1280 KB) | `ota_0` of the bootloader's table (2816 KB) |
| Image | merged: bootloader, partition table, boot_app0 and app | bare app (starts with 0xE9) |
| `/api/status` `build`, About | `standalone`, `Standalone` | `bootloader`, `Bootloader` |

`BUILD_TARGET` is set only on the command line; `src/platform/build_target.h` gives the
default (standalone). Do not edit the default to switch. The bootloader build differs in one
thing: the first statement of `setup()` erases the `otadata` partition.

### Why the otadata erase

ESP32_Bootloader lives in the `factory` partition. When you pick an entry it flashes that
folder's `firmware.bin` into `ota_0` (only if `version.txt` changed), points `otadata` at it
and reboots. Left alone, the ROM would then boot straight into the emulator on every power-up
and the menu would be out of reach. So the bootloader build blanks `otadata` first thing in
`setup()`: this run goes on as normal, and the next power-up falls back to `factory`, the
menu. Picking the same entry again with the same `version.txt` boots it without a reflash.

It comes first so that nothing that can stop the boot (no SD card, a missing ROM) can strand
the board in the emulator. The standalone build must not do it: the esp32dev table has an
`otadata` too, and only the define keeps the erase out. `tools/build_firmware.sh` checks both
ways by disassembling `setup()` in each ELF.

## Download, or build

The [latest release](https://github.com/reyco2000/TTGO-VGA32-CoCo3/releases/latest) has both
flavours already built: `coco3-ttgovga-<version>-<sha>-firmware.bin` (standalone) and
`coco3-ttgovga-<version>-bootloader-sdcard.zip` (the `CoCo3` folder below, zipped). Download
and skip to [The SD card](#the-sd-card) or [Installing ESP32_Bootloader](#installing-esp32_bootloader-and-going-back).
To build instead:

```sh
tools/build_firmware.sh              # both flavours
tools/build_firmware.sh standalone   # the merged USB image only
tools/build_firmware.sh bootloader   # the SD-card package only
```

Both builds are release builds: the script adds `-DNO_PERF_LOG` to `PLATFORMIO_BUILD_FLAGS`
(keeping what you pass), so the images do not print the once-a-second `perf frames=...` line
that `pio run -e ttgo` does. `PERF_LOG=1 tools/build_firmware.sh` keeps it.

It runs `pio run -e ttgo` and/or `pio run -e ttgo_bootloader` (honouring
`PLATFORMIO_BUILD_DIR`), checks the results, and writes to `dist/` (git ignores it):

```
dist/coco3-ttgovga-<version>-<sha>-firmware.bin   standalone, merged, flash at 0x0
dist/sdcard/CoCo3/firmware.bin                    bootloader, bare app image
dist/sdcard/CoCo3/version.txt                     <version>-<sha>
```

The checks, before anything is staged:

- the standalone app fits its `app0` slot, and the bootloader app fits `ota_0` (2816 KB);
  both sizes are printed with the room left;
- each app image starts with the 0xE9 magic (a merged image starts with 0xFF and would be
  flashed into `ota_0` as garbage);
- `setup()` of the bootloader ELF calls `esp_partition_find_first` first and then
  `esp_partition_erase_range`; `setup()` of the standalone ELF calls neither.

The merge uses what `pio run -t upload` would write: the flash mode, frequency and size, the
offsets and the `boot_app0.bin` are read from PlatformIO's own environment
(`pio run -t envdump`), not written into the script. For esp32dev that is dio, 40m, 4MB.

`version.txt` is all ESP32_Bootloader compares. It is `<FIRMWARE_VERSION>-<git short sha>`
(`FIRMWARE_VERSION` from `src/platform/version.h`), so every commit reflashes. With
uncommitted changes the script adds `-dirty` and warns: two dirty builds of one commit get
the same `version.txt`, and the second would not reflash. `VERSION_STRING=...` replaces the
whole value.

The script never uploads, never opens a serial port and never writes to the SD card. It
prints the commands instead.

## The SD card

Copy the `CoCo3` folder to the card's root, beside the emulator's own `coco/` folder:

```
/CoCo3/firmware.bin       the bootloader build
/CoCo3/version.txt
/coco/roms/...            the ROMs, disks, paks and settings, as always (sd-card.md)
/coco/disks/...
```

FAT names ignore case, so TTGO-VGA32-COCO's menu entry `CoCo/` is this emulator's `coco/`
folder. Both can share it: its `firmware.bin` and `version.txt` sit beside `roms/` and
`disks/`, and the menu then shows a `coco` entry (TTGO-VGA32-COCO) as well as `CoCo3`.

ESP32_Bootloader lists every root folder that holds both `firmware.bin` and `version.txt`,
under the folder's name, so the menu shows `CoCo3`. Do not put `firmware.bin` and
`version.txt` in the root itself: the bootloader then skips the menu and boots that one.

Nothing is lost by switching between emulators: this emulator keeps its settings in files
under `/coco/` on the card (machine.cfg, network.cfg and the rest), not in the ESP32's NVS
(the WiFi driver runs with `nvs_enable = 0`). The ESP32_Bootloader reflash of `ota_0` does
not touch them.

## Using it

- Power up: the bootloader menu lists **CoCo3** (and any other emulators on the card). Pick it
  with the arrows and Enter.
- The first time, and whenever `version.txt` changes, the bootloader flashes the emulator, then
  boots it. Otherwise it boots it straight away.
- Every power cycle goes back to the menu.
- To update, build again and copy the new `CoCo3` folder over the old one. `version.txt` holds
  the commit, so a new commit always reflashes.

## Installing ESP32_Bootloader, and going back

Flash ESP32_Bootloader once, from its web flasher or with `pio run -t upload` in its
repository. It writes its own partition table (`factory` at 0x10000, `ota_0` at 0x130000).

To go back to standalone, flash the standalone build the usual way:
`pio run -e ttgo -t upload`, or the merged image with
`esptool.py --chip esp32 -p <port> write_flash 0x0 dist/coco3-ttgovga-...-firmware.bin`. Both
write the esp32dev partition table again, which removes the bootloader.

## Room

The esp32dev `app0` slot is 1280 KB and the firmware is about 1195 KB, so the standalone
build has about 84 KB left; `ota_0` leaves the bootloader build about 1.6 MB. The script
prints both every time.
