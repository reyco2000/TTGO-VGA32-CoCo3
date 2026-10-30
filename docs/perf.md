# Performance notes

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
