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

/* CONCACAF: round 1 the 4 lowest-ranked, two legs (32 v 35, 33 v 34); round 2 the other 31 and
 * the 2 winners in 6 groups (three of 6, three of 5 -- 2026's 28 byes were 31 with no host),
 * played once, the top 2 on; round 3 (the World Cup's season) 3 groups of 4, home and away: the
 * winners and runners-up qualify, the 2 best thirds to the inter-confederation play-off. */
enum { CC_R2G = 6, CC_R2MAX = 6, CC_R3G = 3, CC_R3N = 4 };
typedef struct NatCcState {
    uint8_t  season1, season2;              /* rounds 1-2's season, round 3's; 0xFF none */
    uint8_t  r2Done, done, inWc;
    uint8_t  coachR1;                       /* the coach's team plays round 1 (1 to play, 2 won, 3 lost) */
    uint8_t  r2Mine, r3Mine;                /* the coach's group; 0xFF none */
    uint16_t r1[4], r1Win[2];               /* ties 0 v 3, 1 v 2: the better-ranked at home first */
    uint8_t  r2Size[CC_R2G];
    uint16_t r2[CC_R2G][CC_R2MAX];
    uint16_t r2Qual[2 * CC_R2G];            /* each group's 1st and 2nd */
    uint16_t r3[CC_R3G][CC_R3N];
    uint16_t qual[2 * CC_R3G], ic[2];
} NatCcState;
extern NatCcState g_natCc;
int32_t NatCc_Season(void);                 /* this season a CONCACAF coach plays a round of it */
void    NatCc_SeasonStart(void);            /* steps 2 and 3 */
void    NatCc_PickList(void);
void    NatCc_RestoreRecord(void);
void    NatCc_CareerLeagueEnded(void);      /* the coach's group over (slot 0, or 1 after round 1) */
/* CONCACAF's 6 and its 2 play-off teams once decided this season (n written; 0 while not). */
int32_t NatCc_Qualified(uint16_t *six, uint16_t *two);
/* InitializeNewSeason's end: a coach's first-round tie put in slot 4, before the groups. */
void    NatRest_SeasonReady(void);
/* A league over in slot 1 or 2 (career_teams.c): a qualifying group played there. */
void    NatRest_SideLeagueEnded(void);

/* AFC (the owner's spec): round 1 ranks 27-46, two legs (27 v 46 ...), 10 on; round 2 the 26 others
 * and the 10 in 9 groups of 4, home and away, the top 2 on (18) -- both in the qualifying season;
 * the World Cup's season: round 3 3 groups of 6, home and away, the top 2 qualify (6), the 3rd and
 * 4th to round 4: 2 groups of 3 at one venue, played once, the winners qualify (2), the runners-up
 * to round 5: two legs, the winner to the inter-confederation play-off. A coach's groups are
 * leagues (round 4's in slot 2, beside the friendlies), its two-legged ties in slot 4. */
enum { AFC_R1 = 20, AFC_R2G = 9, AFC_R2N = 4, AFC_R3G = 3, AFC_R3N = 6, AFC_R4G = 2, AFC_R4N = 3 };
typedef struct NatAfcState {
    uint8_t  season1, season2;              /* rounds 1-2's season, rounds 3-5's; 0xFF none */
    uint8_t  r2Done, done, inWc;
    uint8_t  coachR1;                       /* the coach's team in round 1: 1 to play, 2 won, 3 lost */
    uint8_t  r2Mine, r3Mine, r4Mine;        /* the coach's group; 0xFF none */
    uint8_t  stage2;                        /* the coach's World Cup season: 0 round 3, 1 round 4 in
                                             * slot 2, 2 round 5 to play, 3 over, 4 round 4 into slot
                                             * 2 at the next step, 5 the World Cup into slot 2 at the
                                             * next step (round 4's rows there till then) */
    uint8_t  r4Week;                        /* round 4's first week (its record's) */
    uint16_t r1[AFC_R1], r1Win[AFC_R1 / 2]; /* ties i v 19-i */
    uint16_t r2[AFC_R2G][AFC_R2N];
    uint16_t r2Qual[2 * AFC_R2G];
    uint16_t r3[AFC_R3G][AFC_R3N];
    uint16_t r4[AFC_R4G][AFC_R4N];
    uint16_t qual[2 * AFC_R3G + AFC_R4G];   /* round 3's 6, then round 4's 2 */
    uint16_t r5[2], ic;                     /* round 5's two; its winner (0: to play) */
} NatAfcState;
extern NatAfcState g_natAfc;
int32_t NatAfc_Season(void);                /* this season an AFC coach plays a round of it */
void    NatAfc_SeasonStart(void);           /* steps 2 and 3 */
void    NatAfc_PickList(void);
void    NatAfc_RestoreRecord(void);
void    NatAfc_CareerLeagueEnded(void);     /* the coach's group over (slot 0, 1 or 2) */
int32_t NatAfc_Qualified(uint16_t *eight, uint16_t *icTeam);

