# MAME HD6309 reference traces

Host tooling for Task 24. It runs hand-assembled HD6309 test programs on MAME's
own HD6309 (machine `coco3h`, a CoCo 3 with an HD6309E) and records the CPU
state before every instruction and at every interrupt entry. The results are
committed in `test/test_cpu6309/ref/`, so the tests never need MAME. Task 25's
CPU core must replay them register for register and cycle for cycle.

| File | Purpose |
|---|---|
| `progs.py` | The test programs and the shared runtime (handlers, vector stubs). Each instruction is written out as bytes with its mnemonic as a comment. Only branch offsets and the table-driven sweeps are computed. |
| `runner.lua` | MAME autoboot script: boots to BASIC, then loads, traces and stops each program through the debugger. |
| `regen.py` | Builds a throw-away rompath, runs MAME, converts the raw traces into `test/test_cpu6309/ref/*.txt` and checks them. |

## MAME used

- Binary: MAME built from source on Oct 13 2026. `-version` reports `0.289 (mame0289-1423-g8087a62cc00-dirty)`.
- Source: commit `8087a62cc00b50aaf2e3567b00d9deca8a707147` (Fri Oct 9 19:26:51 2026 +0300, "New software list items marked not working ..."). The local changes behind `-dirty` do not touch the 6309 or the CoCo.
- Machine: `coco3h` (`src/mame/trs/coco3.cpp:498`). CPU: `src/devices/cpu/m6809/hd6309.{cpp,lst}` and `base6x09.lst`.
- `regen.py` only runs the MAME binary: it never builds or writes in the MAME tree.

## Regenerating

```
export MAME=<path-to-mame>/mame COCO_ROMS=<path-to-roms>
python3 tools/mame6309/regen.py            # all programs; under a second here
python3 tools/mame6309/regen.py --verbose  # also list operand spelling differences
python3 tools/mame6309/regen.py --keep     # keep the /tmp scratch dir (raw .trace/.meta, mame.out)
python3 tools/mame6309/regen.py --from /tmp/mame6309.XXXX   # re-convert a kept run
```

Options `--mame PATH` and `--roms DIR` are also accepted. The MAME binary
defaults to `$MAME`, else `mame` on the `PATH`. The ROM directory defaults to
`$COCO_ROMS`; with neither that nor `--roms`, the script stops with an error.
Output is deterministic:
two fresh runs gave byte-identical reference files. Any change to a program
shifts the emulated time of all later programs, so the point at which
GIME-timed interrupts land can move. Check the `tfmirq_*` and `int_md*`
traces after editing programs.

### Command line

regen.py makes `/tmp/mame6309.XXXX/` and runs MAME there:

```
mame coco3h -rompath /tmp/mame6309.XXXX/roms -debug -debugger none
     -autoboot_script /tmp/mame6309.XXXX/run.lua -video none -sound none -nothrottle
     -skip_gameinfo -noreadconfig -noplugins
     -nvram_directory /tmp/mame6309.XXXX/nvram   (cfg, sta, diff, snap, inp likewise)
```

The rompath is built from symlinks: `coco3h/coco3.rom`, `coco_fdc/disk10.rom` and
`coco_fdc/disk11.rom`. `gime_ntsc/gime_charset.bin` is a 640-byte zero file,
because the GIME character ROM is not dumped here. It only feeds the video
generator, and MAME warns about its checksum. The scratch directory is deleted
at the end unless `--keep` is given.

## How MAME is driven

- **What did not work:** `-debug -debugger none -debugscript file`. The script's commands never ran, not even `printf` or `quit`, and MAME had to be killed.
- **What works:** a Lua `-autoboot_script` with `-debug -debugger none`.
  - `manager.machine.debugger:command(...)` runs debugger commands synchronously.
  - `emu.register_periodic` callbacks keep running while the debugger is stopped.
  - So the script can stop the CPU at an instruction boundary (a breakpoint), set it up, and `go`.

**Per program** (`runner.lua`):

1. **Boot.** Run 3 s of emulated time to the BASIC prompt, then break at `$A7D5`, BASIC's keyboard wait loop. Later programs start from the stop at the previous program's end breakpoint.
2. **Quieten the interrupt sources.**
   - PIA0/PIA1: clear the CA1/CB1 enables (control registers bit 0), then read the data registers to clear their flags.
   - GIME: write `$FF92`/`$FF93` = 0. This also drops the GIME's IRQ/FIRQ outputs.
   - FDC: write FD-502 DSKREG `$FF40` = 0 (DDEN gates WD1793 INTRQ onto NMI), and read the WD status `$FF48` to clear INTRQ.
