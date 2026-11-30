/*
 * nat_wcrest.c -- World 2026-27's World Cup qualifying: CAF's and the inter-confederation play-off
 * (include/nat_wcrest.h; the owner's spec, phase 5; docs/NATIONAL_COMPETITIONS_2627.md).
 *
 * CAF's groups are halves as CONMEBOL's league (nat_wcq.c): the qualifying season's start draws
 * the 54 into 9 groups by ranking pots (6 pots of 9) and plays each pair once -- simulated, or,
 * the coach's group, as a league -- and the World Cup's season the return matches, the coach's
 * table starting from the first half's (NatCaf_SlotZeroSet). A simulated group keeps each pair's
 * goals and points, so a runner-up's record can leave out the sixth (the spec); the coach's group
 * is read whole, every runner-up compared a game.
 *
 * The coach's play-off ties -- CAF's semi-final and final, the inter-confederation's semi-final
 * and final -- are single matches in slot 4 (COMPID_natRestPlayoff), one at a time, the week after
 * the match before (NatRest_Step), as the UEFA paths' (nat_wcq.c). Neutral venues: the
 * better-ranked first, no home edge in a simulated one.
 */
#include "nat_wcrest.h"

#include "comp_identity.h"
#include "diy_competition.h"
#include "endian_helpers.h"
#include "game_types.h"
#include "nat_comps.h"
#include "nat_qual.h"
#include "nat_rank.h"
#include "nat_wcq.h"
#include "world.h"

#include <string.h>
#ifdef SWOS_SDL_BUILD
#include <stdio.h>
#include <stdlib.h>
#endif

extern uint16_t _selTeamNumber;
extern uint16_t _isNationalSelector;
extern uint16_t _currentSeasonShowing;
extern uint8_t  _seasonPlaying;
extern uint16_t _qualifyingStage1PendingFlag0, _qualifyingStage2PendingFlag0;
extern uint8_t  _friendlyCopy[];
extern uint8_t  _worldCup2Copy[];
extern uint8_t  _africaWorldCupQualificationCopy[];
extern void    *_careerCupPickList[];
extern uint8_t *_currentCompetitionPtr;
extern uint8_t *_diyCompetitionPtr;
extern uint32_t *_diyCompetitionTablePtr;
extern DIYCompetitionEx _diyCompetitionStart;
extern CompetitionSlotBuffer _primaryCompetitionBuf;
extern CompetitionCup _worldCupQualifyingGroup1;
extern const char _aWorldCupQualif_1[], _aWCQualifier_0[];
extern void Career_LoadCompetitionSlotStateFromBuffer(uint8_t *slot);
extern void Career_StoreCompetitionSlotStateToBuffer(uint8_t *slot);
extern void DIY_SortLeagueTableByStandings(void);

NatCafState g_natCaf = { 0xFF, 0xFF };
NatIcState  g_natIc = { 0xFF };
NatRestTie  g_natRestTie;

enum { MEMO_NONE, MEMO_HALF, MEMO_IN, MEMO_OUT, MEMO_CAF_PO, MEMO_CAF_FINAL, MEMO_IC, MEMO_IC_FINAL };
static uint8_t s_memo;                      /* (the hub's notice: not saved) */
enum { KIND_CAF = 1, KIND_IC = 2 };
enum { ST_SEMI = 1, ST_FINAL = 2 };
enum { TS_SLOT = 1, TS_PLAYED = 2 };

void NatRest_Reset(void)
{
    memset(&g_natCaf, 0, sizeof g_natCaf);
    g_natCaf.season1 = g_natCaf.season2 = 0xFF;
    g_natCaf.mine = 0xFF;
    memset(&g_natIc, 0, sizeof g_natIc);
    g_natIc.season = 0xFF;
    memset(&g_natRestTie, 0, sizeof g_natRestTie);
    s_memo = MEMO_NONE;
}

static uint8_t cur(void)
{
    return (uint8_t)_currentSeasonShowing;
}

static int32_t team_conf(uint16_t team)
{
    if (!NatRank_Ensure())
        return -1;
    for (int32_t i = 0; i < g_natRank.n; i++)
        if (g_natRank.e[i].team == team)
            return g_natRank.e[i].conf;
    return -1;
}

static int32_t ranked_above(uint16_t a, uint16_t b)
{
    const int32_t pa = NatRank_Points(a), pb = NatRank_Points(b);
    return pa != pb ? pa > pb : a < b;
}

static int32_t coach_on(void)
{
    return NatComps_On() && _isNationalSelector;
}

/* ==== CAF ==== */

int32_t NatCaf_Season(void)
{
    return coach_on() && g_natCaf.mine < CAF_GROUPS && (g_natCaf.season1 == cur() || g_natCaf.season2 == cur());
}