/* OFC, all in the World Cup's season: round 1 the 4 lowest-ranked, semi-finals and a final at one
 * venue, the winner on; round 2 the 7 others and it, 2 groups of 4 at one venue, played once, the
 * top 2 on; round 3 semi-finals (1A v 2B, 1B v 2A) and a final at one venue: the winner qualifies,
 * the runner-up to the inter-confederation play-off. A coach's group is a league, its single
 * matches in slot 4. */
enum { OFC_R2G = 2, OFC_R2N = 4 };
typedef struct NatOfcState {
    uint8_t  season;                        /* 0xFF none */
    uint8_t  done, inWc;
    uint8_t  coachR1;                       /* 1 to play, 2 won, 3 lost */
    uint8_t  r2Mine;                        /* 0xFF none */
    uint8_t  r2Done;
    uint16_t r1[4], r1Semi[2], r1Win;       /* semi-finals 0 v 3, 1 v 2 (0: to play) */
    uint16_t r2[OFC_R2G][OFC_R2N];
    uint16_t r3[4], r3Semi[2];              /* 1A, 2B, 1B, 2A: semi-finals 0 v 1, 2 v 3 */
    uint16_t qual, ic;
} NatOfcState;
extern NatOfcState g_natOfc;
int32_t NatOfc_Season(void);
void    NatOfc_SeasonStart(void);           /* step 3 */
void    NatOfc_PickList(void);
void    NatOfc_RestoreRecord(void);
void    NatOfc_CareerLeagueEnded(void);
int32_t NatOfc_Qualified(uint16_t *one, uint16_t *icTeam);

/* The continental cups' qualifying (the owner's spec, "Continental cups / Qualifying"; phase 2,
 * step B), in the cup's own season, before its finals (nat_comps.c):
 *   AFCON      CAF's 12 lowest-ranked in 6 two-legged ties, the 6 winners and the 42 others in 12
 *              groups of 4, home and away: winners and runners-up (24)
 *   Asian Cup  AFC's 12 lowest in 6 ties, 40 in 10 groups: winners, runners-up, 4 best thirds (24)
 *   Gold Cup   CONCACAF's 6 lowest in 3 ties, 32 in 8 groups: winners and runners-up (16)
 *   OFC Cup    the 4 lowest in one group played once: its winner and the 7 others (8)
 *   Copa       no qualifying: CONMEBOL's 10 and the Gold Cup's 6 best CONCACAF teams (how far they
 *              got, then the ranking) -- the Gold Cup simulated where the career did not play it
 * Drawn best-ranked first into pots; every match the coach's team does not play simulated (a
 * qualifier's weight in the ranking). The coach's tie is played (two legs, slot 4, before the
 * groups, as AFC's first round), its group is a league (slot 0, or 1 after a tie, friendlies
 * beside it); the cup joins the season in slot 2 when the coach's team qualifies. */
