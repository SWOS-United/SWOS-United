/*
 * conti_season.h -- the season's glue of a world's other confederations' cups
 * (src/conti_season.c over src/world_conti.c; docs/WORLD_2026_27.md).
 */
#ifndef CONTI_SEASON_H
#define CONTI_SEASON_H

#include "swos_types.h"

/* The season end's glue (src/conti_season.c). */
void Conti_Country(void);               /* a country's qualifiers: its table, top 9 and cup winner */
void Conti_SeasonEnd(void);             /* every country seen: the next editions */
void Conti_Reset(void);                 /* a new career */
/* Phase B: the career club's ties (_euroCupSlotIndex 7) and main rounds (8) in slot 3. */
uint8_t *Conti_SeasonTie(uint16_t *index);      /* the season start's (0 = none) */
uint8_t *Conti_RestoreTie(uint16_t index);      /* a loaded career's */
void Conti_TieDecided(uint16_t team1, uint16_t team2, int32_t team2Won);
int32_t Conti_CanStandAside(int32_t lastWeek);  /* slot 3 free for a national championship to lastWeek? */
void Conti_StandAside(const uint8_t *rec);      /* ... its cup out of it meanwhile (Conti_Daily: back) */
void Conti_Daily(void);                         /* a day played: a decided tie -> the next */
void Conti_GroupsEnd(uint8_t *diy, int32_t after);  /* a group stage's end in a main round's contest */
struct DIYTournamentState;
void Conti_FitDates(struct DIYTournamentState *t);  /* a main round's matchdays into the calendar's free weeks */
void Conti_IcRepair(void);                      /* (a save from before: ic2026.c) */
int32_t Conti_IcNext(void);                     /* the career club's next Intercontinental round (ic2026.c), -1 */
int32_t Conti_IcTie(uint16_t *a, uint16_t *b);  /* its two clubs */
void Conti_IcResult(int32_t won);
int32_t Conti_RoundStringIndex(uint8_t compId); /* a tie's round name (_cupRoundStringTable), -1 */
int32_t Conti_TieIsFinal(void);                /* the tie in slot 3 was its cup's final */
int32_t Conti_TrophyBit(void);                  /* slot 3's cup won: the trophy bit to show (statistics.c), -1 none */
int32_t Conti_TrophyTier(void);                 /* slot 3's (index 7 / 8): -1 none, else its cup's rank 0..2 */
int32_t Conti_ReplacesCopa(void);
int32_t Conti_LeaguePlaces(uint8_t file, int32_t conf, uint8_t *mark, int32_t max);  /* a league's cup places */
uint8_t Conti_WeekNow(void);                    /* the career calendar's week (eighths of a month from January) */
extern uint8_t g_contiMainCup;                  /* the cup of the main round in slot 3 */               /* a world's cups: the 96/97 Copa not the career club's */

#endif