static void caf_add(int32_t g, int32_t i, int32_t f, int32_t a)
{
    g_natCaf.played[g][i]++;
    g_natCaf.gf[g][i] = (int16_t)(g_natCaf.gf[g][i] + f);
    g_natCaf.ga[g][i] = (int16_t)(g_natCaf.ga[g][i] + a);
    if (f > a) {
        g_natCaf.won[g][i]++;
        g_natCaf.pts[g][i] = (int16_t)(g_natCaf.pts[g][i] + 3);
    } else if (f == a) {
        g_natCaf.drawn[g][i]++;
        g_natCaf.pts[g][i]++;
    } else
        g_natCaf.lost[g][i]++;
}

/* A group's half simulated: each pair once; the first at i's or j's by parity, the second the
 * other way round. */
static void caf_sim_half(int32_t g, int32_t half)
{
    for (int32_t i = 0; i < CAF_SIZE; i++)
        for (int32_t j = i + 1; j < CAF_SIZE; j++) {
            int32_t h = (i + j) & 1 ? i : j;
            if (half == 2) {
                if (g_natCaf.hosted[g][i] & (1u << j))
                    h = j;
                else if (g_natCaf.hosted[g][j] & (1u << i))
                    h = i;
                else
                    h = h == i ? j : i;
            } else
                g_natCaf.hosted[g][h] |= (uint8_t)(1u << (h == i ? j : i));
            const int32_t v = h == i ? j : i;
            int32_t gh, gv;
            NatQual_SimMatch(g_natCaf.team[g][h], g_natCaf.team[g][v], &gh, &gv);
            NatRank_Result(COMPID_africaWorldCupQualification, g_natCaf.team[g][h], g_natCaf.team[g][v],
                           (uint16_t)gh, (uint16_t)gv, 0, 0, 0);
            caf_add(g, h, gh, gv);
            caf_add(g, v, gv, gh);
            g_natCaf.pairGf[g][h][v] = (uint8_t)(g_natCaf.pairGf[g][h][v] + gh);
            g_natCaf.pairGf[g][v][h] = (uint8_t)(g_natCaf.pairGf[g][v][h] + gv);
            g_natCaf.pairPts[g][h][v] = (uint8_t)(g_natCaf.pairPts[g][h][v] + (gh > gv ? 3 : gh == gv));
            g_natCaf.pairPts[g][v][h] = (uint8_t)(g_natCaf.pairPts[g][v][h] + (gv > gh ? 3 : gh == gv));
        }
}

/* The draw: the CAF teams best-ranked first, 6 pots of 9, one of each a group. 1 when 54. */
static int32_t caf_draw(void)
{
    static NatRankEntry snap[NATRANK_MAX];
    uint16_t caf[CAF_GROUPS * CAF_SIZE];
    int32_t k = 0;
    const int32_t n = NatRank_Snapshot(snap);
    for (int32_t i = 0; i < n && k < CAF_GROUPS * CAF_SIZE; i++)
        if (snap[i].conf == 1 && !snap[i].banned)
            caf[k++] = snap[i].team;
    if (k < CAF_GROUPS * CAF_SIZE)
        return 0;
    for (int32_t p = 0; p < CAF_SIZE; p++) {
        NatQual_Shuffle(&caf[p * CAF_GROUPS], CAF_GROUPS);
        for (int32_t g = 0; g < CAF_GROUPS; g++)
            g_natCaf.team[g][p] = caf[p * CAF_GROUPS + g];
    }
    return 1;
}

static int32_t caf_group_of(uint16_t team, int32_t *idx)
{
    for (int32_t g = 0; g < CAF_GROUPS; g++)
        for (int32_t i = 0; i < CAF_SIZE; i++)
            if (g_natCaf.team[g][i] == team) {
                if (idx)
                    *idx = i;
                return g;
            }
    return -1;
}

/* The coach's record: the AFRICA qualification copy rewritten as a league of the group's 6 (as
 * CONMEBOL's: a WORLD CUP QUALIFYING GROUP's layout), the coach first. */
static void caf_make_record(int32_t meetings)
{
    CompetitionCup *rec = (CompetitionCup *)_africaWorldCupQualificationCopy;
    const int32_t g = g_natCaf.mine;
    int32_t w = 1;
    *rec = _worldCupQualifyingGroup1;
    rec->header.comp.compId = (uint8_t)COMPID_africaWorldCupQualification;
    rec->header.comp.teamNumber = 81;
    rec->header.teams = (int8_t)meetings;               /* (byte 10: the league's rounds) */
    rec->header.roundStringBase = CAF_SIZE;             /* (divisions[0].teams) */
    rec->roundRuleFlags[0] = 1;                         /* (divisions[0].promoted: the winner) */
    rec->name[0] = (char *)_aWorldCupQualif_1;
    rec->name[1] = (char *)_aWCQualifier_0;
    memset(rec->teamSeedList, 0, sizeof rec->teamSeedList);
    BE_WRITE_U16(&rec->teamSeedList[0], _selTeamNumber);
    for (int32_t i = 0; i < CAF_SIZE; i++)
        if (g_natCaf.team[g][i] != _selTeamNumber)
            BE_WRITE_U16(&rec->teamSeedList[w++], g_natCaf.team[g][i]);
}

