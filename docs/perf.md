# Performance notes

## On the board (Task 17)

TTGO-VGA32, 240 MHz. Task 11's loop, `10 POKE65497,0:A=A+1:GOTO10`, typed through the
key matrix by a scratch task that is not in the tree. Checked running: variable `A`
read back and growing. Criterion: at least 1.78 MHz and at least 10% idle. **Met, with no
step of the optimisation ladder used.**

### BASIC loop, 60 s, fast clock, no VGA_STATS

| Mode | MHz | Idle | Emulation us/frame | Wall us/frame |
|---|---|---|---|---|
| 32 columns | 1.786 | 45% | 9025-9040 | 16683 |
| 32 columns, perf overlay | 1.786 | 45% | 9034-9049 | 16683 |
| WIDTH 80 | 1.786 | 45% | 9110-9124 | 16683 |
| WIDTH 80, perf overlay | 1.786 | 45% | 9118-9133 | 16682-16683 |
| HSCREEN 2 | 1.786 | 45% | 9082-9099 | 16683 |
| HSCREEN 2, perf overlay | 1.786 | 45% | 9089-9104 | 16683 |

Ranges are per-second windows; the first two windows of each run are left out. Each run
had one boot. Not included: PS/2, audio and SD,
which do not exist yet.

### VGA callback, BASIC loop, 15-20 s each, VGA_STATS build

Cycles at 240 MHz, from callback entry. `first` is when the callback's first line was
done, `callback` when both were.

| Mode | Worst first | Worst callback | Core 0 |
|---|---|---|---|
| HSCREEN 2 | 8312 | 15911 | 35% |
| HSCREEN 2, full overlay | 10559 | 20567 | 49% |
| HSCREEN 2, scroll | 9726 | 17495 | 39% |
| HSCREEN 2, scroll, full overlay | 11933 | 21947 | 53% |
| HSCREEN 2, base +80, no scroll | 7985 | 15893 | 35% |
| HSCREEN 2, base +160, scroll | 9686 | 17467 | 39% |
| HSCREEN 2, base +240, scroll, full overlay | 11708 | 21593 | 53% |
| WIDTH 80, full overlay | **12353** | **24841** | 64% |

"Full overlay" is all 800 cells, which no real screen fills; the perf overlay is one row.

Limits these are measured against:
- Callback: 28000 is the last point where stretching it lost no interrupts; by 29000
  calls per second had fallen. Worst measured 24841, 11% under.
- First line: about 16500 by the DMA register's reading, not seen at the pins. The
  descriptor model suggests the true limit could be as late as about 24400. Worst
  measured 12353, 25% under the stricter figure. **These counts start at callback entry
  and leave out the delay in getting there**, see `late` below.

### Worst HSCREEN 2 callback

It was scanLine 252, CoCo lines 126 and 127, at about 22600 cycles. A line was copied
if a 257-byte window crossed a block, so at a 160-byte pitch two lines in a row were
copied, per byte through the block table, each taking about 11-12k cycles against 5.9k.
That happens at each block edge (lines 75/76, 126/127, 177/178), and only 126/127 share a
callback. Now only the bytes shown are asked for (the window only with a horizontal
offset) and the copy is a memcpy. HSCREEN 2 with full overlay went from 27476 to 20567.
With a scroll two lines still copy, and a callback holding both is the worst of that
mode, which is the scroll rows above.

### `late`

It is not render time. Under VGA_STATS with serial commands going to a scratch task, 8
of 60 commands gave one late count, each at 2900-7436 cycles after entry, at various
lines. In all 8 the DMA engine was already at descriptor 6 or 7 on entry, so the callback
was entered late: by the Task 16 register trace, 6 is reached roughly 9000 cycles after a
normal entry and 7 roughly 15000. The usual value on entry was not recorded. In 220 s of two runs
with only the per-second stats printing and no commands mid-run, there were none. So
something in serial handling on core 0 delays the interrupt; which part was not isolated.

A delay this size leaves 1500-7500 cycles for the first line, under any line's cost. If
the register reading is the real limit, the left of one line shows old pixels for one
frame. Nobody has looked for that on a monitor. Later work holding interrupts off on
core 0 should expect the same.

### Reading the overlay

`perfToggleOverlay()` shows `MHZ 1.786 FRM 16683 EMU 9090 IDLE 45%` on the top row,
updated about once a second from core 0: wall us/frame (`FRM`) and emulation us/frame
(`EMU`). Task 18 wires it to F11.

### The serial perf line

Dev builds (`pio run -e ttgo`) also print once a second on Serial:
`perf frames=34440 frameUs=16683 emuUsPerFrame=5024 idlePct=69 emuMhz=0.893`. Release images
built by `tools/build_firmware.sh` define `NO_PERF_LOG` and do not print it (`PERF_LOG=1
tools/build_firmware.sh` keeps it). The overlay, `/api/video` and the `VGA_STATS` lines are
unaffected. To turn it off by hand: `PLATFORMIO_BUILD_FLAGS="-DNO_PERF_LOG" pio run -e ttgo`.

## With audio (Task 19)

Every number here comes from a scratch build: the committed `VGA_STATS` counters, plus a
scratch file that is not in the tree for key stuffing, the RTC interrupt timer, the
sample capture and the pin readback. Except where noted, 60 s windows, one boot each,
1.786 MHz, fast clock, 15 s after typing finished. No PS/2 traffic.

Tone is `10 SOUND 100,10:GOTO 10` (or `PLAY "CDEFGAB"`), silent is `A=A+1:GOTO 10`.

| Run | Calls/s | late | overrun | Worst callback | First / second line | Core 0 VGA | Core 0 total | Emulation us/frame | Worst frame | Idle |
|---|---|---|---|---|---|---|---|---|---|---|
| WIDTH 80, tone | 14852-14890 | 0 | 0 | 21202 | 10891 / 21173 | 51% | 57.5% | 11551-11566 | 11585 | 30% |
| HSCREEN 2, tone | 14870-14890 | 0 | 0 | 16063 | 8157 / 16034 | 36% | 44.0% | 11576-11590 | 11612 | 30% |
| WIDTH 80, PLAY | 14850-14884 | 0 | 0 | 21493 | 11014 / 21464 | 51% | 57.5% | 11820-11849 | 11859 | 28-29% |
| WIDTH 80, silent | 14858-14888 | 0 | 0 | 21748 | 11350 / 21719 | 51% | 57.8% | 9487-9550 | 9582 | 42-43% |
| HSCREEN 2, silent | 14870-14890 | 0 | 0 | 16132 | 8203 / 16103 | 36% | 44.1% | 9489-9547 | 9599 | 42-43% |
| WIDTH 80, tone, 590 s | 14848-14894 | 0 | 0 | 22151 | 11107 / 22122 | 51% | 57.5% | 11545-11568 | 11588 | 30% |
| WIDTH 80, tone, no audio task | 14850-14878 | 0 | 0 | 21184 | 11101 / 21155 | 51% | 56.3% | 11541-11556 | 11577 | 30% |
| WIDTH 80, silent, no audio task | 14850-14892 | 0 | 0 | 21400 | 11188 / 21371 | 51% | 56.5% | 9473-9538 | 9574 | 42-43% |

A tone costs emulation about 2 ms a frame whether audio output is on or not: it is the
ROM's tight loop of DAC writes, each of which refreshes the joystick comparator. The
output adds about 1.2 points of core 0 and nothing measurable on core 1.

How each was measured:
- Core 0 total: idle hook returning false, adding up the gaps under 800 cycles between its
  calls as idle time; anything longer means a task or interrupt ran. Includes the stats
  printing. Replaces waiti while it runs, which made no difference to the VGA figures
  (see below). Run-time stats are compiled out of this sdkconfig.
