#ifndef NAT_WCQ_H
#define NAT_WCQ_H
/* nat_wcq.c -- World 2026-27's World Cup qualifying, UEFA (the owner's spec, phase 4), in the World
 * Cup's own season (in Europe qualifying and the finals share one: the owner, 2026-11-26).
 *
 * At the World Cup season's start the UEFA teams (Russia banned) are drawn into 12 groups by
 * ranking pots (six of 5, six of 4). A European national coach's group is the season's main
 * competition, played (a WORLD CUP QUALIFYING GROUP record); the other groups are simulated when it
 * ends, by FIFA's expected result. The 12 winners qualify; the 12 runners-up and the 4 best thirds
 * (on their matches against places 1-4) play 4 play-off paths of 4 -- a single-match semi-final
 * (the better-ranked at home) and a single-match final -- for the last 4 places. The coach's own
 * semi-final and final are played (slot 4, as the Euro's play-off tie: nat_qual.c). Once decided,
 * the 16 go into the 48-team World Cup (nat_comps.c), which joins the season when the coach's team
 * is in it. For every other coach the whole of UEFA's qualifying is simulated at the season's start.
 * Only in World 2026-27; 96/97 and Europe 1984-85 never run any of it. Saved with the career
 * ("national_wc_qualifying"). */
#include <stdint.h>

enum { WCQ_GROUPS = 12, WCQ_GROUP_MAX = 5, WCQ_UEFA = 16, WCQ_PATHS = 4 };

typedef struct NatWcqState {
    uint8_t  season;                        /* the career season it was drawn for; 0xFF none */
    uint8_t  done;                          /* the groups decided */
    uint8_t  mine;                          /* the coach's group record, 0..7; 0xFF the coach is not UEFA's */
    uint8_t  size[WCQ_GROUPS];
    uint16_t team[WCQ_GROUPS][WCQ_GROUP_MAX];   /* by pot: the best-ranked first */
    uint8_t  place[WCQ_GROUPS][WCQ_GROUP_MAX];  /* once done: each team's place, 1 = first */
    uint16_t path[WCQ_PATHS][4];            /* the play-off paths: semi-finals 0 v 1 and 2 v 3, home first */
    uint16_t semiWin[WCQ_PATHS][2];         /* their winners (0: to play) */
    uint16_t qual[WCQ_UEFA];                /* the 12 group winners, then the 4 path winners (0: to play) */
    uint8_t  tie;                           /* the coach's play-off: 0 none, 1 its semi-final in slot 4,
                                             * 2 played, 3 its final in slot 4, 4 played, 5 over */
    uint8_t  tieWeek;                       /* the tie's week (the calendar's key) */
    uint8_t  memo;                          /* a notice for the hub (NatWcq_ShowMemo; not saved) */
} NatWcqState;

extern NatWcqState g_natWcq;                /* the career's (saved) */

void    NatWcq_Reset(void);
/* This season is the national coach's UEFA World Cup qualifying (drawn; over or not). */
int32_t NatWcq_Season(void);
/* The World Cup season's start (nat_comps.c): the draw; the coach's group when the team is UEFA's,
 * else everything simulated at once. 1 when it is drawn. */
int32_t NatWcq_DrawUefa(void);
/* The 16 qualified once decided (n written; 0 while not). */
int32_t NatWcq_Qualified(uint16_t *out);
/* The season's competitions (career_season.c): the coach's group, friendlies -- and, once
 * qualified, the World Cup. */
void    NatWcq_PickList(void);
/* The career's slot-0 league has played its last match (career_teams.c). */
void    NatWcq_CareerGroupEnded(void);
/* The coach's play-off ties (slot 4): decided (diy_competition.c); the next step at the calendar's
 * (career_teams.c); 2 a tie under way, 1 decided and still in the slot, 0 not ours; a loaded
 * career's tie back in slot 4; its round's name (world_cups.c). */
void    NatWcq_TieDecided(uint16_t team1, uint16_t team2, int32_t team2Won);
void    NatWcq_Step(uint16_t week);
int32_t NatWcq_InSlot4(void);
void    NatWcq_RestoreSlot(void);
int32_t NatWcq_RoundStringIndex(uint8_t compId);
/* The hub, back from a match (menus.c): the notice, once. */
void    NatWcq_ShowMemo(void);
/* The season's end (UpdateBoardConfidenceModifiers): the coach's qualification flags. */
void    NatWcq_SeasonEndFlags(void);
#endif
