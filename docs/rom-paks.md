# ROM Cartridges

How to load a cartridge ROM (`.ccc` or `.rom`) and how the emulator runs it.

Menu > Cartridge picks a ROM cartridge for the slot. It is read at boot, so it is saved in
`/coco/machine.cfg` as `cart=/coco/carts/game.ccc` (a path from the card's root; the file's
other lines are kept) and takes the slot from the next boot:

- **It replaces Disk BASIC, and HDB-DOS on a DriveWire boot.** With a cartridge in the slot
  there is no disk controller (the CoCo 3 has one slot, as MAME's): the floppy drives can still
  be mounted from the menu, but the CoCo does not see them. The hard disks at `$FF80` and the
  Becker port at `$FF41/$FF42` stay as they are (MAME takes `$FF41/$FF42` before the
  cartridge). Unload gives back the normal choice at the next boot.
- **The kind of cartridge goes by the file's size.** Up to 32 KB is a plain cartridge (MAME's
  `coco_pak`): a file under 32 KB is repeated to fill 32 KB, and in the GIME's 32K-external ROM
  mode its second 16 KB shows at `$8000` and its first at `$C000`, as MAME maps it. From 32 KB
  to 128 KB it is a bank-switched cartridge (MAME's `banked_16k`): 16 KB at a time at `$C000`
  (and at `$8000` too in the 32K-external mode), the bank chosen by a write to `$FF40`, bank 0
  after a reset. Empty files and files over 128 KB are refused. MAME picks the kind from its
  software list instead; the one difference known is *Mind-Roll*, a 32 KB cartridge that MAME
  runs as `banked_16k`: here it is a plain cartridge, and may not run.
- **BASIC starts it** as it does on a real CoCo: the cartridge ties its CART line to the Q
  clock, which interrupts through PIA1's CB1 (the FIRQ that jumps to `$C000`). As in MAME the
  line moves a few times at each reset and at each write to `$FF20`-`$FF2F`, not on every clock.
- **At boot**, the cartridge comes ahead of `disk11.rom` and HDB-DOS. A cartridge that is
  missing, empty, over 128 KB or does not fit in memory is a `rom:` line on Serial and the boot
  goes on with the normal choice. The `ROMs loaded:` line names it (`cartridge game.ccc (ROM
  pak, 8192 bytes, plain)`, the firmware's own log wording), and the debug API's `/api/bus`
  `cart_rom` too. The cartridge lives in PSRAM: 32 KB for a plain one, the file's size for a
  banked one of whole 16 KB banks, 128 KB otherwise.

---

[← Back to the README](../README.md)