static int32_t caf_meetings(void)
{
    if (g_natCaf.season1 == cur())
        return 1;
    return g_natCaf.season1 != 0xFF && (uint8_t)(g_natCaf.season1 + 1) == g_natCaf.season2 ? 1 : 2;
}

static void caf_decide(void);

void NatCaf_SeasonStart(void)
{
    const int32_t step = NatComps_Step();
    const int32_t coach = coach_on() && team_conf(_selTeamNumber) == 1;
    if (step == 2) {
        memset(&g_natCaf, 0, sizeof g_natCaf);
        g_natCaf.season2 = 0xFF;
        g_natCaf.mine = 0xFF;
        if (!caf_draw()) {
            g_natCaf.season1 = 0xFF;
            return;
        }
        g_natCaf.season1 = cur();
        if (coach)
            g_natCaf.mine = (uint8_t)caf_group_of(_selTeamNumber, 0);
        for (int32_t g = 0; g < CAF_GROUPS; g++)
            if (g != g_natCaf.mine)
                caf_sim_half(g, 1);
        if (g_natCaf.mine == 0xFF)
            g_natCaf.halves = 1;
        else
            caf_make_record(1);
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-rest] CAF World Cup %u qualifying, first half%s\n",
                (unsigned)(World_SeasonYear(_seasonPlaying) + 2),
                g_natCaf.mine == 0xFF ? " (simulated)" : ": the career's group plays it");
#endif
    } else if (step == 3) {
        const int32_t first = g_natCaf.season1 != 0xFF && g_natCaf.halves == 1 &&
                              (uint8_t)(g_natCaf.season1 + 1) == cur();
        if (!first) {
            memset(&g_natCaf, 0, sizeof g_natCaf);
            g_natCaf.season1 = 0xFF;
            if (!caf_draw()) {
                g_natCaf.season2 = 0xFF;
                g_natCaf.mine = 0xFF;
                return;
            }
        }
        g_natCaf.season2 = cur();
        g_natCaf.mine = coach ? (uint8_t)caf_group_of(_selTeamNumber, 0) : 0xFF;
        for (int32_t g = 0; g < CAF_GROUPS; g++)
            if (g != g_natCaf.mine) {
                if (!first)
                    caf_sim_half(g, 1);
                caf_sim_half(g, 2);
            }
        if (g_natCaf.mine != 0xFF) {
            caf_make_record(first ? 1 : 2);
#ifdef SWOS_SDL_BUILD
            fprintf(stderr, "[nat-rest] CAF World Cup %u qualifying, %s: the career's group plays it\n",
                    (unsigned)(World_SeasonYear(_seasonPlaying) + 1), first ? "second half" : "home and away");
#endif
            return;
        }
        g_natCaf.halves = 2;
        caf_decide();
    }
}

void NatCaf_PickList(void)
{
    _careerCupPickList[0] = (void *)_africaWorldCupQualificationCopy;
    _careerCupPickList[1] = (void *)(uintptr_t)-2;
    _careerCupPickList[2] = (void *)_friendlyCopy;
    if (g_natCaf.done && g_natCaf.inWc && g_natCaf.season2 == cur()) {
        _careerCupPickList[3] = (void *)_worldCup2Copy;
        _careerCupPickList[4] = (void *)(uintptr_t)-1;
        return;
    }
    _careerCupPickList[3] = (void *)(uintptr_t)-1;
    _careerCupPickList[4] = 0;
}

void NatCaf_RestoreRecord(void)
{
    if (NatCaf_Season())
        caf_make_record(caf_meetings());
}

/* The coach's group table (the working buffer): written from the first half, or read. */
static int32_t caf_own(int32_t write)
{
    DIYCompetitionEx *ex = &_diyCompetitionStart;
    const int32_t n = (uint16_t)ex->base.numTeams, g = g_natCaf.mine;
    int32_t seen = 0;
    if (n != CAF_SIZE || g >= CAF_GROUPS)
        return 0;
    for (int32_t k = 0; k < n; k++) {
        DIYTeamStats *st = (DIYTeamStats *)((uint8_t *)&ex->base + ex->matchData.league.teamEntryOffsets[k] +
                                            DIY_STANDINGS_OFFSET);
        const TeamFileEx *t = (const TeamFileEx *)diy_resolve_team(st->teamSelOffset);
        int32_t i = -1;
        if (!t || caf_group_of(PACK_BE_U16(t->team.countryNumber, t->team.teamOrdinal), &i) != g)
            continue;
        if (write) {
            st->gamesPlayed = (uint16_t)g_natCaf.played[g][i];
            st->wins = (uint16_t)g_natCaf.won[g][i];
            st->draws = (uint16_t)g_natCaf.drawn[g][i];
            st->losses = (uint16_t)g_natCaf.lost[g][i];
            st->goalsFor = (uint16_t)g_natCaf.gf[g][i];
            st->goalsAgainst = (uint16_t)g_natCaf.ga[g][i];
            st->points = (uint16_t)g_natCaf.pts[g][i];
        } else {
            g_natCaf.played[g][i] = (int16_t)st->gamesPlayed;
            g_natCaf.won[g][i] = (int16_t)st->wins;
            g_natCaf.drawn[g][i] = (int16_t)st->draws;
            g_natCaf.lost[g][i] = (int16_t)st->losses;
            g_natCaf.gf[g][i] = (int16_t)st->goalsFor;
            g_natCaf.ga[g][i] = (int16_t)st->goalsAgainst;
            g_natCaf.pts[g][i] = (int16_t)st->points;
        }
        seen++;
    }
    return seen == CAF_SIZE;
}

