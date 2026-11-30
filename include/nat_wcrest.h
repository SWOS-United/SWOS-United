#ifndef NAT_WCREST_H
#define NAT_WCREST_H
/* nat_wcrest.c -- World 2026-27's World Cup qualifying outside UEFA and CONMEBOL (the owner's spec,
 * phase 5): CAF's, and the inter-confederation play-off (docs/NATIONAL_COMPETITIONS_2627.md).
 *
 * CAF: 9 groups of 6, home and away over two seasons (each pair once a season, as CONMEBOL's
 * league: nat_wcq.c), the 9 winners qualify; the 4 best runners-up (their matches against the
 * sixth left out) play single-match semi-finals and a final at one venue, the winner to the
 * inter-confederation play-off. An African coach's group is played (the game's AFRICA
 * qualification record rewritten as a league of the 6), and its play-off ties (slot 4).
 *
 * The inter-confederation play-off (the World Cup's season): 6 teams -- CAF's, CONMEBOL's 7th,
 * CONCACAF's 2, AFC's, OFC's (from qualifying where it is built, else by ranking) -- in two
 * brackets of 3 at a neutral venue: the 2 best-ranked wait in the finals, the other 4 play
 * semi-finals (the two CONCACAF teams kept apart); the 2 bracket winners qualify. A coach whose
 * team is in it plays its ties (slot 4); otherwise it is simulated when the World Cup is drawn. */
#include <stdint.h>

enum { CAF_GROUPS = 9, CAF_SIZE = 6 };
typedef struct NatCafState {
    uint8_t  season1, season2;              /* the career seasons of the halves; 0xFF none */
    uint8_t  done;                          /* decided: groups and the play-off */
    uint8_t  halves;                        /* halves in the tables, 0..2 */
    uint8_t  mine;                          /* the coach's group this season, 0..8; 0xFF none */
    uint8_t  inWc;                          /* once done: the coach's team in the World Cup */
    uint16_t team[CAF_GROUPS][CAF_SIZE];    /* by pot */
    int16_t  played[CAF_GROUPS][CAF_SIZE], won[CAF_GROUPS][CAF_SIZE], drawn[CAF_GROUPS][CAF_SIZE];
    int16_t  lost[CAF_GROUPS][CAF_SIZE], gf[CAF_GROUPS][CAF_SIZE], ga[CAF_GROUPS][CAF_SIZE];
    int16_t  pts[CAF_GROUPS][CAF_SIZE];
    uint8_t  pairGf[CAF_GROUPS][CAF_SIZE][CAF_SIZE];  /* (simulated) i's goals v j, both legs */
    uint8_t  pairPts[CAF_GROUPS][CAF_SIZE][CAF_SIZE]; /* (simulated) i's points v j */
    uint8_t  hosted[CAF_GROUPS][CAF_SIZE];  /* the first half: bit j of i, i hosted j */
    uint16_t qual[CAF_GROUPS];              /* the winners */
    uint16_t ru[4];                         /* the 4 best runners-up, best first: 0 v 3, 1 v 2 */
    uint16_t ruSemiWin[2], ruWinner;        /* (0: to play) */
} NatCafState;
extern NatCafState g_natCaf;

typedef struct NatIcState {
    uint8_t  season;                        /* 0xFF none */
    uint8_t  done;
    uint16_t seed[2];                       /* waiting in the finals */
    uint16_t semi[2][2];                    /* semi-final k, its winner v seed[k]; the better-ranked first */
    uint16_t semiWin[2], winner[2];         /* (0: to play) */
} NatIcState;
extern NatIcState g_natIc;

/* The coach's tie in these play-offs (slot 4): kind 1 CAF's, 2 the inter-confederation's; stage
 * 1 a semi-final, 2 a final; state 1 in slot 4, 2 played (the next step at the calendar's). */
typedef struct NatRestTie { uint8_t kind, stage, state, week; } NatRestTie;
extern NatRestTie g_natRestTie;

void    NatRest_Reset(void);                /* a new career / a load without them */
int32_t NatCaf_Season(void);                /* this season an African coach plays its group */
void    NatCaf_SeasonStart(void);           /* steps 2 and 3 (nat_comps.c) */
void    NatCaf_PickList(void);
void    NatCaf_SlotZeroSet(const uint8_t *comp);
void    NatCaf_RestoreRecord(void);
void    NatCaf_CareerLeagueEnded(void);
/* CAF's 9 and its play-off team once decided this season (n written; 0 while not). */
int32_t NatCaf_Qualified(uint16_t *nine, uint16_t *icTeam);
/* The inter-confederation play-off's 2 winners for the World Cup: the coach's as played, else
 * simulated now from `six` (NatComps_IcField). The count written. */
int32_t NatIc_Winners(const uint16_t *six, const uint8_t *conf, int32_t n, uint16_t *out);
/* The coach's team goes into it (CONMEBOL's 7th, CAF's play-off winner): its ties built. */
void    NatIc_Enter(void);
/* The coach's ties: decided (diy_competition.c via NatWcq_TieDecided), the next step, slot 4's
 * guard, a load's restore, the round's name; the hub's notice; the season's end flags. */
void    NatRest_TieDecided(uint16_t team1, uint16_t team2, int32_t team2Won);
void    NatRest_Step(uint16_t week);
int32_t NatRest_InSlot4(void);
void    NatRest_RestoreSlot(void);
int32_t NatRest_RoundStringIndex(uint8_t compId);
void    NatRest_ShowMemo(void);
void    NatRest_SeasonEndFlags(void);
#endif
