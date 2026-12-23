#ifndef CAREER_SCORERS_H
#define CAREER_SCORERS_H

/* career_scorers.c -- a career's goals by player, over all its seasons, and MANAGEMENT RECORD's TOP
 * SCORERS (entry 30, left of EXIT; Playa, 2026-12-19): the ten with the most for the teams managed,
 * as CLUB, NAT and the two together. An entry is a player for one team; a player is his name and
 * nationality, so a club's player called up by the national team managed goes on with his own goals.
 * Every match counts, a national team's friendlies too. Saved by name ("career_scorers"). A save
 * from before the list starts with what it knows: each season's best scorers and this season's goals.
 * The goals are counted on every target; the screen is the SDL builds' (openswos/topScorersMenu). */

#include <stdint.h>
#include "game_types.h"

#define CAREER_SCORERS_MAX      256
#define CAREER_SCORERS_NAT_ANY  0xFF    /* a past season's best: the record has only the name */

typedef struct CareerScorer {
    char     player[24];
    char     club[18];
    uint16_t team;                      /* as the game packs it (file << 8 | ordinal) */
    uint16_t goals;
    uint8_t  nationality;
} CareerScorer;

void    CareerScorers_Reset(void);
/* `goals` by `p` of `team` in a match just played or worked out: kept when the career's is the team. */
void    CareerScorers_Scored(const TeamFile *team, const PlayerFile *p, uint8_t goals);
/* An entry (a save's), added to the player's for that team. */
void    CareerScorers_Add(uint16_t team, const char *club, const char *player, uint8_t nationality, uint16_t goals);
/* A career loaded without the list: what its records know. */
void    CareerScorers_FromRecords(void);
int32_t CareerScorers_Count(void);
const CareerScorer *CareerScorers_At(int32_t i);

#define TOP_SCORERS_MENU_NAME    "openswos/topScorersMenu"
#define TOP_SCORERS_MENU_ENTRIES 5      /* (header, EXIT, the text's template, the list, the cells' template) */
int32_t TopScorers_Available(void);
void    TopScorers_Init(void);          /* its handlers registered (--menu=openswos/topScorersMenu) */
void    TopScorers_Show(void);

#endif
