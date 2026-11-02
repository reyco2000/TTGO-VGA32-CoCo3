# CoCo 3 audio on the TTGO-VGA32

This document covers how the emulated CoCo 3's sound gets from the 6809 to the speaker on
GPIO25. It also records the two fixes that removed the steady "tics" heard at normal speed
during Task 22.

## The path, end to end

```
 core 1 (emulation)                          core 0
 ─────────────────────────────────           ───────────────────────────────────────────
 6809 writes PIA → noteSound(cycle)          audio task (prio 6, polls every 2 ms)
          │  level × cycles summed                 │ reads I2S0.out_link_dscr
          ▼                                        ▼
 pushSample(): 1 sample per scanline  ──►  AudioRing<1024>  ──►  AudioFeed::fill()
 (262 per frame, time-weighted avg)        (lock-free SPSC)      (start level, drops, mute)
                                                                   │
                                                                   ▼
                                           4 DMA buffers × 64 samples (≈4.1 ms each)
                                                                   │  I2S0 in DAC mode
                                                                   ▼
                                                     built-in 8-bit DAC → GPIO25
```

### 1. The sound level (src/emu/coco3.cpp, `soundLevel`)

This follows MAME's `coco12.cpp coco_sound()` and `mc14529.cpp`:

- The 6-bit DAC (PIA1 PA bits 7-2) reaches the speaker through **channel 0** of the
  analogue mux. The mux address comes from PIA0 CA2 and CB2.
- Channels 1-3 are the cassette, the cartridge SND line and ground. They are not emulated,
  so they give the idle level `kAudioIdle` (0x7E), not 0. With 0, every mux change would
  click by half the range.
- PIA1 CB2 low inhibits the mux, which then holds its last value.
- The single-bit sound output (PIA1 PB1) is wired straight to the speaker. It adds 0xFC
  and clips at 0xFF.

Every PIA write that can change any of these calls `cpu.requestCycleNote()`. At the end of
that instruction the CPU calls `noteSound(cycle)` with the exact cycle within the line.

### 2. One sample per scanline, averaged over the line (`noteSound` / `pushSample`)

`runFrame` runs the 6809 one scanline at a time (262 lines a frame). After each line it
pushes **one 8-bit sample**.

The sample is the speaker level **averaged over the line, weighted by time**:

- `noteSound` adds `level × cycles` up to the cycle of each change.
- `pushSample` closes the line and divides by the cycles in it.
- Lines with no change skip the division.

The same code works at both clocks: a line holds more cycles in fast mode (1.79 MHz) but
still gives one sample.

### 3. The ring (src/emu/audio_ring.h)

`AudioRing<1024>` is a single-producer, single-consumer ring with atomic head and tail.
Core 1 pushes; core 0 pops. When the ring is full, `push` drops the sample and counts an
overflow; it never blocks emulation.

### 4. The feed (src/emu/audio_feed.h, `AudioFeed`)

Samples arrive one frame's worth at a time but leave at a steady rate, so the fill level
traces a sawtooth. `AudioFeed::fill` manages that:

- **Start:** output waits until the fill stops rising, then trims it to exactly
  `kStartFill` = 280, so the latency is the same on every start. If the fill passes
  `kHighFill` = 500 first, output starts anyway.
- **Drift:** while the fill is above 500, one sample is dropped per buffer. This covers a
  backlog after a slow frame, or an output clock slightly slower than the producer.
- **Running dry:** the last value is held, which counts as an underrun, and buffering
  starts again.
- **Mute** (the F3 menu): holds the last level so there is no thump and discards the
  queue. On unmute it starts as it does at power-on.
- **Word format:** each 16-bit word carries the sample in its high byte, which is what the
  DAC plays. The two halves of each 32-bit FIFO word are swapped, hence `words[i ^ 1]`.

### 5. The output (src/platform/audio_out.cpp)

I2S0 drives the built-in DAC on GPIO25 in DAC mode, the same channel setup as FabGL's
`SoundGenerator`. It runs from PLL_D2; VGA uses the APLL on I2S1.

- **Sample rate:** 80 MHz ÷ ((181 + 40/43) × 28) = **15704.6 Hz**, exactly 262 samples per
  16683 µs frame.
  - This is the rate samples arrive at. Playing the real CoCo's 15734 Hz would run the ring
    dry by 29 samples a second.
  - The cost is 0.19% low, about 3 cents flat.
- **DMA:** 4 descriptors in a ring, 64 samples (about 4075 µs) each, looping for ever.
- **No interrupts, no critical sections:** a task on core 0 at priority 6 polls every 2 ms
  and refills buffers the DMA has finished with. Nothing here can delay the VGA callback,
  and all the code stays in flash, not IRAM.
- **Latency:** about 18-32 ms in the ring plus about 8-12 ms in the DMA buffers.

### Where the DMA is: `out_link_dscr`

`I2S0.out_link_dscr` does **not** name the buffer being played. It names the descriptor
the DMA has prefetched, which is **two ahead** of the one being fetched:

```cpp
constexpr int kDmaDscrAhead = 2;
inline int dmaFetching(int dscr, int bufs) { return (dscr - kDmaDscrAhead + bufs) % bufs; }
```

- The I2S FIFO holds about 8 samples (about 0.5 ms), so the buffer being fetched is what you
  hear.
- `dmaRefill` fills, in order, every buffer from `next` up to the one being fetched, and
  never that one.
- In steady state it refills the buffer just finished, which the DMA reaches again 3
  buffers (about 12 ms) later. That 12 ms is the polling margin.