- Fill: core 1, either side of `runFrame()`, so the true bottom and top of each frame.
- Underruns, drops, late refills: counters in `AudioFeed` and the audio task.
- VGA: as in Task 17.

### Ring and rate

| Run | Fill | Underruns | Overflows | Dropped during the run | Late refills |
|---|---|---|---|---|---|
| WIDTH 80, tone | 231-407 | 0 | 0 | 0 | 0 |
| HSCREEN 2, tone | 231-403 | 0 | 0 | 0 | 0 |
| WIDTH 80, silent | 231-435 | 0 | 0 | 0 | 0 |
| WIDTH 80, tone, 590 s | 231-407 | 0 | 0 | 0 | 0 |

About 50-105 samples are dropped in the first second of each boot, the top reaching 569 then,
and a few more over the next few seconds at the slow clock, whose top is the highest. None
after that. This is before anything is playing. The cause, a backlog being repaid or
otherwise, was not traced.

Samples arrive at 262 per 16683 us, 15704.6 Hz, not the real machine's 15734. I2S divides
80 MHz by (181 + 40/43) x 28, 15704.58 Hz, 0.14 ppm under, or one sample per 7.6 minutes
by arithmetic. Pacing and I2S share a crystal, so that doesn't wander. Measured:
15704.58 Hz from DMA wraps against `esp_timer` over 590 s, with the fill's range unmoved
for the whole of it. The first fill slip this mismatch could cause is hours away, and then
it is one sample. At 15734 Hz it would have run dry at 29 samples a second.

### Stalling core 1 on purpose

A busy wait after `runFrame()`, once each, tone playing, fill 231-407 to start.

| Stall | Fill after | What happened |
|---|---|---|
| 8 ms | 201 at lowest | nothing |
| 20 ms | 11 at lowest | nothing |
| 30 ms | 0, then 798 | hold of 429 samples (27 ms), no overflow |
| 60 ms | 0 | backlog cap hit, hold of 895 samples |
| 200 ms | 0 | backlog cap hit, hold of 3121 samples |
| Pause, 500 ms | 0 | hold of 7933 samples, then playing again |

There was no overflow in any of them. After each stall from 30 ms up, the repaid backlog
took the top back to the high mark and samples were dropped one at a time until it was
under: 220 and 92 in the first two seconds after the 30 ms stall, 25 and 5 after the 60
ms. A slow trickle remained, 6 in the last 25 s of the run. It was falling, but was not
followed further, and each is one sample out of a tone whose period already varies by 2-3.

### VGA entry delay

There is no audio interrupt and no critical section of ours. Descriptors gone at callback
entry, 60 s:

| Run | Bin 3 | Bin 4 | Bin 4 share |
|---|---|---|---|
| WIDTH 80, silent, no audio, no idle hook | 448266 | 1485 | 0.33% |
| WIDTH 80, silent, no audio, idle hook | 448376 | 1439 | 0.32% |
| WIDTH 80, silent, audio, no idle hook | 445358 | 4692 | 1.04% |
| WIDTH 80, silent, audio, idle hook | 446121 | 3762 | 0.84% |
| WIDTH 80, tone, audio, idle hook | 444461 | 5405 | 1.20% |
| HSCREEN 2, tone, audio, idle hook | 447594 | 2364 | 0.53% |

Audio takes bin 4, one bin later or about 2000 cycles, from about 0.3% of callbacks to
about 1%. That is the task waking 500 times a second through the scheduler. Nothing reached
bin 5 in these runs, `late` stayed 0 over 590 s, and the idle hook made no difference.

### One sample a line, the level averaged over it (Task 22a)

`pushSample` used to take the DAC's level at the end of each line, which moved every tone
edge to the 63.6 us grid. In `SOUND 100,50` that is energy outside the tone's harmonics and
their 60 Hz sidebands of -15.7 dB, against -20.2 dB from MAME and -19.3 dB with the level
averaged over the line. Below 3 kHz the bands now match MAME within 0.3 dB. Only lines with
a write to the sound path divide. The position comes from a pending bit taken in the CPU's
slow path, so there is no work per instruction: tone 6565 us a frame slow and 11673 us fast
against 6585 and 11673 before, idle 60% and 30%. `.iram0.text` 122239, margin 8833, was 9001.

### Fast clock

Samples are one per emulated line at either clock, so the sample rate doesn't move. Pitch
does, as on the real machine: BASIC's SOUND and PLAY time their tones by counting CPU
cycles and their lengths by the 60 Hz interrupt, so the fast clock doubles the pitch and
leaves the length alone. Captured leaving the ring on the board:

| | Slow | Fast |
|---|---|---|
| `SOUND 100` | 275.0 Hz | 552.4 Hz |
| `SOUND 200` | 725.8 Hz | 1457.7 Hz |
| `PLAY "L2A"` | 433.9 Hz | 870.9 Hz |
| `PLAY "L2A"` length | 1.053 s | 1.048 s |

Read back on GPIO25 itself through ADC2 channel 8, at the fast clock: `SOUND 100` is about
555 Hz with three levels. A staircase at the slowest clock came back as 200 us steps in
swapped pairs, which confirms the rate formula and the word order `AudioFeed` writes.

The Task 22c refill check (`coco3-audio.md`, fix 2) ran on a scratch build whose descriptors
had eof=1, since it read `out_eof_des_addr`, while the committed firmware's have eof=0; that
production build passed acceptance D on the board.

## With disk I/O (Task 20)

Every number in the tables comes from a scratch build: the committed `VGA_STATS` counters
plus a scratch file, not in the tree, for key stuffing and image handling. One boot per
run, real card, 1.786 MHz, 60 s windows, no PS/2 traffic in any window. The committed
firmware boots with no drive mounted, so these need a mount that only the scratch had.

The disk load is a BASIC loop: `SAVEM` of 8 KB, `LOADM` with a check on both ends, `DIR`,
`KILL`. 29 passes in 60 s, no check failed. The base runs are `A=A+1:GOTO 20`.

| Run | True calls/s | late | overrun | Worst callback | Entry bins 3 / 4 / 5 / 6 | Core 0 total | Emulation us/frame | Worst frame | Idle | Fill | Underruns | Dropped |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| WIDTH 80, base | 14385.7 | 0 | 0 | 21162 | 425725 / 2450 / 0 / 0 | 58.0-58.1% | 9593-9617 | 9633 | 42% | 227-431 | 0 | 0 |
| WIDTH 80, disk | 14385.6 | 27 | 0 | 23315 | 422476 / 3746 / 12 / 0 | 60.4-62.9% | 7733-9783 | 13307 | 41-53% | 201-509 | 0 | 3 |
| HSCREEN 2, base | 14385.7 | 0 | 0 | 16101 | 425962 / 2329 / 0 / 0 | 44.0-44.2% | 9589-9614 | 9629 | 42% | 226-430 | 0 | 0 |
| HSCREEN 2, disk | 14388.0 | 2 | 0 | 17405 | 429781 / 3545 / 69 / 7 | 49.1-52.5% | 7519-9832 | 11641 | 41-54% | 191-515 | 0 | 10 |
| WIDTH 80, disk, SPI interrupt on core 1 | 14385.6 | 0 | 0 | 23033 | 422184 / 3896 / 0 / 0 | 60.4-63.5% | 7759-9782 | 11771 | 41-53% | 201-527 | 0 | 4 |

Overflows, late refills and backlog-cap hits were 0 in every run, and wall time per frame
stayed 16682-16683 us.

True calls/s is calls over `esp_timer` time. Calls per printed window went up under disk
load (14958-15284 against 14872-14916), because the printing task's windows stretched to
at most 1.062 s under the higher-priority disk task. No interrupt was lost.

Latency in us, submit on core 1 to completion on core 0, then to core 1 noticing:

