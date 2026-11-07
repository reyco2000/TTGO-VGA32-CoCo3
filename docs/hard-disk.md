# Hard disk (.vhd)

Two virtual hard disks, ported from MAME's `src/mame/trs/coco_vhd.cpp` and the wiring in
`coco.cpp` (`ff60_read`, `ff60_write`, `current_vhd()`); MAME's `coco3` fits two. Code:
`src/emu/vhd.*`, with the bus decode in `src/emu/coco3.cpp` and the file side in
`src/platform/sd_disk.cpp`.

## Registers

| Address | |
|---|---|
| `$FF80-$FF82` | Logical record number (LRN), high byte first. A record is 256 bytes. |
| `$FF83` | Write: command, 0 read, 1 write, 2 flush. Read: status. |
| `$FF84-$FF85` | Buffer address, high byte first: a CPU address, through the MMU. |
| `$FF86` | Write: drive select, 0 or 1. Any other value leaves `$FF80-$FF85` floating. A reset selects 0. |

Status: `$02` nothing mounted, `$FF` mounted and no command since, `$00` done, `$FE`
unknown command, `$05` failed (a read-only file refuses writes this way). Only `$FF83`
reads as anything but 0 in `$FF80-$FF85`.

A read past the end of the file gives zeros, and a last record cut short is padded with
them. A write past the end grows the file, with zeros in between. The image is the bare
records: no header, any size.

## How it differs from MAME

MAME does the whole command inside the `$FF83` write. Here the sector goes to the disk task
on core 0, as a floppy's does, and the CPU is held until it is done and copied: emulated time,
video and sound go on meanwhile, so a command takes some milliseconds of emulated time
(a cache hit a few emulated lines). The instruction after the write sees the final status, as
in MAME. A reset or a remount in the middle of a command lets the CPU go at once; the read's
bytes are not copied, and a remounted drive keeps its `$FF`.

A write may grow the file by 64 MB past its end at most; further out it fails with `$05`.
MAME grows it to any LRN, but here the zeros are written by the disk task on core 0, and a
wild LRN would keep it busy for minutes with every other disk waiting. A file can't pass
4 GB (FAT) either way.

Sectors go through the disk task's write-through cache, shared with the floppies (eight
entries, drives 4 and 5 keyed by LRN). The image is never loaded whole. Writes reach the
card within 500 ms, on Flush (command 2), and when the F3 menu opens (unless a mount from the
debug API is still running after 3 s; then within 500 ms of its end). That 3 s bound is on the
disk-layer lock only: a disk task busy with a long CoCo request, such as a VHD write that
grows the file, still holds the F3 menu up until it is done.

## Using it

F3, then "Hard disk 0" or "Hard disk 1": the folder browser lists `.vhd` files only. The
Eject row takes `<-` `->` to choose a floppy drive or a hard disk. Mounts are not kept
across a power cycle. At most four image files are open at once (two drives and two hard
disks); New blank disk needs one of the four free.

NitrOS-9 reaches the drives through its `emudsk` driver, the one it uses on MAME: `/H0` is
drive 0 and `/H1` drive 1, on a boot disk built with them. Not yet tried on the board.
