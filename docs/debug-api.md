# Debug HTTP API

The board can serve a small HTTP/JSON API on port 80. You can read and write the CoCo's
registers and memory, pause it, reset it, press keys, mount disks, take a screenshot, read
the GIME's video registers, palette and the VGA timing counters (`/api/video`), and read a
trace of the DriveWire (Becker) port. It uses the routes and field names of
[TTGO-VGA32-COCO](https://github.com/reyco2000/TTGO-VGA32-COCO), so its MCP bridge works
here too. The code is `src/platform/debug_server.cpp`.

There is no authentication and no TLS. Use it only on a trusted LAN.

## Turning it on

F3 → Network → Debug Server (the last row of the Network menu). Left/Right or Enter
changes it. The choice is saved as `debug=on` or `debug=off` in `/coco/network.cfg`. Turning
Network Off in the menu also saves `debug=off`; turning it On again does not bring it back.

It needs Network On and a WiFi connection. The row shows:

| Row | Meaning |
|---|---|
| `Off` | not wanted |
| `On (Network Off)` | saved, but Network is Off, so nothing runs |
| `On (no WiFi)` | waiting for WiFi |
| `On (failed)` | the server could not start (no memory) |
| `http://<ip>` | running; use this address |

The server takes one connection at a time (a new client replaces an idle one, and up to three
more wait to be accepted). While on it costs about 8 KB of internal RAM; about 22 KB stays
free. Off, it costs nothing.

## Routes

Replies are JSON. Numbers in the query or the form body can be decimal or `0x` hex. POST
arguments can go in the query string or in a form body. In the examples, `$H` is the board:

```
H=http://192.168.8.190
```

Every error is JSON, `{"error":"..."}`, with HTTP 400 (bad argument), 404 (unknown route or
wrong method), 500 (the board could not build the reply: "reply too big", "pixel layout not
known", "cannot read network.cfg", "no memory for the copy"), 503 (key queue full, or "reset
in progress": see `/api/reset`) or 504 (core 1 did not answer in 1 s, or a reset not done in
2 s).

In a `VGA_STATS` build each request also writes one line on Serial, such as
`debug: GET /api/status 200 12 ms`.

### GET /api/status

Machine, CPU, pause state, firmware, heap, speed.

```
curl $H/api/status
```

Fields: `machine_type` (4), `machine` ("CoCo 3"), `cpu` ("6809"/"6309"), `coco3_ram_kb`,
`paused`, `firmware`, `build` ("standalone", or "bootloader" for the ESP32_Bootloader build:
see [esp32-bootloader.md](esp32-bootloader.md)), `api`, TTGO's bus summary (`bus_mode` "Off"/"External", `bus_link`,
`cart_rom`, `bus_to_coco`, `bus_from_coco`: the same values as `/api/bus`'s `mode_name`,
`link`, `cart_rom`, `to_coco` and `from_coco`), `int_free`, `int_min`, `int_largest`, `int8_free`, `int8_min`,
`int8_largest`, `fps`, `srv_stack_free`, `osd_state` (1 while the menu is open), `key_joy`
(Setup > Key stick: "off", "right" or "left"), `joy` (both sticks as the CoCo reads them:
`axis` RX, RY, LX, LY, 0..63 with 31 centre, and `buttons`, bit 0 right fire 1, bit 1 left fire
1, bit 2 right fire 2, bit 3 left fire 2), `serial` (the bitbanger port, [serial.md](serial.md):
`port` "off"/"on", `dest` "console"/"file"/"both" (the Output row), `mode` "printer"/"terminal",
`baud`, and since boot `tx` bytes the CoCo sent, `rx` bytes it was sent, `ferr` framing errors
in what it sent, `tx_drops` bytes it sent that found the ring full, `rx_drops` console bytes
that found the ring full; and the print to file: `job` true from a job's first byte to its end
(5 s with no byte), `file` the file now or the last one (`PRINT001.TXT`, "" before the first),
`file_bytes` written to it, `file_drops` bytes dropped since boot (the 4 KB buffer full, 999
files, or a card error), `file_state` "idle", "scanning" (a job reading the folder; `file` is
still the last job's), "opening", "open" (`file` is the job's), "full" (the last job found 999
files) or "error" (the last job had a card error); "full" stays until a job finds a free
number, "error" until a file opens, and both clear when Output or Port changes).