| Run | Cache hit | Read | Write | Flush | Seen by core 1 |
|---|---|---|---|---|---|
| WIDTH 80 | 18 / 60 / 245 | 671 / 1557 / 18033 | 394 / 2818 / 19833 | 1969 / 4028 / 19370 | 21 / 3765 / 31708 |
| HSCREEN 2 | 21 / 72 / 246 | 939 / 1817 / 14060 | 751 / 3026 / 23582 | 1817 / 4142 / 23198 | 24 / 3905 / 31741 |

Each cell is min / mean / max, over 189-191 hits, 972-978 reads, 1053-1084 writes and
81-83 flushes per run. "Seen" counts all three kinds. It includes the wait for the next
frame's burst, as polling only happens while a frame is running: writes took about 40 a
second and reads about 80, which is about one floppy's speed.

**No card access stalled a frame.** The worst request was 31.7 ms and the worst frame
13307 us against the 16683 us budget, with the CPU running or HALTed by the controller as
on the real machine. Core 1 touches only an atomic flag and a zero-timeout queue send. Refused
sends were 0. If the queue were full, `submit()` would say no and `Wd1793` would retry on
the next emulated line, with nothing lost.

### Clock

FabGL's default limit of 19000 kHz is under the lowest speed `sdmmc_init_host_frequency`
chooses from, 20000 kHz, which left the card at its 400 kHz probing clock. The SPI2
clock register read back 20000 kHz after the change. A read took about 12 ms and a write
about 25 ms before it, about 0.8 ms and 3.4 ms after on an idle 32-column screen. FabGL's comment
says it slowed the card because core 2.0.0 may crash with VGA and Wi-Fi on; Wi-Fi isn't used,
and 20 MHz ran every test here with no crash or failed request, the hashes matching.

### `late` and the SPI interrupt

Disk I/O brings `late` back: 27 in 60 s in WIDTH 80 and 2 in HSCREEN 2, the callback entered
one or two bins late with a first line of about 10000 cycles. That leaves the left of one
line showing old pixels for one frame, if the register reading is the real limit. Nobody
has looked for that on a monitor.

The cause is the SPI driver's interrupt on core 0, which `CONFIG_SPI_MASTER_ISR_IN_IRAM`
leaves in flash. Mounting from a task pinned to core 1 moves only that interrupt, and `late`
goes to 0 and bins 5 and 6 empty, as in the table's last row (also in a second run, 50 s).
Core 1 is meant to be emulation only, so **the committed mount stays on core 0**; moving
it is a ruling for whoever owns that rule. It would be a few lines in `sdMount()`.

### What is and isn't on the card

Writes reach the file at once and FATFS's per-file sector at once, and the card when FATFS
moves off that sector or at a flush. A flush comes within 500 ms of the first write since
the last one, and immediately on unmount or `diskFlushAll()`. So a power cut can lose up to
about 500 ms of answered writes, and DECB's own multi-sector updates can be cut in the
middle, as on a real floppy. Everything before a successful flush is on the card, as far as
the card's own write cache allows. A flush updates the directory entry, so a cut during one
could tear that sector. A failed flush is logged on Serial, drops the drive's cached
sectors, and fails later writes; the guest can't be told about the writes already answered.

A true power cycle has not been run. The check here was a reset over the serial lines: an
image hashed the same across it, and `LOAD` and `RUN` worked.

### Memory and interrupts

- FATFS's buffers would be in PSRAM (`FATFS_ALLOC_PREFER_EXTRAM`), so core 0 would store to
  PSRAM on each sector. `--wrap=ff_memalloc` keeps them internal: 18659 bytes, 0 PSRAM, and
  PSRAM free unchanged through the runs. The request buffer, cache and FATFS buffers are all internal, so
  the disk path makes no PSRAM stores and the open question from Task 16 doesn't arise
  for it. That question stays unanswered in general.
- Cost: the committed firmware has 29912 bytes of internal RAM free after boot, largest
  block 21492. `kSdMaxFiles` went from 4 to 3 to save 4.1 KB, since FATFS is built for
  4096-byte sectors, so at most 3 images can be open. Task 28 put it back to 4 for the two
  hard disks (`docs/hard-disk.md`): 4.1 KB less internal heap, not yet measured on the board.
- SD doesn't disable the flash cache: `libsdmmc`, `libdriver` and the FATFS mount path don't
  reference `spi_flash`, and the VGA interrupt read PSRAM all through the runs with no
  cache-disabled panic.
- Disk task: priority 3, under audio (6) and FabGL's PS/2 (5), over input (2). Lowest
  stack free 1572 of 4096 bytes.
- FAT read-only: `f_stat` shows `AM_RDO`, `stat()` doesn't (`st_mode` 0100777 either way),
  and both `fopen "r+"` and `open(O_RDWR)` fail with errno 13. The backend relies on that.

## With the menu (Task 21)

Scratch build as in Task 20: the committed `VGA_STATS` counters plus a scratch file, not in
the tree, injecting keys at FabGL's queue and reading the overlay cells back. One boot per
mode, real card, the card's `/coco/` plus 151 scratch files in `/coco/disks/`, 166 names in
the list, 148 of them 27 or more characters, program `A=A+1:GOTO 20` at 1.786 MHz, 60 s
windows, no PS/2 traffic. Raw logs were kept with the task report, not in the tree.

| Run | True calls/s | late | overrun | Worst callback | Core 0 total | Emulation us/frame | Idle | Fill | Underruns | Dropped |
|---|---|---|---|---|---|---|---|---|---|---|
| WIDTH 80, before the menu | 14385.7 | 0 | 0 | 21295 | 58.8-58.9% | 9592-9616 | 42% | 228-432 | 0 | 0 |
| WIDTH 80, main screen | 14385.9 | 0 | 0 | 25096 | 70.6-70.8% | paused | - | - | 0 | 0 |
| WIDTH 80, 166-name list | 14386.0 | 0 | 0 | 25360 | 70.6-70.9% | paused | - | - | 0 | 0 |
| WIDTH 80, 8 s from closing | 14386.4 | 0 | 0 | 24997 | 58.9-63.7% | 9590-9592 | 42% | 0-561 | 0 | 35 |
| WIDTH 80, after the menu | 14385.7 | 0 | 0 | 21407 | 58.8-59.1% | 9580-9592 | 42% | 296-501 | 0 | 4 |
| HSCREEN 2, before the menu | 14385.7 | 0 | 0 | 16072 | 44.5-44.6% | 9589-9613 | 42% | 228-432 | 0 | 0 |
| HSCREEN 2, main screen | 14385.3 | 1 | 0 | 20023 | 56.7-56.9% | paused | - | - | 0 | 0 |
| HSCREEN 2, 166-name list | 14385.9 | 0 | 0 | 20023 | 56.7-57.2% | paused | - | - | 0 | 0 |
| HSCREEN 2, 8 s from closing | 14456.9 | 0 | 0 | 19843 | 44.3-48.1% | 9569-9577 | 42% | 0-551 | 0 | 25 |
| HSCREEN 2, after the menu | 14385.6 | 0 | 0 | 16030 | 44.3-44.4% | 9558-9571 | 42% | 295-502 | 0 | 4 |

Emulated MHz was 1.786 and wall time per frame 16683 us (once 16682) in every window with
the machine running, and backlog-cap hits were 0. The worst frame in each window ending at
closing was 9611 us (WIDTH 80) and 9590 us (HSCREEN 2), so **closing makes no catch-up
burst**: `emuTask` restarts its schedule on resume and nothing is owed. HSCREEN 2's 14456.9 in the 8 s
window is one printed window's edge over 7.3 s (one window read 15562), not a rate.

