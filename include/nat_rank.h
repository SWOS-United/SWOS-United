#ifndef NAT_RANK_H
#define NAT_RANK_H

/* nat_rank.c -- World 2026-27's national ranking (the owner's spec, "World 2026-27 National
 * Competitions": phase 1). FIFA's men's ranking as the world's data gives it
 * (competitions/national_ranking.json, scripts/worldgen/nat_ranking.py), moved after every match
 * between two national teams by FIFA's own formula, P = P_before + I x (W - W_e), and saved with the
 * career ("national_ranking"). Only in World 2026-27: 96/97 and Europe 1984-85 never run any of it.
 * Both targets; without the world's file (the Amiga, which reads no JSON) the base is the same ranking
 * baked into the game (src/nat_rank_base.c, scripts/worldgen/nat_ranking_bake.py). */

#include <stdint.h>

#define NATRANK_CONF_NONE 0xFFu        /* confederation: 0 UEFA, 1 CAF, 2 CONMEBOL, 3 CONCACAF, 4 AFC, 5 OFC */

typedef struct NatRankEntry {
    uint16_t team;                     /* country << 8 | ordinal (the packed team word) */
    uint8_t  conf;
    uint8_t  banned;                   /* in no competition (Russia) */
    int32_t  points;                   /* hundredths of a ranking point */
} NatRankEntry;

#define NATRANK_MAX 256

#define NATRANK_SEASONS 40             /* (a career's most: CAREER_MAX_SEASONS) */

typedef struct NatRankState {
    uint8_t      init;                 /* 0: not started this career (taken from the base at first use) */
    uint16_t     n;
    NatRankEntry e[NATRANK_MAX];
    int32_t      seasonDiff[NATRANK_SEASONS];   /* the coached national team's points won or lost, a season
                                                 * (hundredths; MANAGEMENT RECORD) */
} NatRankState;

extern NatRankState g_natRank;         /* the career's (saved) */

int32_t  NatRank_On(void);             /* World 2026-27 is the current world */
void     NatRank_Reset(void);          /* a new career / a save without it: from the base at first use */
void     NatRank_ClearBase(void);      /* the world's data, as loaded (DataJson_LoadNationalRanking) */
void     NatRank_AddBase(uint16_t team, int32_t points, uint8_t conf, uint8_t banned);
int32_t  NatRank_AddBakedBase(void);    /* nat_rank_base.c (generated): the teams added, 0 without the worlds */
int32_t  NatRank_BakedFileTeams(uint8_t file);   /* nat_rank_base.c: the nations of a national file */
int32_t  NatRank_Ensure(void);         /* the career's ranking ready; 0 when not in World 2026-27 */
void     NatRank_RestoreEntry(uint16_t team, int32_t points);  /* a save's (conf/banned from the base) */

const NatRankEntry *NatRank_Find(uint16_t team);   /* 0: not a ranked national team */
/* The ranking as it stands, best first (points, then team word: NatRank_Position's order), into out
 * (NATRANK_MAX); the number of teams. Changes nothing a save holds: before the career has started
 * its ranking, the base it will start from. 0 when not in World 2026-27. */
int32_t  NatRank_Snapshot(NatRankEntry *out);
int32_t  NatRank_Points(uint16_t team);            /* hundredths; -1 unranked */
int32_t  NatRank_Position(uint16_t team);          /* 1 = best; 0 unranked */
int32_t  NatRank_Banned(uint16_t team);

/* The coached national team's ranking points won (+) or lost (-) in career season `season`
 * (hundredths): the MANAGEMENT RECORD's FIFA RANKING (+/-X.XX). */
int32_t  NatRank_SeasonDiff(int32_t season);
/* `team`'s points in the ranking a career starts from (the world's file, else the baked one:
 * FIFA's of 2026-11-25), hundredths; -1 unranked. FIFA RANKING's +/- column. */
int32_t  NatRank_BasePoints(uint16_t team);

/* FIFA's expected result W_e x 10000 (0..10000) of a team `drHundredths` ranking points (hundredths)
 * above its opponent: the formula's own, for a simulated match (nat_qual.c). */
int32_t  NatRank_Expected(int32_t drHundredths);

/* A match between two national teams (both 80..85) has been decided: compId the competition's,
 * shootout 0 none / 1 team1 won it / 2 team2 won it, knockout nonzero in a knockout tie,
 * stageTeams the teams left in that stage (QF on = 8 or fewer). Anything else is ignored. */
void NatRank_Result(uint8_t compId, uint16_t team1, uint16_t team2, uint16_t goals1, uint16_t goals2,
                    int32_t shootout, int32_t knockout, int32_t stageTeams);

/* A friendly's / invitation's opponent: a national team ranked near `team` (by points), not banned,
 * not in `used` (n of them, packed words in big-endian byte order, as the cups' lists hold them);
 * 0xFFFF: none (the caller keeps its own pick). Random by the game's generator. */
uint16_t NatRank_PickOpponent(uint16_t team, const uint8_t *used, int32_t n);

#endif
