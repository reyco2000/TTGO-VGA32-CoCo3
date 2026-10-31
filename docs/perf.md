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