Since Task 31 the F3 menu is the pixel overlay (640x240 pixels in PSRAM, painted by
`MenuCanvas`): while it is open `drawLine` writes those lines out and does no render, no
cell overlay and no video RAM reads. Before that (Task 29) the menu covered every cell and
`drawLine` skipped `renderLine` under it; the pixel overlay replaced that skip, which was
removed in Task 33 along with the `opaque` parameter of `vgaSetOverlay`. The perf overlay has
empty cells, so it still renders the picture.

On the board (VGA_STATS c00c3d2, 171 one-second windows with the menu open) the Task 31
copy, 640 device bytes a line, cost about 10.9k cycles by the end of a callback's first line and 18-20k by
the end of its second; maxCallback was mostly 18-28k, 12 windows went over 28000 with a peak of
30408, and there were 6 late lines and 14 overruns in all, none of them visible. The cost was
PSRAM cache misses: 1280 bytes, 40 cache lines, per callback, from a buffer far bigger than
the cache. Since Task 32 the buffer holds 4 bits a pixel, indices of a 16-entry menu palette
(the menu uses 15 colours), 320 bytes a line and 76.8 KB in all: half the reads. `drawLine`
reads a 32-bit word of 8 pixels and writes two output words through a 256-entry table of
half-words in internal RAM, one per byte (two pixels, already in the FIFO's order): 80
iterations of 24 instructions a line, with no calls. The estimate is 6-7k cycles a line: 10
cache misses at 400-490 cycles each (the old figures less their copy loop, over 20 misses a
line) and about 2.2k for the loop, so about 12.5-14.5k a callback against the old 18-20k.
On the board (VGA_STATS 07c823d, 23 one-second windows with the menu open) a line cost
6.2-8.0k cycles and maxCallback was 10-16k, peak 15970 against the old 30408, with no late
lines, no overruns and no audio underruns. The input task's stack low point was 3052 bytes free.

Task 59: back to 8 bits a pixel for the GUI redesign, which uses all 64 colours. Each byte is
the device pixel, already in the FIFO's order, and `drawLine` copies a line's 640 bytes with
`memcpy` (IRAM); the buffer is 153.6 KB. This is the read volume of Task 31's copy again.
On the board (VGA_STATS 460c0e2, 39 one-second windows with the menu open, read from
`/api/video`) maxCallback was mostly 20-21k, avgCycles 6.0k and core 0 about 40% (27% with the
menu closed). While the owner moved around the menu, 4 windows went over 28000, peak 29774,
with 1 overrun each: the repaints write PSRAM while the interrupt reads it. Late lines were
0-2 a second, as with the menu closed. Nothing was visible: no flicker, and the menu looks as
before. The owner accepted this cost for the 64 colours.

Task 63: the menu writes less. With Phase 3 (VGA_STATS 1111808) moving around the menu gave
p90 30.4k, peak 34325 and 39 overruns in about 2.5 minutes, from the paints' writes to the
PSRAM buffer. The Midnight helpers now write each pixel once (docs/menu.md, Painting); the
host counts, in bytes written (of them written twice): a main-menu move 58.6k (34.3k) -> 24.8k
(0.5k); a list move 39-43k (6-10k) -> 25.5-27k (0); a live row value 11-12k (0.9-2.3k) -> 9.9k
(0); a list screen's entry 239-261k (99-121k) -> 141k (1.3-1.8k); the first paint after open
583k -> 155k; a popup 143k -> 42k; closing it 431k -> 141k. On the board (VGA_STATS a4704b9,
short runs only: the debug server misses polls while the menu repaints) two runs gave 4 overruns
in 17 s (peak 32276) and 0 in about 30 s (peak 25374), against Phase 3's 0.28 overruns a
second. A second commit paused the paint 150 us every 2 KB (esp_rom_delay_us on inputTask);
it doubled the rate (22 overruns in 42 s, peak 34958) and was reverted: the busy-wait runs on
core 0, the VGA interrupt's core, so it only stretches the paint.

Phases 4 and 5 (VGA_STATS 494225d and 39e0356), polled about every 2 s while the owner moved
around the menu: Phase 4 had 19 overruns in 68 menu-open samples (peak 33344); Phase 5, with
every screen in the new style, had 13 in 376 samples (peak 33689, p90 22.4k), most of them in
one minute of moving around. None were visible on the screen.

The figures below were taken before either skip, with the old 40x20 cell menu. The whole-screen overlay adds about 4000 cycles to the callback and 12 points of core 0,
because every line now also draws 40 cells over the picture it has rendered. 25360 is
inside the last clean point of 28000. The core 0 load falls back on closing.

Audio: mute holds the last level and throws away what is queued. The first output after
resuming waits for the ring like the output at boot, reaching the high mark. Over the 43
closes of the functional run that averaged about 350 samples (22 ms) of the last level,
then about 60 dropped one at a time (4 ms in all) to come back under it. The fill
then sits about 65 samples higher than before the menu, 296-501 against 228-432, with 4
samples dropped per 60 s while it trims. That is the `AudioFeed` start behaviour Task 19
recorded, not new. Underruns stayed 0 through everything: the menu doesn't count as one.

Opening took 1-21 ms including the flush, with nothing dirty. The frame count stopped
while open.

### Memory

| Internal RAM | Bytes free |
|---|---|
| With the scratch task's 4096-byte stack, at the end of boot | 20012, largest 12788 |
| With 166 names listed | 12476, low-water 9968 |
| After the list is dropped | 19812 |
| Lowest in the long run, two drives mounted, 166 names listed | 8952 |

The list took about 7.5 KB to hold and about 10 KB at its peak (the vector being copied as
it grows). Mounting asks for no more, FATFS having allocated for `kSdMaxFiles` at card mount.
The committed firmware has about 7.8 KB more than these, having neither the scratch task
nor the stats: 27820 free after boot, largest 19444, where Task 20 had 29912. The input task's stack went from 4096 to 5120 for the listing; lowest free 1908.

Listing 166 names took 75-125 ms, at priority 2, under audio and the card. Late and overrun
above are in windows that exclude it, but the whole functional run including every listing
and a 0.85 s blank disk totalled 4 late, overrun 0, in about 300 s.

Task 21a replaced that list: next section.

## Browsing the card (Task 21a)

The menu lists one folder at a time. The rows of the Task 21 tables above were the merged
`/coco/` and `/coco/disks/` list; that list is gone, and with it what follows on PSRAM.

**PSRAM.** In this build (`CONFIG_SPIRAM_USE_MALLOC`, `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096`)
`malloc` gives PSRAM to anything of 4096 bytes or more, and to anything at all once internal RAM
can't serve it. `std::vector<std::string>` at 24 bytes a name doubled from 128 names (3072 bytes)
to 256 (6144), so the 129th name moved the whole vector into PSRAM, with every string's size,
pointer and short text in it, and core 0 stored to it through the listing and the sort. The
list is now one block, taken with `heap_caps_malloc(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)`.
That can't be PSRAM. Names and offsets are all inside it, which a host test checks name by name,
so the Task 16 question doesn't arise for the list. On the board PSRAM free read 3720835 before,
during and after listing.

**The figures in the Memory table above overstate.** `MALLOC_CAP_INTERNAL` counts the IRAM left
over as well, which takes only 32-bit accesses and so can't hold a name: 7580 bytes in the
committed firmware (27552 internal, `dma free` 19972) and 6768 in the scratch build. So the 8952
"lowest" of Task 21 was about 2 KB of byte-usable RAM, and its 6 KB floor was not the floor it
meant. The floor and the log now use the 8-bit figure.

| Byte-usable internal RAM | Free | Largest | Lowest so far |
|---|---|---|---|
| Committed firmware, after boot | 19972 | 19444 | - |
| Scratch build without stats, 3 KB task, before the menu | 15740 | 14836 | 15624 |
| The same, 21, 151 and 203 rows listed | 6128 | 5364 | 5368 |
| The same, list dropped | 15740 | 14836 | 5368 |
| Scratch build with stats, 5 KB task, 151 rows | 6128 | 5876 | 5340 |

The block is 10 KB, or what is there if that would leave under 6 KB: on the committed firmware
that should be the full 10 KB, leaving about 9.7 KB. Those numbers are arithmetic; the committed
firmware has no way to drive the menu without hands. The block is taken whole and at once, so
there is no peak from a vector growing, and it is freed before the next folder is read. A name
costs its length plus 3 bytes, so 10 KB holds the 256-name limit up to names of 37 characters on
average. A list that stops says `List full`; it was seen at 197 names in a 5.5 KB block.

Folders are read in a pass of their own before the disks, so neither limit can hide a folder
behind disks. The limits still apply to folders themselves: past 256 names, or past what the
block holds, the folders read after that point are dropped and the list says `List full`. A
host test covers that with 300 files and with a small block; on the board both subfolders of the
`List full` folder were there, but they were also made first. If no block can be had the list
holds only `..` and says it is full, also host-tested only.

**FATFS file types.** `vfs_fat_readdir_r` (libfatfs.a, disassembled) sets `d_type` from the
`AM_DIR` attribute: `DT_DIR` or `DT_REG`, never `DT_UNKNOWN`. The card's listing agreed, on 36
entries. So the list uses `d_type` and makes no `stat` for each name.

**Paths.** `sd_disk.cpp` holds 128 bytes with `/sdcard` in front, which leaves 120 characters on
the volume. A folder or a disk past that is refused on a status line, before anything happens to
the drive. Seen: `Folder path too long` at 121 and `Path too long` on a file in a folder of 120,
and a mount at 97.

**Time and stack.** Reading a folder takes 3-27 ms for up to 21 rows, 81-143 ms for 151 rows
and 107-111 ms for about 200, at priority 2. `inputTask` lowest free was 2336 of 5120 through listing and
mounting (New blank was not run on it here; Task 21 had 1908 with it, and that path changed
by nothing that uses more stack). `readFolder` takes 153 bytes for the path, and
FATFS takes about 512 more for a long name as it is built with `CONFIG_FATFS_LFN_STACK`.
`diskTask` lowest free 1636 of 4096, with the longest path mounted.

**Video.** One boot in WIDTH 80 at 0.893 MHz, `A=A+1:GOTO 10`, no PS/2 traffic, 150 files in the folder:

| Window | True calls/s | late | overrun | Worst callback | Underruns |
|---|---|---|---|---|---|
| 60 s before the menu | 14385.8 | 0 | 0 | 21469 | 0 |
| 30 s on the 151-row list, reached by 4 folder reads | 14385.0 | 0 | 0 | 25099 | 0 |
| 60 s after closing | 14385.6 | 0 | 0 | 24949 (the closing edge) | 0 |

IRAM: `.iram0.text` 122071, margin 9001; it was 9081.

## All RAM in PSRAM (Task 39)

Blocks `$38-$3F` (64K) moved from internal RAM to PSRAM, so all CoCo RAM was in PSRAM and 64K
of internal RAM free for WiFi. Since Task 42 that is only so with Network On; Off, the default,
keeps those blocks internal again (next section). Measured on the board with a scratch build
identical to this change, before the commit:

- BASIC prompt, 0.89 MHz, 25 s: emu 5160 us/frame (5164 after), idle 69% both, VGA maxCallback about 9.55k both, late/overrun 0. DMA-capable free RAM after input-up 8660 before, 74324 after (+65.7 KB).
- BASIC fast loop (`10 POKE65497,0` / `20 A=A+1:GOTO20`): emu mean 9630 us/frame before, 9600 after; idle 41-44% both; underruns 0.
- NitrOS-9 text/gshell desktop: VGA maxCallback 14.9k before, 15-16k after, late 1 each. gshell graphics (after only): 28-29.9k with overruns, the known, accepted figure.

No measurable cost in these runs. gshell's graphics screen, measured later, was the exception:
next section.

## Network boot layout (Task 42)

Board measurements (VGA_STATS, gshell desktop with a window open, same screen each time):

| Build | Blocks `$38-$3F` | Overruns per second (gfx) | Median callback | Flicker the person saw |
|---|---|---|---|---|
| 860463d, before Task 39 | internal | 3 | 27976 | bottom sixth only, very little |
| e7a2603 (Task 39 + 40) | PSRAM | 450 | 29036 | lower two thirds |
| 255ac42 (+ Task 41) | PSRAM | 417 | 29313 | lower two thirds |
| probe, `$3C-$3F` internal | half | 374 | 29202 | bottom 20-30 lines |
| probe, `$38-$3B` internal | half | 427 | 28218 | bottom third |

The VGA interrupt reads the displayed screen, and a 160-byte line from PSRAM costs about 500
cycles of cache misses; the gshell screen at 512K spans all of `$38-$3F`, so half of them
internal is not enough. Task 41 was not the cause (its A/B against e7a2603 matched).

WiFi with lean settings (static rx 4, dynamic rx 16, static tx 4, AMPDU off, NVS off, started
before emuTask and VGA) took about 67.5 KB of internal RAM: netif 9.4 KB, `esp_wifi_init`
56.1 KB, start 2.1 KB. With all RAM in PSRAM but the ROM buffers internal, 184 bytes were left
after VGA, audio and input. WiFi and 64K of internal CoCo RAM cannot both fit.

So the Network row (F3 > Network), saved in `/coco/network.cfg` and read at boot before any allocation,
picks one of two layouts (`ram_alloc.cpp`, docs/gime.md "Memory placement"):

- Off (default; also with no card, no file or a bad one): blocks `$38-$3F` and the ROM buffers
  (56 KB) internal, as at 860463d. Since the Task 43a fix the ROM buffers are in PSRAM in both
  layouts (next section).
- On: all 256 blocks and the ROM buffers in PSRAM, about 120 KB more internal RAM than Off,
  for WiFi; gshell's graphics then flicker as measured above.

Serial says which at boot: `memory layout: network off, internal free=... largest=... dma
free=... psram free=...`. A change from the menu asks first, then is saved and
restarts the board; a hard reset keeps the layout. WiFi: next section.

### The real cause: a slow pixel loop (Tasks 56c, 56d)

gshell's screen is FF99 = 0x35: 80 bytes a line, 2 bits per pixel, each pixel doubled
(320x200x4), not one of the 160-byte modes assumed above. `emitGraphics` had fast paths
only for bpp 4 x2 and bpp 2 x1; bpp 2 x2 went through the generic loop, which shifts,
accumulates and branches per pixel. Task 56c's VGA_STATS split of the worst lines (gshell,
RGB, `t56/exp-56c.jsonl`), in cycles of [fetch, pixel work]:

| 56c experiment | Fetch | Pixel work | Overruns/s |
|---|---|---|---|
| none | 0.6-2k | 11.5-13.4k | ~630 |
| line copied to internal RAM first | ~0.95k | ~12.2k | ~600 |
| interrupt levels 2-3 masked around the render | ~1k | ~12.5k | ~650 |
| fetch only, then a border fill | 1.4-2.3k | 359 | 0 |

So PSRAM and interrupts were not it: the pixel loop was. Core 1's frame burst only made
it slower. Task 56d gives every (bpp, xscale) pair a mode can produce a loop with no branch
per pixel: a per-line table of whole output words (16 entries at most, only those the mode
uses), one or more aligned word stores per input byte. The output is byte-identical to
the old loop (host tests against a copy of it). On the host, a gshell line went from
about 237 to 52 ns. Board, gshell RGB, VGA_STATS 236b07f, Network On (2026-11-09):

| | before (6c60593) | after 56d |
|---|---|---|
| overruns/s | ~610-650 | 0 |
| `maxCallback` | 29.5-31.6k | 12.8-14.0k |
| `avgCycles` | ~11k | ~5.1k |
| `core0Pct` | 67-70 | 28-32 |
| worst-line pixel work | 11.5-13.4k | 2.6-3.8k |