With 4 buffers, "2 ahead" and "2 behind" name the same buffer, so the sign cannot be
measured on this chain. It rests on the VGA chain on I2S1, which has many descriptors:
there, `out_link_dscr` is 3 past `out_eof_des_addr` in about 99% of callbacks. A
`static_assert(kDmaBufs == 4)` guards this: changing the buffer count needs a new
measurement.

## The tics: two causes, two fixes

The symptom was a steady tic on every note at normal speed (0.893 MHz), with `SOUND` and
`PLAY` alike. Fast mode (`POKE 65497,0`) sounded clean. The mouse and disk access made no
difference. There were no drops or underruns.

### Fix 1: average the level over each line (9e45a11)

**Before:** each line's sample was the level at the end of the line, a point sample.

- That moved every edge of a tone to a line boundary: up to 64 µs of jitter, repeating
  with the tone.
- The jitter folded high harmonics down into inharmonic tones, heard as steady tics.

**After:** the time-weighted average described in step 2.

- In the host test `test_sound_edges_keep_their_place_inside_a_line` (test/test_coco3; a 13.91-line square
  wave), edge jitter fell from 0.289 to under 0.05 lines.
- The PC builds' WAVs became clean. **The board still ticked**, so a second cause remained
  on the output side.

### Fix 2: never refill the buffer being fetched (20c5cc2, corrected in 4857bb7)

**Cause:** the old code took `out_link_dscr` as the current buffer and refilled `dscr + 2`.
With 4 buffers, that was **the buffer the DMA was fetching**.

- The poll landed 0-2 ms into each fetch, so the first 0-31 samples of each 64-sample
  buffer came from the previous lap: 256 samples (16.3 ms) old. The new samples followed.
- At 0.893 MHz, `SOUND 100` has a period of about 57.1 samples, and 256 samples is 4.48
  periods. The stale part was **half a period out of phase**, a loud splice every 4.1 ms.
- In fast mode the period is about 28.4 samples, and 256 is 9.005 periods. The stale part
  was **almost in phase**, so it could not be heard. That is why only normal speed ticked.

**How it was found** (Task 22c; logs in `.superpowers/sdd/.../t22a-logs/t22c/`):

- **Spectrum:** the board capture had lines at k × 245.38 Hz (the DMA buffer rate)
  ± 29.7 Hz, plus ±9.2 Hz sidebands.
  - 9.24 Hz = 500 Hz (the 2 ms poll) − 2 × 245.38 Hz. The poll timing showed in the
    output, which only a refill race can cause.
  - Modelling the race on the clean PC stream reproduced the same lines at similar levels.
- **Register probe** (scratch firmware): `out_link_dscr` moves as a buffer's last word
  enters the FIFO. Under the old policy, `dscr + 2` was the buffer being fetched in 11963
  of 11963 polls.
- **Check:** a scratch build checked every refill against `out_eof_des_addr + 1`. Over
  5876 refills, none hit the buffer being fetched. Underruns, overflows and late refills
  were all 0.

**Fix:** the `dmaFetching` / `dmaFirstRefill` / `dmaRefill` helpers in `audio_feed.h`,
used by `audioTask`.

- 20c5cc2 had the sign of the offset reversed. With 4 buffers it behaved identically, but
  review caught it, and 4857bb7 corrected it.
- `test/test_audio` builds the register from the measured relation (fetching + 2). It runs
  with 4 and 8 buffers and fails with the reversed formula.
- The cost is about 8 ms more output latency.

### Result on the board

`SOUND 100,100` at normal speed, captured at 48 kHz from the board's audio out and from the
emulators on the PC:

| Recording | Period | Autocorrelation | Strongest sub-fundamental line |
|---|---|---|---|
| Board before fix 2 (`capture_20261102_115730.wav`) | 3930.5 µs | 0.514 | −6.2 dB |
| **Board after fix 2** (`capture_20261102_132403.wav`) | **3623.2 µs** | **0.939** | **−20.7 dB** |
| PC build of this emulator (`native2_n_sound50.wav`) | 3623.8 µs | 0.967 | −28.5 dB |
| MAME (`mame_n_sound50.wav`) | 3604.6 µs | 0.966 | −28.6 dB |

The board now plays 276.0 Hz and repeats period after period like the reference. On
listening, 2026-11-02: "sound is perfect now". Fast mode had already sounded clean before
the fix.

## Checking it again

- **Host:** `pio test -e native -f test_audio`. The refill tests fail if the buffer being
  fetched is ever written.
- **Board, counters:** build with `VGA_STATS`. The serial log prints
  `audio fill=… underruns=… held=… dropped=… overflows=… lateRefills=…`. In normal running,
  underruns, overflows and late refills are 0. About 56 drops at boot are expected, from
  the start trim.
- **Board, by ear and capture:** at normal speed, `SOUND 100,100` and
  `PLAY "CDEFGABCDEFGAB"`, then the same after `POKE 65497,0` (`POKE 65496,0` to return).
  In a 48 kHz capture of `SOUND 100,100`, the period should be about 3624 µs with
  autocorrelation above 0.9.

## Known limits

- Pitch is 0.19% low (about 3 cents), the price of locking the sample rate to the frame.
- Cassette audio and the cartridge SND line are not emulated: mux channels 1-3 are silent.
- Changing `kDmaBufs` from 4 needs the `out_link_dscr` lead measured again; the
  `static_assert` in `audio_out.cpp` enforces this.
- If the audio task is held off for more than about 12 ms, the DMA replays a buffer from
  the previous lap. `lateRefills` counts these under `VGA_STATS`; none have been seen.