void NatCaf_SlotZeroSet(const uint8_t *comp)
{
    if (comp != _africaWorldCupQualificationCopy || !NatCaf_Season() || g_natCaf.season2 != cur() ||
        g_natCaf.halves != 1)
        return;
    Career_LoadCompetitionSlotStateFromBuffer((uint8_t *)&_primaryCompetitionBuf);
    if (caf_own(1)) {
        DIY_SortLeagueTableByStandings();
        Career_StoreCompetitionSlotStateToBuffer((uint8_t *)&_primaryCompetitionBuf);
    }
}

/* A group's places (indices into its teams, best first): points, goal difference, goals, ranking. */
static void caf_places(int32_t g, int32_t *ord)
{
    for (int32_t i = 0; i < CAF_SIZE; i++)
        ord[i] = i;
    for (int32_t i = 1; i < CAF_SIZE; i++)
        for (int32_t j = i; j > 0; j--) {
            const int32_t a = ord[j], b = ord[j - 1];
            const int32_t pa = g_natCaf.pts[g][a], pb = g_natCaf.pts[g][b];
            const int32_t da = g_natCaf.gf[g][a] - g_natCaf.ga[g][a], db = g_natCaf.gf[g][b] - g_natCaf.ga[g][b];
            int32_t up;
            if (pa != pb)
                up = pa > pb;
            else if (da != db)
                up = da > db;
            else if (g_natCaf.gf[g][a] != g_natCaf.gf[g][b])
                up = g_natCaf.gf[g][a] > g_natCaf.gf[g][b];
            else
                up = ranked_above(g_natCaf.team[g][a], g_natCaf.team[g][b]);
            if (!up)
                break;
            ord[j] = b;
            ord[j - 1] = a;
        }
}

/* A runner-up's record a game (x1000), the sixth's matches left out where known. */
typedef struct { uint16_t team; int32_t pts, gd, gf; } RuRow;

static RuRow caf_runner_up(int32_t g, const int32_t *ord)
{
    const int32_t r = ord[1], six = ord[CAF_SIZE - 1];
    int32_t pl = g_natCaf.played[g][r], pt = g_natCaf.pts[g][r], f = g_natCaf.gf[g][r], a = g_natCaf.ga[g][r];
    RuRow x;
    if (g != g_natCaf.mine && pl >= 2) {    /* (a simulated group: both legs against the sixth out) */
        pl -= 2;
        pt -= g_natCaf.pairPts[g][r][six];
        f -= g_natCaf.pairGf[g][r][six];
        a -= g_natCaf.pairGf[g][six][r];
    }
    if (pl < 1)
        pl = 1;
    x.team = g_natCaf.team[g][r];
    x.pts = pt * 1000 / pl;
    x.gd = (f - a) * 1000 / pl;
    x.gf = f * 1000 / pl;
    return x;
}

static int32_t ru_better(const RuRow *a, const RuRow *b)
{
    if (a->pts != b->pts)
        return a->pts > b->pts;
    if (a->gd != b->gd)
        return a->gd > b->gd;
    if (a->gf != b->gf)
        return a->gf > b->gf;
    return ranked_above(a->team, b->team);
}

static uint16_t other(uint16_t a, uint16_t b, uint16_t x)
{
    return x == a ? b : a;
}

/* A neutral single match simulated (the better-ranked first): its winner. */
static uint16_t sim_neutral(uint16_t a, uint16_t b, int32_t stageTeams)
{
    const uint16_t h = ranked_above(a, b) ? a : b;
    return NatQual_SimTieEdge(COMPID_natRestPlayoff, h, other(a, b, h), 0, 0, 0, stageTeams);
}

