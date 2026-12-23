#ifndef SLOT_GOALS_H
#define SLOT_GOALS_H

/* slot_goals.c -- the goals of the contests in a career's slot 4: Super Cups, the Intercontinental
 * Cup, play-offs, a national team's knockouts. A player has four goal counters (PlayerFile.goalStats)
 * and there are five slots, so in the worlds those goals are counted in column 0, the league's
 * (GoalStats_Column, game_init.c) -- and a Super Cup's scorers list showed the league's (Playa,
 * 2026-12-18). Here each is kept once more by contest, club and player: the top scorers take them
 * out of LGE into a column of their own, and a contest's list is made from them. Saved by name
 * ("slot_goals"), this season's alone. The worlds' careers only: 96/97 stays the original's. */

#include <stdint.h>
#include "game_types.h"

#define SLOT_GOALS_MAX     128
#define SLOT_GOALS_CONTEST 32

typedef struct SlotGoal {
    char     contest[SLOT_GOALS_CONTEST];
    char     player[24];
    char     club[18];
    uint16_t team;                      /* the club, as the game packs it (file << 8 | ordinal) */
    uint8_t  season, goals;
} SlotGoal;

void    SlotGoals_Reset(void);                      /* a new career / a save without them */
/* `goals` by `p` of `team` in the contest slot 4 holds (nothing when not a world's career). */
void    SlotGoals_Scored(const TeamFile *team, const PlayerFile *p, uint8_t goals);
void    SlotGoals_Add(uint8_t season, const char *contest, uint16_t team, const char *club,
                      const char *player, uint8_t goals);                           /* (a save's) */
uint8_t SlotGoals_Of(uint16_t team, const PlayerFile *p);       /* his, of those in goalStats[0] */
uint8_t SlotGoals_In(const char *contest, uint16_t team, const PlayerFile *p);      /* ... in one contest */
/* The goals screens' columns for them, one a contest: this season's with a goal (the managed club's
 * screens; another club's: those it scored in), in the order played. Past SLOT_GOALS_COLUMNS the last
 * holds the rest. None for a national coach: the knockouts are the same contest as his column 0. */
#define SLOT_GOALS_COLUMNS 3
int32_t SlotGoals_Columns(uint16_t team);
const char *SlotGoals_Heading(uint16_t team, int32_t column);               /* three letters */
uint8_t SlotGoals_InColumn(uint16_t team, uint16_t playersTeam, const PlayerFile *p, int32_t column);
/* The contest's scorers, best first, then by surname: the n-th or NULL. */
const SlotGoal *SlotGoals_Scorer(const char *contest, int32_t n);
int32_t SlotGoals_Count(void);                      /* (the save: every entry) */
const SlotGoal *SlotGoals_At(int32_t i);

#endif