### GET /api/log

The firmware's last log lines, plain text, oldest first: a 4 KB ring in PSRAM that every log
line goes into. With the serial port's output on the console (serial.cfg `port=on` and
`dest=console` or `both`) the lines no longer go out on the USB console, so this is where to
read them.

```
curl $H/api/log
```

### POST /api/pause, POST /api/resume

```
curl -X POST $H/api/pause
curl -X POST $H/api/resume
```

Reply: `{"paused":true}`. Sound is muted while paused. The API's pause and the menu's pause
are separate holds. Closing the menu does not undo an API pause, and `/api/resume` while the
menu is open leaves the machine paused.

### GET /api/registers, POST /api/registers

```
curl $H/api/registers
curl -X POST "$H/api/registers?pc=0x2600&a=0x55"
```

Reply: `a b d x y u s pc dp cc`, `flags` (e f h i n z v c), `cpu`, `cycles`, and on a 6309
`e f w v md native`. A POST sets any of `a b d x y u s pc dp cc` (and `e f w v md` on a
6309; on a 6809 that is a 400). A value too big for its register is a 400 (TTGO truncates).

### GET /api/mem, POST /api/mem

```
curl "$H/api/mem?addr=0xC000&len=16"
curl "$H/api/mem?addr=0x10000&len=16&space=phys"
curl -X POST "$H/api/mem?addr=0x2600&data=8e2600"
```

`space=cpu` (default) goes through the MMU and the I/O page; `space=phys` is the raw RAM
(addresses up to 512 KB or 2 MB). `len` is 1 to 4096. `data` is hex, up to 4096 bytes. Reply
to a read: `addr len space data`; to a write: `addr written`.

A `space=cpu` read at `$FF00` and above has side effects, as a CPU read would.

### POST /api/inject

Write code and optionally set PC and resume.

```
curl -X POST "$H/api/inject?addr=0x2600&data=20FE&pc=0x2600&resume=1"
```

Reply: `addr written pc_set resumed`. `resumed` is whether the machine runs now: with the
menu open it stays paused, and `resumed` is false.

### POST /api/reset

```
curl -X POST $H/api/reset              # soft reset
curl -X POST "$H/api/reset?hard=1"     # hard reset
```

Reply: `{"reset":true,"hard":false}`. It works while paused and is done when the reply comes.
A hard reset clears the RAM first, paced so the picture keeps its PSRAM time, with the CPU
held: about 0.15 s at 512 KB and 0.6 to 0.8 s at 2 MB, paused or running. The reply waits
for that (up to 2 s, then 504), so memory, register and inject writes after it stay.

A reset (soft or hard, by any route) while the menu's Debug > Dump page is writing a dump
cancels that dump and removes its files, the finished CPU file included; the page shows
"Cancelled: machine reset".

