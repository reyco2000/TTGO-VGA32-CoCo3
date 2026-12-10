# DriveWire and FujiNet

The emulator talks **DriveWire** through an emulated **Becker port** (`$FF41` status,
`$FF42` data: the same virtual port MAME, XRoar and VCC use), and carries those bytes over
WiFi to a DriveWire server on your network. The CoCo boots HDB-DOS from the cartridge slot
and sees the server's disks as its own drives.

```
 CoCo 3 (HDB-DOS / NitrOS-9)                         your PC or server
 ┌──────────────────────────┐     WiFi, TCP 65504    ┌───────────────────────────┐
 │ DWRead / DWWrite         │ ─────────────────────▶ │ pyDriveWire, DW4, lwwire  │
 │ Becker port $FF41/$FF42  │ ◀───────────────────── │ or FujiNet-PC             │
 └──────────────────────────┘   board port 48504     └───────────────────────────┘
```

**Contents:** [What you need](#what-you-need) · [Setting it up](#setting-it-up) ·
[FujiNet](#fujinet) · [DriveWire replaces Disk BASIC](#drivewire-replaces-disk-basic) ·
[Recovering from a dropped connection](#recovering-from-a-dropped-connection) ·
[Single-connection servers](#single-connection-servers-and-the-fixed-local-port) ·
[Link status](#link-status-and-a-server-that-vanishes) ·
[The DriveWire screen](#the-drivewire-screen-f3-menu) · [Server notes](#server-notes)

## What you need

- **Network On** and a WiFi network (the F3 menu's Network tile, or `network.cfg` on the card; see the
  [README](../README.md#sd-card)).
- **A DriveWire server** on the same network, listening on TCP port 65504:
  [pyDriveWire](https://github.com/n6il/pyDriveWire), DW4, lwwire, or
  [FujiNet-PC](https://github.com/FujiNetWIFI/fujinet-firmware).
- **HDB-DOS for the CoCo 3 Becker port** in `/coco/roms/` on the SD card. Build it from
  [ToolShed](https://github.com/n6il/toolshed)'s `hdbdos` folder:

```
/coco/roms/hdbdw3bc3.rom    HDB-DOS 1.4, Becker port, CoCo 3, 8 KB        (dw_rom=standard)
/coco/roms/hdbdw3bc3t.rom   the same with a 2 s DriveWire timeout, 8 KB   (dw_rom=timeout, optional)
```

## Setting it up

The Becker port is the emulator-only DriveWire link: HDB-DOS (or NitrOS-9 built for the
Becker port) talks through `$FF41`/`$FF42`, and the board passes the bytes over WiFi to a
**DriveWire server on your LAN**: [pyDriveWire](https://github.com/n6il/pyDriveWire), DW4,
lwwire or FujiNet-PC, listening on TCP port 65504. The disks are then the server's. Add to
`network.cfg`:

```
network=on
ssid=MyHomeNetwork
password=my secret passphrase
drivewire=on
dw_host=192.168.1.20
dw_port=65504
dw_rom=standard
```

- `drivewire=on|off` (default off). The port is on only when this boot has `network=on`,
  `drivewire=on` and a `dw_host=`. It does not need a WiFi network yet: with no `ssid=`,
  HDB-DOS is still loaded and the port waits (`Waiting for WiFi`) until you join one from
  the WiFi screen.
- `dw_host=` the server's IPv4 address or name, up to 63 bytes (letters, digits, `.`, `-`).
- `dw_port=` 1 to 65535, default 65504.
- `dw_rom=standard|timeout` (default standard): which HDB-DOS goes in the cartridge slot.
  `standard` is `/coco/roms/hdbdw3bc3.rom`; `timeout` is `hdbdw3bc3t.rom`, the same HDB-DOS
  with a 2 s timeout in DWRead. **Standard waits for the server:** with the server down (at
  boot or mid-command) the CoCo sits in DWRead with interrupts masked and looks frozen, as
  on real hardware, and carries on by itself when the server answers. **Timeout** gives up
  after 2 s and reports an I/O error instead.

## FujiNet

[FujiNet](https://fujinet.online/) software on the CoCo (the CONFIG app, `fujinet-lib`
programs, the `N:` network device, TNFS and HTTP disk mounts, the clock) reaches the
FujiNet only through HDB-DOS's `DWRead`/`DWWrite` vectors, so to the CoCo the Becker port
looks the same as any other DriveWire link. FujiNet-PC, the FujiNet firmware built for a PC,
is a DriveWire server on port 65504, so the board connects to it exactly as to pyDriveWire.

1. Build FujiNet-PC for the CoCo from
   [fujinet-firmware](https://github.com/FujiNetWIFI/fujinet-firmware): `./build.sh -p COCO`.
   Apply the read-timeout patch below first.
2. Make sure FujiNet-PC's **Becker over IP** (BOIP) setting is on and listening on port 65504.
3. On the board, set `drivewire=on` and `dw_host=` to the PC running FujiNet-PC (Setup >
   Network > DriveWire), then restart.
4. HDB-DOS boots from the slot. Run FujiNet's CONFIG from it as on a real FujiNet.

**FujiNet-PC's default read timeout is too short for WiFi.** Its Becker-over-IP code waits
only 500 ms for each byte. TCP never loses a byte, it only delays one, and a WiFi
retransmission can take longer than that. When that happens the DriveWire stream goes out of
step (`Checksum error` in FujiNet-PC's log) and the CoCo hangs in `DWRead`. The one-line
patch [`tools/fujinet-pc-boip-timeout.patch`](../tools/fujinet-pc-boip-timeout.patch) raises
the wait to 5 s. Apply it to your `fujinet-firmware` checkout
(`git apply /path/to/fujinet-pc-boip-timeout.patch`) before `./build.sh -p COCO`. Using the
timeout HDB-DOS (`dw_rom=timeout`) also helps from the CoCo side: it gives up after 2 s with
an I/O error instead of hanging.

FujiNet-PC, like pyDriveWire, serves one connection at a time; see
[Single-connection servers](#single-connection-servers-and-the-fixed-local-port).

> FujiNet support comes from [TTGO-VGA32-COCO](https://github.com/reyco2000/TTGO-VGA32-COCO),
> whose DriveWire client this one follows. On this emulator, HDB-DOS with pyDriveWire is the
> tested path. FujiNet-PC uses the same link, but its CONFIG app has not been run on this
> board yet.

## DriveWire replaces Disk BASIC

**DriveWire on swaps Disk BASIC for HDB-DOS**: `disk11.rom` is not loaded, so the floppy
drives (`.dsk` through the WD1793) are not usable from BASIC; set `drivewire=off` to get them
back. If the HDB-DOS file is missing or not 8 KB, the boot says so on the serial port and
loads `disk11.rom` as usual. The boot's `ROMs loaded:` line names the cartridge ROM used.
The port is always there, the server may not be: with no server connected `$FF41` says
nothing is waiting and what the CoCo writes is kept and sent when the server connects (as
real Becker hardware and TTGO-VGA32-COCO, not MAME, whose port with no socket reads `$5A`
and lets HDB-DOS run on with junk).

## Recovering from a dropped connection

**When the board recovers by itself from a drop** (the server restarted, or was lost, below):
only with `dw_rom=standard`, only when the request in flight is one whole HDB-DOS disk read or
write (`OP_READEX`, `OP_WRITE`, or their re-tries; NitrOS-9's disk reads and writes are these
too), and only when the connection dropped before the server's first reply byte. The request
is then sent again on the next connection, and HDB-DOS carries on with no CoCo reset
(`replays=` on the serial counters line, `replays` in the debug API). It is kept until the
reply starts, so it goes again if that connection drops too, on up to 3 connections and while
it last went out less than 120 s ago. A write may so reach the server twice, which does no
harm (the same sector). In every other case (the timeout ROM, a drop after the reply started,
NitrOS-9 virtual-channel traffic, more bytes queued behind the request than its own, the
request older than 120 s, more than 512 bytes unanswered) nothing is sent again
(`replaySkipped=`, `replay_skipped`) and the standard HDB-DOS still needs a CoCo reset. A
CoCo reset keeps the connection: what the server still sends for the old request is thrown
away, and HDB-DOS's next command carries on. The connection is opened
again only if it fails or the server closes it.

## Single-connection servers and the fixed local port

**Single-connection servers** (pyDriveWire, FujiNet-PC) serve one connection at a time and
ignore a new one while they think the old one is still open. A power cycle, a flash or a
crash of the board sends no FIN, so the server keeps waiting on the dead connection. The
board therefore always connects from the same local port, 48504: its first SYN after the
power cycle names the dead connection, the server's TCP answers it with an ACK, the board
(which has no such connection) answers that with a RST, the server drops the dead connection
and goes back to accepting, and the board's SYN, sent again at once, connects. So a power
cycle of the board should need no pyDriveWire restart when the board gets the same IP and
reconnects from port 48504. The exceptions, which need one restart of the server:
- the first boot after flashing this over older firmware, which connected from a random port;
- a different DHCP address for the board (a new IP is a new connection to the server);
- the minutes after a WiFi drop, until the board is back on 48504 (below).

After the board closes a connection itself (WiFi lost), it keeps that connection's port for
at least 2 minutes (TCP's TIME_WAIT, longer while a FIN it could not send is retried), so the
reconnect goes from another port (serial: `dw: local port 48504 not usable`,
`portFallbacks=`, `port_fallbacks` in the debug API), and the server may still hold the old
connection. The board then goes back to 48504 by itself: once the port is free on the board,
at a moment when no request is waiting for a reply and the CoCo has been quiet for 2 s, with the
machine not paused (it looks at most every 10 s), it closes the connection properly and
reconnects from 48504 (`dw: local port 48504 free again`, `portReturns=`, `port_returns` in
the debug API). It needs a quiet CoCo: NitrOS-9 polling DriveWire all the time can keep it off
the fixed port. Before a power cycle, check that `port_returns` has gone up (or that
`port_fallbacks` is 0); on an ephemeral port a power cycle can hang the DriveWire boot as before. A restart from the menu closes the
connection properly first. On the server's PC, `net.ipv4.tcp_rfc1337 = 1` makes a reconnect
after a pyDriveWire restart take up to about 60 s (the PC's TIME_WAIT on the same port pair);
the default, 0, does not.

## Link status and a server that vanishes

The WiFi screen's panel has a `DriveWire` line: `Off`, `No host`, `Bad network.cfg`, `Waiting for WiFi`,
`Connecting host:port`, `Connected host:port`, `Server lost`, or `Failed (errno)` (`Failed
(DNS)` when the name does not resolve), with retries after 1, 2, 4, 8, 16, then every 30 s.
**A server that vanishes** (powered off, off the network) is noticed by TCP keepalive: about
11 s after its last packet the line shows `Server lost` once (serial: `dw: Server lost, retry
in 1 s`), then the usual `Failed (errno)` while the board retries as above (`lost=` on the
serial counters line, `server_lost` in the debug API). So an outage of the server or its
network longer than about 11 s drops the session even if the server comes back; a
one-connection server (pyDriveWire) that still holds the old connection then drops it when the
board reconnects from its fixed port, as after a power cycle. A disk request in flight is
sent again when the board reconnects, as above: the server must be back within 120 s of the
request, or of its last replay.

## The DriveWire screen (F3 menu)

**Network > DriveWire** (F3 menu) edits these keys: a panel with the link, the bytes to and
from the server and `Restart to apply` when the file differs from what this boot runs, then
the rows **DriveWire** (On / Off), **Server** (the host, or `none`), **Port** and **Restart
now** (asks Yes / No, then restarts the board). Each change is saved to `network.cfg` at once
(the toggle at once, host and port on Enter): only the key changed is written, every other
line kept as it is, the other DriveWire keys too; a bad host or port typed gives the reason
on the status line and saves nothing. A bad `dw_host=` or `dw_port=` typed into the file by
hand shows on its row as `bad: ` and its first 12 characters, until it is replaced there.
The new values apply after the restart. `dw_rom=` stays file-only. The DriveWire row shows
`On`, `Off`, `On (no host)`, `On (bad host)`, `On (bad port)` or `On (Network Off)`.

## Server notes

### pyDriveWire

**pyDriveWire over WiFi needs `dw server timeout 5`**: with a shorter timeout it drops the
status byte after a TCP retransmission (`cmdReadEx timeout getting crc` in its log).

See also: [docs/menu.md](menu.md) (the WiFi and DriveWire screens) and
[docs/debug-api.md](debug-api.md) (the DriveWire counters and the port trace).
