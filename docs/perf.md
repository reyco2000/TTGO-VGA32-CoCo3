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
