#ifndef TRANSFER_WINDOW_H
#define TRANSFER_WINDOW_H
/* transfer_window.c -- World 2026-27's transfer windows (the owner, 2026-11-30;
 * docs/WORLD_2026_27.md 6q): a club career's own buying, and the bids for its players, only while
 * its country's window is open (FIFA's registration periods: src/transfer_window_data.c, from
 * scripts/worldgen/transfer_windows.py); releasing a player and the computer clubs' market go on all
 * season. The career screen's fixture list shows TRANSFER WINDOW OPEN (green) and TRANSFER
 * DEADLINE DAY (red) between the matches the dates fall between. 96/97, Europe 1984-85 and a national coach:
 * no windows. Nothing saved: the dates and the calendar give it. */
#include <stdint.h>
#include "world.h"

typedef struct TransferWindowRow {
    uint8_t country;                        /* the team file number */
    uint8_t m1s, d1s, m1e, d1e;             /* window 1: start, end (month, day) */
    uint8_t m2s, d2s, m2e, d2e;             /* window 2 */
} TransferWindowRow;
extern const TransferWindowRow g_transferWindows[];
extern const int32_t g_transferWindowsCount;

int32_t TransferWindow_On(void);            /* the windows apply (a World 2026-27 club career) */
int32_t TransferWindow_Open(void);          /* 1 when buying is allowed now (always when not On) */
/* Between two rows of the fixture list (calendar keys; prevKey -1: before the first row): 1 a
 * window opens, 2 its deadline day, 0 none. */
int32_t TransferWindow_Between(int32_t prevKey, int32_t key);
void    TransferWindow_ClosedMemo(void);    /* the president's memo: closed, opens again on <date> */
#endif
