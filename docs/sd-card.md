# The SD card

What goes on the microSD card, what the board does when something is missing, and the
`network.cfg` file for WiFi and the debug API. For DriveWire's keys in the same file, see
[drivewire.md](drivewire.md).

## Layout

```
/coco/roms/coco3.rom    Color BASIC 3 / Extended BASIC, 32 KB  (required)
/coco/roms/disk11.rom   Disk BASIC 1.1, 8 KB                    (for disks)
/coco/roms/hdbdw3bc3.rom  HDB-DOS 1.4 for the CoCo 3 Becker port, 8 KB  (for DriveWire)
/coco/roms/hdbdw3bc3t.rom the same with a 2 s DriveWire timeout, 8 KB   (optional)
/coco/disks/            a good place for .dsk and .vhd images; new blank disks go here
/coco/carts/            a good place for ROM paks (.ccc, .rom); the cartridge browser opens here
/coco/network.cfg       the Network setting and the WiFi network (optional)
/coco/machine.cfg       the ROM pak in the slot, cart=<path> (optional; the menu writes it)
/coco/serial.cfg        the serial port: port=, mode=, baud=, dest= (optional; the menu writes it, docs/serial.md)
/coco/print/            print jobs, PRINT001.TXT to PRINT999.TXT, with the serial port's Output on
                        File or Both (made when the first job starts; docs/serial.md)
```

## When the board stops at boot

With no card, or one that is not FAT (FAT32), the emulator stops at boot on a screen with
a warning triangle and an SD card: insert a FAT card and restart. With the card but a
required ROM missing or the wrong size (`coco3.rom` always, `disk11.rom` unless a ROM pak
or the DriveWire HDB-DOS is in the slot), it stops on a screen with a ROM chip that lists
every such file (`disk11.rom (bad size)` for a wrong size): copy them into `/coco/roms/`
and restart. The serial port (115200) shows the same lines, each ROM's reason and the size
it should be, every 5 s.

## network.cfg: WiFi

`network.cfg` is plain text, a `key=value` a line, for example:

```
network=on
ssid=MyHomeNetwork
password=my secret passphrase
```

With `network=on` the board joins that network at boot (WPA2, or an open network with no
`password=` line or an empty one) and Network > WiFi shows `Connecting`, the IP address, or
`Failed (reason)`; it retries on its own. The SSID is up to 32 bytes, the password 8 to 63.
A value is everything after the first `=`, with spaces at both ends trimmed, so a password
can hold `=` but cannot start or end with a space. The Network row changes only the
`network=` line (Off also writes `debug=off`) and restarts the board, the WiFi screen only `ssid=` and `password=`; other lines are kept. If only a cut-short `network.cfg.tmp` is on
the card (a save interrupted by a power cut), a save from the menu fails rather than lose
its lines: fix the file on a PC. The password is never printed on the serial port or shown
on the screen (except as you type it on the WiFi screen).

## network.cfg: the debug API

`debug=on|off` (default off) turns on the HTTP debug API; Network > Debug Server sets it, and
turning Network Off in the menu sets it to off. It
needs `network=on` and a WiFi connection. See [debug-api.md](debug-api.md): with it
you can read and write registers and memory, press keys, mount disks, take screenshots,
check the video registers and trace the DriveWire port from a PC, with curl or an MCP bridge.
`GET /api/video` returns the GIME video registers (`$FF90-$FF9F` as last written; the chip
itself cannot be read back), the palette, the monitor and artifact setting, the colour table
the VGA uses, and the mode and border of a few lines. A `VGA_STATS` build adds the VGA timing
counters: overruns, the worst lines, and core 0 load.

## Notes

You supply the ROMs. The GIME character font is built in. The F3 menu can browse the
whole card, so images can sit in any folder.

---

[← Back to the README](../README.md)
