# The serial port (bitbanger)

The CoCo 3's built-in serial port has no UART: software toggles a PIA pin to send (PIA1 PA1,
TXD) and reads another to receive (PIA1 PB0, RXD), with timing loops. BASIC's `LLIST`,
`PRINT #-2` and terminal programs use it. The emulator turns those levels into bytes and back
(after MAME's `coco.cpp`, `bus/rs232/printer.cpp` and `diserial`), 8N1, and can put the port on
the TTGO's USB console, the same USB lead that flashes the board.

## Settings

F3 > Setup > Serial port. Each change applies at once and is saved on the card.

| Row | Values | |
|---|---|---|
| Port | **Off**, Console | Off is a CoCo with nothing on its serial port: TXD goes nowhere, RXD reads 0. Console puts it on the USB console. |
| Mode | **Printer**, Terminal | Printer: RXD is held at "ready", as MAME's Radio Shack serial printer does, so BASIC never waits; what the PC sends is thrown away. Terminal: RXD idles at mark (1) and what the PC sends goes into the CoCo. |
| Baud | 300, **600**, 1200, 2400, 4800, 9600 | The CoCo side, 8N1. The PC side is always 115200. |

Bold is the default. Setup's row shows a summary: `Off`, `Console 600 Prn`, `Console 9600 Term`.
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
port=console
mode=printer
baud=600
dest=console
```

- `port=off|console`, `mode=printer|terminal`, `baud=300|600|1200|2400|4800|9600`.
- `dest=console|file|both` is for printing to a file on the card (to come). It is read and
  written back, but today all output goes to the console.

A missing file or a missing line gives that setting's default (Off, Printer, 600). A line with
a bad value is skipped: the key keeps an earlier good line's value, or else its default.

## Printing a listing

1. Set Port to Console, Mode to Printer, Baud to 600.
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

The bytes go out raw, with no translation. Print-to-file is the next step.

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
  before serial.cfg is read. After that, with Port on Console, only the CoCo's bytes go out.
- **Logs are at `/api/log`.** While Port is Console, the firmware's log lines don't go to the
  console: they go into a 4 KB ring, readable with the debug API, `curl http://<board>/api/log`
  ([debug-api.md](debug-api.md)). The ring always holds the last lines, with the port on or off.
  With the network off there is no way to read them; set Port to Off to see them on the
  console again.
- **Counters:** `/api/status` has `serial {port, mode, baud, tx, rx, ferr, tx_drops,
  rx_drops}`. `ferr` counts bytes the CoCo sent with a bad stop bit (a baud mismatch).
  `tx_drops` counts CoCo bytes lost because the board's 256-byte ring was full.
- **9600 baud is the edge.** The ring is drained every 10 ms, and between the steps of the
  board's once-a-second work. At 9600 baud it fills in 266 ms (at 600, in 4 s), so a step that
  stalls longer than that, such as switching the debug server on or off from the menu (a write
  to the card) while a long `LLIST` runs, can lose bytes: watch `tx_drops`. 4800 baud and below
  have twice the room or more.
- **The halt screens still reach the console.** If the board stops at boot (no ROM, out of
  memory), the console is the log's again, so the message is on the screen and on the console.
- **The Debug screen's Print** sends nothing while Port is Console (its note says so); use the
  RAM dump to the card. With Port Off it goes to the console only, not into the log ring.

## How it works

- Core 1 decodes TXD's edges into bytes and frames RXD from bytes, in emulated E-clock time
  (`src/emu/bitbanger.h`), with a 256-byte ring each way.
- Core 0 (`src/platform/serial_port.cpp`) moves the bytes: every 10 ms the system task writes
  the CoCo's bytes to UART0, no more than UART0 takes without waiting, and in Terminal mode
  reads the PC's bytes into the CoCo's ring, no more than it has room for. Core 1 never touches
  UART0.
- UART0 has no transmit ring (HardwareSerial's default), so a write goes straight into the
  128-byte hardware FIFO. The pump writes no more than `Serial.availableForWrite()`, the FIFO's
  free bytes; in ESP-IDF 4.4.5's `uart_tx_all` (the build's, checked in its `libdriver.a`) a
  write that fits is copied and returns, and only a write that doesn't fit waits for the FIFO to
  empty. Nothing else writes UART0 while the port is on the console.
- The log lines go through `src/platform/log.h`, which skips UART0 while the port is on the
  console and also silences ESP-IDF's own log.
