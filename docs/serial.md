# The serial port (bitbanger)

The CoCo 3's built-in serial port has no UART: software toggles a PIA pin to send (PIA1 PA1,
TXD) and reads another to receive (PIA1 PB0, RXD), with timing loops. BASIC's `LLIST`,
`PRINT #-2` and terminal programs use it. The emulator turns those levels into bytes and back
(after MAME's `coco.cpp`, `bus/rs232/printer.cpp` and `diserial`), 8N1, and can put the port on
the TTGO's USB console, the same USB lead that flashes the board, print it to files on the SD
card, or both.

## Settings

F3 > Setup > Serial port. Each change applies at once and is saved on the card.

| Row | Values | |
|---|---|---|
| Port | **Off**, On | Off is a CoCo with nothing on its serial port: TXD goes nowhere, RXD reads 0. |
| Output | **Console**, File, Both | Where the CoCo's bytes go: the USB console, a file a print job on the card, or both. |
| Mode | **Printer**, Terminal | Printer: RXD is held at "ready", as MAME's Radio Shack serial printer does, so BASIC never waits; what the PC sends is thrown away. Terminal: RXD idles at mark (1) and what the PC sends goes into the CoCo. |
| Baud | 300, **600**, 1200, 2400, 4800, 9600 | The CoCo side, 8N1. The PC side is always 115200. |

Bold is the default. Setup's row shows a summary: `Off`, `Console 600 Prn`, `File 600 Prn`,
`Both 9600 Term`, and `File full 600 Prn` while the print folder has 999 files.
A change applies at the key; it is written to the card a second after the last change, on
leaving the screen, or when the menu closes. Any change also throws away the PC's bytes not yet
sent to the CoCo, so nothing typed under the old setting arrives under the new one.

The baud must be the one the CoCo's software uses. BASIC's is 600 at power-on; it is set with
`POKE 150,n` (the delay at $96): 180 for 300, 87 for 600, 41 for 1200, 18 for 2400, 7 for 4800,
1 for 9600.

## serial.cfg

`/coco/serial.cfg` on the card, written by the menu, read at boot. A `key=value` a line, any
case, as `network.cfg`:

```
port=on
mode=printer
baud=600
dest=file
```

- `port=off|on`, `dest=console|file|both`, `mode=printer|terminal`,
  `baud=300|600|1200|2400|4800|9600`.
- `port=console`, as the first version wrote it, reads as `on`; with no `dest=` line its bytes
  go to the console, as before. The menu writes `port=on`. An older firmware (before print to
  file) reads `port=on` as a bad value, so it treats the port as Off.

A missing file or a missing line gives that setting's default (Off, Console, Printer, 600). A
line with a bad value is skipped: the key keeps an earlier good line's value, or else its
default.

## Printing a listing

1. Set Port to On, Output to Console, Mode to Printer, Baud to 600.
2. On the PC, open a terminal on the board's port at **115200**, 8N1, no flow control, for
   example `picocom -b 115200 /dev/ttyACM0` or `screen /dev/ttyACM0 115200`.
3. On the CoCo:

```
10 PRINT "HELLO"
20 GOTO 10
LLIST
```

The listing comes out on the terminal. `PRINT #-2,"HELLO"` sends one line. BASIC ends lines
with CR only: tell the terminal to add a line feed (picocom `--imap crcrlf`).

The bytes go out raw, with no translation.

## Printing to a file

Set Port to On, Output to File (or Both, for the console as well), Mode to Printer. Then on the
CoCo:

```
10 PRINT "HELLO"
20 GOTO 10
LLIST
```

The listing goes into `/coco/print/PRINT001.TXT` on the card; the next listing into
`PRINT002.TXT`, and so on.

- **One file per job.** A print job starts at the CoCo's first byte and ends after **5 s with
  no output**: the rest of its bytes are then written and the file is complete. Two `LLIST`s
  less than 5 s apart go into one file. Setting Output away from File, or Port to Off, ends the
  job at once.
- **What is on the card.** The bytes are written 512 at a time, each write opening the file,
  appending and closing it, so everything written so far is on the card. Bytes not yet
  written (less than 512, or the end of a job within its 5 s) are lost if the board is switched
  off or the card is taken out: wait 5 s after the last byte.
- **Where.** `/coco/print/` is made when the first job starts. The number is the first one
  from 001 to 999 that no file in the folder has at the job's first byte; delete or move the
  files you have read and the numbers come free again. A file there is never written over:
  if one turns up under the number picked (the folder read cut short), the next free number
  is taken.
- **Raw bytes.** What the CoCo sends goes in as is: BASIC ends lines with CR alone (`\r`), so a
  PC text editor may show the listing on one line. `tr '\r' '\n' < PRINT001.TXT` or an editor
  that takes Mac line ends shows it right.
- **999 files.** With PRINT001.TXT to PRINT999.TXT all there, a job writes nothing: its bytes are
  dropped and counted (`file_drops`), the log says so once, Setup's row reads `File full ...`
  and `/api/status` `serial.file_state` is "full". Make room in the folder; the next job
  starts a file again, and `full` clears then (or at once when Output or Port changes).
- **No card, a card error.** The job's bytes are dropped and counted, with one log line a
  job; the CoCo never waits. The next job tries again. A write also fails, the same way, when
  the board's internal memory is too low for the card driver's 512-byte transfer buffer (it
  can be, for a moment, while NitrOS-9 boots).
- **The log stays on the console** with Output File: only the CoCo's bytes to the console
  silence it (Console or Both). In Terminal mode the PC's bytes still come from the console,
  whatever Output says.
- **Speed.** The CoCo's bytes wait in a 4 KB buffer (4 s at 9600 baud) and are written 512
  bytes at a time, the rest at the job's end. A card that stalls longer than that loses
  bytes, counted in `file_drops`.
- **Open files.** The card has four file slots, and each mounted disk image (floppy or hard
  disk) keeps one. A print write takes one only while it runs, so printing works with up to
  three images mounted. With four mounted there is no slot free: the job is dropped as a card
  error (and the menu's saves to the card fail too).

## Terminal mode

With Mode on Terminal, what is typed in the PC's terminal reaches the CoCo as serial bits at the
baud set, for a CoCo terminal program (or a BASIC receive routine) to read. There is no flow
control: the CoCo side takes 256 bytes ahead, and the rest waits in the board's USB buffer
(what is typed while the F3 menu is open is held the same way, and arrives when it closes). In
Terminal mode `PRINT #-2` waits for the line to be ready, as on a real CoCo with nothing
attached: use Printer mode for `LLIST`.

## Things to know

- **Opening the port resets the board.** On the TTGO-VGA32, opening the USB serial port toggles
  the reset line, even with DTR and RTS off. Open the terminal first, then use the CoCo; or
  open it, and wait for the board to boot again.
- **The boot messages still appear.** The ESP32's ROM bootloader prints a few lines at every
  reset (`ets Jun  8 2016 ...`, `rst:`, `boot:`), and the firmware's own first lines go out
  before serial.cfg is read. After that, with Output on Console, only the CoCo's bytes go out.
- **Logs are at `/api/log`.** While the CoCo's bytes go to the console (Output Console or
  Both), the firmware's log lines don't go to the console: they go into a 4 KB ring, readable with the debug API, `curl http://<board>/api/log`
  ([debug-api.md](debug-api.md)). The ring always holds the last lines, with the port on or off.
  With the network off there is no way to read them; set Port to Off, or Output to File, to
  see them on the console again.
- **Counters:** `/api/status` has `serial {port, dest, mode, baud, tx, rx, ferr, tx_drops,
  rx_drops, job, file, file_bytes, file_drops, file_state}`. `ferr` counts bytes the CoCo sent
  with a bad stop bit (a baud mismatch). `tx_drops` counts CoCo bytes lost because the board's
  256-byte ring was full; `file_drops` those the print to file lost (see above).
- **9600 baud is the edge.** The ring is drained every 10 ms, and between the steps of the
  board's once-a-second work. At 9600 baud it fills in 266 ms (at 600, in 4 s), so a step that
  stalls longer than that, such as switching the debug server on or off from the menu (a write
  to the card) while a long `LLIST` runs, can lose bytes: watch `tx_drops`. 4800 baud and below
  have twice the room or more.
- **The halt screens still reach the console.** If the board stops at boot (no ROM, out of
  memory), the console is the log's again, so the message is on the screen and on the console.
- **The Debug screen's Print** sends nothing while the CoCo's bytes go to the console (its
  note says so); use the RAM dump to the card. Otherwise it goes to the console only, not into
  the log ring.

## How it works

- Core 1 decodes TXD's edges into bytes and frames RXD from bytes, in emulated E-clock time
  (`src/emu/bitbanger.h`), with a 256-byte ring each way.
- Core 0 (`src/platform/serial_port.cpp`) moves the bytes: every 10 ms the system task writes
  the CoCo's bytes to UART0, no more than UART0 takes without waiting, and in Terminal mode
  reads the PC's bytes into the CoCo's ring, no more than it has room for. Core 1 never touches
  UART0.
- With Output File or Both, the pump also hands the CoCo's bytes to the print job
  (`src/platform/print_file.cpp`, its states in `print_logic.h`): a 4 KB ring in PSRAM, and
  each card operation (a step of reading the folder, 64 names at most; the open; a 512-byte
  write; the close) goes to the disk task, the one that serves the CoCo's own disks, through
  its queue. The disk task does one request at a time, so a CoCo disk sector waits for one
  print operation at most; the pump never waits on the card.
- UART0 has no transmit ring (HardwareSerial's default), so a write goes straight into the
  128-byte hardware FIFO. The pump writes no more than `Serial.availableForWrite()`, the FIFO's
  free bytes; in ESP-IDF 4.4.5's `uart_tx_all` (the build's, checked in its `libdriver.a`) a
  write that fits is copied and returns, and only a write that doesn't fit waits for the FIFO to
  empty. Nothing else writes UART0 while the port is on the console.
- The log lines go through `src/platform/log.h`, which skips UART0 while the port is on the
  console and also silences ESP-IDF's own log.
