/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
#ifndef COLOR_SPRITES_H
#define COLOR_SPRITES_H

#include "game_types.h"

void ConvertColorsAndTextSprites(TeamGame *team1, TeamGame *team2);

/* The match's player sheets loaded from a menu and `n` frames of the first skin set coloured for the
 * MENU palette: kit = a team file's primary kit (type, stripes, basic, shorts, socks), face 0..3.
 * 0 where it cannot (the Jaguar's sheets). The next match loads and colours its own over them. */
/* amigaSheets: the Amiga's player sheets, where they are installed, whatever the match graphics */
int32_t ColorSprites_MenuPlayer(const uint8_t kit[5], int32_t face, const uint16_t *frames, int32_t n,
                                int32_t amigaSheets);

#endif