/* The groups decided and the runners-up's play-off drawn; every tie not the coach's simulated. */
static void caf_decide(void)
{
    RuRow ru[CAF_GROUPS];
    for (int32_t g = 0; g < CAF_GROUPS; g++) {
        int32_t ord[CAF_SIZE];
        caf_places(g, ord);
#ifdef SWOS_SDL_BUILD
        if (g == g_natCaf.mine) {           /* SWOS_TEST_CAF_PLACE=<n> (the rigs): the coach's team n-th */
            const char *e = getenv("SWOS_TEST_CAF_PLACE");
            const int32_t at = e ? atoi(e) - 1 : -1;
            if (at >= 0 && at < CAF_SIZE)
                for (int32_t k = 0; k < CAF_SIZE; k++)
                    if (g_natCaf.team[g][ord[k]] == _selTeamNumber && k != at) {
                        const int32_t x = ord[k];
                        ord[k] = ord[at];
                        ord[at] = x;
                        break;
                    }
        }
        fprintf(stderr, "[nat-rest] CAF group %d%s:", g + 1, g == g_natCaf.mine ? " (played)" : "");
        for (int32_t k = 0; k < CAF_SIZE; k++)
            fprintf(stderr, " %04X %dpts", (unsigned)g_natCaf.team[g][ord[k]], (int)g_natCaf.pts[g][ord[k]]);
        fprintf(stderr, "\n");
#endif
        g_natCaf.qual[g] = g_natCaf.team[g][ord[0]];
        ru[g] = caf_runner_up(g, ord);
    }
    for (int32_t i = 1; i < CAF_GROUPS; i++)
        for (int32_t j = i; j > 0 && ru_better(&ru[j], &ru[j - 1]); j--) {
            const RuRow x = ru[j];
            ru[j] = ru[j - 1];
            ru[j - 1] = x;
        }
#ifdef SWOS_SDL_BUILD
    if (getenv("SWOS_TEST_CAF_PLACE") && atoi(getenv("SWOS_TEST_CAF_PLACE")) == 2)
        for (int32_t i = 4; i < CAF_GROUPS; i++)   /* (and among the 4 best) */
            if (ru[i].team == _selTeamNumber) {
                const RuRow x = ru[i];
                ru[i] = ru[3];
                ru[3] = x;
            }
#endif
    for (int32_t i = 0; i < 4; i++)
        g_natCaf.ru[i] = ru[i].team;
    g_natCaf.ruSemiWin[0] = g_natCaf.ruSemiWin[1] = g_natCaf.ruWinner = 0;
    for (int32_t s = 0; s < 2; s++) {
        const uint16_t a = g_natCaf.ru[s], b = g_natCaf.ru[3 - s];
        if (a != _selTeamNumber && b != _selTeamNumber)
            g_natCaf.ruSemiWin[s] = sim_neutral(a, b, 4);
    }
    if (g_natCaf.ruSemiWin[0] && g_natCaf.ruSemiWin[1])
        g_natCaf.ruWinner = sim_neutral(g_natCaf.ruSemiWin[0], g_natCaf.ruSemiWin[1], 2);
    if (g_natCaf.ruWinner)
        g_natCaf.done = 1;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-rest] CAF play-off: %04X v %04X, %04X v %04X -> %04X\n", (unsigned)g_natCaf.ru[0],
            (unsigned)g_natCaf.ru[3], (unsigned)g_natCaf.ru[1], (unsigned)g_natCaf.ru[2], (unsigned)g_natCaf.ruWinner);
#endif
}

int32_t NatCaf_Qualified(uint16_t *nine, uint16_t *icTeam)
{
    if (!g_natCaf.done || g_natCaf.season2 != cur())
        return 0;
    memcpy(nine, g_natCaf.qual, sizeof g_natCaf.qual);
    *icTeam = g_natCaf.ruWinner;
    return CAF_GROUPS;
}

/* ==== the coach's ties (slot 4) ==== */

static CompetitionCup s_tie;
static char kCaf0[] = "CAF WORLD CUP PLAY-OFF", kCaf1[] = "CAF PLAY-OFF";
static char kIc0[] = "INTER-CONFEDERATION PLAY-OFF", kIc1[] = "I.C. PLAY-OFF";

/* The current tie's two, the better-ranked first; 0 none. */
static int32_t tie_teams(uint16_t *a, uint16_t *b)
{
    uint16_t x = 0, y = 0;
    if (g_natRestTie.kind == KIND_CAF) {
        if (g_natRestTie.stage == ST_SEMI) {
            const int32_t s = g_natCaf.ru[1] == _selTeamNumber || g_natCaf.ru[2] == _selTeamNumber;
            x = g_natCaf.ru[s];
            y = g_natCaf.ru[3 - s];
        } else {
            x = g_natCaf.ruSemiWin[0];
            y = g_natCaf.ruSemiWin[1];
        }
    } else if (g_natRestTie.kind == KIND_IC) {
        const int32_t k = g_natIc.semi[1][0] == _selTeamNumber || g_natIc.semi[1][1] == _selTeamNumber ||
                          g_natIc.seed[1] == _selTeamNumber;
        if (g_natRestTie.stage == ST_SEMI) {
            x = g_natIc.semi[k][0];
            y = g_natIc.semi[k][1];
        } else {
            x = g_natIc.seed[k];
            y = g_natIc.semiWin[k];
        }
    }
    if (!x || !y)
        return 0;
    *a = ranked_above(x, y) ? x : y;
    *b = other(x, y, *a);
    return 1;
}

