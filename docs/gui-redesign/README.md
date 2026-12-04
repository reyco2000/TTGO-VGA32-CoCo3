# F3 menu redesign: Midnight

A design package for a new look of the F3 menu, with detailed colour icons, rounded
cards, inline controls and a modal dialog style. **Implemented** on branch `feat/menu-8bpp`
(Phases 0 to 5; see the Progress section of [REDESIGN_PLAN.md](REDESIGN_PLAN.md)).

It is adapted from the supervisor redesign of
[TTGO-VGA32-COCO](https://github.com/reyco2000/TTGO-VGA32-COCO/tree/main/docs/gui-redesign).
This emulator's menu is a port of that supervisor (see [../menu.md](../menu.md)), so the design
fits, but the file names, the screen size (640x240 here, 640x200 there) and the colour model
(this menu draws into its own pixel buffer) differ. Only the **Midnight** theme is in scope.

| File | What it is |
|---|---|
| [REDESIGN_PLAN.md](REDESIGN_PLAN.md) | The work in phases for this emulator: files, functions, tests, board gates and done-when criteria |
| [STYLE_GUIDE.md](STYLE_GUIDE.md) | The visual spec: colours (RGB565), Midnight tokens, fonts, components, icons and per-screen layouts at 640x240 |
| [poc/](poc/) | The approved Midnight mockups from the source repo. They are drawn at 640x200 and the source's menu tiles (WiFi where this menu has Machine), so treat them as the look, not exact coordinates |
| [`../../tools/gui_poc/`](../../tools/gui_poc/) | The Python renderer that drew the mockups (`pip install pillow; python3 tools/gui_poc/screens.py`), copied unchanged. It is the pixel reference for the icons |

![Main menu, Midnight](poc/01_main_menu_midnight.png)
![Disk Manager, Midnight](poc/03_disk_manager.png)
