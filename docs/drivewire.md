# DriveWire and FujiNet

The emulator talks **DriveWire** through an emulated **Becker port** (`$FF41` status, `$FF42`
data, the same virtual port MAME, XRoar and VCC use) and carries the bytes over WiFi to a
DriveWire server on your network. The CoCo boots HDB-DOS from the cartridge slot and sees the
server's disks as its own drives.

```
 CoCo 3 (HDB-DOS / NitrOS-9)                         your server
 ┌──────────────────────────┐     WiFi, TCP 65504    ┌───────────────────────────┐
 │ Becker port $FF41/$FF42  │ ◀────────────────────▶ │ pyDriveWire, DW4, lwwire, │
 └──────────────────────────┘   board port 48504     │ FujiNet-PC or FujiNet CYD │
                                                     └───────────────────────────┘
```

## What you need

- **Network On** and a WiFi network (F3 menu Network tile, or `network.cfg`; see the
  [README](../README.md#sd-card)).
- **A DriveWire server** listening on TCP port 65504: [pyDriveWire](https://github.com/n6il/pyDriveWire),
  DW4, lwwire, FujiNet-PC, or the standalone FujiNet board below.
- **HDB-DOS for the CoCo 3 Becker port**, built from [ToolShed](https://github.com/n6il/toolshed)'s
  `hdbdos` folder:

```
/coco/roms/hdbdw3bc3.rom    HDB-DOS 1.4, Becker port, CoCo 3, 8 KB     (dw_rom=standard)
/coco/roms/hdbdw3bc3t.rom   the same with a 2 s DriveWire timeout       (dw_rom=timeout, optional)
```

## Setting it up

Add to `network.cfg`, or use **Setup > Network > DriveWire** in the F3 menu:

```
network=on
ssid=MyHomeNetwork
password=my secret passphrase
drivewire=on
dw_host=192.168.1.20
dw_port=65504
dw_rom=standard
```

- `drivewire=on|off` (default off). Needs `network=on` and a `dw_host=`. With no WiFi yet the
  port waits (`Waiting for WiFi`) until you join one.
- `dw_host=` the server's IPv4 address or name (up to 63 characters).
- `dw_port=` default 65504.
- `dw_rom=standard|timeout`. **Standard** waits for the server: with the server down the CoCo
  looks frozen in DWRead, as on real hardware, and carries on when it answers. **Timeout**
  gives up after 2 s with an I/O error. `dw_rom=` is file-only.

Changes made in the menu are saved to `network.cfg` at once and apply after a restart
(**Restart now** on the same screen).

**DriveWire replaces Disk BASIC:** with it on, `disk11.rom` is not loaded, so the `.dsk`
floppy drives are not usable from BASIC. Set `drivewire=off` to get them back. If the HDB-DOS
file is missing, the board loads `disk11.rom` as usual.

## FujiNet

FujiNet software on the CoCo (CONFIG, `fujinet-lib` programs, the `N:` device, TNFS and HTTP
mounts) goes through HDB-DOS's DriveWire vectors, so it works over the Becker port like any
other DriveWire link.

### Standalone server: FujiNet on an ES3C28P board

If you want a server that needs no PC, build your own on an **ES3C28P** "Cheap Yellow Display"
board (2.8" ESP32-S3). The firmware and project are at
**[reyco2000/fujinet-firmware](https://github.com/reyco2000/fujinet-firmware)**, a FujiNet port
made for this emulator. The board joins your WiFi, listens on port 65504 and serves four
drives; point `dw_host=` at its IP address.

### FujiNet-PC

1. Build FujiNet-PC from [fujinet-firmware](https://github.com/FujiNetWIFI/fujinet-firmware)
   with `./build.sh -p COCO`, after applying
   [`tools/fujinet-pc-boip-timeout.patch`](../tools/fujinet-pc-boip-timeout.patch).
   Its stock 500 ms per-byte wait is too short for WiFi retransmissions (`Checksum error` in
   its log, CoCo hangs in DWRead); the patch raises it to 5 s.
2. Turn on **Becker over IP** on port 65504.
3. Set `dw_host=` to the PC and restart the board, then run CONFIG from HDB-DOS.

## Server notes

- **pyDriveWire** needs `dw server timeout 5` for WiFi (otherwise `cmdReadEx timeout getting crc`).
- **Single-connection servers** (pyDriveWire, FujiNet-PC) serve one connection at a time. The
  board always connects from local port 48504, so after a power cycle its reconnect clears the
  server's dead connection and no server restart is needed. A server restart is needed after
  the board gets a new DHCP address, or the first time after flashing older firmware.
- `net.ipv4.tcp_rfc1337 = 1` on the server's PC delays reconnects by up to about 60 s; the
  default 0 does not.

## When the link drops

- **Status:** the WiFi screen's `DriveWire` line shows `Off`, `No host`, `Waiting for WiFi`,
  `Connecting`, `Connected`, `Server lost` or `Failed (errno)`. Retries come after 1, 2, 4, 8,
  16 s, then every 30 s. A vanished server is noticed about 11 s after its last packet.
- **Automatic recovery:** with `dw_rom=standard`, a whole disk read or write that was in flight
  when the connection dropped (before any reply) is sent again on reconnect, up to 3 times and
  within 120 s. HDB-DOS carries on with no reset. In other cases, reset the CoCo; the
  connection is kept.
- **After a WiFi drop** the board reconnects from another local port for a few minutes, then
  moves back to 48504 by itself when the CoCo is quiet. Check that `port_returns` went up (or
  `port_fallbacks` is 0) before power cycling.

See also: [docs/menu.md](menu.md) (WiFi and DriveWire screens) and
[docs/debug-api.md](debug-api.md) (DriveWire counters: `replays`, `server_lost`,
`port_fallbacks`, `port_returns`, and the port trace).
