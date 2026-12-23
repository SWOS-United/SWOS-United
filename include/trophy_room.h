#ifndef TROPHY_ROOM_H
#define TROPHY_ROOM_H

/* trophy_room.c -- MANAGEMENT RECORD's TROPHY ROOM (entry 29; Playa, 2026-12-18): everything the
 * manager has won in the career. The cups with how often each was won, the totals, then a row a
 * competition -- its name, how often, its seasons as 26/27 -- in the order first won; the red arrows
 * scroll it. Read from the seasons' records (the league and three lines, season_extra.c's), so an
 * older save shows its titles too. SDL builds (a JSON menu, openswos/trophyRoomMenu); the Amiga
 * compiles the stubs and never shows the button. */

#include <stdint.h>

#define TROPHY_ROOM_MENU_NAME    "openswos/trophyRoomMenu"
#define TROPHY_ROOM_MENU_ENTRIES 8      /* (header, EXIT, 2 arrows, the text's and the cups' templates, the list, the cells' template) */

int32_t TrophyRoom_Available(void);
void    TrophyRoom_Init(void);          /* its handlers registered (--menu=openswos/trophyRoomMenu) */
void    TrophyRoom_Show(void);

#endif
