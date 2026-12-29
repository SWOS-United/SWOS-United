/*
 * player_records.h -- VIEW COMPETITIONS' PLAYER RECORDS (SWOS United, World 2026-27 careers):
 * the career's Ballon d'Or winners (ballon_dor.c) and Golden Boot winners, the most recent first.
 *
 * The screen is SDL only (the flags are the lobby's sheet); the Amiga compiles stubs and keeps the
 * button hidden.
 */
#ifndef PLAYER_RECORDS_H
#define PLAYER_RECORDS_H

#include <stdint.h>

#define PLAYER_RECORDS_MENU_NAME "openswos/playerRecordsMenu"
#define PLAYER_RECORDS_MENU_ENTRIES 9    /* (player_records.c PR_*: the menu-selftest checks it) */

/* A Golden Boot winner (ballon_dor.c names one at every season's end: the most goals of the season,
 * his club's and his country's). */
#define GOLDEN_BOOT_WINNERS 64
typedef struct GoldenBootWinner {
    char     name[23];
    uint8_t  nationality;
    char     club[18];
    uint16_t year;                      /* the season's first year (2026 for 2026/27) */
    uint16_t nationalGoals;
    uint16_t clubGoals;
    uint16_t team;                      /* his club then (file << 8 | ordinal) */
    uint16_t nationalTeam;              /* his country's national team (0xFFFF: none in the world) */
    uint8_t  calendar;                  /* a calendar-year season (2026) rather than 2026/27 */
    uint8_t  recordSeason;              /* the record's season he was named in; 0xFF */
    uint8_t  yours;                     /* the career's club / national team's player; 0xFF not known */
    uint8_t  position;                  /* 0 GK .. 7 A */
} GoldenBootWinner;

void    GoldenBoot_Reset(void);
int32_t GoldenBoot_WinnerCount(void);
const GoldenBootWinner *GoldenBoot_Winner(int32_t newest);  /* 0: the most recent */
void    GoldenBoot_Add(const GoldenBootWinner *w);          /* (the oldest goes past GOLDEN_BOOT_WINNERS) */
/* "2026/27" (or "2026" for a calendar-year season; short: "26/27") */
void    GoldenBoot_SeasonLabel(const GoldenBootWinner *w, int32_t shortForm, char *out, int32_t cap);
/* The Golden Boot, a gold boot side on with no base, centred on cx, standing on `bottom`, in the
 * menus' colours: big, the announcement's (30 x 15 drawn 2x); else PLAYER RECORDS' (16 x 9, 1x). */
#define GOLDEN_BOOT_ART_W 30
#define GOLDEN_BOOT_ART_H 15
#define GOLDEN_BOOT_ART_SCALE 2
#define GOLDEN_BOOT_SMALL_W 16
#define GOLDEN_BOOT_SMALL_H 9
void    GoldenBoot_DrawTrophy(int32_t cx, int32_t bottom, int32_t big);
void    GoldenBoot_DrawSmall(int32_t cx, int32_t bottom, int32_t scale);   /* (the 16 x 9 boot at any scale) */

int32_t PlayerRecords_Available(void);  /* a World 2026-27 career, on a target with the screen */
void    PlayerRecords_Init(void);       /* its handlers registered (--menu=openswos/playerRecordsMenu) */
void    PlayerRecords_Show(void);

#endif
