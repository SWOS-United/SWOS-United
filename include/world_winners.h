/*
 * world_winners.h -- the SEASON WINNERS page (src/world_winners.c; the SWOS 96/97 Mod's
 * winners.py, its titles from fmtgame.win_lines; docs/WORLD_2026_27.md, phase 4).
 *
 * The competition view's STATISTICS gets a WINNERS entry, shown for a world league division with a
 * title beyond its table (a play-off, a stage title, a stage table) and for a state championship.
 * Its page lists each title of the viewed division: its name, then its winner this season, IN
 * PROGRESS (started, no winner yet) or TO BE PLAYED; then, on a page of its own, the last season's
 * titles of the division the career club played in (league_playoffs.h, g_leagueWinners).
 */
#ifndef WORLD_WINNERS_H
#define WORLD_WINNERS_H

#include "swos_types.h"

/* The statistics menu's onInit / onReturn: the WINNERS entry shown or hidden. */
void CompetitionStatsInit(void);

/* The viewed contest (_diyCompetitionStart) has titles on the page: its WINNERS entry shown. */
int32_t WorldWinners_Available(void);
/* The contest the STATISTICS screen shows (ModApi_ViewedCompetition): its competition id
 * (comp_id), whether it is its country's league, and then its division. 0 when there is one. */
int32_t WorldWinners_Viewed(uint8_t *competitionId, int32_t *league, uint8_t *division);

/* WINNERS (fire): the page. */
void CompetitionStatsWinners(void);

/* The page's onInit, its NEXT PAGE, its pages (the career autopilot's test views). */
void WorldWinnersMenuInit(void);
void WorldWinnersNextPage(void);
int32_t WorldWinners_Pages(void);

/* The season end, after LeaguePlayoffs_Decide: the last season's titles it wrote, stamped with
 * the season. */
void WorldWinners_SeasonDecided(void);

/* A new career: none. */
void WorldWinners_Reset(void);

/* Every league division's and domestic cup's winner of the season just ended, in any country of a
 * world (its final tables and cups, as the season loop shows them): recorded at the season end
 * (career_season.c careerCompetitionFinished: kind a MODCOMP_*, the cup's winner -- a league's is
 * its final table's 1st), shown on any league's page as the last season (WINNERS 2026-27), saved
 * ("season_finals"). */
#define WORLD_FINALS_MAX 512
typedef struct {
    uint8_t  country;           /* World_FileCountry, the index of _competitionsTable */
    uint8_t  kind;              /* MODCOMP_LEAGUE, _SECOND_CUP, _THIRD_CUP */
    uint8_t  division;
    uint16_t team;
} WorldFinal;
typedef struct {
    uint8_t    season;          /* _seasonPlaying of the season they ended (0: none) + 1 */
    uint16_t   n;
    WorldFinal e[WORLD_FINALS_MAX];
} WorldFinals;
extern WorldFinals g_worldFinals;
void WorldWinners_KeepFinished(uint8_t country, uint8_t kind, uint8_t division, uint16_t cupWinner);
/* The next season begun (InitializeNewSeason): the season just ended becomes the last one. */
void WorldWinners_NewSeason(void);

/* A national coach's competitions (a world's career, _isNationalSelector): each one the career plays
 * -- a tournament, a continental cup, a qualifying group -- its winner when it is decided
 * (diy_competition.c: a cup's final, a league's last match), this season's and last season's, on any
 * of its contests' WINNERS page with the Nations League's winner (g_natNl). Saved ("national_winners"). */
#define NAT_WINNERS_MAX 24
typedef struct {
    uint8_t  compId;
    uint16_t team;
    char     name[32];
} NatWinner;
typedef struct {
    uint8_t   season;           /* _seasonPlaying + 1 of `now` (0: none) */
    uint8_t   nNow, nLast;
    NatWinner now[NAT_WINNERS_MAX], last[NAT_WINNERS_MAX];
} NatWinners;
extern NatWinners g_natWinners;
void WorldWinners_NationalWon(uint8_t compId, const int8_t *name, uint16_t team);

#endif
