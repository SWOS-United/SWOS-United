#ifndef BALLON_DOR_H
#define BALLON_DOR_H

/* ballon_dor.c -- the Ballon d'Or (Theologistic, 2026-12-22): World 2026-27 careers only.
 *
 * Once a calendar year, when the career's calendar passes 31 December, the best player in the world
 * over that year is named. Every player has hidden points:
 *   - REAL: goals, clean sheets (keepers and defenders) and appearances in the matches the game plays
 *     or works out with players (the career club's competitions: Bdo_Scored, Bdo_Match), weighted
 *     by the competition (the World Cup most) and, for domestic football, by the league's strength;
 *   - ESTIMATED where a club's league was not played match by match: from its last full season's
 *     final table (kept at every season end: Bdo_LeagueFinished), its goals shared among its
 *     starters by position and skill, its clean sheets from the goals it let in. A club the game
 *     tracked for part of the year gets the estimate for the part it did not;
 *   - TROPHIES: every league, cup and European cup won at the season end (Bdo_Won), and the summer's
 *     international tournaments -- in a club career decided quietly here, from the national ranking
 *     with the Ballon d'Or's own random numbers (the game's never drawn), the real ones in a national
 *     team's career (Bdo_NationalWon).
 * League strength is the quality of a country's top-division players (their average price), so a
 * goal in Spain counts for more than one in San Marino.
 *
 * The winner gets +1 on his three main skills for the rest of that season (a keeper: +1 keeper
 * rating), past 7 too, in the match only: the database and his value never change. */

#include "swos_types.h"
#include "game_types.h"

#define BDO_CLASSES   10                /* the competitions a point is weighted by (ballon_dor.c kClassMult) */
#define BDO_LEDGER    1536              /* players with real points in a year */
#define BDO_TROPHIES  640               /* titles won in a year: clubs' and nations' */
#define BDO_WINNERS   64                /* PLAYER RECORDS' winners kept (a career longer: the oldest go) */

/* The holder: who he is and his points, the year, the season his boost lasts. */
typedef struct BdoHolder {
    char     name[23];
    uint8_t  nationality;
    uint16_t team;                      /* his club then (file << 8 | ordinal) */
    char     club[18];
    uint8_t  position;                  /* 0 GK .. 7 A (PF_POSITION) */
    uint8_t  season;                    /* _seasonPlaying he was named in (0xFF: none) */
    uint16_t year;                      /* the calendar year he won (0: no holder yet) */
    int32_t  points;
    uint8_t  yours;                     /* he played for the career's club / national team when named
                                           (MANAGEMENT RECORD, TROPHY ROOM); 0xFF: not known (an older save) */
    uint8_t  recordSeason;              /* the record's season (_seasonInformationsArray) he was named in; 0xFF */
} BdoHolder;

typedef struct BdoEntry {
    char     name[23];
    uint8_t  nationality;
    uint16_t team;                      /* the club he last played for */
    uint8_t  goals[BDO_CLASSES];
    uint8_t  cleanSheets[BDO_CLASSES];
    uint8_t  apps[BDO_CLASSES];
} BdoEntry;

typedef struct BdoTrophy {
    uint16_t team;                      /* a club, or a national team */
    uint8_t  kind;                      /* BDO_T_* */
    uint8_t  place;                     /* 1 won, 2 the final lost */
    uint16_t year;                      /* the calendar year it was decided in */
} BdoTrophy;

enum {
    BDO_T_LEAGUE = 1, BDO_T_LOWER_LEAGUE, BDO_T_CUP, BDO_T_LEAGUE_CUP,
    BDO_T_CL, BDO_T_EL, BDO_T_UECL,
    BDO_T_WC = 16, BDO_T_EURO, BDO_T_COPA, BDO_T_AFCON, BDO_T_ASIAN, BDO_T_GOLD, BDO_T_NL
};

/* A club's last full season (its line of the final table), by global team number. */
typedef struct BdoSeasonLine {
    uint8_t  place;                     /* 1 the champion; 0 no line */
    uint8_t  teams;
    uint8_t  division;
    uint8_t  played;
    uint8_t  goalsFor;
    uint8_t  goalsAgainst;
} BdoSeasonLine;

typedef struct BdoState {
    uint16_t      lastYear;             /* the last calendar year named (0: not started) */
    uint16_t      nLedger;
    uint16_t      nTrophies;
    uint16_t      nReal;                /* (the real national winners: kept apart, ballon_dor.c) */
    BdoHolder     holder;
    BdoEntry      ledger[BDO_LEDGER];
    BdoTrophy     trophies[BDO_TROPHIES];
    BdoTrophy     real[32];
    uint8_t       tracked[GLOBAL_TEAM_NUMBERS];     /* league matches played with players this year */
    BdoSeasonLine last[GLOBAL_TEAM_NUMBERS];
    uint16_t      nWinners;             /* every winner of the career, the oldest first (PLAYER RECORDS) */
    BdoHolder     winners[BDO_WINNERS];
} BdoState;

extern BdoState g_bdo;

int32_t Bdo_On(void);                   /* a World 2026-27 career */
void    Bdo_Reset(void);                /* a new career / a save without it */