enum { CUPQ_MAXG = 12, CUPQ_R1 = 12, CUPQ_FIELD = 24 };
typedef struct NatCupqState {
    uint8_t  season;                        /* the cup's season (cur()); 0xFF none */
    uint8_t  cup;                           /* nat_comps.c's: 0 AFCON, 1 Gold Cup, 2 Asian Cup, 4 OFC */
    uint8_t  coachR1;                       /* the coach's team in the preliminary round: 1 to play,
                                             * 2 won, 3 lost; 0 not in it */
    uint8_t  mine;                          /* the coach's group; 0xFF none */
    uint8_t  done, in;                      /* the field decided; the coach's team in it */
    uint8_t  groups, ties, legs;            /* this cup's draw */
    uint8_t  nField;
    uint16_t r1[CUPQ_R1], r1Win[CUPQ_R1 / 2];   /* ties i v (2*ties-1-i) */
    uint16_t grp[CUPQ_MAXG][4];
    uint16_t field[CUPQ_FIELD];             /* the finals' teams once decided */
    uint8_t  gcSeason;                      /* the Gold Cup's season its 6 for the Copa are of; 0xFF */
    uint16_t gcSix[6];
} NatCupqState;
extern NatCupqState g_natCupq;
/* The cup's season start (nat_comps.c, the coach's cup `cup`): 2 the coach's team plays qualifying
 * (the finals filled when it is decided: NatComps_CupQualified); 1 the field decided now (n in *n,
 * the teams in out); 0 none (no ranking). The Copa's field (CONMEBOL's 10 and the Gold Cup's 6). */
int32_t NatCupq_SeasonStart(int32_t cup, uint16_t *out, int32_t *n);
int32_t NatCupq_CopaField(uint16_t *out);
int32_t NatCupq_Season(void);               /* this season the coach plays a qualifying round */
void    NatCupq_PickList(void);
void    NatCupq_RestoreRecord(void);
void    NatCupq_CareerLeagueEnded(void);    /* the coach's group over */

/* The UEFA Nations League (the owner's spec, phase 6), in Europe's seasons after a tournament
 * (2026/27, 2028/29, then every 2 seasons), in the Invitation tournament's place: leagues A, B, C of
 * 16 (4 groups of 4) and D of 6 (2 groups of 3), home and away -- the career's first edition by the
 * ranking (1-16 A, 17-32 B, 33-48 C, the rest D), then promotion and relegation (A's 4th places
 * down; B's winners up, 4th places down; C's winners up, its 2 worst 4th places down; D's winners
 * up). League A's winners and runners-up: quarter-finals over two legs (1A-2B, 1B-2A, 1C-2D,
 * 1D-2C), semi-finals and a final. The coach's group is a league (slot 0, friendlies beside it), its
 * ties are played (slot 4); everything else simulated. */
enum { NL_TEAMS = 54, NL_GROUPS = 14 };
typedef struct NatNlState {
    uint8_t  season;                        /* the edition's season (cur()); 0xFF none */
    uint8_t  init;                          /* the leagues known (else the ranking's) */
    uint8_t  mine;                          /* the coach's group (0-3 A, 4-7 B, 8-11 C, 12-13 D); 0xFF */
    uint8_t  done;                          /* the groups decided (the next edition's leagues in lg) */
    uint8_t  coachStage;                    /* League A's knockouts: 1 its quarter-final, 2 its
                                             * semi-final, 3 its final; 0 none (or over) */
    uint16_t lg[NL_TEAMS];                  /* A 0-15, B 16-31, C 32-47, D 48-53 */
    uint16_t grp[NL_GROUPS][4];             /* (D's: 3, the fourth 0) */
    uint16_t qf[8], qfWin[4], sfWin[2], winner;
    /* the groups' final tables (done): by place -- team, played, goals for and against, points
     * (VIEW WORLD's NATIONS LEAGUE: conti_view.c) */
    uint16_t tabTeam[NL_GROUPS][4];
    uint8_t  tabPl[NL_GROUPS][4], tabGf[NL_GROUPS][4], tabGa[NL_GROUPS][4], tabPts[NL_GROUPS][4];
} NatNlState;
extern NatNlState g_natNl;
/* This season's Nations League winner (its final decided), 0 none (the WINNERS page: world_winners.c). */
uint16_t NatNl_WinnerThisSeason(void);
void    NatNl_SeasonStart(void);            /* a European coach's season (nat_comps.c) */
int32_t NatNl_Season(void);                 /* this season the coach plays its group */
void    NatNl_PickList(void);
void    NatNl_RestoreRecord(void);
void    NatNl_CareerLeagueEnded(void);
/* MANAGEMENT RECORD's line of the coach's League A knockouts this season (its group is the league's
 * line): the name and its result (the record's codes), NULL when the coach's team is in none. */
const char *NatNl_RecordLine(int8_t *code);
/* The squad screen's heading for a qualifying group's record another contest is played on this season
 * (the Nations League, a cup's qualifying), NULL the record's own. */
const char *NatRest_GroupAbbrev(uint8_t compId);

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
