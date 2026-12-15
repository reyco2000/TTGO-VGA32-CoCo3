// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/boot_halt.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The boot halt screens, on FabGL's text controller.
// ============================================================================

// The boot halt screens (Task 57, halt_logic.h) on FabGL's text controller. Not a paletted
// bitmap controller: VGA8Controller at 640x200 needs 48 KB of internal RAM for its frame
// with FabGL's 40 KB largest-block reserve on top, and links an IRAM interrupt handler of
// its own, where IRAM has about 2 KB to spare. The text controller is the one fatalHalt
// already links; the icons are custom glyphs in a copy of its font (codes 0x80 up, which
// the screens' ASCII text never uses).
#include <Arduino.h>
#include <cstring>
#include "esp_heap_caps.h"
#include "fabgl.h"
#include "platform/platform.h"

namespace {

static_assert(int(halt::BrightWhite) == int(fabgl::BrightWhite) && int(halt::Grey) == int(fabgl::BrightBlack) &&
                  int(halt::BrightRed) == int(fabgl::BrightRed) && int(halt::White) == int(fabgl::White),
              "halt::Colour must follow fabgl::Color");

constexpr int kFirstGlyph = 0x80, kGlyphCount = 0x80;

// What the controller takes on top of the map and the font copy: its font in internal RAM
// (3.5 KB), its 16 KB colour pattern table, its DMA descriptors and line buffers (about
// 23 KB of DMA memory). With some room left.
constexpr size_t kNeedInternal = 48 * 1024, kNeedLargest = 17 * 1024;

void echo(const halt::Screen& s)
{
    for (int i = 0; i < s.serialCount; i++) logPrintln(s.serial[i]);
    for (int i = 0; i < s.lineCount; i++) logPrintln(s.lines[i].text);
}

uint32_t cell(uint8_t ch, halt::Colour fg, halt::Colour bg)
{
    fabgl::GlyphOptions opt;
    opt.value = 0;
    return GLYPHMAP_ITEM_MAKE(ch, bg, fg, opt);
}

// The icon box's cells into map, their glyphs into glyphs (a copy of the font).
void paintIcons(const halt::Screen& s, const uint8_t* font, uint8_t* glyphs, uint32_t* map)
{
    int used = 0;
    const int left = halt::iconLeftCol(s.icon);
    for (int r = 0; r < halt::kIconRows; r++)
        for (int c = 0; c < halt::iconCols(s.icon); c++) {
            halt::Cell cl;
            halt::iconCell(s.icon, c, r, font, &cl);
            uint8_t code = ' ';
            if (cl.glyph) {
                int g = 0;
                while (g < used && memcmp(glyphs + (kFirstGlyph + g) * halt::kCellH, cl.bits, halt::kCellH)) g++;
                if (g == used && used < kGlyphCount)
                    memcpy(glyphs + (kFirstGlyph + used++) * halt::kCellH, cl.bits, halt::kCellH);
                if (g < used) code = uint8_t(kFirstGlyph + g);
            }
            map[(halt::kIconRow + r) * halt::kCols + left + c] = cell(code, cl.fg, cl.bg);
        }
}

} // namespace

void bootHalt(const halt::Screen& s)
{
    // The machine never runs: the console is the log's again (serial.cfg port=on, dest=console or both muted it).
    logSetMuted(false);
    echo(s);

    // Built here and not before, as fatalHalt's: the working path must not hold I2S1.
    auto* vga = new fabgl::VGATextController;
    const fabgl::FontInfo* base = vga->getFont();
    const size_t fontBytes = 256 * size_t(halt::kCellH);
    // The interrupt reads the map: internal RAM. The copy is only read by setResolution.
    auto* map = static_cast<uint32_t*>(
        heap_caps_malloc(halt::kCols * halt::kRows * sizeof(uint32_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    auto* glyphs = static_cast<uint8_t*>(heap_caps_malloc(fontBytes, MALLOC_CAP_8BIT));
    const bool fits = map && glyphs && base && base->width == halt::kCellW && base->height == halt::kCellH &&
                      heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= kNeedInternal &&
                      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) >= kNeedLargest;
    if (!fits) {
        logPrintf("halt: no room for the halt screen (internal free=%u largest=%u), plain text\n",
                      unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                      unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
        heap_caps_free(map);
        heap_caps_free(glyphs);
        delete vga;
        fatalHalt(s.fallback);
    }

    memcpy(glyphs, base->data, fontBytes);
    for (int i = 0; i < halt::kCols * halt::kRows; i++) map[i] = cell(' ', halt::Black, halt::Black);
    paintIcons(s, base->data, glyphs, map);
    for (int i = 0; i < s.lineCount; i++) {
        const halt::Line& l = s.lines[i];
        if (l.row >= halt::kRows) continue;
        const int col = halt::lineCol(l);
        for (int k = 0; l.text[k] && col + k < halt::kCols; k++)
            map[l.row * halt::kCols + col + k] = cell(uint8_t(l.text[k]), l.colour, halt::Black);
    }

    static fabgl::FontInfo font;
    font = *base;
    font.data = glyphs;
    vga->begin();
    vga->setFont(&font);
    vga->setResolution();
    vga->enableCursor(false);
    vga->setTextMap(map, halt::kRows);

    // Repeated for whoever opens the port late.
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        echo(s);
    }
}