static void make_tie_record(void)
{
    uint16_t a, b;
    if (!tie_teams(&a, &b)) {
        memset(&s_tie, 0, sizeof s_tie);
        return;
    }
    if (g_natRestTie.kind == KIND_CAF)
        NatQual_MakeTie(&s_tie, (uint8_t)COMPID_natRestPlayoff, g_natRestTie.week, kCaf0, kCaf1, a, b);
    else
        NatQual_MakeTie(&s_tie, (uint8_t)COMPID_natRestPlayoff, g_natRestTie.week, kIc0, kIc1, a, b);
}

static void build_tie(uint8_t kind, uint8_t stage, uint16_t week)
{
    uint16_t a, b;
    g_natRestTie.kind = kind;
    g_natRestTie.stage = stage;
    g_natRestTie.state = TS_SLOT;
    g_natRestTie.week = (uint8_t)week;
    if (!tie_teams(&a, &b)) {
        memset(&g_natRestTie, 0, sizeof g_natRestTie);
        return;
    }
    make_tie_record();
    NatQual_PutTie(&s_tie, a, b);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-rest] the career's %s %s: %04X v %04X, week %u (played)\n",
            kind == KIND_CAF ? "CAF play-off" : "inter-confederation play-off",
            stage == ST_SEMI ? "semi-final" : "final", (unsigned)a, (unsigned)b, (unsigned)week);
#endif
}

/* The coach's qualifying over: the World Cup drawn and, the team in it, joining the season. */
static void coach_decided(int32_t reachedPlayoff)
{
    const int32_t in = NatComps_FillWorldCup();
    const int32_t conf = team_conf(_selTeamNumber);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-rest] the career's team %04X %s\n", (unsigned)_selTeamNumber,
            in ? "qualified: the World Cup joins the season" : "did not qualify");
#endif
    _qualifyingStage1PendingFlag0 = (uint16_t)in;
    if (!in && reachedPlayoff)
        _qualifyingStage2PendingFlag0 = 1;
    s_memo = (uint8_t)(in ? MEMO_IN : MEMO_OUT);
    if (conf == 1) {
        g_natCaf.inWc = (uint8_t)in;
        if (in)
            NatCaf_PickList();
    } else if (conf == 2) {
        g_natCm.inWc = (uint8_t)in;
        if (in)
            NatCm_PickList();
    }
    if (in)
        NatQual_IntoSeason(_worldCup2Copy);
}

/* ==== the inter-confederation play-off ==== */

/* Its two brackets from the six: the 2 best-ranked wait in the finals, the other 4 in
 * semi-finals (1 v 4 and 2 v 3 of them, the two CONCACAF teams apart). */
static int32_t ic_draw(const uint16_t *six, const uint8_t *conf, int32_t n)
{
    uint16_t t[6];
    uint8_t c[6];
    if (n != 6)
        return 0;
    memcpy(t, six, sizeof t);
    memcpy(c, conf, sizeof c);
    for (int32_t i = 1; i < 6; i++)
        for (int32_t j = i; j > 0 && ranked_above(t[j], t[j - 1]); j--) {
            const uint16_t x = t[j];
            const uint8_t y = c[j];
            t[j] = t[j - 1];
            c[j] = c[j - 1];
            t[j - 1] = x;
            c[j - 1] = y;
        }
    memset(&g_natIc, 0, sizeof g_natIc);
    g_natIc.season = cur();
    g_natIc.seed[0] = t[0];
    g_natIc.seed[1] = t[1];
    if ((c[2] == 3 && c[5] == 3) || (c[3] == 3 && c[4] == 3)) {
        g_natIc.semi[1][0] = t[2];          /* (2 v 3 of the four ... */
        g_natIc.semi[1][1] = t[4];
        g_natIc.semi[0][0] = t[3];          /* ... CONCACAF's apart) */
        g_natIc.semi[0][1] = t[5];
    } else {
        g_natIc.semi[1][0] = t[2];          /* the best of the four v the fourth, against the 2nd seed */
        g_natIc.semi[1][1] = t[5];
        g_natIc.semi[0][0] = t[3];
        g_natIc.semi[0][1] = t[4];
    }
    return 1;
}

static int32_t ic_has(uint16_t team)
{
    for (int32_t k = 0; k < 2; k++)
        if (g_natIc.seed[k] == team || g_natIc.semi[k][0] == team || g_natIc.semi[k][1] == team)
            return 1;
    return 0;
}