While a reset is under way (asked for from the menu, say, or a 504 reply's), `POST
/api/mem`, `POST /api/registers` and `POST /api/inject` answer 503 `{"error":"reset in
progress"}` and change nothing. Reads still answer, with RAM part cleared.

### GET /api/machine, POST /api/machine

```
curl $H/api/machine
curl -X POST "$H/api/machine?type=4&cpu=6309&ram=2048"
```

CoCo 3 only, so `type` must be 4. `cpu` is 6809 or 6309, `ram` is 512 or 2048 (KB). A change
does a hard reset in place, not a reboot, and the reply says `"rebooting":false`. As with
`/api/reset?hard=1`, the reply comes once the RAM is clear.

### GET /api/nvram

```
curl $H/api/nvram
```

Returns the keys of `/coco/network.cfg` as a JSON object. The password is only `"set"` or
`""`. (TTGO dumps its NVS here.)

### GET /api/screenshot.png

```
curl -o shot.png $H/api/screenshot.png
```

A 640x240, 8-bit indexed PNG, about 158 KB, about 7 s over WiFi. `?fb=1` is accepted and
gives the same picture. The menu overlay is not captured.

The CoCo is paused only while the frame is drawn (tens of ms). In 2 MB mode, when PSRAM runs
short, it stays paused for the whole transfer, up to about 35 s. Do not use it while a game
needs to keep running in that mode.

### POST /api/key

```
curl -X POST "$H/api/key?hid=0x04"              # press A
curl -X POST "$H/api/key?hid=0x1E&shift=1"      # shift-1
curl -X POST "$H/api/key?toggle=1"              # F3: open or close the menu
```

`hid` is the USB HID keyboard usage (letters, digits, F1-F12, arrows, keypad, ...). The key
goes where a PS/2 key would: the CoCo keyboard when the menu is shut, the menu when it is
open. `shift=1` and `ctrl=1` are extras. `toggle=1` replies once the menu has opened or shut,
with `osd_state`. Reply: `{"ok":true,"hid":4}`.

- Keys sent while the API holds the pause (and the menu is shut) are kept: they wait in the
  queue, in order, and reach the CoCo once `/api/resume` lets it run. A key already down when
  the pause starts stays down until then. F3, F11 and F12 (the board's own keys) are not held
  back, but they wait behind any CoCo key queued before them, so a `toggle=1` sent then
  replies with the menu still shut (`osd_state:0`). That queued F3 still fires after the
  resume, once the keys before it are typed, and the menu opens then; a client that read
  `osd_state:0` must not send more keys into it by mistake.
- A physical F3 on the keyboard during an API pause opens the menu: an injected key already
  down is cancelled (the CoCo never sees it), and the keys still waiting go to the menu.
- The screenshot's own short API pause and a server stop hold and release the keys the same
  way `/api/resume` does.
- Keypad `+ - * /` (HID 0x57, 0x56, 0x55, 0x54) are the way to type those symbols.
- The queue is 8 deep, plus the key being typed; a full queue is a 503 (`key queue full`,
  with `paused: the keys go on resume` during a pause). No key is dropped without that reply.

### GET /api/disk, POST /api/disk

```
curl $H/api/disk
curl -X POST "$H/api/disk?op=mount&drive=0&path=/coco/disks/GAME.DSK"
curl -X POST "$H/api/disk?op=mount&drive=hd0&path=/coco/disks/HD.VHD"
curl -X POST "$H/api/disk?op=eject&drive=0"
curl -X POST "$H/api/disk?op=flush"
```

Floppy drives are 0 and 1, the only floppies. `drive=2` is `hd0` and `drive=3` is `hd1`, the
hard disks, not floppy drives 2 and 3 (TTGO's rule: floppy count + N; the docstring of TTGO's
MCP bridge says floppies 0-3, which is not so here). A `.DSK` sent to drive 2 mounts as
`hd0`. Paths are from the card root, such as `/coco/disks/NAME.DSK` (a leading `/sdcard` is
dropped). `flush` writes every drive's pending changes. Mounts are not remembered across a
power cycle.

GET reply: `drives` (drive, mounted, and when mounted path, bytes, read_only, dirty),
`hd_enabled`, `hard_disks` (same, with `"hd0"`, `"hd1"`). POST reply: `ok op drive`.

### GET /api/bus, POST /api/bus

DriveWire settings and counters.

```
curl $H/api/bus
curl -X POST "$H/api/bus?mode=1&host=192.168.8.137&port=65504&rom_to=0"
curl -X POST "$H/api/bus?mode=0"
```

`mode` 0 is Off, 1 is External. `host` and `port` are optional (they keep the saved value);
`rom_to=1` picks the 2 s timeout ROM. It writes `network.cfg`, closes DriveWire cleanly and
reboots the board, as TTGO does. Reply: `{"rebooting":true,"mode":1}`.

GET fields: `mode mode_name host port rom_timeout cart_rom link link_up` and the counters
`to_coco from_coco connects max_reply_ms server_lost to_server from_server underruns tx_dropped
resyncs resync_discarded replays replay_overflows replay_skipped port_fallbacks
port_returns`. `replays` counts the
requests the server had not answered when the connection dropped, sent again on a new
connection: only one whole HDB-DOS disk request (READEX or WRITE), only with the standard
ROM, never after the reply has started or a CoCo reset, on up to 3 connections and within
120 s (README, DriveWire). `port_fallbacks` counts the connection tries that went from an
ephemeral port because the board's fixed local port (48504) was still in use on the board
(its own TIME_WAIT after a close it started, or a FIN_WAIT after a WiFi loss, README). `port_returns` counts the times the
link, on an ephemeral port, was closed at an idle moment to reconnect from 48504 once it was
free again; each adds 1 to `connects` and shows `Connecting` for a moment (not a drop). `replay_skipped` counts the unanswered copies not sent again (not
one whole request, the timeout ROM, too old, too many tries). `replay_overflows` counts the
times more than 512 bytes went unanswered, so nothing was kept to send again. `server_lost` counts the connections dropped because the server
vanished (powered off, off the network): TCP keepalive probes it after 5 s with nothing
received, and the link goes to `Server lost` about 11 s after the server's last packet,
whether the CoCo was idle or waiting on a reply. `Server lost` shows once (serial: `dw: Server
lost, retry in 1 s`), then the usual `Failed (errno)` while the board retries. `cart_rom` is
the cartridge ROM loaded at boot, as on TTGO: the HDB-DOS file with DriveWire on,
`disk11.rom` otherwise, or the ROM pak's file name when one is in the slot (Task 55,
README "ROM paks").

### GET /api/becker

The byte trace of the Becker port, for finding DriveWire problems.

```
curl $H/api/becker
curl "$H/api/becker?clear=1"      # read, then empty the rings
```

Fields:

- `link`: the DriveWire state. `trace`: whether the rings are running.
- `counters`: the same counters as `/api/bus`.
- `port.events`: what the CoCo did at `$FF41/$FF42`, as `[stamp, kind, byte]`. `kind` is
  `"s"` (status read), `"r"` (data read), `"e"` (data read with nothing waiting) or `"w"`
  (write). The byte is decimal. `stamp` = `(frame << 16) | scanline`, which wraps after
  65536 frames (about 18 min).
- `net.events`: what the TCP client did, as `[us, kind, len, hex]`. `us` is the time in
  microseconds, `kind` is `"recv"`, `"send"`, `"conn"`, `"close"` or `"replay"` (the
  unanswered request sent again first on a new connection), `hex` is the first 8 bytes. In a `close` event, `len` is the errno.
- `port.lost`, `net.lost`: entries that fell off a ring.

The rings hold 2048 port and 256 net events, in PSRAM. They run only while the server is on
with DriveWire enabled.

- The copy is taken without pausing the CoCo. Once a ring has wrapped, its oldest entries may
  tear.
- With `clear=1`, events pushed between the copy and the clear are dropped.
- A recv drained after a CoCo reset shows as a recv but never reaches the CoCo.

### GET /api/video

The GIME's video state, the colours, and (in a `VGA_STATS` build) the VGA callback's counters.
The GIME's registers are write-only and a read at `$FF00+` acts on the chips, so this is the
way to see them.

```
curl $H/api/video
```

Fields:

- `gime`: the shadow of `$FF90-$FF9F`, what was last written, as 32 hex digits.
- `palette`: `$FFB0-$FFBF`, 16 values 0-63.
- `legacy`: FF90 bit 7 as latched for the frame (VDG-compatible video).
- `monitor`: `"RGB"` or `"Composite"`. `artifact`: 0 off, 1 phase A, 2 phase B.
- `lut`: the 64 device pixels the picture is drawn with, one per 6-bit GIME colour, as 128 hex
  digits. Bits 0-1 are red, 2-3 green, 4-5 blue (FabGL's RGB222), 6-7 the sync levels. On a
  composite monitor several GIME colours share a pixel: 46 distinct, see `docs/gime.md`.
- `lines`: the front buffer's state of lines 0, 22, 23, 120, 222, 223 and 239: `line`,
  `addr` (physical, before the FF9F offset), `ff98`, `ff99`, `ff9a` (the border as a 6-bit
  colour), `ff9f`, `border` (the whole line is border), `cocoCompat`, `vdgMode`, `bank`, and
  `borderPixel`, the `lut` pixel of `ff9a & 0x3F` that the border is drawn with.
- `stats`: `null` without `VGA_STATS`. Otherwise the last completed second of counters, the
  ones the serial `vga ...` lines print each second: `seq` (seconds counted since boot), `ms`
  (`millis()` when it closed), `ageMs`, `core`, `calls`, `avgCycles`, `maxCallback`, `late`,
  `overrun`, `cacheOff`, `core0Pct`, `entryHist` (16 bins of the entry delay, the serial
  `entryDescs` with the zeros), `worstLines` (the 10 lines with the most cycles from callback
  entry to the line's end, as `[line, cycles]`, worst first), `firstDone`/`firstDoneLine`
  and `secondDone`/`secondDoneLine` (the worst even and odd line), and `lateLine` (-1 with no
  late one in that second), `lateEntryDescs`, `lateDescs`, `lateCycles`. Also `null` in the
  first second after boot, before one has completed. Then the diagnostic fields below (Task
  56c).

Reading it does not pause the CoCo and does not clear the serial counters.

- The GIME shadow and the palette come from core 1 between frames, through the same request
  slot as `/api/registers` (504 if it does not answer in 1 s).
- `lines` is read from the front buffer with no pause. Core 1 may publish the next frame and
  start writing over it meanwhile, so lines from two frames, or a half-rewritten line, can
  show. The picture tolerates the same thing. `lut` can mix two monitors if the menu changes
  the monitor during the read.
- `stats` is the second the serial printer last closed, not a live count. Two reads less than
  a second apart can return the same `seq`.

#### Example: what mode is on screen

NitrOS-9 gshell, read on the board. Fields not shown are cut:

```
curl -s $H/api/video | jq '{gime, palette, legacy, monitor, l: .lines[2]}'
{
  "gime": "6c000900090000008035200000ec0000",
  "palette": [0, 16, 32, 48, 22, 52, 41, 62, 48, 10, 0, 34, 22, 52, 41, 62],
  "legacy": false,
  "monitor": "RGB",
  "l": {"line": 23, "addr": 483328, "ff98": 128, "ff99": 53, "ff9a": 32, "border": false}
}
```

The `gime` string is two hex digits per register from `$FF90`: `$FF98` is bytes 8 (`80`) and
`$FF99` is byte 9 (`35`). Decoded as MAME's `gime.cpp` does:

| Register | Value | Meaning |
|---|---|---|
| FF98 | `$80` | bit 7: graphics (not text); bits 0-2: 1 line per row |
| FF99 | `$35` | bits 5-6 `01`: 200 lines (top border 23, as on the board); bits 2-4 `101`: 80 bytes a row; bits 0-1 `01`: 4 colours → 320x200x4 |
| FF9A | 32 | border colour, the same GIME colour as palette 2, the background |
| palette | 0, 16, 32, 48 | the 4 colours in use: on composite a black-to-white grey ramp |

`border` per line and `borderPixel` show where the top and bottom border are and what they
are drawn with. `lut[ff9a]` gives the device pixel; on a composite monitor compare it with the
`lut` entries of the palette colours to see whether two colours share a pixel.

In a `VGA_STATS` build, `stats.overrun` (callbacks over 28000 cycles a second) and
`stats.worstLines` say whether the screen is near the limit that shows as flicker:

```
curl -s $H/api/video | jq '.stats | {overrun, maxCallback, avgCycles, core0Pct, worstLines}'
```

The diagnostic fields in `stats` (`VGA_STATS` only):

- `exp`: the experiment switch (`POST /api/video`) when the second closed.
- `lineCost`: the 10 lines with the largest render cost of their own, as `[line, fetch,
  pixel]` in CPU cycles (240 MHz), worst first, both from the same sample. `fetch` is the
  first touch of the bytes the line reads from video RAM (a byte in each 32-byte cache line),
  or with `exp=1` their copy into internal RAM. `pixel` is `renderLine` after that (with
  `exp=3`, a solid fill). The overlay, the halfword swap and the stats are not in either.
  Each half saturates at 65535.
- `core1BusyPct` and `core1BusyLines`: how often core 1 was inside `runFrame` when the
  callback for a line was entered, over all lines and per 8-line band (30 bands, lines 0-7
  first), in percent. -1 is a band with no line drawn in that second. Core 1 sets a flag just
  before `runFrame` and clears it just after; the services, a hard reset's RAM clear and the
  pacer's wait count as not busy.
- `ints`: core 0's interrupts as Xtensa bit masks, hex. `enable` is INTENABLE, read by the
  task that closes the second, and `aboveL1` the enabled ones above level 1, the only ones that
  can preempt the callback (a level-1 interrupt). `entryAnd` and `entryOr` are the INTERRUPT
  (pending) register at callback entry, ANDed and ORed over the second: the callback's own
  bit is in `entryAnd`. `exitOr` is the pending register at callback exit, ORed. `newPending`
  counts callbacks that ended with a bit pending that was not pending at their entry, that is
  an interrupt the callback held back.

### POST /api/video (VGA_STATS only, diagnostic)

Sets the VGA callback's experiment switch, to separate where a slow line's time goes. It is
off (0) at boot and stays as set until the next POST or reboot. The plain build has no such
route (404).

```
curl -X POST "$H/api/video?exp=1"
{"exp":1}
```

- `exp=0`: normal. The callback touches the line's bytes first (timed as `fetch`), then
  renders from the cache (`pixel`).
- `exp=1`: the line's bytes are copied into an internal-RAM buffer (`fetch`), and the line is
  rendered from that buffer (`pixel`). `pixel` is then the render cost without PSRAM. The
  first `exp=1` takes about 1.3 KB of internal heap, kept until reboot; 500 if it is not there.
- `exp=2`: as 0, with interrupt levels 2 and 3 also masked on core 0 from callback entry to the
  second line's end (the callback runs at level 1, so level-1 interrupts are already held off).
  Level 4 and up (the interrupt watchdog) still run. It holds those levels off for at most one
  callback, about 125 us.
- `exp=3`: the line's bytes are touched (`fetch`), then the line is filled with its border
  colour (`pixel`). The picture shows solid bands. `fetch` is then the fetch cost alone.
- Anything else is 400.

The picture is normal with 0, 1 and 2. A `stats` read covers the second that closed last, so
wait two seconds after a switch before reading.

## Differences from TTGO

- CoCo 3 only. `POST /api/machine` changes `cpu` and `ram` with a hard reset, not a reboot.
- `/api/key` reaches the CoCo keyboard when the menu is shut, and the menu when it is open.
  During an API pause the CoCo's keys wait in the queue until the resume.
- The core-1 routes (registers, memory, inject) answer with the menu open. TTGO gives 504.
  The menu's Debug screen reads the machine through the same request slot (Task 54); a request
  that finds the slot taken, as can happen during a RAM dump to the card, gets 504 at once.
- A reset while paused takes effect at once, and a hard reset replies once the RAM is clear.
- `/api/nvram` returns `network.cfg`, not NVS.
- Disks: two floppies, `hd0`/`hd1` (also `drive=2`/`drive=3`, never floppies 2 and 3), mounts
  not remembered at boot.
- `/api/becker`, `/api/video` and `/api/log` are new.

## MCP bridge

TTGO's `mcp-bridge/coco_mcp_bridge.py` works unchanged:

```
claude mcp add coco3-debug \
  --env COCO_DEBUG_HOST=http://192.168.8.190 \
  -- python /path/to/TTGO-VGA32-COCO/mcp-bridge/coco_mcp_bridge.py
```

It needs `mcp>=1.2,<2`. mcp 2.x renamed FastMCP and the bridge then fails at import.

## Example: the DriveWire LOADM hang

A `LOADM` over DriveWire hung. The trace showed the CoCo's checksum reaching the server about
140 ms late, which is one WiFi TCP retransmission. The server (pyDriveWire, "cmdReadEx timeout getting crc") had
already given up waiting for the checksum, so it never sent the status byte, and HDB-DOS
waited for it. The board lost nothing: every byte was in the trace. The fix is on the server
side, a longer checksum timeout.
