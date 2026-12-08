// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/kbd_layouts.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The PS/2 keyboard layouts, on top of FabGL's.
// ============================================================================

// The keyboard layouts for the PS/2 keyboard, on top of FabGL's. LatamLayout is the one of
// TTGO-VGA32-COCO (src/hal/hal_keyboard.cpp), by the same author.
//
// How FabGL resolves a key (devdrivers/keyboard.cpp): scancodeToVK looks the scancode up in
// the active layout's table, then in the inherited one's; VKtoAlternateVK then looks for a
// {vkey, ctrl, lalt, ralt, shift} entry that matches the modifiers exactly, again active
// layout first and the inherited one only if the active one has no match. The dead-key
// tables are read from the active layout only (no inheritance), so an empty table switches
// them off. That is deliberate in all four layouts here: a dead key would swallow the next
// vowel into an accented vkey the CoCo can't type, so the accents are typed plainly.
#include "fabgl.h"
#include "platform/kbd_layouts.h"

using namespace fabgl;

namespace {

// FabGL's SpanishLayout is Castilian (Spain): SHIFT+3 = "·" (VK_INTERPUNCT,
// which has no CoCo equivalent and gets dropped), with "#" on AltGr+3. On a
// Latam keyboard SHIFT+3 = "#" and "@" = AltGr+Q, so inherit Spain and
// override those combos — the active layout is searched before the inherited
// one (FabGL VKtoAlternateVK), so these entries win over Spain's.
// The empty deadkey tables are deliberate: FabGL reads deadKeysVK from the
// active layout only (no inheritance), so this also disables Spain's accent
// deadkeys (´ ` ¨ ^), which would otherwise swallow the following vowel into
// accented VKs the CoCo can't type anyway.
const KeyboardLayout LatamLayout = {
    "LA",            // name
    "Spanish Latam", // desc
    &SpanishLayout,
    {},              // single-byte scancodes (inherited)
    {},              // extended scancodes (inherited)
    {
        { VK_3, { 0, 0, 0, 1 }, VK_HASH }, // SHIFT+3 = #
        { VK_q, { 0, 0, 1, 0 }, VK_AT },   // AltGr+Q = @
    },
    {},              // deadkeys — none (see comment above)
    {},              // deadkey translations
};

// Portuguese Brazil, ABNT2, on top of the US layout. Set 2 scancodes where it differs from
// US (US position in brackets), each shifted symbol coming from the US alternate table
// unless it is listed below:
//   0x0E  ' "        (US ` ~)   VK_QUOTE, SHIFT -> VK_QUOTEDBL from US.
//   0x54  ´ `        (US [ {)   VK_ACUTEACCENT, SHIFT -> VK_GRAVEACCENT. No dead keys, so they come
//                               out plainly; the CoCo has neither and drops them.
//   0x5B  [ {        (US ] })   VK_LEFTBRACKET, SHIFT -> VK_LEFTBRACE from US.
//   0x4C  ç Ç        (US ; :)   VK_CEDILLA_c, SHIFT -> VK_CEDILLA_C. The CoCo has no ç and drops it.
//   0x52  ~ ^        (US ' ")   VK_TILDE, SHIFT -> VK_CARET (typed plainly, not a dead key).
//   0x5D  ] }        (US \ |)   VK_RIGHTBRACKET, SHIFT -> VK_RIGHTBRACE from US.
//   0x61  \ |        (the ISO key between left Shift and Z, no US key)  VK_BACKSLASH, SHIFT ->
//                               VK_VERTICALBAR from US.
//   0x4A  ; :        (US / ?)   VK_SEMICOLON, SHIFT -> VK_COLON from US.
//   0x51  / ?        (the ABNT extra key, left of right Shift, no US key)  VK_SLASH, SHIFT ->
//                               VK_QUESTION from US.
//   0x6D  keypad .   (the ABNT keypad key, no US key)  VK_KP_PERIOD.
// Same as US and so not listed: 0x4E - _, 0x55 = +, 0x41 , < and 0x49 . >; the digits keep
// SHIFT+2 = @ and the rest of the US row. SHIFT+6 is ¨ here, not ^: VK_DIAERESIS, which the
// CoCo has no key for and drops. AltGr+Q = / and AltGr+W = ? are the ABNT2 alternatives of
// the extra key, for keyboards without it. The 0x51/0x6D/0x61 scancodes are not in the US
// table, so the lookup falls through to the entries below, not to a US key.
const KeyboardLayout BrazilLayout = {
    "PTBR",                  // name
    "Portuguese BR (ABNT2)", // desc
    &USLayout,
    {
        { 0x0E, VK_QUOTE },
        { 0x54, VK_ACUTEACCENT },
        { 0x5B, VK_LEFTBRACKET },
        { 0x4C, VK_CEDILLA_c },
        { 0x52, VK_TILDE },
        { 0x5D, VK_RIGHTBRACKET },
        { 0x61, VK_BACKSLASH },
        { 0x4A, VK_SEMICOLON },
        { 0x51, VK_SLASH },
        { 0x6D, VK_KP_PERIOD },
    },
    {},              // extended scancodes (inherited)
    {
        // in_key, { CTRL, LALT, RALT, SHIFT }, out_key
        { VK_6,           { 0, 0, 0, 1 }, VK_DIAERESIS },     // SHIFT+6 = ¨
        { VK_ACUTEACCENT, { 0, 0, 0, 1 }, VK_GRAVEACCENT },   // SHIFT+´ = `
        { VK_CEDILLA_c,   { 0, 0, 0, 1 }, VK_CEDILLA_C },     // SHIFT+ç = Ç
        { VK_TILDE,       { 0, 0, 0, 1 }, VK_CARET },         // SHIFT+~ = ^
        { VK_q,           { 0, 0, 1, 0 }, VK_SLASH },         // AltGr+Q = /
        { VK_w,           { 0, 0, 1, 0 }, VK_QUESTION },      // AltGr+W = ?
    },
    {},              // deadkeys: none
    {},              // deadkey translations
};

const KeyboardLayout FrenchND = {
    "FR-ND", "French (no dead keys)", &FrenchLayout, {}, {}, {}, {}, {},
};

const KeyboardLayout ItalianND = {
    "IT-ND", "Italian (no dead keys)", &ItalianLayout, {}, {}, {}, {}, {},
};

} // namespace

const KeyboardLayout* kbdLayout(emu::KbdLang lang)
{
    switch (lang) {
    case emu::KbdLang::EsLatam: return &LatamLayout;
    case emu::KbdLang::PtBr:    return &BrazilLayout;
    case emu::KbdLang::Fr:      return &FrenchND;
    case emu::KbdLang::It:      return &ItalianND;
    default:                    return &USLayout;
    }
}
