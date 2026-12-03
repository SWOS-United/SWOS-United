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
#include "game_types.h"   /* CompetitionCup */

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
    uint16_t euro[NATQ_EURO];               /* once done: the 24, in the order they qualified (the
                                             * coach's play-off tie's place 0 until it is played) */
    uint8_t  tie;                           /* the coach's play-off tie: 0 none, 1 in slot 4 to play,
                                             * 2 played (the Euro still to put in the season), 3 over */
    uint8_t  tieWeek;                       /* its week (the calendar's key) */
    uint8_t  memo;                          /* a notice for the hub (NatQual_ShowMemo; not saved) */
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

/* The coach's play-off tie (a best third), played in slot 4 as a single match with extra time and
 * penalties (as ic2026.c's): decided (diy_competition.c, beside Ic2026_TieDecided); the Euro put in
 * the season at the next calendar step (NatQual_Step, career_teams.c), never inside the cup's own
 * processing; 2 its tie under way, 1 decided and still in the slot, 0 not ours (the rebuilds'
 * guards); a loaded career's tie back in slot 4; its round's name (world_cups.c). */
void    NatQual_TieDecided(uint16_t team1, uint16_t team2, int32_t team2Won);
void    NatQual_Step(void);
int32_t NatQual_InSlot4(void);
void    NatQual_RestoreSlot(void);
int32_t NatQual_RoundStringIndex(uint8_t compId);

/* The hub, back from a match (menus.c): the qualifying's notice, once -- qualified, the play-off to
 * play, or out -- as a memo from the president. */
void    NatQual_ShowMemo(void);

/* ---- shared with nat_wcq.c (the World Cup's qualifying) ---- */
typedef struct NatQualRow { uint16_t team; int16_t played, pts, gf, ga; } NatQualRow;
uint32_t NatQual_Below(uint32_t n);                         /* 0..n-1, the game's generator */
void     NatQual_Shuffle(uint16_t *a, int32_t n);
/* A simulated match by FIFA's expected result (the home side 100 points up). */
void     NatQual_SimMatch(uint16_t home, uint16_t away, int32_t *gh, int32_t *ga);
void     NatQual_SimMatchEdge(uint16_t home, uint16_t away, int32_t edge, int32_t *gh, int32_t *ga);
/* A simulated single tie (penalties by the expected result), the ranking moved: the winner. */
uint16_t NatQual_SimTie(uint8_t compId, uint16_t h, uint16_t v, uint8_t *goalsH, uint8_t *goalsV,
                        int32_t stageTeams);
uint16_t NatQual_SimTieEdge(uint8_t compId, uint16_t h, uint16_t v, int32_t edge, uint8_t *goalsH,
                            uint8_t *goalsV, int32_t stageTeams);   /* (edge 0: a neutral venue) */
/* The career's group as its league ended, by place: its teams (0: not a table). */
int32_t  NatQual_ReadOwn(NatQualRow *out);
int32_t  NatQual_RowsLeft(void);                            /* calendar rows after the current */
uint16_t NatQual_Week(void);                                /* the calendar's week now */
/* A finals record put in the season's third slot (the pick list: the caller's, first). */
void     NatQual_IntoSeason(uint8_t *rec);
/* A record into slot 1 or 2 mid-season, the slot's earlier rows retired (kept by name). */
void     NatQual_IntoSlot(uint8_t *rec, uint16_t slot);
/* A memo from the president, alone: two lines (%b the coach's team). */
void     NatQual_Memo(char *l1, char *l2);
/* A single tie's record (one match, extra time, penalties), home first; and it put in slot 4. */
void     NatQual_MakeTie(CompetitionCup *rec, uint8_t compId, uint16_t week, char *name0,
                         char *name1, uint16_t home, uint16_t away);
void     NatQual_PutTie(CompetitionCup *rec, uint16_t home, uint16_t away);
/* The same over two legs (weeks week and week + 2). */
void     NatQual_MakeTie2(CompetitionCup *rec, uint8_t compId, uint16_t week, char *name0, char *name1,
                          uint16_t home, uint16_t away);

#endif
