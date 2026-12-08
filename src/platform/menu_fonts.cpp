// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/menu_fonts.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The menu canvas's fonts on the board: FabGL's, as osd_canvas.cpp's current_font()
//  picks them. All three are fixed width.
// ============================================================================
#include "fabgl.h"
#include "platform/menu_canvas.h"

namespace {

MenuFont fromFabgl(const fabgl::FontInfo& f)
{
    return MenuFont{f.width, f.height, f.data};
}

} // namespace

const MenuFont* menuBoardFonts()
{
    static const MenuFont fonts[3] = {fromFabgl(fabgl::FONT_6x8), fromFabgl(fabgl::FONT_8x8),
                                      fromFabgl(fabgl::FONT_8x14)};
    return fonts;
}
