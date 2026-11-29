/*
 * nat_comps.c -- World 2026-27's national competitions (include/nat_comps.h).
 *
 * Phase 2 of the owner's spec: the cycle by the season's year, and the 24-team European
 * Championship. Everything here is reached only through NatComps_On(): 96/97 and Europe 1984-85
 * keep the game's own 20-season table (_careerTeamFlagsByRegionTable) and their own Euro.
 */
#include "nat_comps.h"

#include "endian_helpers.h"
#include "game_types.h"
#include "nat_rank.h"
#include "world.h"

#include <string.h>
#ifdef SWOS_SDL_BUILD
#include <stdio.h>
#endif

extern uint16_t _selTeamNumber;
extern uint8_t  _seasonPlaying;
extern uint16_t _qualifyingStage1PendingFlag1;  /* the Euro's: the team is in its finals */
extern uint16_t _euroChampionshipQualTeam;      /* the Euro's host (the game's name) */
extern uint8_t  _europeanChampionships2Copy[];  /* the career's European Championship record */

enum { kFirstYear = 2026, kEuroTeams = 24 };

/* The season flags (_someTeamFlags) the rest of the game reads. */
enum { kNone = 0x00, kTournament = 0x02, kWcQualifying = 0x40, kWorldCup = 0x80 };

int32_t NatComps_On(void)
{
    return NatRank_On();
}

int32_t NatComps_Step(void)
{
    const uint16_t year = World_SeasonYear(_seasonPlaying);    /* the season's first year */
    return year < kFirstYear ? 0 : (int32_t)((year - kFirstYear) & 3);
}

/* A confederation's continental cup: its season's step (the region's team file: 80 Europe,
 * 81 Africa, 82 South America, 83 North America, 84 Asia, 85 Oceania). */
static int32_t cup_step(uint8_t region)
{
    switch (region) {
    case 81: return 0;          /* the Africa Cup of Nations, 2027 */
    case 83: return 0;          /* the Gold Cup, 2027 */
    case 82: return 1;          /* the Copa America, 2028 */
    case 84: return 1;          /* the Asian Cup, December 2027 - January 2028 */
    case 85: return 1;          /* the OFC Nations Cup, 2028 */
    default: return 1;          /* Europe: the Euro, 2028 */
    }
}

uint8_t NatComps_SeasonFlags(void)
{
    const uint8_t region = (uint8_t)(_selTeamNumber >> 8);
    const int32_t step = NatComps_Step();
    if (step == 3)
        return kWorldCup;
    if (step == 2)
        return kWcQualifying;
    return step == cup_step(region) ? kTournament : kNone;
}

/* The 24-team Euro (UEFA's since 2016): 6 groups of 4, the winners, the runners-up and the 4 best
 * thirds into a round of 16, then quarter-finals, semi-finals and the final (no third place). The
 * stages as the 24-team World Cup record has them (competition_data.c _worldCup); after the last,
 * the record's end mark, as the 16-team Euro's. */
static void euro_format(CompetitionTournament *ec)
{
    static const int8_t kRounds[6][3] = { { 24, 6, 4 }, { 16, 0, 16 }, { 8, 0, 8 }, { 4, 0, 4 },
                                          { 2, 0, 2 }, { 1, 1, 1 } };
    static const int8_t kRules[6] = { 0, 20, 20, 20, 20, 0 };
    ec->header.roundStringBase = 5;
    for (int32_t r = 0; r < 6; r++) {
        ec->header.rounds[r].teamCount = kRounds[r][0];
        ec->header.rounds[r].groupCount = kRounds[r][1];
        ec->header.rounds[r].teamGroupCount = kRounds[r][2];
    }
    memcpy(ec->roundRuleFlags, kRules, sizeof kRules);
}

int32_t NatComps_FillEuro(void)
{
    CompetitionTournament *ec = (CompetitionTournament *)_europeanChampionships2Copy;
    uint8_t *list = (uint8_t *)comp_team_seed_list((Competition *)ec);
    uint8_t taken[NATRANK_MAX];
    int32_t n = 0, in = 0;

    if (!NatRank_Ensure() || !list)
        return 0;
    euro_format(ec);
    memset(taken, 0, sizeof taken);
    /* the best-ranked first: the pots, below */
    while (n < kEuroTeams) {
        int32_t best = -1;
        for (int32_t i = 0; i < g_natRank.n; i++) {
            const NatRankEntry *e = &g_natRank.e[i];
            if (taken[i] || e->conf != 0 || e->banned)
                continue;
            if (best < 0 || e->points > g_natRank.e[best].points)
                best = i;
        }
        if (best < 0)
            break;
        taken[best] = 1;
        BE_WRITE_U16(list + 2 * n, g_natRank.e[best].team);
        in |= g_natRank.e[best].team == _selTeamNumber;
        n++;
    }
    if (n == kEuroTeams) {
        /* The draw: four pots by ranking (1-6, 7-12, 13-18, 19-24), one team of each in every
         * group, in random order -- written group by group (A's four, then B's...), the order the
         * first stage takes them in (diy_competition.c isDrawnEuro). */
        extern uint16_t Rand2(void);
        uint16_t ranked[kEuroTeams];
        for (int32_t i = 0; i < kEuroTeams; i++)
            ranked[i] = BE_READ_U16(list + 2 * i);
        for (int32_t pot = 0; pot < 4; pot++) {
            uint16_t *p = &ranked[pot * 6];
            for (int32_t i = 5; i > 0; i--) {
                const int32_t j = (int32_t)(((uint32_t)Rand2() * (uint32_t)(i + 1)) >> 8);
                const uint16_t x = p[i];
                p[i] = p[j];
                p[j] = x;
            }
            for (int32_t g = 0; g < 6; g++)
                BE_WRITE_U16(list + 2 * (g * 4 + pot), p[g]);
        }
    }
    for (int32_t i = n; i < 32; i++)
        BE_WRITE_U16(list + 2 * i, 0);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-comps] Euro %u: %d teams by ranking%s:", (unsigned)(World_SeasonYear(_seasonPlaying) + 1),
            (int)n, in ? " (the career's team in it)" : "");
    for (int32_t i = 0; i < n; i++)
        fprintf(stderr, " %04X", (unsigned)BE_READ_U16(list + 2 * i));
    fprintf(stderr, "\n");
#endif
    return n == kEuroTeams && in;
}

void NatComps_SeasonStart(void)
{
    const uint8_t region = (uint8_t)(_selTeamNumber >> 8);
    _euroChampionshipQualTeam = 0xFFFF;     /* no host qualifies (the game does not say where) */
    if (region == 80 && NatComps_Step() == cup_step(80))
        _qualifyingStage1PendingFlag1 = (uint16_t)NatComps_FillEuro();
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-comps] season %u/%02u: step %d, flags %02X for %04X\n",
            (unsigned)World_SeasonYear(_seasonPlaying), (unsigned)((World_SeasonYear(_seasonPlaying) + 1) % 100),
            (int)NatComps_Step(), (unsigned)NatComps_SeasonFlags(), (unsigned)_selTeamNumber);
#endif
}
