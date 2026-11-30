#ifndef NAT_QUAL_H
#define NAT_QUAL_H

/* nat_qual.c -- World 2026-27's Euro qualifying (the owner's spec, phase 4), in the Euro's own season
 * (in Europe qualifying and the finals share one: the owner, 2026-11-26).
 *
 * At the season's start the UEFA teams (Russia banned) are drawn into 10 groups by ranking pots; the
 * national coach's group is the season's main competition, played (an E.C. QUALIFYING GROUP record),
 * the other nine are simulated when it ends, by FIFA's expected result. The 10 winners and 10
 * runners-up qualify, the 8 best thirds play 4 single play-off ties for the last 4 places; the 24 are
 * drawn into the Euro (nat_comps.c), which is put into the same season beside the friendlies. Only
 * the national coach's European team in World 2026-27; 96/97 and Europe 1984-85 never run any of it.
 * Saved with the career ("national_qualifying"). */

#include <stdint.h>

enum { NATQ_GROUPS = 10, NATQ_GROUP_MAX = 6, NATQ_EURO = 24, NATQ_THIRDS = 8 };

typedef struct NatQualState {
    uint8_t  season;                        /* the career season it was drawn for; 0xFF none */
    uint8_t  done;                          /* the qualifying decided (the coach's group over) */
    uint8_t  mine;                          /* the coach's group, 0..9 */
    uint8_t  size[NATQ_GROUPS];
    uint16_t team[NATQ_GROUPS][NATQ_GROUP_MAX];   /* by pot: the best-ranked first */
    uint8_t  place[NATQ_GROUPS][NATQ_GROUP_MAX];  /* once done: each team's final place, 1 = first */
    uint16_t playoff[NATQ_THIRDS];          /* once done: the play-off's ties, 0-1, 2-3, ...: home first */
    uint8_t  playoffGoals[NATQ_THIRDS];
    uint16_t euro[NATQ_EURO];               /* once done: the 24, in the order they qualified */
} NatQualState;

extern NatQualState g_natQual;             /* the career's (saved) */

void    NatQual_Reset(void);                /* a new career / a save without it */
/* This season is the national coach's Euro qualifying (drawn, not yet over or over). */
int32_t NatQual_EuroSeason(void);
/* The Euro season's start (nat_comps.c): the draw. 1 when the coach's team is in a group. */
int32_t NatQual_DrawEuro(void);
/* The season's competitions (career_season.c, setCupPickList_Europe): the coach's group first, then
 * friendlies -- and, once the qualifying is decided and the team in it, the Euro. */
void    NatQual_PickList(void);
/* Career_..._ApplyChanges (career_teams.c): the career's slot-0 league has just played its last
 * match. When that is the coach's qualifying group: the other groups and the play-off decided, the
 * Euro drawn and put in the season's third competition slot. */
void    NatQual_CareerGroupEnded(void);
/* The season's end (UpdateBoardConfidenceModifiers): the coach's qualification flags. */
void    NatQual_SeasonEndFlags(void);

#endif