/* Every bracket not the coach's played out (a semi-final first). */
static void ic_sim(void)
{
    for (int32_t k = 0; k < 2; k++) {
        const int32_t mine = g_natIc.seed[k] == _selTeamNumber || g_natIc.semi[k][0] == _selTeamNumber ||
                             g_natIc.semi[k][1] == _selTeamNumber;
        if (!g_natIc.semiWin[k] && !(mine && g_natIc.seed[k] != _selTeamNumber))
            g_natIc.semiWin[k] = sim_neutral(g_natIc.semi[k][0], g_natIc.semi[k][1], 4);
        if (!g_natIc.winner[k] && !mine)
            g_natIc.winner[k] = sim_neutral(g_natIc.seed[k], g_natIc.semiWin[k], 2);
    }
    g_natIc.done = g_natIc.winner[0] && g_natIc.winner[1];
#ifdef SWOS_SDL_BUILD
    if (g_natIc.done)
        fprintf(stderr, "[nat-rest] inter-confederation play-off: %04X v (%04X v %04X) -> %04X; %04X v (%04X v %04X) -> %04X\n",
                (unsigned)g_natIc.seed[0], (unsigned)g_natIc.semi[0][0], (unsigned)g_natIc.semi[0][1],
                (unsigned)g_natIc.winner[0], (unsigned)g_natIc.seed[1], (unsigned)g_natIc.semi[1][0],
                (unsigned)g_natIc.semi[1][1], (unsigned)g_natIc.winner[1]);
#endif
}

int32_t NatIc_Winners(const uint16_t *six, const uint8_t *conf, int32_t n, uint16_t *out)
{
    if (!(g_natIc.done && g_natIc.season == cur())) {
        if (!ic_draw(six, conf, n))
            return 0;
        ic_sim();
    }
    out[0] = g_natIc.winner[0];
    out[1] = g_natIc.winner[1];
    return 2;
}

void NatIc_Enter(void)
{
    uint16_t six[6];
    uint8_t conf[6];
    const int32_t n = NatComps_IcField(six, conf);
    if (!ic_draw(six, conf, n) || !ic_has(_selTeamNumber)) {
        coach_decided(1);
        return;
    }
    ic_sim();                               /* (the other bracket, and the coach's other semi-final) */
    s_memo = MEMO_IC;
    if (g_natIc.seed[0] == _selTeamNumber || g_natIc.seed[1] == _selTeamNumber)
        build_tie(KIND_IC, ST_FINAL, (uint16_t)(NatQual_Week() + 1));
    else
        build_tie(KIND_IC, ST_SEMI, (uint16_t)(NatQual_Week() + 1));
}

/* ==== the coach's league end, the ties' steps ==== */

void NatCaf_CareerLeagueEnded(void)
{
    if (!NatCaf_Season() || g_natCaf.done || _currentCompetitionPtr != _africaWorldCupQualificationCopy)
        return;
    if (!caf_own(0))
        return;
    if (cur() == g_natCaf.season1 && cur() != g_natCaf.season2) {
        g_natCaf.halves = 1;
        s_memo = MEMO_HALF;
        return;
    }
    g_natCaf.halves = 2;
    caf_decide();
    for (int32_t s = 0; s < 4; s++)
        if (g_natCaf.ru[s] == _selTeamNumber) {     /* the coach's semi-final, the week after */
            s_memo = MEMO_CAF_PO;
            build_tie(KIND_CAF, ST_SEMI, (uint16_t)(NatQual_Week() + 1));
            return;
        }
    coach_decided(0);
}

void NatRest_TieDecided(uint16_t team1, uint16_t team2, int32_t team2Won)
{
    uint16_t a, b;
    if (g_natRestTie.state != TS_SLOT || !tie_teams(&a, &b) ||
        (uint8_t)_diyCompetitionStart.base.field_2E != COMPID_natRestPlayoff)
        return;
    if (!((team1 == a && team2 == b) || (team1 == b && team2 == a)))
        return;
    const uint16_t w = team2Won ? team2 : team1;
    if (g_natRestTie.kind == KIND_CAF) {
        if (g_natRestTie.stage == ST_SEMI)
            g_natCaf.ruSemiWin[g_natCaf.ru[1] == a || g_natCaf.ru[2] == a] = w;
        else {
            g_natCaf.ruWinner = w;
            g_natCaf.done = 1;
        }
    } else {
        const int32_t k = g_natIc.semi[1][0] == a || g_natIc.semi[1][1] == a || g_natIc.seed[1] == a;
        if (g_natRestTie.stage == ST_SEMI)
            g_natIc.semiWin[k] = w;
        else
            g_natIc.winner[k] = w;
    }
    g_natRestTie.state = TS_PLAYED;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-rest] %s %s (played): %04X v %04X -> %04X\n",
            g_natRestTie.kind == KIND_CAF ? "CAF play-off" : "inter-confederation play-off",
            g_natRestTie.stage == ST_SEMI ? "semi-final" : "final", (unsigned)a, (unsigned)b, (unsigned)w);
#endif
}

