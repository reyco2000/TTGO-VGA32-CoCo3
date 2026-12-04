# CoCo 3 on the TTGO-VGA32

An emulator of the Tandy Color Computer 3 for the LilyGO TTGO-VGA32 board (ESP32-PICO-D4,
4 MB PSRAM). It drives a VGA monitor, a PS/2 keyboard and mouse, the board's audio jack and
an SD card. [MAME](https://www.mamedev.org/) is the reference: the CPU, GIME, PIAs, floppy
controller and hard disk are ported from MAME's sources and checked against it, then
rewritten in plain C++ small and fast enough for the ESP32.

## What it does

- **CoCo 3** with 512K or 2 MB of RAM, chosen in the F3 menu.
- **CPU:** MC6809, or HD6309 with native mode, chosen in the F3 menu.
- **Speed:** full speed at 60 frames a second, at both the normal 0.89 MHz and the fast
  1.79 MHz clock.
- **Video:** every GIME text and graphics mode and the CoCo 1/2 modes, 64 colours, an RGB
  or composite monitor with artifact colours, all on 640×480 VGA.
- **Floppy disks:** four drives of `.dsk` (JVC) images, read and write, through an emulated
  WD1793 (FD-502).
- **Hard disks:** two virtual hard disks of `.vhd` images (MAME's `coco_vhd`), as used by
  NitrOS-9.
- **DriveWire:** the Becker port at `$FF41/$FF42` (as MAME, XRoar and VCC have it) and a
  DriveWire TCP client over WiFi, with HDB-DOS in the cartridge slot.
- **ROM paks:** a `.ccc` or `.rom` cartridge of up to 128 KB in the slot, bank-switched past
  32 KB (MAME's `coco_pak` and `banked_16k`), started by BASIC as on a real CoCo.
- **Sound:** the 6-bit DAC and the 1-bit sound output, on GPIO25.
- **Input:**
  - a PS/2 keyboard mapped to the CoCo matrix, in English (US), Spanish (Latin America),
    Portuguese (Brazil ABNT2), French or Italian layout, with a Key Mapper to bind any PC key
    to a CoCo symbol, arrow or ALT/CTRL/CLEAR/F1/F2 key;
  - a PS/2 mouse as the right or left joystick;
  - the keyboard as a joystick (arrows, Right Ctrl and Right Alt fire), on the right or left
    stick, turned on in F3 > Setup > Key stick.

Software checked on the board: Disk Extended Color BASIC, OS-9 Level 2, NitrOS-9 6309
Level 2 from a hard disk, and games. See [docs/acceptance.md](docs/acceptance.md).

**Not emulated:** the cassette and serial ports, save states, real joysticks, the hi-res
joystick interface, and cartridges other than ROM paks (no Multi-Pak, so a pak and the disk
controller are never in at the same time).

## Hardware

| | |
|---|---|
| Board | LilyGO TTGO-VGA32 v1.4 (ESP32-PICO-D4, 240 MHz, 4 MB flash, 4 MB PSRAM) |
| Display | Any VGA monitor (640×480 at 60 Hz, 64 colours) |
| Keyboard, mouse | PS/2, on the board's two PS/2 ports |
| Sound | The board's audio jack (GPIO25) |
| Storage | microSD card, FAT |

## SD card

```
/coco/roms/coco3.rom    Color BASIC 3 / Extended BASIC, 32 KB  (required)
/coco/roms/disk11.rom   Disk BASIC 1.1, 8 KB                    (for disks)
/coco/roms/hdbdw3bc3.rom  HDB-DOS 1.4 for the CoCo 3 Becker port, 8 KB  (for DriveWire)
/coco/roms/hdbdw3bc3t.rom the same with a 2 s DriveWire timeout, 8 KB   (optional)
/coco/disks/            a good place for .dsk and .vhd images; new blank disks go here
/coco/carts/            a good place for ROM paks (.ccc, .rom); the cartridge browser opens here
/coco/network.cfg       the Network setting and the WiFi network (optional)
/coco/machine.cfg       the ROM pak in the slot, cart=<path> (optional; the menu writes it)
```

With no card, or one that is not FAT (FAT32), the emulator stops at boot on a screen with
a warning triangle and an SD card: insert a FAT card and restart. With the card but a
required ROM missing or the wrong size (`coco3.rom` always, `disk11.rom` unless a ROM pak
or the DriveWire HDB-DOS is in the slot), it stops on a screen with a ROM chip that lists
every such file (`disk11.rom (bad size)` for a wrong size): copy them into `/coco/roms/`
and restart. The serial port (115200) shows the same lines, each ROM's reason and the size
it should be, every 5 s.

`network.cfg` is plain text, a `key=value` a line, for example:

```
network=on
ssid=MyHomeNetwork
password=my secret passphrase
```

With `network=on` the board joins that network at boot (WPA2, or an open network with no
`password=` line or an empty one) and Setup > Network > WiFi shows `Connecting`, the IP address, or
`Failed (reason)`; it retries on its own. The SSID is up to 32 bytes, the password 8 to 63.
A value is everything after the first `=`, with spaces at both ends trimmed, so a password
can hold `=` but cannot start or end with a space. The Network row changes only the
`network=` line, the WiFi screen only `ssid=` and `password=`; other lines are kept. If only a cut-short `network.cfg.tmp` is on
the card (a save interrupted by a power cut), a save from the menu fails rather than lose
its lines: fix the file on a PC. The password is never printed on the serial port or shown
on the screen (except as you type it on the WiFi screen).

`debug=on|off` (default off) turns on the HTTP debug API; Setup > Network > Debug Server sets it. It
needs `network=on` and a WiFi connection. See [docs/debug-api.md](docs/debug-api.md): with it
you can read and write registers and memory, press keys, mount disks, take screenshots,
check the video registers and trace the DriveWire port from a PC, with curl or an MCP bridge.
`GET /api/video` returns the GIME video registers (`$FF90-$FF9F` as last written; the chip
itself cannot be read back), the palette, the monitor and artifact setting, the colour table
the VGA uses, and the mode and border of a few lines. A `VGA_STATS` build adds the VGA timing
counters: overruns, the worst lines, and core 0 load.

### DriveWire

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

**DriveWire on swaps Disk BASIC for HDB-DOS**: `disk11.rom` is not loaded, so the floppy
drives (`.dsk` through the WD1793) are not usable from BASIC; set `drivewire=off` to get them
back. If the HDB-DOS file is missing or not 8 KB, the boot says so on the serial port and
loads `disk11.rom` as usual. The boot's `ROMs loaded:` line names the cartridge ROM used.
The port is always there, the server may not be: with no server connected `$FF41` says
nothing is waiting and what the CoCo writes is kept and sent when the server connects (as
real Becker hardware and TTGO-VGA32-COCO, not MAME, whose port with no socket reads `$5A`
and lets HDB-DOS run on with junk).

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

**Setup > Network > DriveWire** (F3 menu) edits these keys: a panel with the link, the bytes to and
from the server and `Restart to apply` when the file differs from what this boot runs, then
the rows **DriveWire** (On / Off), **Server** (the host, or `none`), **Port** and **Restart
now** (asks Yes / No, then restarts the board). Each change is saved to `network.cfg` at once
(the toggle at once, host and port on Enter): only the key changed is written, every other
line kept as it is, the other DriveWire keys too; a bad host or port typed gives the reason
on the status line and saves nothing. A bad `dw_host=` or `dw_port=` typed into the file by
hand shows on its row as `bad: ` and its first 12 characters, until it is replaced there.
The new values apply after the restart. `dw_rom=` stays file-only. The DriveWire row shows
`On`, `Off`, `On (no host)`, `On (bad host)`, `On (bad port)` or `On (Network Off)`.

**pyDriveWire over WiFi needs `dw server timeout 5`**: with a shorter timeout it drops the
status byte after a TCP retransmission (`cmdReadEx timeout getting crc` in its log).

You supply the ROMs. The GIME character font is built in. The F3 menu can browse the
whole card, so images can sit in any folder.

### ROM paks

Menu > Cartridge picks a ROM pak for the slot. The pak is read at boot, so it is saved in
`/coco/machine.cfg` as `cart=/coco/carts/game.ccc` (a path from the card's root; the file's
other lines are kept) and takes the slot from the next boot:

- **It replaces Disk BASIC, and HDB-DOS on a DriveWire boot.** With a pak in the slot there
  is no disk controller (the CoCo 3 has one slot, as MAME's): the floppy drives can still be
  mounted from the menu, but the CoCo does not see them. The hard disks at `$FF80` and the
  Becker port at `$FF41/$FF42` stay as they are (MAME takes `$FF41/$FF42` before the
  cartridge). Unload gives back the normal choice at the next boot.
- **The kind of pak goes by the file's size.** Up to 32 KB is a plain pak (MAME's `coco_pak`):
  a file under 32 KB is repeated to fill 32 KB, and in the GIME's 32K-external ROM mode its
  second 16 KB shows at `$8000` and its first at `$C000`, as MAME maps it. From 32 KB to 128 KB
  it is a bank-switched pak (MAME's `banked_16k`): 16 KB at a time at `$C000` (and at `$8000`
  too in the 32K-external mode), the bank chosen by a write to `$FF40`, bank 0 after a reset.
  Empty files and files over 128 KB are refused. MAME picks the kind from its software list
  instead; the one difference known is *Mind-Roll*, a 32 KB pak that MAME runs as `banked_16k`:
  here it is a plain pak, and may not run.
- **BASIC starts it** as it does on a real CoCo: the pak ties the cartridge's CART line to the
  Q clock, which interrupts through PIA1's CB1 (the FIRQ that jumps to `$C000`). As in MAME the
  line moves a few times at each reset and at each write to `$FF20`-`$FF2F`, not on every clock.
- **At boot**, the pak comes ahead of `disk11.rom` and HDB-DOS. A pak that is missing, empty,
  over 128 KB or does not fit in memory is a `rom:` line on Serial and the boot goes on with
  the normal choice. The `ROMs loaded:` line names the pak (`cartridge game.ccc (ROM pak, 8192
  bytes, plain)`), and the debug API's `/api/bus` `cart_rom` too. The pak lives in PSRAM: 32 KB
  for a plain one, the file's size for a banked one of whole 16 KB banks, 128 KB otherwise.

## Keys

| Key | |
|---|---|
| F3 | Menu (the supervisor): disks, cartridge (ROM paks), setup (mouse and keyboard joysticks, perf overlay, and the Keyboard and Network menus), machine (RAM size, CPU, monitor, artifact colours), reset, debug (CPU and GIME state, memory, RAM dump to the card), about |
| F11 | Performance overlay |
| F12 | Reset (soft) |
| Ctrl+F12 | Hard reset (power cycle) |

The menu opens on eight tiles in a 4x2 grid (Disks, Cartridge, Setup, Machine; Reset, Debug,
About, Resume: the order of the supervisor of
[TTGO-VGA32-COCO](https://github.com/reyco2000/TTGO-VGA32-COCO), with Machine in its WiFi
place), drawn in the new Midnight style: a header with the CPU and RAM in use, badges for the
mounted drives, a running cartridge and the WiFi, and a status bar with the four drives. The
popups have the same style, and so do the lists (Setup, Machine, Keyboard, Network, Cartridge)
and the WiFi and DriveWire screens: icon rows with their values as switches, choices and
buttons, and a help line for the row under the cursor. Disks shows the drives as cards, and the
file list has type icons, the folder in a path chip and a badge after each mounted image. About,
the Key Mapper (its keyboard picture kept) and Debug (its dense pages kept) have the same window,
header and key bar. Arrows move
over the tiles and up and down the lists; Left/Right change a value; Enter opens or applies;
Esc goes back one level (on the tiles it closes); F3 closes from anywhere. Disks lists drives 0 and 1 and hard disks 0 and 1 (Enter opens the
file list, `.dsk` or `.vhd`, with PgUp/PgDn/Home/End), Eject and New blank disk. Memory and
CPU open a picker with the current choice marked; picking the other asks No/Yes and on Yes
hard-resets the CoCo with it. Machine's COMPOSITE-RGB Artifact row picks the artifact colours
(Off, A, B); changing Monitor sets it to what that monitor shows.

Setup has five rows: Mouse stick, Key stick, Keyboard, Perf overlay and Network. Mouse stick
picks the joystick the mouse moves (Right or Left). Key stick turns the keyboard joystick Off or
puts it on the Right or Left stick: the arrows move it (back to centre on release), Right Ctrl
is fire 1 and Right Alt fire 2, and while it is on those keys reach only the stick, not the
CoCo (Left Alt is still ALT). It is saved as `kjoy=` in `/coco/keyboard.cfg`. The two can share
a stick: it follows whichever moved last, and both press its buttons. On a non-US layout Right
Alt is AltGr, and holding it as fire 2 can change what other keys type. Keyboard and Network open
menus of their own (Esc comes back to their row); Setup's row shows a summary of each
(`Symbol, English (US)`; for Network what runs: `On 192.168.8.190` when connected,
`On (connecting)`, `On` or `Off`, then ` (restart)` when the saved setting differs).

- **Setup > Keyboard**: Keyboard Mode (Symbol or Positional), Keyboard Language and Key
  Mapper. Key Mapper shows the CoCo 3 keyboard: Enter on a key binds a PC key to it (Delete
  clears, Esc cancels), T tests what keys type, C clears all; bindings are saved on the card.
  Keyboard Language picks the PC keyboard's layout (Symbol mode; Positional mode always uses
  US positions). The language and the bindings are kept in `/coco/keyboard.cfg` on the card.
- **Setup > Network**: Network (Off/On), WiFi, DriveWire and Debug Server. Network is kept in
  `/coco/network.cfg` and picks the memory layout at the next boot (`On (restart)` means
  saved, not yet in use; restart the board to apply it). With Network On the WiFi row shows
  the station's state (`Off`, `No SSID`, `Connecting`, the IP, `Failed (201)` with the reason
  code, `Failed (retry)`, `Disconnected`, or `Not started` if WiFi could not be brought up).
  Enter on it opens the WiFi screen: a status panel (state, SSID, IP, DriveWire) and Config
  WiFi (scan, pick a network, type its password; `Other network...` asks for the name first;
  R rescans), Connect (the saved network), Stop / Disconnect (until Connect or the next boot)
  and Forget Credentials (asks first). A picked network is saved to `network.cfg`; if that
  fails it is joined anyway for this boot and the panel says `Not saved: <reason>`. With
  Network Off the screen only says `Set Network On and restart`. Typing uses the keyboard
  language. DriveWire opens the DriveWire screen (above), and Debug Server turns the debug
  API on or off.

Cartridge has three rows. Cartridge shows the pak saved for the next boot (`None` for none),
with ` (restart)` when that is not the one running, or ` (not loaded)` when this boot could
not load it (the boot's `rom:` line says why). Load cartridge... opens the file list on
`/coco/carts/` (the card's root if there is no such folder), listing `.ccc` and `.rom` files;
Unload cartridge empties the slot. Either asks Restart now? with the pak's name and size: No
saves it for the next boot, Yes saves it and restarts the board (which loads the new slot),
Esc drops the change. Going back to the pak that runs is saved with no question.

Reset asks Soft reset, Hard reset or Cancel. Mounts and the other settings are not saved across power cycles.

Debug has three pages, Left/Right between them (Esc back to the tiles), the machine held
paused as everywhere in the menu:

- **CPU / GIME Status**: the registers (PC S U X Y A B DP CC, and W V MD on the HD6309), the
  CPU cycles, $FF90-$FF9F, the MMU (on/off and the task), the video mode, resolution and
  vertical offset, and both MMU tasks' registers. Enter prints the same lines and the palette
  to Serial; moving between pages never does.
- **Memory Hex Dump**: 128 bytes as the CPU sees them (the MMU applied), 8 rows of 16.
  0-9 and A-F roll a digit into the address from the right, Up/Down move 128 bytes, Enter
  prints the window to Serial. The I/O page $FF00-$FFDF shows `--`: reading it would act on
  the PIAs, the disk controller, the Becker port and the GIME's interrupt flags (the debug
  API's `/api/mem` does read it, with those effects). $FFE0-$FFFF show the ROM vectors.
- **Dump RAM to SD**: Enter writes two hex-text files to `/coco/dumps/` on the card,
  `DUMPnnn-CPU.txt` (the CPU's 64K as on the Memory page) and `DUMPnnn-RAM.txt` (all of the
  RAM, 512K or 2 MB, by physical address), nnn the first number with neither file there. Each
  line is `AAAAA: 16 bytes |ASCII|` (a 4-digit address for the CPU file, 5 for 512K, 6 for
  2 MB). A bar shows the progress (2 MB is about 10 MB of text); Esc cancels. A file is
  written as `.tmp` and renamed when whole, so a failed write leaves no half file. Every
  cancel (Esc, F3, or a soft or hard reset from the menu, the debug API or Ctrl+F12) removes
  the file being written and the finished CPU file too: the card never keeps half a dump.
  The page then says "Cancelled." or "Cancelled: machine reset". If the card has no `/coco`
  or `/coco/dumps` folder, the first save creates it.

## Building

The project is built with [PlatformIO](https://platformio.org/). It uses the Arduino
framework, `espressif32@6.4.0` and FabGL 1.0.9.

```sh
pio run -e ttgo -t upload                          # build and flash the board
PLATFORMIO_BUILD_FLAGS="-DVGA_STATS" pio run -e ttgo -t upload   # with timing counters on serial
COCO_ROMS=/path/to/roms pio test -e native         # host tests (about 800)
```

Host tests that need real ROMs read them from `COCO_ROMS`; without it they are skipped.
The serial console runs at 115200 baud. With `VGA_STATS` it prints frame, video, audio,
disk and stack counters every second.

## How it is built

The short version is below; [docs/architecture.md](docs/architecture.md) has the full one.

- **Core 1** runs only the emulation, one scanline at a time, 262 lines a frame.
- **Core 0** runs everything else:
  - the VGA scanline interrupt;
  - audio;
  - PS/2;
  - the SD card;
  - the menu.
- **Memory:**
  - the hot code is in IRAM;
  - the CoCo RAM is in PSRAM, except, with Network Off (the default), the 64K the power-on
    map uses, which is internal so the VGA interrupt reads the screen fast (the ROM is in
    PSRAM in both layouts);
    Network On puts all of it in PSRAM to leave the internal RAM for WiFi. The setting is
    read at boot.

| Folder | |
|---|---|
| `src/emu/` | The machine, free of Arduino and ESP headers: 6809/6309 CPU, GIME, PIAs, memory and MMU, renderer, WD1793, JVC disks, VHD, keyboard, audio ring |
| `src/platform/` | The ESP32 side: VGA output, audio, PS/2 input, SD disk service, menu, task setup |
| `test/` | Unity host tests, one folder per unit |
| `tools/mame6309/` | Scripts that record HD6309 reference traces from MAME's `coco3h` |

## Documentation

| | |
|---|---|
| [docs/architecture.md](docs/architecture.md) | How the project is built: the two halves of the code, tasks and cores, a frame, memory, boot, build |
| [docs/gime.md](docs/gime.md) | The GIME: registers, MMU, video modes, timing, renderer optimisations, and how it maps onto the board |
| [docs/video.md](docs/video.md) | The video path from core 1 to the VGA pins, overlays, screenshots, and every FabGL call |
| [docs/menu.md](docs/menu.md) | How the F3 menu works: where it runs, keys, model and actions, painting, saved settings |
| [docs/coco3-audio.md](docs/coco3-audio.md) | The sound path from the PIAs to the DAC, and the fixes that made it clean |
| [docs/hard-disk.md](docs/hard-disk.md) | The virtual hard disk: registers, and how it differs from MAME |
| [docs/cpu6309.md](docs/cpu6309.md) | The HD6309: what comes from MAME, how one interpreter runs both CPUs, where it differs |
| [docs/perf.md](docs/perf.md) | Timing budgets, measurements and what they cost |
| [docs/acceptance.md](docs/acceptance.md) | Acceptance results on the real board |

## ⚠️ Vibe Coding Alert

Full transparency: this project was built by an ESP32 hobbyist working with AI coding assistants, not a professional embedded/C++ developer. If you're an experienced embedded engineer, you might look at this codebase and wince. That's okay.

The goal here was to scratch an itch — get a CoCo 3 emulator, ported from MAME, running on cheap VGA32 hardware — and learn along the way. The code works, but it's likely missing patterns, optimizations, or elegance that only years of embedded/C++ experience can provide.

This is where you come in. If you see something that makes you cringe, please consider contributing rather than just closing the tab. This is open source specifically because human expertise is irreplaceable. Whether it's refactoring, better error handling, cycle-accuracy fixes, or architectural guidance — PRs and issues are welcome.

Think of it as a chance to mentor an AI-assisted developer through code review. We all benefit when experienced developers share their knowledge.

## Credits

- **Reinaldo Torres / CoCo Byte Club** — ESP32 port and hardware design — [reyco2000@cocobyte.club](mailto:reyco2000@cocobyte.club)
- **The [MAME](https://www.mamedev.org/) team** — the reference this emulator is ported from: the CoCo 3, GIME, 6809/6309, PIA, floppy and hard disk sources (Nathan Woods, Aaron Giles, Olivier Galibert, Dirk Best and others)
- **Ciaran Anscomb** — [XRoar](http://www.6809.org.uk/xroar/) CoCo/Dragon emulator (the GIME font)
- **Claude Code (Anthropic)** — co-development of the ESP32 port
- **Fabrizio Di Vittorio** — [FabGL](http://www.fabgl.com/) VGA / PS/2 library

## License

The firmware as a whole is distributed under **GPL-3.0-or-later**: see [COPYING.GPL](COPYING.GPL).

- Code ported from MAME keeps MAME's BSD-3-Clause licence and copyright-holder lines.
- The project's own files are BSD-3-Clause; see [LICENSE](LICENSE).
- The GIME font in `src/emu/font_gime.*` comes from XRoar and is GPL-3.0-or-later.