3. **Load.** Zero `$0000-$7FFF` and `$FE00-$FEFF` (RAM). Write the program and its data, and read every byte back. `$FFF0-$FFFF` is ROM and is only compared.
4. **Set registers.** Set every register through `cpu.state[...]` (MD = 0), then turn the trace on:
   ```
   trace <name>.trace,maincpu,noloop,{tracelog "s %04X %02X %02X %02X %02X %04X %04X %04X %04X %02X %02X %04X %02X %d ",pc,a,b,e,f,x,y,u,s,dp,cc,v,md,totalcycles}
   ```
   - A `tracelog "S ..."` line records the initial state, because the first instruction's hook has already fired at the stop.
   - The debugger adds MAME's disassembly to each line, and writes `(interrupted at XXXX, IRQ n)` when an interrupt is taken.
5. **Run.** `bpset <end>` and `go`. Every program ends in `BRA *` at `end`.
   - The breakpoint fires after the trace line for `end` is written, so the last state is the final one.
   - On stop, the script dumps the check regions.
   - Runaways stop after 2 emulated seconds and are reported.
6. **Watch outside RAM.** While a program runs, read and write taps record every access to `$8000-$FDFF` (BASIC in RAM, not loaded by us) and `$FF00-$FFEF` (I/O). regen.py fails if any access is outside the expected I/O list (see below).

**Interrupts.** Interrupts are used only in `tfmirq_*` and `int_md*`. In those, the program arms them itself:

- **IRQ and FIRQ:** write `$FF90` = `$FC` (BASIC's `$CC` plus IEN|FEN), then `$FF92`/`$FF93` = `$10`. The GIME's horizontal-border interrupt then fires once per scan line, about every 57 cycles at 0.89 MHz.
- **NMI:** write `$FF40` = `$20` (DDEN), then `$FF48` = `$D8` (WD1793 force interrupt, immediate).
- **Handlers:** each handler disarms its source before `RTI`: `CLR $FF92`, `CLR $FF93` or `CLR $FF40`. CLR's dummy read of that register is the only I/O read in the runs, and CLR's result does not depend on it.

These I/O writes go to plain RAM on a flat test bus and do nothing there. The
replay asserts the lines itself, at the points the trace records.

## Shared memory map (all programs)

| Address | Contents |
|---|---|
| `$0000` | `JMP $0F40`. The 6309 trap vector `$FFF0` holds `$0000` in the CoCo 3 ROM. |
| `$0F00` IRQ, `$0F10` FIRQ, `$0F20` NMI | Handler: `CLR` the source register, `INC` a counter, `RTI` |
| `$0F40` trap | `BITMD #$80`, `BITMD #$40`, `INC $0F86`, `RTI` |
| `$0F50` SWI3, `$0F58` SWI2, `$0F60` SWI | `INC` a counter, `RTI` |
| `$0F80-$0F86` | Counters: IRQ, FIRQ, NMI, SWI, SWI2, SWI3, trap |
| `$1F00-$21FF` | Pattern data where a program asks for it. Every byte is in `$10-$3F`, so any pointer read from it stays in RAM. |
| `$3000-$30FF` | Direct page (DP = `$30`) |
| `$6000-` | Program, above every EA the indexed sweep can form |
| `$7D00-$7FFF` | Stacks: U = `$7E00`, S = `$7F00` |
| `$FEEE-$FEFF` | `JMP` stubs that the ROM vectors point at |
| `$FFF0-$FFFF` | Vectors, as in the CoCo 3 ROM |

**Initial registers** (unless a program says otherwise):

| Register | Value |
|---|---|
| A, B, E, F | `$00` |
| X | `$2000` |
| Y | `$2100` |
| U | `$7E00` |
| S | `$7F00` |
| DP | `$30` |
| CC | `$50` |
| V | `$A55A` |
| MD | `$00` |

Every program starts with `LDS #$7F00` and then `LDMD #$00` or `#$01` (`int_md*`: `#$00`-`#$03`). The `LDS` arms NMI on a fresh CPU, and the `LDMD` sets the mode.

## Reference file format (`test/test_cpu6309/ref/<name>.txt`)

```
# comments
name alu_emu
org 6000                 first instruction
end 631B                 the final BRA *; the last state is here
mem 0000 7E0F40          initial memory, hex, up to 64 bytes a line; everything else is 0
check 1F00 0600          regions compared at the end
s PC A B E F X Y U S DP CC V MD cycles ; disassembly
i IRQ 601E               interrupt entry; the address is the PC it interrupted (pushed)
final 3000 F000...       non-zero bytes of the check regions at the end; the rest is 0
done
```

- **`s` lines.** Each `s` line is the state at an instruction boundary, before the instruction at PC executes.
  - `cycles` counts from the first `s` line, which is the initial state at cycle 0.
  - Between two `s` lines exactly one instruction executes. Traps and SWIs need no special line: the next state is in the handler.
- **`i` lines.** An `i` line between two `s` lines means: the instruction at the first `s` executed, then the CPU took that interrupt, and the second `s` is the state at the handler's first instruction.
  - To replay it, assert the line after that instruction, run one interrupt entry, and release the line. The handlers disarm the source before `RTI`, so a level line never needs to stay up.
  - Two `i` lines in a row: an NMI was taken right after another entry, before the handler's first instruction (see "Doubtful behaviour").
- **`i` after a TFM.** When the `s` before an `i` is a TFM, MAME aborted the TFM part-way. MAME's TFM checks for pending interrupts before each byte, rewinds PC by 3 and returns.
  - The bytes moved before the abort are the drop in W between the TFM's `s` line and the handler's `s` line. This can be 0.
  - After RTI, the TFM is fetched and traced again, and finishes.
- **Disassembly.** The text after `;` is MAME's disassembly. Where MAME's trace showed `FCB` for code it executed, the line carries the hand-written mnemonic plus `[MAME trace disassembly showed: ...]`.
- **Reading the files.** `test/test_cpu6309/ref_reader.h` parses the files. `fillMemory()` builds the flat 64K image, and `expectedFinal()` gives the expected check regions.

## Programs and coverage

Each of the first 12 rows runs twice: `_emu` (MD = 0) and `_nat` (MD = 1).

| Program | Covers |
|---|---|
| `alu` | 6809 8/16-bit ALU with edge values (carry, half carry, overflow, DAA, MUL, SEX, ABX); NEG..CLR on A, B and memory (direct, indexed, extended); every opcode of columns `$9x-$Bx` and `$Dx-$Fx`; old-opcode timing in native mode |
| `ctl` | All 16 short and long branches, each taken and not taken under several CC values; BSR, LBSR, JSR (extended, direct, indexed, indirect), JMP (three forms), RTS, `PULS PC`; PSHS/PULS/PSHU/PULU over each register and all at once; basic EXG/TFR; LEA; SWI, SWI2, SWI3 and RTI |
| `imm` | OIM/AIM/EIM/TIM (direct, indexed, extended); LDQ #; SEXW over edge values; BITMD; LDMD switching modes mid-program (`$00`-`$03`) |
| `page2` | ADDR..CMPR with 16/16, 8/8 and mixed (promoted) pairs, the 0 register, CC/DP destinations and a PC destination; PSHSW/PULSW/PSHUW/PULUW; the D and W inherent ops over edge values; SUBW..ADDW, CMPY/LDY/STY in all modes; LDW/STW; LDQ/STQ; LDS/STS |
| `page3` | E/F inherent ops; SUBE/CMPE/LDE/ADDE/STE and the F set in all modes; CMPU/CMPS; MULD/DIVD/DIVQ in each addressing mode |
| `divmul` | DIVD and DIVQ: sign combinations, range overflow, 2's complement overflow, zero dividend, divide by zero (trap). MULD sign and edge cases |
| `bitops` | BAND, BIAND, BOR, BIOR, BEOR, BIEOR, LDBT, STBT on CC, A and B, various bit pairs |
| `indexed` | All 256 indexed post-bytes through `LDA`: 5-bit offsets, auto inc/dec, accumulator offsets A/B/D/E/F/W, n8/n16 offsets, PC-relative, `[n16]`, and the W modes `,W` `n,W` `,W++` `,--W` with their indirect forms. The four illegal post-bytes (`$92 $B2 $D2 $F2`) run last and trap. Plus LEA through the W and E/F modes |
| `tfrexg` | TFR with every source 0-F into every destination except PC (240 pairs); EXG for every pair without PC (225); TFR D/X/Y/U/W/V,PC and EXG X,PC / PC,Y with controlled targets |
| `tfm` | TFM in all four forms, with each of D, X, Y, U and S; overlapping ranges; W = 0; invalid register codes (trap with W ≠ 0, no trap with W = 0) |
| `tfmirq` | TFM aborted by IRQ and by FIRQ part-way and resumed, across the forms; some cases abort before the first byte |
| `illegal` | 19 page-0, 14 page-2 and 12 page-3 illegal opcodes, trapping to `$FFF0` and setting MD bit 6 |

The `int_md0`-`int_md3` programs run once each, at MD = `$00`/`$01`/`$02`/`$03` (emulation/native, FIRQ partial/entire state). Each covers:

- IRQ, FIRQ and NMI entry and RTI;
- IRQ and FIRQ raised on the same edge (FIRQ first, then IRQ after its RTI);
- SWI, SWI2 and SWI3.

**Opcode coverage**, counted against MAME's `hd6309.lst` dispatch tables (both modes):

| | Executed | Not executed |
|---|---|---|
| Page 0 | 233 of 237 entries | `$10`/`$11` (prefixes), `SYNC`, `CWAI` |
| Page 2 | All 121 | |
| Page 3 | All 83 | |
| Indexed post-bytes | All 256 | |

There are 28 files, 6554 states and 528 KB in all.

## Known limits

- **SYNC and CWAI are not traced.** Their wait ends when a GIME-timed interrupt arrives, and the trace cannot say when the line rose.
- **MAME only shows when an interrupt is taken, not when its line went up.** That is enough for replay at instruction boundaries. Inside TFM, the abort point has to be derived from W.
- **Cycle counts are per instruction, as MAME totals them.** Bus-cycle placement inside an instruction is not recorded.
- **Memory is only compared at the end**, and only in the check regions: `$0F80-$0F87`, `$1F00-$24FF`, `$3000-$30FF` and `$7D00-$7FFF`.
- **8-bit register-register ops with CC, DP or 0 as the source are not traced.** MAME's 8-bit `read_operand()` has no case for them and stops with `fatalerror("Unexpected")`. Examples: `ADDR 0,A` (`$10 $30 $C8`) and `ADDR CC,A`.
- **MAME's trace disassembly is sometimes wrong** (148 places; execution is unaffected):
  - It shows `FCB` for `$1050`/`$1057`/`$1058`, which its CPU core executes (see below).
  - It shows `FCB` for the next opcode after one of those or after an illegal `$10`/`$11` opcode. Even `JMP $0F40` at `$0000` and `BITMD` at `$0F40` are affected.
- **The GIME character ROM is a zero stand-in.** It does not affect the CPU.

## Doubtful MAME behaviour (recorded as is, not fixed)

1. **NEGW, ASRW and ASLW** (`$1050`, `$1057`, `$1058`) execute as W versions of NEG, ASR and ASL. The real 6309 doesn't have them, and MAME's own disassembler treats them as invalid. The traces include them (`page2_*`).
2. **LDMD** loads all 8 bits into MD and sets N, Z and V like an ordinary load. Hitachi documents only bits 0-1 as writable and CC as unaffected.
3. **BITMD** tests any MD bit and does not clear bits 6/7 after reading them, so the trap flags stay set (see `illegal_*`, `divmul_*`). The real chip clears the bits it tests.
4. **DIVD and DIVQ:**
   - A correct quotient of exactly -128 (DIVD) or -32768 (DIVQ) is flagged as 2's complement overflow (N|V set). Examples: `$FF80/1`, `$0080/$FF`, `$FFFF8000/1`.
   - On range overflow with a negative dividend, D/Q is left holding the negated dividend (from the source; not visible in the chosen values).
5. **Timings that MAME's source calls guesses:**
   - OIM/AIM/EIM/TIM ("this is just a guess");
   - TFM's per-byte and final timing;
   - `JSR` indexed taking one cycle less in native mode ("dubious, but the old core did this").
6. **TFM with an invalid register code** traps only when W ≠ 0, because the codes are checked inside the transfer loop. An aborted TFM re-fetches its three opcode bytes on resume, and those cycles count again.
7. **One WD1793 forced interrupt gives two NMI edges in MAME's CoCo FDC/cartridge-line model.** The second NMI is taken right after the first entry, before the handler runs (`int_md1`-`md3`; `int_md0` got only one). The CPU behaviour is correct for two edges; the double edge is a machine-side artifact.
