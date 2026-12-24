/* replays_menu.h -- REPLAYS' MATCH REPLAYS (SDL builds; src/replays_menu.c). */
#ifndef REPLAYS_MENU_H
#define REPLAYS_MENU_H

#include <stdint.h>

void ReplaysMenu_Register(void);        /* its handlers' names, for the menus' JSON (once) */
void ReplaysMenu_Show(void);
int32_t ReplaysMenu_ScrollAtEdge(int32_t down);     /* (menu_system.c: up or down at its lists' edge) */

#endif