void NatRest_Step(uint16_t week)
{
    if (g_natRestTie.state != TS_PLAYED || !coach_on())
        return;
    const uint8_t kind = g_natRestTie.kind, stage = g_natRestTie.stage;
    memset(&g_natRestTie, 0, sizeof g_natRestTie);
    if (kind == KIND_CAF) {
        if (stage == ST_SEMI) {
            const int32_t won = g_natCaf.ruSemiWin[0] == _selTeamNumber || g_natCaf.ruSemiWin[1] == _selTeamNumber;
            if (won) {
                s_memo = MEMO_CAF_FINAL;
                build_tie(KIND_CAF, ST_FINAL, (uint16_t)(week + 1));
                return;
            }
            g_natCaf.ruWinner = sim_neutral(g_natCaf.ruSemiWin[0], g_natCaf.ruSemiWin[1], 2);
            g_natCaf.done = 1;
            coach_decided(1);
            return;
        }
        if (g_natCaf.ruWinner == _selTeamNumber)
            NatIc_Enter();
        else
            coach_decided(1);
        return;
    }
    {   /* the inter-confederation play-off */
        const int32_t k = g_natIc.semi[1][0] == _selTeamNumber || g_natIc.semi[1][1] == _selTeamNumber ||
                          g_natIc.seed[1] == _selTeamNumber;
        if (stage == ST_SEMI && g_natIc.semiWin[k] == _selTeamNumber) {
            s_memo = MEMO_IC_FINAL;
            build_tie(KIND_IC, ST_FINAL, (uint16_t)(week + 1));
            return;
        }
        if (stage == ST_SEMI)               /* (lost: the bracket's final simulated) */
            g_natIc.winner[k] = sim_neutral(g_natIc.seed[k], g_natIc.semiWin[k], 2);
        g_natIc.done = g_natIc.winner[0] && g_natIc.winner[1];
        coach_decided(1);
    }
}

int32_t NatRest_InSlot4(void)
{
    if (_diyCompetitionPtr != (uint8_t *)&s_tie)
        return 0;
    return g_natRestTie.state == TS_SLOT ? 2 : 1;
}

void NatRest_RestoreSlot(void)
{
    if (g_natRestTie.state != TS_SLOT || !coach_on())
        return;
    make_tie_record();
    _diyCompetitionPtr = (uint8_t *)&s_tie;
    _diyCompetitionTablePtr = (uint32_t *)0;
}

int32_t NatRest_RoundStringIndex(uint8_t compId)
{
    if (compId != COMPID_natRestPlayoff)
        return -1;
    return g_natRestTie.stage == ST_SEMI ? 7 : 8;   /* SEMI-FINAL, FINAL */
}

void NatRest_SeasonEndFlags(void)
{
    if (!coach_on())
        return;
    if (NatCaf_Season() && g_natCaf.done && g_natCaf.season2 == cur()) {
        int32_t po = 0;
        for (int32_t s = 0; s < 4; s++)
            po |= g_natCaf.ru[s] == _selTeamNumber;
        if (g_natCaf.inWc)
            _qualifyingStage1PendingFlag0 = 1;
        else if (po)
            _qualifyingStage2PendingFlag0 = 1;
    }
    if (g_natIc.season == cur() && ic_has(_selTeamNumber) && !_qualifyingStage1PendingFlag0)
        _qualifyingStage2PendingFlag0 = 1;
}

void NatRest_ShowMemo(void)
{
    static char hA[] = "HALF OF THE WORLD CUP QUALIFYING IS PLAYED:";
    static char hB[] = "THE RETURN MATCHES COME NEXT SEASON.";
    static char inA[] = "CONGRATULATIONS! %b HAVE QUALIFIED";
    static char inB[] = "FOR THE WORLD CUP.";
    static char cpA[] = "%b ARE AMONG THE 4 BEST RUNNERS-UP:";
    static char cpB[] = "THE CAF PLAY-OFF, A SEMI-FINAL AND A FINAL.";
    static char cfA[] = "%b WON THE CAF PLAY-OFF SEMI-FINAL:";
    static char cfB[] = "ONE MORE MATCH FOR THE NEXT PLAY-OFF.";
    static char icA[] = "%b GO INTO THE INTER-CONFEDERATION";
    static char icB[] = "PLAY-OFF FOR A PLACE AT THE WORLD CUP.";
    static char ifA[] = "%b WON THE PLAY-OFF SEMI-FINAL:";
    static char ifB[] = "ONE MORE MATCH FOR A PLACE AT THE WORLD CUP.";
    static char outA[] = "YOU DID NOT QUALIFY FOR THE WORLD CUP.";
    static char outB[] = "YOUR SEASON IS OVER.";
    static char outC[] = "ONLY FRIENDLIES ARE LEFT THIS SEASON.";
    const uint8_t memo = s_memo;
    s_memo = MEMO_NONE;
    if (memo == MEMO_NONE || !coach_on())
        return;
    switch (memo) {
    case MEMO_HALF:      NatQual_Memo(hA, hB); break;
    case MEMO_IN:        NatQual_Memo(inA, inB); break;
    case MEMO_CAF_PO:    NatQual_Memo(cpA, cpB); break;
    case MEMO_CAF_FINAL: NatQual_Memo(cfA, cfB); break;
    case MEMO_IC:        NatQual_Memo(icA, icB); break;
    case MEMO_IC_FINAL:  NatQual_Memo(ifA, ifB); break;
    default:             NatQual_Memo(outA, NatQual_RowsLeft() ? outC : outB); break;
    }
}
