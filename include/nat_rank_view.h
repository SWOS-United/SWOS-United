#ifndef NAT_RANK_VIEW_H
#define NAT_RANK_VIEW_H

/* nat_rank_view.c -- VIEW COMPETITIONS' FIFA RANKING (entry 10): World 2026-27's national ranking
 * (nat_rank.c) as it stands in the career, as SWOS's league tables, 21 teams a page, the red arrows; the career's
 * national team blue. SDL builds (a JSON menu, openswos/natRankingMenu); the Amiga compiles the
 * stubs and never shows the button. */

#include <stdint.h>

#define NAT_RANKING_MENU_NAME    "openswos/natRankingMenu"
#define NAT_RANKING_MENU_ENTRIES 7      /* (header, EXIT, 2 arrows, the cells' 2 templates, the table) */

int32_t NatRankView_Available(void);   /* World 2026-27 and a screen to show it on */
void    NatRankView_Init(void);         /* its handlers registered (--menu=openswos/natRankingMenu) */
void    NatRankView_Show(void);

#endif