The owner saw no flicker in gshell after 56d. The 28000-cycle limit is no longer reached in
gshell.

## WiFi (Task 43a)

With Network On and an `ssid=` in `network.cfg`, `wifi_sta.cpp` starts the station in sysTask
after the memory and the ROMs and before emuTask and `vgaBegin` (docs/gime.md, "No flash
writes while VGA runs"). Plain ESP-IDF, not Arduino's `WiFi` class (built with our core-1 flag
and the default buffers): `esp_netif_init`, the default event loop, the default STA netif,
`esp_wifi_init` with the lean settings above (static rx 4, dynamic rx 16, static tx 4, AMPDU
rx/tx off, NVS off, task on core 0), RAM storage, STA mode, WPA2 threshold (open with no
password), `esp_wifi_start`, power save off (latency for DriveWire), `esp_wifi_connect`.
Any step failing leaves WiFi off with a line on Serial; the boot never halts for it. A
disconnect retries after 1, 2, 4, 8, 16, then every 30 s (sysTask's once-a-second loop); an
IP starts the delay over. The state machine is `wifi_logic.h`, host-tested.

Costs measured by the probes (progress.md, 2026-11-05): internal heap, netif 9.4 KB,
`esp_wifi_init` 56.1 KB, start 2.1 KB (about 67.5 KB). Linking WiFi also costs static DRAM,
in both layouts: about 20.6 KB (`.dram0.data` +6.9 KB, `.dram0.bss` +13.7 KB: libnet80211
7.5 KB, libpp 3.8 KB, lwIP 3.1 KB, libphy 2.2 KB, coexist 1.8 KB, wpa_supplicant 1.4 KB).
Network Off had about 8.6 KB of internal heap left at "input up" (Task 42, VGA_STATS), less
than that static growth, so the ROM buffers moved to PSRAM (below).

| Build (Task 43a) | `.iram0.text` | IRAM free | `.dram0.data` | `.dram0.bss` | static DRAM left |
|---|---|---|---|---|---|
| plain | 127511 | 2532 | 26276 | 51560 | 46736 |
| VGA_STATS | 128027 | 2016 | 26388 | 53704 | 44480 |

Serial at boot: `wifi: heap before / after esp_wifi_init / after esp_wifi_start` (internal
8-bit free, low-water, largest), the cores of the `wifi`, `tiT` and `sys_evt` tasks, then
`wifi: connected to "...", ip ...`, and once, 10 s after the first IP, `wifi: heap 10 s after
connecting`. The SSID is printed, the password never.

### The WiFi screen (Task 43b)

With Network On the driver is now started even with no `ssid=` (state `No SSID`, no connect),
so the menu can scan; the cost is the same ~67.5 KB as with one. `esp_wifi_start` is followed
by a wait for `WIFI_EVENT_STA_START` (at most 5 s, else stop, deinit, WiFi off), so the PHY
calibration a first boot writes to flash is done before the VGA starts (`wifi: STA_START after
N ms`). After that only `esp_wifi_set_config` (RAM), `esp_wifi_connect`, `esp_wifi_disconnect`
and the scan calls are used (docs/gime.md). The scan is `esp_wifi_scan_start` non-blocking,
polled every 250 ms by the menu (`WIFI_EVENT_SCAN_DONE`); its records (at most 32 of 80 bytes,
2.5 KB) and the menu's list (24 x 35 bytes) are in PSRAM and freed after. The driver's own
list of found APs is internal heap until it is taken: `wifi: heap before scan` and `wifi: heap
scan done` (free, low-water, largest) give that peak on the board.

| Build (Task 43b) | `.iram0.text` | IRAM free | `.dram0.data` | `.dram0.bss` | static DRAM left |
|---|---|---|---|---|---|
| plain | 127511 | 2532 | 26628 | 51624 | 46320 |
| VGA_STATS | 128027 | 2016 | 26724 | 53760 | 44088 |

The VGA callback's cache-off guard (Task 43b fix round 2, docs/gime.md) costs 36 bytes of IRAM plain
(`.iram0.text` 127511 -> 127547, free 2496) and 60 with VGA_STATS (128027 -> 128087, free 1956), and one IRAM call (`spi_flash_cache_enabled`, a register
read) per callback.

### ROM in PSRAM (Task 43a fix)

The ROM, cartridge and ROM-write scratch (56 KB, `RomBuffers`) are in PSRAM in both layouts;
Network Off keeps only blocks `$38-$3F` internal. Measured on the board (controller's probe,
exactly this change on 6610c77, VGA_STATS, Network Off):

| | ROM internal (earlier builds) | ROM in PSRAM |
|---|---|---|
| internal 8-bit free at "input up" | 8652 (440177f, no WiFi linked) | 45480 (WiFi linked) |
| BASIC fast loop, emu us/frame | 9481-9630 | mean 9426 (9005-9478) |
| HSCREEN 2 maxCallback / overruns | | 21169 / 0 |
| NitrOS-9 text overruns | | 0 |
| gshell graphics secondDone median | 28330 (440177f) | 28292 |
| audio underruns | 0 | 0 |

No measurable cost: the ROM's hot bytes stay in the PSRAM cache. Network Off is measured.

## DriveWire (Task 44)

The Becker port (`src/emu/becker.h`, MAME `coco_dwsock.cpp`) is two SPSC rings in the machine
(internal RAM): rx 2 KB server -> CoCo, tx 512 B CoCo -> server. With no server the port
reads as nothing waiting and keeps the CoCo's writes for when one connects (fix round 3, not
MAME's no-socket `$5A`). A `$FF41`/`$FF42` access with
the port on costs core 1 one flash call and two atomic loads (link state, the other side's
index); nothing runs per instruction or per line. `dw_client.cpp` is a task on core 0
(priority 1, 3 KB stack): DNS/connect (3 s timeout, `TCP_NODELAY`), then a loop that sends what
the CoCo wrote and reads only what the rx ring can take (the rest waits in lwIP: TCP flow
control). Core 1 sends no notification, so no FreeRTOS call and no new IRAM code is on it.

**Pacing (fix round 2).** The first build waited in `select()` with a 1 ms timeout for as long
as the link was up: on the board (0d46156, VGA_STATS, pyDriveWire, idle at the BASIC prompt)
that put core 0 at 87.5 % load against 33.7 % with WiFi alone, as each lwIP call takes its
locks. Now (`DwPacer`, dw_logic.h, host-tested):
- *Active*, from a send until the reply's first byte (1 s at most), and then until 20 ms pass
  with no byte either way: `select()` on the socket with a 1 ms timeout, so a reply goes into
  the ring as it lands and the reply latency is as before.
- *Idle*, the rest of the time: `vTaskDelay(1)` and a look at the tx ring (two atomic loads, no
  lwIP), and one `recv(MSG_DONTWAIT)` every 500 ms to see the socket is still there (a close
  or an error, or bytes the server sent on its own). The first byte the CoCo writes is picked
  up within one tick.
Software that polls the server all the time (NitrOS-9's virtual channels) keeps it active, as
it should. The controller measures the idle and active core-0 load on the board.

**CoCo reset (fix round 2).** The connection is kept. The first build closed and reconnected,
and pyDriveWire (listening with backlog 0, one connection at a time, as FujiNet-PC) stayed on
the old connection and ignored the new SYNs: every reconnect failed with 116 (ETIMEDOUT) until
the server was restarted. Now the port shows nothing waiting from the reset until core 0 has
flushed rx, dropped the old request (the ring's pre-reset bytes and the unsent rest) and drained the old reply
until 50 ms pass with no byte (500 ms at most, `DwResync`). DriveWire has its own opcodes to
resync a server (OP_RESET, OP_INIT); whether HDB-DOS sends one when it starts is for the board
to show. A reset in the middle of a request leaves the server waiting for the rest of it, so
the next command's first bytes may complete it: expect one failed command after such a
reset (HDB-DOS retries). What the CoCo writes after the reset is kept and sent after the drain. A deliberate close
(WiFi lost, `dwShutdown` for a restart) sends a FIN and waits up to 200 ms for the server's.

**A drop before the reply (Task 52).** After a board reset, pyDriveWire still held the dead
connection; the board's new one went into its backlog and HDB-DOS's 5-byte boot request went
out in full, unread. The server's restart reset the link (`Failed (104)`), and the request
was lost with it: HDB-DOS waited until a CoCo reset (board, t48). Now the client keeps a copy
of the bytes sent since the server's last byte (`DwReplay`, 512 B of internal RAM, taken with
the socket buffers only when DriveWire is on) and, on the next connection, sends it first,
then the unsent rest of the chunk and the tx ring. The board recovers by itself only in this
case: `dw_rom=standard`, one whole HDB-DOS disk request in flight (`OP_READEX` $D2,
`OP_REREADEX` $F2, 5 bytes; `OP_WRITE` $57, `OP_REWRITE` $77, 263 bytes, as pyDriveWire's
`dwconstants.py` and `cmdReadEx`/`cmdWrite` read them, with nothing queued behind it; or the
start of one with exactly its rest queued), and a drop before the server's first reply byte.
More queued than the request's own bytes means the CoCo has moved on (a client that does not
wait after a request), so the copy would go out as a duplicate or a false start: skipped (Task
52 fix 2). When a skipped copy is a request's start with its rest queued, the rest is dropped
with it, so it never reaches the server as a fragment. Anything else would reach a fresh
server as a new command and leave the link out of step: a READEX's 2-byte checksum alone (its
first byte, about the sector's mean, often reads as an opcode), two commands, a fragment,
NitrOS-9's virtual channels. The timeout ROM is left out too: it gave up after 2 s, so the
replay's reply would land after HDB-DOS's own retry. Those copies are dropped and counted
(`replaySkipped`), as are copies older than 120 s (since they last went out) and those tried on
3 connections; then the standard HDB-DOS still needs a CoCo reset. The copy stays after a
replay until the reply's first byte, so a replay into a stale server's backlog (the server
lost, pyDriveWire still holding the old connection, then restarted) goes again on the
connection after. The first byte received clears the copy (the CoCo may have taken part of
the reply), and so does a CoCo reset (on the connection, or while it is down). Past 512
unanswered bytes nothing is kept (`replayOverflows`). A write may reach the server twice: the
same sector, no harm. `replays=`, `replayOverflows=` and `replaySkipped=` on the counters
line, `replays`, `replay_overflows` and `replay_skipped` in the debug API, and a `replay`
event in `/api/becker`'s net trace. The age limit was 30 s in the fix round and is 120 s
since Task 53: an old READEX or WRITE is still the one the standard HDB-DOS waits on (a CoCo
reset clears the copy), and 30 s was short for a pyDriveWire restart by hand.

**A fixed local port (Task 53).** The stale connection above came back after every power
cycle, flash or reset of the board (since Task 44): pyDriveWire kept serving the dead
connection (ESTAB, Recv-Q 0) and the board's new one sat in its backlog (ESTAB, Recv-Q 10),
the menu showing Connected and HDB-DOS hanging at boot until pyDriveWire was restarted. Now
every connection goes from local port 48504 (`DwLocalPort`, dw_logic.h; below lwIP's
ephemeral range 0xC000-0xFFFF, so no other socket of the board gets it). After a power cycle
the board's SYN carries the dead connection's 4-tuple: Linux answers a SYN on an established
connection with a challenge ACK (RFC 5961 4.2, `tcp_validate_incoming`), lwIP in SYN_SENT
answers an ACK with a RST whose sequence number is that ACK's ack number, the server's
RCV.NXT, which Linux takes (an exact match, RFC 5961 3.2) and resets the dead connection, so
pyDriveWire's read fails and it goes back to `accept()`; lwIP sends the SYN again at once
(esp-lwip `tcp_in.c`, SYN_SENT: "Resend SYN immediately", at most TCP_SYNMAXRTX = 6 times),
and that one reaches the listener. So the first try connects within a few round trips, well
inside the 3 s connect timeout and before DwLink's first 1 s backoff. Should Linux's
per-socket challenge-ACK rate limit (500 ms) skip the ACK, the try times out after 3 s and
the next one, 1 s later, does the dance: about 4 s, against a standard HDB-DOS that waits
for its boot request forever. The socket gets SO_REUSEADDR (ESP-IDF builds lwIP with
SO_REUSE = 1), so the board's own TIME_WAIT (2 MSL = 120 s, TCP_MSL 60 s) after a close it
started does not fail the bind; lwIP's `tcp_connect` still refuses the same 4-tuple while
that TIME_WAIT lasts (EADDRINUSE), and that try then goes from an ephemeral port
(`portFallbacks=` on the counters line, `port_fallbacks` in the debug API, a `dw: local port
48504 not usable` line). ESP-IDF builds lwIP without SO_LINGER, so the TIME_WAIT cannot be
skipped. After a close with the server reachable the server got the FIN and holds nothing
stale. After a WiFi loss it may not have: the FIN waits in FIN_WAIT_1 (retransmitted, RTO 3 s
with backoff, up to TCP_MAXRTX = 12), then FIN_WAIT_2 (up to 20 s) and TIME_WAIT (120 s),
and the server may still hold the 48504 connection. A connection from an ephemeral port would
then live until the next drop, and a power cycle meanwhile would meet a stale connection on
that port, which the SYN from 48504 does not name: the old hang.

**Back to the fixed port (Task 53b).** So while the link is on an ephemeral port, at an idle
moment (`DwPortReturn::idle`, dw_logic.h: the pacer idle, the tx ring and the chunk empty,
everything read by the CoCo, nothing sent since the server's last byte, no copy, no CoCo reset
pending) and at most every 10 s, the client asks whether 48504 is free on the board: a bind on
a scratch socket without SO_REUSEADDR. lwIP's `tcp_bind` (tcp.c, 2.1.3-esp) then checks all
four pcb lists, TIME_WAIT included (`max_pcb_list = NUM_TCP_PCB_LISTS` unless SOF_REUSEADDR),
and with INADDR_ANY any pcb on the port is ERR_USE; the bound, unconnected pcb is CLOSED, so
`close()` frees it at once (`tcp_close_shutdown`, `case CLOSED`), no TIME_WAIT. Port free:
the link is closed gracefully (the server reads a FIN and goes back to `accept()`) and the
board reconnects from 48504 at once (`portReturns=`, `port_returns`, `dw: local port 48504
free again`). A stale 48504 connection still on the server is cleared by that SYN, as after a
power cycle. A request in flight is never cut: the move also needs 2 s (`DwPortReturn::kMoveQuietMs`) with
no byte either way, counted in running time only, and never while the machine is paused
(`g_paused`: menu, debug API, screenshot), so it cannot fall in the gap where a READEX waits
for the CoCo's checksum. The look and the close are in the same pass of
the loop, nothing is sent between them, and a request the CoCo writes from then on waits in
the tx ring and goes first on the new connection (and were one already out, Task 52's replay
would send it again). The cost is one reconnect at a quiet moment: a few hundred ms normally; with a stale
48504 connection still on the server about 4 s (the SYN is dropped while the server's accept
queue still holds the old connection, one `Failed (116)` and the 1 s retry).

A pyDriveWire restart leaves the PC's side of `65504 <-> 48504` in TIME_WAIT for 60 s; the
board's SYN into it draws an ACK, lwIP's RST clears it and the next SYN connects, unless the
PC has `net.ipv4.tcp_rfc1337 = 1` (RST ignored in TIME_WAIT): then the reconnect can take up to
about 60 s. The default, and the development PC's setting, is 0.

**Latency.** Core 1 runs a frame of CoCo time in a burst (about 9.4 ms of the 16.7 ms period at
0.89 MHz, above) and then sleeps. The CoCo sees a reply only while it runs, so a request and
its reply that do not fit in what is left of the burst wait for the next frame: a round trip
is about one frame at worst, a few ms (the LAN and the 1 ms poll) at best. HDB-DOS reads a
sector in two exchanges (`OP_READEX` + 256 bytes, then the checksum + 1 byte), so expect one to
two frames a sector: about **7.5 to 15 KB/s** expected from the emulator's side alone.

**Measured (ca27669, VGA_STATS, 0.89 MHz, WiFi, pyDriveWire v0.6 with `dw server timeout 5`
and its hex-dump logging on, 2026-11-07).** A big LOADM, from the `/api/becker` net trace of
63 sectors over 5.2 s: **3.1 KB/s, 12 sectors/s, about 82 ms a sector**. Per sector (median,
µs from the client's send/recv events):

| Step | Median | Max | Whose time |
|---|---|---|---|
| `OP_READEX` sent -> 256 bytes in | 41960 | 79588 | server + WiFi |
| 256 bytes in -> checksum sent | 6903 | 9219 | CoCo (HDB-DOS sums the sector) |
| checksum sent -> status byte in | 23488 | 47336 | server + WiFi |
| status in -> next request sent | 18869 | 22900 | CoCo (LOADM, the frame burst) |

The two server round trips take 65 ms of the 82, against a 7-12 ms ping to the board, so the
server side sets the speed: pyDriveWire writing a hex dump of every packet to its log is the
first suspect. Measure again with its logging off before changing the client. The CoCo's own
26 ms is about one and a half frames, as expected above. `maxReplyMs` was 7 and `slow` 0: no
stall on the emulator's side.
`dw: ... maxReplyMs=` is the longest time from server bytes into the ring to the CoCo having
read them all (TTGO's `dw_client_max_reply_ms`); more than one frame means a stall on the
emulator's side, not the network's.

Serial: `ROMs loaded: coco3.rom, cartridge hdbdw3bc3.rom, Becker port on`, the presence of both
HDB-DOS files, then `dw: Waiting for WiFi`, `dw: Connecting host:port`, `dw: Connected
host:port`, `dw: Failed (errno), retry in N s`, each with a counters line (`to server`, `from
server`, `coco read/wrote`, `txDropped`, `underruns`, `connects`, `lost` for servers lost to
the TCP keepalive (`dw: Server lost`, Task 49), `maxReplyMs`, `slow` for replies over 400 ms,
`resets` and `discarded` for CoCo resets on the connection and the old-reply bytes thrown
away, `replays`, `replayOverflows` and `replaySkipped` for unanswered requests sent again on a
new connection, copies past 512 B and copies not sent again, `portFallbacks` for tries from an
ephemeral port, the fixed local port busy, `portReturns` for links closed at an idle moment to
go back to it); with VGA_STATS the counters line comes every second, with the task's `stackFree`.

| Build (Task 44) | `.iram0.text` | IRAM free | `.dram0.data` | `.dram0.bss` | static DRAM left |
|---|---|---|---|---|---|
| plain | 127691 | 2352 | 26772 | 55608 | 42192 |
| VGA_STATS | 128231 | 1812 | 26884 | 57752 | 39936 |

IRAM +144: `readScs`/`writeScs` +43 and +33 (the enabled check and the call) and `strstr`
(lwIP's DNS; str* stay in IRAM). `atoi`, linked by lwIP sockets' `netif_find`, is moved to
flash by extra_script_iram.py (fix round: nothing in IRAM calls it). Static DRAM about
-4.1 KB in both layouts: the rings (2.5 KB) and lwIP's socket and DNS state; the client's two
512-byte socket buffers come from the heap only when DriveWire is on.

## IRAM for WiFi (Task 41)

Linking WiFi (`esp_wifi_init`/`esp_wifi_start`) adds about 16.1 KB to `.iram0.text`, almost
all of it prebuilt (libphy, coexist, rtc, freertos, pp). At e7a2603 IRAM had 2448 bytes free,
so `extra_script_iram.py` moves code that never runs from an interrupt or with the flash
cache off to flash, without patching FabGL or the framework:

- FabGL's `BitmappedDisplayController` drawing code, its `Rect` helpers and `SoundGenerator`
  (about 7.3 KB): their `.iram1.*` sections are renamed to `.text.*` after compiling and before
  archiving. Nothing here draws through that class or starts that generator.
- libc time, stdio, `strtol`/`strtoul`/`sccl` and `getenv_r` objects (about 8.7 KB, code and
  rodata): a filtered copy of the framework's `sections.ld` in the build dir, found first by
  `-T sections.ld`. `mem*`, `str*`, ctype, `itoa` and `utoa` stay in IRAM (the VGA interrupt,
  core 1, `abort()` and `__assert_func` use them).

IRAM free is `0x400A0000 - _iram_end`. Static DRAM left is the top of `dram0_0_seg`
(0x3FFDC200) minus `_heap_start`.

| Build | `.iram0.text` | IRAM free | `.dram0.data` | `.dram0.bss` | static DRAM left |
|---|---|---|---|---|---|
| plain, before | 127595 | 2448 | 19532 | 37880 | 67160 |
| plain, after | 111031 | 19012 | 19360 | 37880 | 67336 |
| VGA_STATS, before | 128111 | 1932 | 19644 | 40024 | 64904 |
| VGA_STATS, after | 111547 | 18496 | 19472 | 40024 | 65080 |
| WiFi probe, plain | 127271 | **2772** | 26196 | 51512 | 46864 |
| WiFi probe, VGA_STATS | 127787 | **2256** | 26308 | 53656 | 44608 |

The WiFi probe is a scratch build, not in the tree. It adds this to sysTask after "input up":
`esp_netif_init(); esp_event_loop_create_default(); esp_netif_create_default_wifi_sta();
wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT(); cfg.wifi_task_core_id = 0;
esp_wifi_init(&cfg); esp_wifi_set_mode(WIFI_MODE_STA); esp_wifi_start();`
(with `esp_wifi.h`, `esp_netif.h` and `esp_event.h`).
Both link. A scan of the final images finds no direct call and no literal from IRAM code into
the moved code. The one IRAM reference is `esp_reent_init` storing the address of `_cleanup_r`,
which is not a call.

## Host throughput (Task 11)

These are HOST figures only. They say nothing about ESP32 speed; the on-device
measurement is Task 17.

Benchmark: `test/test_bench` boots the real ROMs, types
`10 POKE65497,0:A=A+1:GOTO10` and `RUN` through the key matrix, then times 600
frames. The test confirms BASIC is actually running (simple variable `A` is
found and changes during the timed run) and that the machine is in fast mode.

| Metric | Value |
|---|---|
| Host time per emulated frame | ~45 us (vs. 16683 us real-time budget) |
| Emulated CPU cycles per frame | 29802.5 (expected 262 x 113.75 = 29802) |

Host: CPU "Intel Core i7-14700", `gcc` 13.3.0, PlatformIO `native` env,
flags `-std=gnu++17 -O2 -Isrc`, single thread.

Re-run: `COCO_ROMS=<dir> pio test -e native -f test_bench -v`
