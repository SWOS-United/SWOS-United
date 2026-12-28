/* replays_menu.h -- REPLAYS' MATCH REPLAYS (SDL builds; src/replays_menu.c). */
#ifndef REPLAYS_MENU_H
#define REPLAYS_MENU_H

#include <stddef.h>
#include <stdint.h>

void ReplaysMenu_Register(void);        /* its handlers' names, for the menus' JSON (once) */
void ReplaysMenu_Show(void);
int32_t ReplaysMenu_ScrollAtEdge(int32_t down);     /* (menu_system.c: up or down at its lists' edge) */

/* For LIVE CAST's list, laid out as this one (mod_menus2020.c): */
struct MenuEntry;
void ReplaysMenu_Fit(int32_t ordinal, char *s, size_t cap);         /* `s` cut to the entry's width */
void ReplaysMenu_DrawGoals(struct MenuEntry *e, const char *one, const char *two);  /* beside its dash */
/* A page on (or back) from the list's edge, the cursor on it: 1 turned. `row`: the first row's ordinal */
int32_t ReplaysMenu_Turn(int32_t *top, int32_t num, int32_t rows, int32_t row, int32_t down);
int32_t Menus2020_LiveTurn(int32_t down);           /* LIVE CAST's own (mod_menus2020.c) */

#endif
