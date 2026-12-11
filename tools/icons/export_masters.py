# license:BSD-3-Clause
# copyright-holders:reyco
"""Writes the F3 menu's icon masters (docs/gui-redesign/STYLE_GUIDE.md, section 6) as RGBA
PNGs at logical size:

    tools/icons/large/<name>.png   34x28, the tiles and the dialog glyph
    tools/icons/small/<name>.png   16x12, the row icons

Most masters come unchanged from the approved mockups' renderer, tools/gui_poc/icons.py
(the Network tile is its WiFi tile). The ones this menu has and the source does not (machine,
the Machine tile's until Task 67, now only on the icon sheet; the language, keycap,
stop, cross and speedometer rows) are drawn here with the same Icon API and the same rules:
light from the top-left, a K outline, NAVY only as the large icons' (+1,+1) shadow.

Run from anywhere, isolated:  python3 -I tools/icons/export_masters.py
Then regenerate the C header: python3 -I tools/gen_icons.py
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..', '..'))
POC = os.path.join(ROOT, 'tools', 'gui_poc')

# The mockup library reads FabGL's font headers when it is imported (and downloads them if
# they are missing). Icons use no fonts: point it at PlatformIO's FabGL copy when there is
# one, so no download is needed.
_fabgl_fonts = os.path.join(ROOT, '.pio', 'libdeps', 'ttgo', 'FabGL', 'src', 'fonts')
if 'FABGL_FONTS' not in os.environ and os.path.isdir(_fabgl_fonts):
    os.environ['FABGL_FONTS'] = _fabgl_fonts

sys.dont_write_bytecode = True     # leave no __pycache__ in tools/gui_poc
sys.path.insert(0, POC)
import icons as poc                # noqa: E402  (tools/gui_poc/icons.py)
from lib import (Icon, K, D, G, W, NAVY, SKY, CYAN, GREEN, MGREEN, MRED, RED)  # noqa: E402

LW, LH = poc.LW, poc.LH
SW, SH = poc.SW, poc.SH


# ---------------------------------------------------------------- new large icon
def machine():
    """A CoCo 3 from the front: G case with a W top edge, D keyboard well with W key dots
    and a K space bar, MRED/GREEN/SKY badge stripe on the right, K outline."""
    i = Icon(LW, LH)
    # the raised back of the case, behind the keyboard
    i.rect(3, 3, 27, 5, K)
    i.rect(4, 4, 25, 3, G)
    i.rect(4, 4, 25, 1, W)
    # the case
    i.rect(0, 7, 33, 19, K)
    i.rect(1, 8, 31, 17, G)
    i.rect(1, 8, 31, 1, W)                      # top edge
    i.rect(1, 9, 1, 15, W)                      # lit left edge
    i.rect(31, 9, 1, 16, D)                     # right side in shade
    i.rect(1, 24, 31, 1, D)                     # bottom edge in shade
    # keyboard well
    i.rect(3, 10, 21, 13, K)
    i.rect(4, 11, 19, 11, D)
    for r in range(4):
        for c in range(9 - (r == 3)):
            i.px(5 + c * 2 + (r % 2), 12 + r * 2, W)
    i.rect(8, 20, 11, 1, K)                     # space bar
    # the CoCo 3 badge: three colour stripes on the right
    for k, col in enumerate((MRED, GREEN, SKY)):
        i.rect(26, 12 + k * 2, 4, 1, col)
    i.rect(26, 19, 4, 2, K)                     # cartridge slot
    i.shadow(NAVY, 1, 1)
    return i


def network():
    """The Network tile in the small WiFi icon's style (plain arcs, 4 colours): SKY outer
    arcs, a CYAN inner arc and a W dot, NAVY shadow. Owner 2026-12-10."""
    i = Icon(LW, LH)
    cx, cy = 17, 21
    for r, col in ((15, SKY), (10, SKY), (5, CYAN)):
        i.arc([cx - r * 1.2, cy - r, cx + r * 1.2, cy + r], 222, 318, col, 3)
    i.rect(cx - 2, cy - 1, 4, 3, W)
    i.shadow(NAVY, 1, 1)
    return i


# ---------------------------------------------------------------- new row icons
def s_language():
    """SKY globe with GREEN land and a W glint."""
    i = Icon(SW, SH)
    i.ell(1, 0, 14, 12, K)
    i.ell(2, 1, 12, 10, SKY)
    i.rect(4, 3, 3, 2, GREEN); i.rect(5, 5, 2, 3, GREEN); i.px(6, 8, GREEN)
    i.rect(9, 2, 3, 2, GREEN); i.rect(10, 4, 3, 2, GREEN); i.rect(9, 7, 2, 2, GREEN)
    i.px(4, 2, W)
    return i


def s_keycap():
    """One G key with a W top edge and a K letter."""
    i = Icon(SW, SH)
    i.rect(2, 0, 12, 12, K)
    i.rect(3, 1, 10, 9, G)
    i.rect(3, 1, 10, 1, W)                      # top edge
    i.rect(3, 2, 1, 8, W)                       # lit left edge
    i.rect(3, 10, 10, 1, D)                     # key side
    # the letter A
    i.rect(7, 3, 2, 1, K)
    i.px(6, 4, K); i.px(9, 4, K)
    i.rect(6, 5, 4, 1, K)
    i.px(6, 6, K); i.px(9, 6, K)
    i.px(6, 7, K); i.px(9, 7, K)
    return i


def s_stop():
    """MRED square with a RED top edge."""
    i = Icon(SW, SH)
    i.rect(3, 1, 10, 10, K)
    i.rect(4, 2, 8, 8, MRED)
    i.rect(4, 2, 8, 1, RED)
    i.rect(4, 3, 1, 7, RED)
    return i


def s_cross():
    """MRED X with a K outline."""
    i = Icon(SW, SH)
    for (a, b) in (((3, 1), (12, 10)), ((12, 1), (3, 10))):
        i.line([a, b], K, 4)
    for (a, b) in (((3, 1), (12, 10)), ((12, 1), (3, 10))):
        i.line([a, b], MRED, 2)
    i.px(4, 2, RED); i.px(11, 2, RED)
    return i


def s_speedo():
    """W dial, G rim, MRED needle, K hub."""
    i = Icon(SW, SH)
    i.ell(1, 0, 14, 12, K)
    i.ell(2, 1, 12, 10, G)
    i.ell(3, 2, 10, 8, W)
    for (x, y) in ((5, 3), (8, 2), (11, 3), (4, 6), (12, 6)):
        i.px(x, y, D)                           # scale ticks
    i.line([(8, 6), (11, 3)], MRED)             # needle
    i.rect(7, 6, 2, 2, K)                       # hub
    return i


# ---------------------------------------------------------------- the sets
LARGE = {
    'disks': poc.floppy,
    'cart': poc.cartridge,
    'setup': poc.gear,
    'machine': machine,
    'network': network,
    'reset': poc.reset,
    'debug': poc.debug,
    'about': poc.about,
    'resume': poc.resume,
    'warning': poc.warning,
}

SMALL = {
    'monitor': poc.s_monitor,
    'keyboard': poc.s_keyboard,
    'joystick': poc.s_joystick,
    'wifi': poc.s_wifi,
    'chip': poc.s_chip,
    'page': poc.s_page,
    'sd': poc.s_sd,
    'check': poc.s_check,
    'folder': poc.s_folder,
    'up': lambda: poc.s_folder(True),
    'harddisk': poc.s_harddisk,
    'harddisk_empty': lambda: poc.s_harddisk(D),
    'cart': poc.s_cart,
    'floppy': poc.s_floppy,
    'floppy_empty': lambda: poc.s_floppy(D),
    'language': s_language,
    'keycap': s_keycap,
    'stop': s_stop,
    'cross': s_cross,
    'speedo': s_speedo,
}


def main():
    for sub, table, size in (('large', LARGE, (LW, LH)), ('small', SMALL, (SW, SH))):
        out = os.path.join(HERE, sub)
        os.makedirs(out, exist_ok=True)
        for name, fn in table.items():
            img = fn().img
            assert img.size == size, (name, img.size)
            img.save(os.path.join(out, name + '.png'), optimize=True)
        print('%s: %d masters' % (sub, len(table)))


if __name__ == '__main__':
    main()
