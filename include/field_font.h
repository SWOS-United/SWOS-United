/*
 * field_font.h -- the typeface of a field text is typed into (SDL builds).
 *
 * The menu font is capitals only, and a password is not: a JSON menu's entry with
 * "font": "field" (docs/MENUS.md) has its text drawn in this one instead -- 8 rows, a pixel
 * between the characters ("field_mono": fixed 8-pixel cells), small letters and ASCII's symbols
 * -- into the menu's picture as the menu font is: the entry's
 * text colour, the menu font's shadow (colour 8) a pixel right and down, its alignment.
 */
#ifndef SWOS_FIELD_FONT_H
#define SWOS_FIELD_FONT_H

#include <stdint.h>
#include "menu_system.h"

#define FIELD_FONT_GAP  1       /* pixels between a character's ink and the next's */
#define FIELD_FONT_CELL 8       /* `mono`: every character this wide (40 columns in 320) */

/* The glyphs themselves: ASCII 0x20..0x7E in order, 8 bytes each (a row a byte, bit 7 the
 * leftmost pixel). The web build's page draws its end screen in them (src/main.c). */
const uint8_t *FieldFont_Glyphs(void);
/* `mono` 0: each character as wide as its ink, FIELD_FONT_GAP to the next; 1: fixed cells. */

/* Pixels wide (the shadow's column not counted). */
int32_t FieldFont_Width(const uint8_t *text, int32_t mono);
/* The text with its top-left at x, y of the menu's picture, in palette colour `colour`. */
void    FieldFont_Draw(int32_t x, int32_t y, const uint8_t *text, uint16_t colour, int32_t mono);
/* The entry's text (0xFF: the cursor); `flags` the entry's stringFlags (bit 15 left, bit 14
 * right, else centred). A text wider than the box: its end. */
void    FieldFont_DrawEntry(const MenuEntry *e, const uint8_t *text, uint16_t colour, uint16_t flags,
                            int32_t mono);

#endif