/* ---- what happens in the year ---- */
/* `goals` by `p` of `team` in the match just played or worked out (the competition: the active one). */
void    Bdo_Scored(const TeamFile *team, const PlayerFile *p, uint8_t goals, uint16_t column);   /* (the goal counter they went into) */
/* A result of the active competition: the starters' appearances and clean sheets. */
void    Bdo_Match(const TeamFileEx *t1, const TeamFileEx *t2, uint16_t g1, uint16_t g2);
/* The season end: a league division's final table is in the DIY buffer (its country's file). */
void    Bdo_LeagueFinished(uint8_t division);
/* The season end: a competition won (kind: MODCOMP_*; continental: index 0 CL, 1 EL, 2 UECL). */
void    Bdo_Won(uint8_t modKind, uint8_t division, uint16_t team);
void    Bdo_ContinentalWon(int32_t tier, uint16_t team);
/* The season end, before the next is made: the summer's international tournaments decided. */
void    Bdo_SeasonEnd(void);
/* A national team's career: a tournament it played decided (compId, the winner). */
void    Bdo_NationalWon(uint8_t compId, uint16_t team);

/* ---- the award ---- */
/* At a menu between matches: when the next match is in a new calendar year, the year before is named
 * (once). 1 when a winner was named now (the announcement: phase 3). */
int32_t Bdo_YearEnd(void);

/* The holder, his mark and his boost live until the next winner is named; 0: none yet. */
const BdoHolder *Bdo_Holder(void);
/* PLAYER RECORDS (player_records.c): the career's winners, 0 the most recent; their number. */
int32_t Bdo_WinnerCount(void);
const BdoHolder *Bdo_Winner(int32_t newest);
/* PLAYER RECORDS: the holder's NAME and NAT on the goalkeeper's green (YELLOW_GREEN_BLACK_14), his
 * name white (the owner, 2026-12-29). Elsewhere -- every screen that lists a club's players -- his row
 * is as any other's, with his mark below (until 2026-12-29 his row was green there too). */
#define BDO_ROW_COLOUR 14
struct MenuEntry;
/* The holder's mark (a small gold ball) by his face or after his price (`right`, its text `rightText`,
 * 0: the box's edge; `right` 0: no room there), after his row is drawn. */
void Bdo_HolderMark(const PlayerFile *p, const struct MenuEntry *face, const struct MenuEntry *right,
                    const uint8_t *rightText);

/* MANAGEMENT RECORD and TROPHY ROOM (the owner, 2026-12-23): the career's manager had the winner named
 * in the record's season `season` -- a row "BALLON D'OR  WINNER" and the trophy after the season's
 * others; a row in the TROPHY ROOM's UEFA cell. Only the winner counts, not the places. */
int32_t Bdo_RecordWon(int32_t season);
/* The small Ballon d'Or (the size of the game's own trophies, as TROPHY ROOM and MANAGEMENT RECORD
 * draw them; PLAYER RECORDS too): the gold football alone, no base (the owner, 2026-12-29), centred on
 * cx, its top at `top` (FillRectangle's coordinates). */
#define BDO_BALL_W 12
#define BDO_BALL_H 12
void Bdo_DrawSmallBall(int32_t cx, int32_t top);

/* `p` is the holder (name and nationality). */
int32_t Bdo_IsHolder(const PlayerFile *p);

/* ---- the boost (the match only) ---- */
/* A player's three main skills as the game shows them: their PlayerInfo index (0 passing .. 6
 * finishing) and letters ("FHS"). The count (0 for a keeper: the game shows none). */
int32_t Bdo_MainSkills(const PlayerFile *p, uint8_t index[3], char letters[4]);
/* AdjustPlayerSkills (match_sim.c), its skills set: the holder's +1 (side 0 top, 1 bottom). */
void    Bdo_AdjustMatchSkills(int32_t side, uint16_t playerIdx, const PlayerFile *p, PlayerInfo *pi);
/* The match's holder: the engine's tables are read one step past 7 for him only (skill_ext.h). */
int32_t Bdo_InfoIsHolder(const PlayerInfo *pi);
/* VIEW RESULT: +3 to the team score of a side with the holder in its squad (the owner, 2026-12-23);
 * 0 otherwise -- he takes it with him when he moves. */
#define BDO_VIEW_RESULT_BONUS 3
int32_t Bdo_ViewResultBonus(const TeamFileEx *team);

/* ---- the Golden Boot (the owner, 2026-12-23) ---- */
/* The season's European and international goals by competition (BdoEntry's classes), by player; kept
 * in the save. */
#define GB_SEASON_GOALS 768
typedef struct GbSeasonGoals {
    char     name[23];
    uint8_t  nationality;
    uint8_t  goals[BDO_CLASSES];
    uint8_t  inColumn[4];               /* his continental goals that also went into a goal counter (goalStats[k]):
                                           taken out of it, so a goal is counted once (gb_club) */
} GbSeasonGoals;
extern GbSeasonGoals g_gbSeason[GB_SEASON_GOALS];
extern uint16_t      g_gbSeasonN;
/* The season's scorers seen so far (as their leagues finish), the best kept; kept in the save. */
#define GB_CANDIDATES 96
typedef struct GbCandidate {
    char     name[23];
    char     club[18];
    uint8_t  nationality, position, face, division, country, price, share;
    uint16_t team;
    uint8_t  g[4];                      /* his goal counters (the most seen) */
    uint8_t  kit[5];                    /* his club's home kit */
} GbCandidate;
extern GbCandidate g_gbCand[GB_CANDIDATES];
extern uint16_t    g_gbCandN;
/* The season end's update done (career_season.c: every league worked out): the season's top scorer, his
 * club's goals and his country's, named (PLAYER RECORDS from now) and his announcement made ready. */
void    GoldenBoot_SeasonEnd(void);
void    GoldenBoot_CupFinished(void);       /* (a domestic cup of the season's update played: its scorers) */
/* At a menu between matches: his announcement, once (1 when shown). */
int32_t GoldenBoot_Announce(void);

#endif
