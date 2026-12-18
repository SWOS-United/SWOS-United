/*
 * nat_wcrest.c -- World 2026-27's World Cup qualifying outside UEFA and CONMEBOL: CAF's, CONCACAF's,
 * AFC's, OFC's and the inter-confederation play-off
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
extern uint8_t  _northAmericaWorldCupQualificationCopy[];
extern uint8_t  _asiaWorldCupQualificationCopy[];
extern uint8_t  _oceaniaWorldCupQualificationCopy[];
extern uint8_t *_secondaryCompetitionPtr;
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
NatCcState  g_natCc = { 0xFF, 0xFF };
NatAfcState g_natAfc = { 0xFF, 0xFF };
NatOfcState g_natOfc = { 0xFF };

enum { MEMO_NONE, MEMO_HALF, MEMO_IN, MEMO_OUT, MEMO_CAF_PO, MEMO_CAF_FINAL, MEMO_IC, MEMO_IC_FINAL,
       MEMO_R1_WON, MEMO_NEXT_SEASON, MEMO_AFC_R4, MEMO_AFC_R5, MEMO_OFC_R1_FINAL, MEMO_OFC_SEMI,
       MEMO_OFC_FINAL, MEMO_CUP_IN, MEMO_CUP_OUT, MEMO_NL_QF, MEMO_NL_UP, MEMO_NL_DOWN, MEMO_NL_SF,
       MEMO_NL_F, MEMO_NL_WON };
static uint8_t s_memo;                      /* (the hub's notice: not saved) */
enum { KIND_CAF = 1, KIND_IC = 2, KIND_CC_R1 = 3, KIND_AFC_R1 = 4, KIND_AFC_R5 = 5, KIND_OFC_R1 = 6,
       KIND_OFC_R3 = 7, KIND_CUPQ = 8, KIND_NL_QF = 9, KIND_NL_FIN = 10 };
static uint8_t s_nlMemoLeague;              /* (the Nations League notice's league: not saved) */
static const char *const kKindName[11] = { "", "CAF play-off", "inter-confederation play-off",
    "CONCACAF first round", "AFC first round", "AFC fifth round", "OFC first round", "OFC third round",
    "cup qualifying preliminary round", "Nations League quarter-final", "Nations League finals" };
static int32_t two_legged(uint8_t kind)
{
    return kind == KIND_CC_R1 || kind == KIND_AFC_R1 || kind == KIND_AFC_R5 || kind == KIND_CUPQ ||
           kind == KIND_NL_QF;
}
static void cq_r1_decided(void);
static void nl_after(uint8_t kind, uint8_t stage, uint16_t week);
static void afc_r1_decided(void);
static void afc_r5_decided(void);
static void ofc_step(uint8_t stage, uint16_t week);
enum { ST_SEMI = 1, ST_FINAL = 2 };
enum { TS_SLOT = 1, TS_PLAYED = 2, TS_PENDING = 3,     /* (pending: built at the next calendar step) */
       TS_DONE = 4 };                                   /* (decided: its row stays in slot 4, so a load
                                                         *  builds its record again -- NatRest_RestoreSlot) */

void NatRest_Reset(void)
{
    memset(&g_natCaf, 0, sizeof g_natCaf);
    g_natCaf.season1 = g_natCaf.season2 = 0xFF;
    g_natCaf.mine = 0xFF;
    memset(&g_natIc, 0, sizeof g_natIc);
    g_natIc.season = 0xFF;
    memset(&g_natRestTie, 0, sizeof g_natRestTie);
    memset(&g_natCc, 0, sizeof g_natCc);
    g_natCc.season1 = g_natCc.season2 = 0xFF;
    g_natCc.r2Mine = g_natCc.r3Mine = 0xFF;
    memset(&g_natAfc, 0, sizeof g_natAfc);
    g_natAfc.season1 = g_natAfc.season2 = 0xFF;
    g_natAfc.r2Mine = g_natAfc.r3Mine = g_natAfc.r4Mine = 0xFF;
    memset(&g_natOfc, 0, sizeof g_natOfc);
    g_natOfc.season = 0xFF;
    g_natOfc.r2Mine = 0xFF;
    memset(&g_natCupq, 0, sizeof g_natCupq);
    g_natCupq.season = g_natCupq.gcSeason = 0xFF;
    g_natCupq.mine = 0xFF;
    memset(&g_natNl, 0, sizeof g_natNl);
    g_natNl.season = 0xFF;
    g_natNl.mine = 0xFF;
    s_memo = MEMO_NONE;
}

static uint8_t cur(void)
{
    return (uint8_t)_currentSeasonShowing;
}

uint16_t NatNl_WinnerThisSeason(void)
{
    return g_natNl.season == cur() && g_natNl.season != 0xFF ? g_natNl.winner : 0;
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
static char kQ0[] = "WORLD CUP QUALIFICATION", kQ1[] = "W.C. QUALIFIER";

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
    } else if (g_natRestTie.kind == KIND_CC_R1) {
        const int32_t p = g_natCc.r1[1] == _selTeamNumber || g_natCc.r1[2] == _selTeamNumber;
        x = g_natCc.r1[p];
        y = g_natCc.r1[3 - p];
    } else if (g_natRestTie.kind == KIND_AFC_R1) {
        for (int32_t p = 0; p < AFC_R1 / 2; p++)
            if (g_natAfc.r1[p] == _selTeamNumber || g_natAfc.r1[AFC_R1 - 1 - p] == _selTeamNumber) {
                x = g_natAfc.r1[p];
                y = g_natAfc.r1[AFC_R1 - 1 - p];
            }
    } else if (g_natRestTie.kind == KIND_AFC_R5) {
        x = g_natAfc.r5[0];
        y = g_natAfc.r5[1];
    } else if (g_natRestTie.kind == KIND_OFC_R1) {
        if (g_natRestTie.stage == ST_SEMI) {
            const int32_t p = g_natOfc.r1[1] == _selTeamNumber || g_natOfc.r1[2] == _selTeamNumber;
            x = g_natOfc.r1[p];
            y = g_natOfc.r1[3 - p];
        } else {
            x = g_natOfc.r1Semi[0];
            y = g_natOfc.r1Semi[1];
        }
    } else if (g_natRestTie.kind == KIND_OFC_R3) {
        if (g_natRestTie.stage == ST_SEMI) {
            const int32_t s = g_natOfc.r3[2] == _selTeamNumber || g_natOfc.r3[3] == _selTeamNumber;
            x = g_natOfc.r3[2 * s];
            y = g_natOfc.r3[2 * s + 1];
        } else {
            x = g_natOfc.r3Semi[0];
            y = g_natOfc.r3Semi[1];
        }
    } else if (g_natRestTie.kind == KIND_NL_QF) {
        for (int32_t k = 0; k < 4; k++)
            if (g_natNl.qf[2 * k] == _selTeamNumber || g_natNl.qf[2 * k + 1] == _selTeamNumber) {
                x = g_natNl.qf[2 * k];
                y = g_natNl.qf[2 * k + 1];
            }
    } else if (g_natRestTie.kind == KIND_NL_FIN) {
        if (g_natRestTie.stage == ST_SEMI) {
            const int32_t k = g_natNl.qfWin[2] == _selTeamNumber || g_natNl.qfWin[3] == _selTeamNumber;
            x = g_natNl.qfWin[2 * k];
            y = g_natNl.qfWin[2 * k + 1];
        } else {
            x = g_natNl.sfWin[0];
            y = g_natNl.sfWin[1];
        }
    } else if (g_natRestTie.kind == KIND_CUPQ) {
        const int32_t k2 = 2 * g_natCupq.ties;
        for (int32_t p = 0; p < g_natCupq.ties; p++)
            if (g_natCupq.r1[p] == _selTeamNumber || g_natCupq.r1[k2 - 1 - p] == _selTeamNumber) {
                x = g_natCupq.r1[p];
                y = g_natCupq.r1[k2 - 1 - p];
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
    else if (g_natRestTie.kind == KIND_NL_QF || g_natRestTie.kind == KIND_NL_FIN) {
        extern char *NatNl_TieName(void);
        if (g_natRestTie.kind == KIND_NL_QF)
            NatQual_MakeTie2(&s_tie, (uint8_t)COMPID_natRestPlayoff, g_natRestTie.week, NatNl_TieName(),
                             NatNl_TieName(), a, b);
        else
            NatQual_MakeTie(&s_tie, (uint8_t)COMPID_natRestPlayoff, g_natRestTie.week, NatNl_TieName(),
                            NatNl_TieName(), a, b);
    } else if (g_natRestTie.kind == KIND_CUPQ) {     /* (the cup's qualifying: its names) */
        extern char *NatCupq_TieName(int32_t shortName);
        NatQual_MakeTie2(&s_tie, (uint8_t)COMPID_natRestPlayoff, g_natRestTie.week, NatCupq_TieName(0),
                         NatCupq_TieName(1), a, b);
    } else if (two_legged(g_natRestTie.kind))
        NatQual_MakeTie2(&s_tie, (uint8_t)COMPID_natRestPlayoff, g_natRestTie.week, kQ0, kQ1, a, b);
    else if (g_natRestTie.kind == KIND_OFC_R1 || g_natRestTie.kind == KIND_OFC_R3)
        NatQual_MakeTie(&s_tie, (uint8_t)COMPID_natRestPlayoff, g_natRestTie.week, kQ0, kQ1, a, b);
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
            kKindName[kind & 7], two_legged(kind) ? "tie" : stage == ST_SEMI ? "semi-final" : "final",
            (unsigned)a, (unsigned)b,
            (unsigned)week);
#endif
}

/* A tie decided inside a competition's own processing (a group's end in slot 1 or 2) is built at
 * the next calendar step: a slot put in there would be stored over by the competition that ended. */
static void build_tie_later(uint8_t kind, uint8_t stage)
{
    g_natRestTie.kind = kind;
    g_natRestTie.stage = stage;
    g_natRestTie.state = TS_PENDING;
    g_natRestTie.week = 0;
}

static void afc_r4_into_slot(uint16_t week);
static int32_t afc_r4_here(void);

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
    } else if (conf == 3) {
        g_natCc.inWc = (uint8_t)in;
        if (in)
            NatCc_PickList();
    } else if (conf == 4) {
        g_natAfc.inWc = (uint8_t)in;
        if (in && afc_r4_here()) {
            /* round 4 played this season: its rows are slot 2's, and this is called inside its
             * processing -- the World Cup into slot 2 at the next calendar step (NatRest_Step), its
             * rows retired then. Put in at once its group's rows were read as the World Cup's: a
             * row of garbage teams, VerifyTeamLoaded's panic (the owner, 2026-12-01) */
            g_natAfc.stage2 = 5;
            return;
        }
        g_natAfc.stage2 = 3;
        if (in)
            NatAfc_PickList();
    } else if (conf == 5) {
        g_natOfc.inWc = (uint8_t)in;
        if (in)
            NatOfc_PickList();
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
    if (g_natRestTie.kind == KIND_CC_R1)
        g_natCc.r1Win[g_natCc.r1[1] == a || g_natCc.r1[2] == a] = w;
    else if (g_natRestTie.kind == KIND_NL_QF) {
        for (int32_t k = 0; k < 4; k++)
            if (g_natNl.qf[2 * k] == a || g_natNl.qf[2 * k + 1] == a)
                g_natNl.qfWin[k] = w;
    } else if (g_natRestTie.kind == KIND_NL_FIN) {
        if (g_natRestTie.stage == ST_SEMI)
            g_natNl.sfWin[g_natNl.qfWin[2] == a || g_natNl.qfWin[3] == a] = w;
        else
            g_natNl.winner = w;
    } else if (g_natRestTie.kind == KIND_CUPQ) {
        for (int32_t p = 0; p < g_natCupq.ties; p++)
            if (g_natCupq.r1[p] == a || g_natCupq.r1[2 * g_natCupq.ties - 1 - p] == a)
                g_natCupq.r1Win[p] = w;
    } else if (g_natRestTie.kind == KIND_AFC_R1) {
        for (int32_t p = 0; p < AFC_R1 / 2; p++)
            if (g_natAfc.r1[p] == a || g_natAfc.r1[AFC_R1 - 1 - p] == a)
                g_natAfc.r1Win[p] = w;
    } else if (g_natRestTie.kind == KIND_AFC_R5) {
        g_natAfc.ic = w;
        g_natAfc.done = 1;
    } else if (g_natRestTie.kind == KIND_OFC_R1) {
        if (g_natRestTie.stage == ST_SEMI)
            g_natOfc.r1Semi[g_natOfc.r1[1] == a || g_natOfc.r1[2] == a] = w;
        else
            g_natOfc.r1Win = w;
    } else if (g_natRestTie.kind == KIND_OFC_R3) {
        if (g_natRestTie.stage == ST_SEMI)
            g_natOfc.r3Semi[g_natOfc.r3[2] == a || g_natOfc.r3[3] == a] = w;
        else {
            g_natOfc.qual = w;
            g_natOfc.ic = other(a, b, w);
            g_natOfc.done = 1;
        }
    } else if (g_natRestTie.kind == KIND_CAF) {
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
            kKindName[g_natRestTie.kind < 11 ? g_natRestTie.kind : 0], two_legged(g_natRestTie.kind) ? "tie" :
            g_natRestTie.stage == ST_SEMI ? "semi-final" : "final", (unsigned)a,
            (unsigned)b, (unsigned)w);
#endif
}

void NatRest_Step(uint16_t week)
{
    if (!coach_on())
        return;
    if (g_natAfc.stage2 == 4 && g_natAfc.season2 == cur()) {     /* (AFC's round 4 into slot 2) */
        afc_r4_into_slot(week);
        return;
    }
    if (g_natAfc.stage2 == 5 && g_natAfc.season2 == cur()) {     /* (the World Cup into slot 2, */
        g_natAfc.stage2 = 3;                                      /*  round 4's rows retired) */
        NatAfc_PickList();
        NatQual_IntoSlot(_worldCup2Copy, 2);
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-rest] AFC: the World Cup into slot 2 (week %u)\n", (unsigned)week);
#endif
        return;
    }
    if (g_natRestTie.state == TS_PENDING) {
        build_tie(g_natRestTie.kind, g_natRestTie.stage, (uint16_t)(week + 1));
        return;
    }
    if (g_natRestTie.state != TS_PLAYED)
        return;
    const uint8_t kind = g_natRestTie.kind, stage = g_natRestTie.stage;
    g_natRestTie.state = TS_DONE;           /* (kind, stage, week kept: the row's record on a load) */
    if (kind == KIND_CC_R1) {
        extern void NatCc_R1Decided(void);
        NatCc_R1Decided();
        return;
    }
    if (kind == KIND_AFC_R1) {
        afc_r1_decided();
        return;
    }
    if (kind == KIND_CUPQ) {
        cq_r1_decided();
        return;
    }
    if (kind == KIND_NL_QF || kind == KIND_NL_FIN) {
        nl_after(kind, stage, week);
        return;
    }
    if (kind == KIND_AFC_R5) {
        afc_r5_decided();
        return;
    }
    if (kind == KIND_OFC_R1 || kind == KIND_OFC_R3) {
        ofc_step((uint8_t)(kind == KIND_OFC_R1 ? stage : stage + 2), week);
        return;
    }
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
    extern CompetitionSlotBuffer _diyCompetitionContextBuf;
    /* the tie to play, and one played or decided: its row stays on the career screen (a save after
     * it loaded with slot 4 empty, and the screen crashed drawing the row, 2026-12-01) */
    if ((g_natRestTie.state != TS_SLOT && g_natRestTie.state != TS_PLAYED && g_natRestTie.state != TS_DONE) ||
        !coach_on() || (uint8_t)_diyCompetitionContextBuf.tourn.header.field_2E != COMPID_natRestPlayoff)
        return;
    make_tie_record();
    _diyCompetitionPtr = (uint8_t *)&s_tie;
    _diyCompetitionTablePtr = (uint32_t *)0;
}

int32_t NatRest_RoundStringIndex(uint8_t compId)
{
    if (compId != COMPID_natRestPlayoff)
        return -1;
    if (g_natRestTie.kind == KIND_CC_R1 || g_natRestTie.kind == KIND_AFC_R1 || g_natRestTie.kind == KIND_CUPQ)
        return 0;                                   /* ROUND 1 */
    if (g_natRestTie.kind == KIND_AFC_R5)
        return 4;                                   /* ROUND 5 */
    if (g_natRestTie.kind == KIND_NL_QF)
        return 6;                                   /* QUARTER-FINAL */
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
    if (NatCc_Season() && g_natCc.done && g_natCc.season2 == cur() && g_natCc.inWc)
        _qualifyingStage1PendingFlag0 = 1;
    if (NatAfc_Season() && g_natAfc.done && g_natAfc.season2 == cur() && g_natAfc.inWc)
        _qualifyingStage1PendingFlag0 = 1;
    if (NatOfc_Season() && g_natOfc.done && g_natOfc.season == cur() && g_natOfc.inWc)
        _qualifyingStage1PendingFlag0 = 1;
    if (g_natIc.season == cur() && ic_has(_selTeamNumber) && !_qualifyingStage1PendingFlag0)
        _qualifyingStage2PendingFlag0 = 1;
}

/* a + b + c into d (the notices' lines: no printf on the Amiga) */
static void cup_line(char *d, const char *a, const char *b, const char *c)
{
    const char *const p[3] = { a, b, c };
    for (int32_t i = 0; i < 3; i++)
        for (const char *q = p[i]; *q; q++)
            *d++ = *q;
    *d = 0;
}

char *NatCupq_TieName(int32_t shortName);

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
    static char r1A[] = "%b WON THE FIRST ROUND:";
    static char r1B[] = "ON TO THE GROUP STAGE.";
    static char nsA[] = "%b ARE THROUGH TO THE NEXT ROUND:";
    static char nsB[] = "IT IS PLAYED NEXT SEASON.";
    static char ifA[] = "%b WON THE PLAY-OFF SEMI-FINAL:";
    static char ifB[] = "ONE MORE MATCH FOR A PLACE AT THE WORLD CUP.";
    static char a4A[] = "%b GO INTO THE FOURTH ROUND:";
    static char a4B[] = "A GROUP OF 3 FOR TWO MORE PLACES.";
    static char a5A[] = "%b GO INTO THE FIFTH ROUND:";
    static char a5B[] = "TWO MATCHES FOR THE PLAY-OFF PLACE.";
    static char o1A[] = "%b WON THE SEMI-FINAL:";
    static char o1B[] = "THE FIRST ROUND'S FINAL IS NEXT.";
    static char osA[] = "%b ARE THROUGH TO THE SEMI-FINALS:";
    static char osB[] = "THE WINNER GOES TO THE WORLD CUP.";
    static char ofA[] = "%b ARE IN THE FINAL: THE WINNER";
    static char ofB[] = "QUALIFIES, THE LOSER GOES TO THE PLAY-OFF.";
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
    case MEMO_R1_WON:    NatQual_Memo(r1A, r1B); break;
    case MEMO_NEXT_SEASON: NatQual_Memo(nsA, nsB); break;
    case MEMO_AFC_R4:    NatQual_Memo(a4A, a4B); break;
    case MEMO_AFC_R5:    NatQual_Memo(a5A, a5B); break;
    case MEMO_OFC_R1_FINAL: NatQual_Memo(o1A, o1B); break;
    case MEMO_OFC_SEMI:  NatQual_Memo(osA, osB); break;
    case MEMO_OFC_FINAL: NatQual_Memo(ofA, ofB); break;
    case MEMO_NL_QF: {
        static char a[] = "%b ARE IN THE NATIONS LEAGUE", b[] = "QUARTER-FINALS: TWO MATCHES IN MARCH.";
        NatQual_Memo(a, b);
        break;
    }
    case MEMO_NL_SF: {
        static char a[] = "%b ARE IN THE NATIONS LEAGUE FINALS:", b[] = "A SEMI-FINAL, THEN THE FINAL.";
        NatQual_Memo(a, b);
        break;
    }
    case MEMO_NL_F: {
        static char a[] = "%b ARE IN THE NATIONS LEAGUE FINAL:", b[] = "ONE MORE MATCH FOR THE TROPHY.";
        NatQual_Memo(a, b);
        break;
    }
    case MEMO_NL_WON: {
        static char a[] = "CONGRATULATIONS! %b HAVE WON", b[] = "THE UEFA NATIONS LEAGUE.";
        NatQual_Memo(a, b);
        break;
    }
    case MEMO_NL_UP:
    case MEMO_NL_DOWN: {
        static char a[48], b[44];
        static const char *const kL[4] = { "A", "B", "C", "D" };
        cup_line(a, "%b ARE ", memo == MEMO_NL_UP ? "PROMOTED:" : "RELEGATED:", "");
        cup_line(b, "LEAGUE ", kL[s_nlMemoLeague & 3], " IN THE NEXT NATIONS LEAGUE.");
        NatQual_Memo(a, b);
        break;
    }
    case MEMO_CUP_IN: {
        static char ciB[40];
        cup_line(ciB, "FOR THE ", NatComps_CupShortName(g_natCupq.cup), ".");
        NatQual_Memo(inA, ciB);
        break;
    }
    case MEMO_CUP_OUT: {
        static char coA[52];
        cup_line(coA, "YOU DID NOT QUALIFY FOR THE ", NatComps_CupShortName(g_natCupq.cup), ".");
        NatQual_Memo(coA, NatQual_RowsLeft() ? outC : outB);
        break;
    }
    default:             NatQual_Memo(outA, NatQual_RowsLeft() ? outC : outB); break;
    }
}

/* ==== shared: a simulated group, a coach's group record, a two-legged tie ==== */

typedef struct { uint16_t team; int16_t played, pts, gf, ga; } GRow;

static int32_t grow_better(const GRow *a, const GRow *b)
{
    if (a->pts != b->pts)
        return a->pts > b->pts;
    if (a->gf - a->ga != b->gf - b->ga)
        return a->gf - a->ga > b->gf - b->ga;
    if (a->gf != b->gf)
        return a->gf > b->gf;
    return ranked_above(a->team, b->team);
}

static void grow_sort(GRow *r, int32_t n)
{
    for (int32_t i = 1; i < n; i++)
        for (int32_t j = i; j > 0 && grow_better(&r[j], &r[j - 1]); j--) {
            const GRow x = r[j];
            r[j] = r[j - 1];
            r[j - 1] = x;
        }
}

static void grow_add(GRow *r, int32_t f, int32_t a)
{
    r->played++;
    r->gf = (int16_t)(r->gf + f);
    r->ga = (int16_t)(r->ga + a);
    r->pts = (int16_t)(r->pts + (f > a ? 3 : f == a));
}

/* `n` teams each pair `legs` times (once: at i's or j's home by parity), sorted into r. */
static void sim_group_at(const uint16_t *teams, int32_t n, int32_t legs, uint8_t compId, int32_t neutral,
                         GRow *r)
{
    memset(r, 0, sizeof(GRow) * (uint32_t)n);
    for (int32_t i = 0; i < n; i++)
        r[i].team = teams[i];
    for (int32_t leg = 0; leg < legs; leg++)
        for (int32_t i = 0; i < n; i++)
            for (int32_t j = i + 1; j < n; j++) {
                int32_t h = (i + j) & 1 ? i : j;
                if (leg)
                    h = h == i ? j : i;
                const int32_t v = h == i ? j : i;
                int32_t gh, gv;
                if (neutral)
                    NatQual_SimMatchEdge(r[h].team, r[v].team, 0, &gh, &gv);
                else
                    NatQual_SimMatch(r[h].team, r[v].team, &gh, &gv);
                NatRank_Result(compId, r[h].team, r[v].team, (uint16_t)gh, (uint16_t)gv, 0, 0, 0);
                grow_add(&r[h], gh, gv);
                grow_add(&r[v], gv, gh);
            }
    grow_sort(r, n);
}

static void sim_group(const uint16_t *teams, int32_t n, int32_t legs, uint8_t compId, GRow *r)
{
    sim_group_at(teams, n, legs, compId, 0, r);
}

/* The coach's group as its league ended (the working buffer), by place: NatQual_ReadOwn's. */
static int32_t read_group(GRow *r, int32_t n)
{
    NatQualRow q[8];
    const int32_t k = NatQual_ReadOwn(q);
    if (k != n)
        return 0;
    for (int32_t i = 0; i < n; i++) {
        r[i].team = q[i].team;
        r[i].played = q[i].played;
        r[i].pts = q[i].pts;
        r[i].gf = q[i].gf;
        r[i].ga = q[i].ga;
    }
    return 1;
}

/* A qualifying record's copy rewritten as the coach's league of `n` (a WORLD CUP QUALIFYING GROUP's
 * layout, as CONMEBOL's and CAF's), the coach first. */
static void make_league(uint8_t *copy, uint8_t compId, uint8_t region, const uint16_t *teams, int32_t n,
                        int32_t meetings, int32_t through)
{
    CompetitionCup *rec = (CompetitionCup *)copy;
    int32_t w = 1;
    *rec = _worldCupQualifyingGroup1;
    rec->header.comp.compId = compId;
    rec->header.comp.teamNumber = (int8_t)region;
    rec->header.teams = (int8_t)meetings;
    rec->header.roundStringBase = (int8_t)n;
    rec->roundRuleFlags[0] = (int8_t)through;
    rec->name[0] = (char *)_aWorldCupQualif_1;
    rec->name[1] = (char *)_aWCQualifier_0;
    memset(rec->teamSeedList, 0, sizeof rec->teamSeedList);
    BE_WRITE_U16(&rec->teamSeedList[0], _selTeamNumber);
    for (int32_t i = 0; i < n; i++)
        if (teams[i] != _selTeamNumber)
            BE_WRITE_U16(&rec->teamSeedList[w++], teams[i]);
}

/* A simulated two-legged tie (a at home first): its winner, a level aggregate on penalties by the
 * expected result. */
static uint16_t sim_two_legs(uint8_t compId, uint16_t a, uint16_t b, int32_t stageTeams)
{
    int32_t g1, g2, g3, g4, pens = 0;
    NatQual_SimMatch(a, b, &g1, &g2);
    NatRank_Result(compId, a, b, (uint16_t)g1, (uint16_t)g2, 0, 1, stageTeams);
    NatQual_SimMatch(b, a, &g3, &g4);
    const int32_t ta = g1 + g4, tb = g2 + g3;
    if (ta == tb)
        pens = (int32_t)NatQual_Below(10000) < NatRank_Expected(NatRank_Points(b) - NatRank_Points(a)) ? 1 : 2;
    NatRank_Result(compId, b, a, (uint16_t)g3, (uint16_t)g4, pens, 1, stageTeams);
    return ta > tb || (ta == tb && pens == 2) ? a : b;
}

/* The conf's teams best-ranked first (banned left out): n written. */
static int32_t conf_teams(int32_t conf, uint16_t *out, int32_t cap)
{
    static NatRankEntry snap[NATRANK_MAX];
    const int32_t n = NatRank_Snapshot(snap);
    int32_t k = 0;
    for (int32_t i = 0; i < n && k < cap; i++)
        if ((int32_t)snap[i].conf == conf && !snap[i].banned)
            out[k++] = snap[i].team;
    return k;
}

/* `n` teams best-ranked first into `g` groups: pots of g, one of each a group, the last pot's into
 * as many random groups. size[] written; team[g][slot]. */
static void draw_into(const uint16_t *t, int32_t n, int32_t g, uint16_t *team, int32_t stride, uint8_t *size)
{
    uint16_t pot[16];
    const int32_t full = n / g, extra = n % g;
    for (int32_t i = 0; i < g; i++)
        size[i] = (uint8_t)full;
    for (int32_t p = 0; p < full; p++) {
        memcpy(pot, &t[p * g], (uint32_t)g * sizeof pot[0]);
        NatQual_Shuffle(pot, g);
        for (int32_t i = 0; i < g; i++)
            team[i * stride + p] = pot[i];
    }
    if (extra) {
        uint8_t chosen[16];
        int32_t k = 0;
        memset(chosen, 0, sizeof chosen);
        memcpy(pot, &t[full * g], (uint32_t)extra * sizeof pot[0]);
        NatQual_Shuffle(pot, extra);
        while (k < extra) {
            const int32_t i = (int32_t)NatQual_Below((uint32_t)g);
            if (!chosen[i]) {
                chosen[i] = 1;
                team[i * stride + full] = pot[k++];
                size[i] = (uint8_t)(full + 1);
            }
        }
    }
}

/* ==== CONCACAF ==== */

static int32_t cc_coach(void)
{
    return coach_on() && team_conf(_selTeamNumber) == 3;
}

int32_t NatCc_Season(void)
{
    if (!cc_coach())
        return 0;
    if (g_natCc.season1 == cur())
        return g_natCc.r2Mine < CC_R2G || g_natCc.coachR1;
    return g_natCc.season2 == cur() && g_natCc.r3Mine < CC_R3G;
}

static int32_t cc_group_of2(uint16_t team)
{
    for (int32_t g = 0; g < CC_R2G; g++)
        for (int32_t i = 0; i < g_natCc.r2Size[g]; i++)
            if (g_natCc.r2[g][i] == team)
                return g;
    return -1;
}

static int32_t cc_group_of3(uint16_t team)
{
    for (int32_t g = 0; g < CC_R3G; g++)
        for (int32_t i = 0; i < CC_R3N; i++)
            if (g_natCc.r3[g][i] == team)
                return g;
    return -1;
}

static void cc_make_record(void)
{
    if (g_natCc.season2 == cur() && g_natCc.r3Mine < CC_R3G)
        make_league(_northAmericaWorldCupQualificationCopy, (uint8_t)COMPID_northAmericaWorldCupQualification, 83,
                    g_natCc.r3[g_natCc.r3Mine], CC_R3N, 2, 2);
    else if (g_natCc.r2Mine < CC_R2G)
        make_league(_northAmericaWorldCupQualificationCopy, (uint8_t)COMPID_northAmericaWorldCupQualification, 83,
                    g_natCc.r2[g_natCc.r2Mine], g_natCc.r2Size[g_natCc.r2Mine], 1, 2);
}

/* A round-2 group's top 2 into r2Qual. */
static void cc_r2_place(int32_t g, const GRow *r)
{
    g_natCc.r2Qual[2 * g] = r[0].team;
    g_natCc.r2Qual[2 * g + 1] = r[1].team;
}

static void cc_r2_sim(int32_t g)
{
    GRow r[CC_R2MAX];
    sim_group(g_natCc.r2[g], g_natCc.r2Size[g], 1, (uint8_t)COMPID_northAmericaWorldCupQualification, r);
    cc_r2_place(g, r);
}

/* Rounds 1 and 2 drawn; everything not the coach's simulated. */
static int32_t cc_rounds12(int32_t coach)
{
    uint16_t t[48];
    const int32_t n = conf_teams(3, t, 48);
    if (n < 4 + 2 * CC_R2G * 2)
        return 0;
#ifdef SWOS_SDL_BUILD
    if (coach && getenv("SWOS_TEST_CC_R1"))     /* (the rigs: the coach's team in round 1, for the lowest) */
        for (int32_t i = 0; i < n - 4; i++)
            if (t[i] == _selTeamNumber) {
                const uint16_t x = t[n - 1];
                t[n - 1] = t[i];
                t[i] = x;
                break;
            }
#endif
    memcpy(g_natCc.r1, &t[n - 4], sizeof g_natCc.r1);
    g_natCc.coachR1 = 0;
    for (int32_t p = 0; p < 2; p++) {
        const uint16_t a = g_natCc.r1[p], b = g_natCc.r1[3 - p];
        if (coach && (a == _selTeamNumber || b == _selTeamNumber)) {
            g_natCc.coachR1 = 1;
            g_natCc.r1Win[p] = _selTeamNumber;          /* (for the draw: the coach's, until it is played) */
        } else
            g_natCc.r1Win[p] = sim_two_legs((uint8_t)COMPID_northAmericaWorldCupQualification, a, b, 4);
    }
    t[n - 4] = g_natCc.r1Win[0];
    t[n - 3] = g_natCc.r1Win[1];
    draw_into(t, n - 2, CC_R2G, &g_natCc.r2[0][0], CC_R2MAX, g_natCc.r2Size);
    g_natCc.r2Mine = coach ? (uint8_t)cc_group_of2(_selTeamNumber) : 0xFF;
    for (int32_t g = 0; g < CC_R2G; g++)
        if (g != g_natCc.r2Mine)
            cc_r2_sim(g);
    if (g_natCc.r2Mine == 0xFF)
        g_natCc.r2Done = 1;
    return 1;
}

static void cc_round3(void);

void NatCc_SeasonStart(void)
{
    const int32_t step = NatComps_Step();
    const int32_t coach = cc_coach();
    if (step == 2) {
        const uint8_t keep = g_natCc.season1;
        memset(&g_natCc, 0, sizeof g_natCc);
        (void)keep;
        g_natCc.season1 = cur();
        g_natCc.season2 = 0xFF;
        g_natCc.r2Mine = g_natCc.r3Mine = 0xFF;
        if (!cc_rounds12(coach)) {
            g_natCc.season1 = 0xFF;
            return;
        }
        if (g_natCc.r2Mine != 0xFF && !g_natCc.coachR1)
            cc_make_record();
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-rest] CONCACAF World Cup %u qualifying, rounds 1-2%s\n",
                (unsigned)(World_SeasonYear(_seasonPlaying) + 2),
                g_natCc.coachR1 ? ": the career's team in round 1" : g_natCc.r2Mine != 0xFF ?
                ": the career's group plays round 2" : " (simulated)");
#endif
    } else if (step == 3) {
        if (!(g_natCc.r2Done && g_natCc.season1 != 0xFF && (uint8_t)(g_natCc.season1 + 1) == cur())) {
            memset(&g_natCc, 0, sizeof g_natCc);
            g_natCc.season1 = 0xFF;
            g_natCc.r2Mine = g_natCc.r3Mine = 0xFF;
            if (!cc_rounds12(0))
                return;
            g_natCc.r2Done = 1;
        }
        g_natCc.season2 = cur();
        cc_round3();
    }
}

static void cc_decide3(GRow (*r)[CC_R3N]);

/* Round 3: the 12 best-ranked first into 4 pots of 3; the coach's group played, the rest now. */
static void cc_round3(void)
{
    uint16_t t[2 * CC_R2G];
    uint8_t size[CC_R3G];
    memcpy(t, g_natCc.r2Qual, sizeof t);
    for (int32_t i = 1; i < 2 * CC_R2G; i++)
        for (int32_t j = i; j > 0 && ranked_above(t[j], t[j - 1]); j--) {
            const uint16_t x = t[j];
            t[j] = t[j - 1];
            t[j - 1] = x;
        }
    draw_into(t, 2 * CC_R2G, CC_R3G, &g_natCc.r3[0][0], CC_R3N, size);
    g_natCc.r3Mine = cc_coach() ? (uint8_t)cc_group_of3(_selTeamNumber) : 0xFF;
    if (g_natCc.r3Mine != 0xFF) {
        cc_make_record();
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-rest] CONCACAF World Cup %u qualifying, round 3: the career's group plays it\n",
                (unsigned)(World_SeasonYear(_seasonPlaying) + 1));
#endif
        return;
    }
    GRow r[CC_R3G][CC_R3N];
    for (int32_t g = 0; g < CC_R3G; g++)
        sim_group(g_natCc.r3[g], CC_R3N, 2, (uint8_t)COMPID_northAmericaWorldCupQualification, r[g]);
    cc_decide3(r);
}

/* Round 3 decided: the winners and runners-up in, the 2 best thirds to the play-off. */
static void cc_decide3(GRow (*r)[CC_R3N])
{
    GRow th[CC_R3G];
    for (int32_t g = 0; g < CC_R3G; g++) {
#ifdef SWOS_SDL_BUILD
        if (g == g_natCc.r3Mine) {          /* SWOS_TEST_CC_PLACE=<n> (the rigs): the coach's team n-th */
            const char *e = getenv("SWOS_TEST_CC_PLACE");
            const int32_t at = e ? atoi(e) - 1 : -1;
            if (at >= 0 && at < CC_R3N)
                for (int32_t k = 0; k < CC_R3N; k++)
                    if (r[g][k].team == _selTeamNumber && k != at) {
                        const GRow x = r[g][k];
                        r[g][k] = r[g][at];
                        r[g][at] = x;
                        break;
                    }
        }
        fprintf(stderr, "[nat-rest] CONCACAF round 3 group %d%s:", g + 1, g == g_natCc.r3Mine ? " (played)" : "");
        for (int32_t k = 0; k < CC_R3N; k++)
            fprintf(stderr, " %04X %dpts", (unsigned)r[g][k].team, (int)r[g][k].pts);
        fprintf(stderr, "\n");
#endif
        g_natCc.qual[2 * g] = r[g][0].team;
        g_natCc.qual[2 * g + 1] = r[g][1].team;
        th[g] = r[g][2];
    }
    grow_sort(th, CC_R3G);
#ifdef SWOS_SDL_BUILD
    if (getenv("SWOS_TEST_CC_PLACE") && atoi(getenv("SWOS_TEST_CC_PLACE")) == 3 && th[2].team == _selTeamNumber) {
        const GRow x = th[2];               /* (and among the 2 best) */
        th[2] = th[1];
        th[1] = x;
    }
#endif
    g_natCc.ic[0] = th[0].team;
    g_natCc.ic[1] = th[1].team;
    g_natCc.done = 1;
}

int32_t NatCc_Qualified(uint16_t *six, uint16_t *two)
{
    if (!g_natCc.done || g_natCc.season2 != cur())
        return 0;
    memcpy(six, g_natCc.qual, sizeof g_natCc.qual);
    two[0] = g_natCc.ic[0];
    two[1] = g_natCc.ic[1];
    return 2 * CC_R3G;
}

void NatCc_PickList(void)
{
    const int32_t r2 = g_natCc.season1 == cur() && g_natCc.r2Mine < CC_R2G;
    if (g_natCc.season1 == cur() && g_natCc.coachR1 && g_natCc.coachR1 != 2) {  /* (round 1 to play or
                                                                                 *  lost: friendlies) */
        _careerCupPickList[0] = (void *)_friendlyCopy;
        _careerCupPickList[1] = (void *)(uintptr_t)-2;
        _careerCupPickList[2] = (void *)(uintptr_t)-1;
        _careerCupPickList[3] = 0;
        _careerCupPickList[4] = 0;
        return;
    }
    if (r2 && g_natCc.coachR1 == 2) {                       /* (won: the group in slot 1) */
        _careerCupPickList[0] = (void *)_friendlyCopy;
        _careerCupPickList[1] = (void *)(uintptr_t)-2;
        _careerCupPickList[2] = (void *)_northAmericaWorldCupQualificationCopy;
        _careerCupPickList[3] = (void *)(uintptr_t)-1;
        _careerCupPickList[4] = 0;
        return;
    }
    _careerCupPickList[0] = (void *)_northAmericaWorldCupQualificationCopy;
    _careerCupPickList[1] = (void *)(uintptr_t)-2;
    _careerCupPickList[2] = (void *)_friendlyCopy;
    if (g_natCc.done && g_natCc.inWc && g_natCc.season2 == cur()) {
        _careerCupPickList[3] = (void *)_worldCup2Copy;
        _careerCupPickList[4] = (void *)(uintptr_t)-1;
        return;
    }
    _careerCupPickList[3] = (void *)(uintptr_t)-1;
    _careerCupPickList[4] = 0;
}

void NatCc_RestoreRecord(void)
{
    if (NatCc_Season() && !(g_natCc.season1 == cur() && (g_natCc.coachR1 == 1 || g_natCc.coachR1 == 3)))
        cc_make_record();
}

/* Round 1 decided (NatRest_Step): won -- the group into slot 1; lost -- the coach's group with the
 * real winner simulated, the season friendlies only. */
void NatCc_R1Decided(void)
{
    const int32_t p = g_natCc.r1[1] == _selTeamNumber || g_natCc.r1[2] == _selTeamNumber;
    const uint16_t w = g_natCc.r1Win[p];
    const int32_t g = g_natCc.r2Mine;
    if (w == _selTeamNumber) {
        g_natCc.coachR1 = 2;
        s_memo = MEMO_R1_WON;
        cc_make_record();
        NatCc_PickList();
        NatQual_IntoSlot(_northAmericaWorldCupQualificationCopy, 1);
        return;
    }
    g_natCc.coachR1 = 3;
    if (g < CC_R2G) {
        for (int32_t i = 0; i < g_natCc.r2Size[g]; i++)
            if (g_natCc.r2[g][i] == _selTeamNumber)
                g_natCc.r2[g][i] = w;
        cc_r2_sim(g);
    }
    g_natCc.r2Mine = 0xFF;
    g_natCc.r2Done = 1;
    s_memo = MEMO_OUT;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-rest] the career's team %04X out in CONCACAF's first round\n", (unsigned)_selTeamNumber);
#endif
}

void NatCc_CareerLeagueEnded(void)
{
    if (!NatCc_Season() || (uint8_t)_diyCompetitionStart.base.field_2E != COMPID_northAmericaWorldCupQualification)
        return;
    if (g_natCc.season1 == cur() && g_natCc.r2Mine < CC_R2G && !g_natCc.r2Done) {
        GRow r[CC_R2MAX];
        const int32_t g = g_natCc.r2Mine;
        if (!read_group(r, g_natCc.r2Size[g]))
            return;
        cc_r2_place(g, r);
        g_natCc.r2Done = 1;
        s_memo = (uint8_t)(r[0].team == _selTeamNumber || r[1].team == _selTeamNumber ? MEMO_NEXT_SEASON : MEMO_OUT);
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-rest] CONCACAF round 2 (played): %04X %04X through\n", (unsigned)r[0].team,
                (unsigned)r[1].team);
#endif
        return;
    }
    if (g_natCc.season2 == cur() && g_natCc.r3Mine < CC_R3G && !g_natCc.done) {
        GRow r[CC_R3G][CC_R3N];
        if (!read_group(r[g_natCc.r3Mine], CC_R3N))
            return;
        for (int32_t g = 0; g < CC_R3G; g++)
            if (g != g_natCc.r3Mine)
                sim_group(g_natCc.r3[g], CC_R3N, 2, (uint8_t)COMPID_northAmericaWorldCupQualification, r[g]);
        cc_decide3(r);
        if (g_natCc.ic[0] == _selTeamNumber || g_natCc.ic[1] == _selTeamNumber) {
            NatIc_Enter();
            return;
        }
        coach_decided(0);
    }
}

void NatRest_SeasonReady(void)
{
    if (!coach_on() || (g_natRestTie.state && g_natRestTie.state != TS_DONE))
        return;                             /* (a tie decided before -- its row kept -- is no tie) */
    /* (a first round before the groups' week 72: two legs at 62 and 64, OFC's semi-final at 62) */
    if (cc_coach() && g_natCc.season1 == cur() && g_natCc.coachR1 == 1)
        build_tie(KIND_CC_R1, ST_SEMI, 62);
    else if (team_conf(_selTeamNumber) == 4 && g_natAfc.season1 == cur() && g_natAfc.coachR1 == 1)
        build_tie(KIND_AFC_R1, ST_SEMI, 62);
    else if (team_conf(_selTeamNumber) == 5 && g_natOfc.season == cur() && g_natOfc.coachR1 == 1)
        build_tie(KIND_OFC_R1, ST_SEMI, 62);
    else if (NatCupq_Season() && g_natCupq.coachR1 == 1)      /* (a cup's preliminary round) */
        build_tie(KIND_CUPQ, ST_SEMI, 62);
}

void NatRest_SideLeagueEnded(void)
{
    NatCupq_CareerLeagueEnded();
    NatCc_CareerLeagueEnded();
    NatAfc_CareerLeagueEnded();
    NatOfc_CareerLeagueEnded();
}

/* ==== AFC ==== */

static int32_t afc_coach(void)
{
    return coach_on() && team_conf(_selTeamNumber) == 4;
}

int32_t NatAfc_Season(void)
{
    if (!afc_coach())
        return 0;
    if (g_natAfc.season1 == cur())
        return g_natAfc.r2Mine < AFC_R2G || g_natAfc.coachR1;
    return g_natAfc.season2 == cur() && g_natAfc.r3Mine < AFC_R3G;
}

static int32_t group_of(const uint16_t *t, int32_t groups, int32_t size, uint16_t team)
{
    for (int32_t g = 0; g < groups; g++)
        for (int32_t i = 0; i < size; i++)
            if (t[g * size + i] == team)
                return g;
    return -1;
}

/* Round 4 is in slot 2 this season: put there (stage 1 on), its rows to the season's end unless the
 * World Cup took the slot (stage 3 with the team in it). */
static int32_t afc_r4_here(void)
{
    if (g_natAfc.season2 != cur() || g_natAfc.r4Mine >= AFC_R4G || g_natAfc.stage2 == 0 ||
        g_natAfc.stage2 == 4)
        return 0;
    return !(g_natAfc.stage2 == 3 && g_natAfc.done && g_natAfc.inWc);
}

/* Round 4's record (the coach's group of 3, played once from r4Week) in the OCEANIA copy, which an
 * AFC coach never uses: slot 0 keeps round 3's. */
static void afc_r4_record(void)
{
    CompetitionCup *rec = (CompetitionCup *)_oceaniaWorldCupQualificationCopy;
    make_league(_oceaniaWorldCupQualificationCopy, (uint8_t)COMPID_asiaWorldCupQualification, 84,
                g_natAfc.r4[g_natAfc.r4Mine], AFC_R4N, 1, 1);
    rec->header.comp.beginMonth = (int8_t)g_natAfc.r4Week;          /* (the calendar's keys, as a */
    rec->header.comp.endMonth = (int8_t)(g_natAfc.r4Week + 10 > 127 ? 127 : g_natAfc.r4Week + 10);  /* tie's) */
}

static void afc_make_record(void)
{
    if (g_natAfc.season2 == cur() && g_natAfc.r3Mine < AFC_R3G) {
        make_league(_asiaWorldCupQualificationCopy, (uint8_t)COMPID_asiaWorldCupQualification, 84,
                    g_natAfc.r3[g_natAfc.r3Mine], AFC_R3N, 2, 2);
        if (afc_r4_here())
            afc_r4_record();
    } else if (g_natAfc.r2Mine < AFC_R2G)
        make_league(_asiaWorldCupQualificationCopy, (uint8_t)COMPID_asiaWorldCupQualification, 84,
                    g_natAfc.r2[g_natAfc.r2Mine], AFC_R2N, 2, 2);
}

static void afc_r2_sim(int32_t g)
{
    GRow r[AFC_R2N];
    sim_group(g_natAfc.r2[g], AFC_R2N, 2, (uint8_t)COMPID_asiaWorldCupQualification, r);
    g_natAfc.r2Qual[2 * g] = r[0].team;
    g_natAfc.r2Qual[2 * g + 1] = r[1].team;
}

/* Rounds 1 and 2 drawn; everything not the coach's simulated. */
static int32_t afc_rounds12(int32_t coach)
{
    uint16_t t[48];
    uint8_t size[AFC_R2G];
    const int32_t n = conf_teams(4, t, 48);
    if (n != 26 + AFC_R1)
        return 0;
#ifdef SWOS_SDL_BUILD
    if (coach && getenv("SWOS_TEST_AFC_R1"))    /* (the rigs: the coach's team in round 1, for the lowest) */
        for (int32_t i = 0; i < 26; i++)
            if (t[i] == _selTeamNumber) {
                const uint16_t x = t[n - 1];
                t[n - 1] = t[i];
                t[i] = x;
                break;
            }
#endif
    memcpy(g_natAfc.r1, &t[26], sizeof g_natAfc.r1);
    g_natAfc.coachR1 = 0;
    for (int32_t p = 0; p < AFC_R1 / 2; p++) {
        const uint16_t a = g_natAfc.r1[p], b = g_natAfc.r1[AFC_R1 - 1 - p];
        if (coach && (a == _selTeamNumber || b == _selTeamNumber)) {
            g_natAfc.coachR1 = 1;
            g_natAfc.r1Win[p] = _selTeamNumber;         /* (for the draw: the coach's, until it is played) */
        } else
            g_natAfc.r1Win[p] = sim_two_legs((uint8_t)COMPID_asiaWorldCupQualification, a, b, AFC_R1);
    }
    memcpy(&t[26], g_natAfc.r1Win, sizeof g_natAfc.r1Win);
    draw_into(t, 26 + AFC_R1 / 2, AFC_R2G, &g_natAfc.r2[0][0], AFC_R2N, size);
    g_natAfc.r2Mine = coach ? (uint8_t)group_of(&g_natAfc.r2[0][0], AFC_R2G, AFC_R2N, _selTeamNumber) : 0xFF;
    for (int32_t g = 0; g < AFC_R2G; g++)
        if (g != g_natAfc.r2Mine)
            afc_r2_sim(g);
    if (g_natAfc.r2Mine == 0xFF)
        g_natAfc.r2Done = 1;
    return 1;
}

static void afc_round3(void);

void NatAfc_SeasonStart(void)
{
    const int32_t step = NatComps_Step();
    const int32_t coach = afc_coach();
    if (step == 2) {
        memset(&g_natAfc, 0, sizeof g_natAfc);
        g_natAfc.season1 = cur();
        g_natAfc.season2 = 0xFF;
        g_natAfc.r2Mine = g_natAfc.r3Mine = g_natAfc.r4Mine = 0xFF;
        if (!afc_rounds12(coach)) {
            g_natAfc.season1 = 0xFF;
            return;
        }
        if (g_natAfc.r2Mine != 0xFF && !g_natAfc.coachR1)
            afc_make_record();
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-rest] AFC World Cup %u qualifying, rounds 1-2%s\n",
                (unsigned)(World_SeasonYear(_seasonPlaying) + 2),
                g_natAfc.coachR1 ? ": the career's team in round 1" : g_natAfc.r2Mine != 0xFF ?
                ": the career's group plays round 2" : " (simulated)");
#endif
    } else if (step == 3) {
        if (!(g_natAfc.r2Done && g_natAfc.season1 != 0xFF && (uint8_t)(g_natAfc.season1 + 1) == cur())) {
            memset(&g_natAfc, 0, sizeof g_natAfc);
            g_natAfc.season1 = 0xFF;
            g_natAfc.r2Mine = g_natAfc.r3Mine = g_natAfc.r4Mine = 0xFF;
            if (!afc_rounds12(0)) {
                g_natAfc.season2 = 0xFF;
                return;
            }
            g_natAfc.r2Done = 1;
        }
        g_natAfc.season2 = cur();
        g_natAfc.stage2 = 0;
        afc_round3();
    }
}

static void afc_decide3(GRow (*r)[AFC_R3N]);

/* Round 3: the 18 best-ranked first into 6 pots of 3; the coach's group played, the rest now. */
static void afc_round3(void)
{
    uint16_t t[2 * AFC_R2G];
    uint8_t size[AFC_R3G];
    memcpy(t, g_natAfc.r2Qual, sizeof t);
    for (int32_t i = 1; i < 2 * AFC_R2G; i++)
        for (int32_t j = i; j > 0 && ranked_above(t[j], t[j - 1]); j--) {
            const uint16_t x = t[j];
            t[j] = t[j - 1];
            t[j - 1] = x;
        }
    draw_into(t, 2 * AFC_R2G, AFC_R3G, &g_natAfc.r3[0][0], AFC_R3N, size);
    g_natAfc.r3Mine = afc_coach() ? (uint8_t)group_of(&g_natAfc.r3[0][0], AFC_R3G, AFC_R3N, _selTeamNumber) : 0xFF;
    if (g_natAfc.r3Mine != 0xFF) {
        afc_make_record();
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-rest] AFC World Cup %u qualifying, round 3: the career's group plays it\n",
                (unsigned)(World_SeasonYear(_seasonPlaying) + 1));
#endif
        return;
    }
    GRow r[AFC_R3G][AFC_R3N];
    for (int32_t g = 0; g < AFC_R3G; g++)
        sim_group(g_natAfc.r3[g], AFC_R3N, 2, (uint8_t)COMPID_asiaWorldCupQualification, r[g]);
    afc_decide3(r);
}

/* SWOS_TEST_AFC_PLACE=<n> / SWOS_TEST_AFC_R4=<n> (the rigs): the coach's team n-th in its group. */
static void test_place(GRow *r, int32_t n, const char *var)
{
#ifdef SWOS_SDL_BUILD
    const char *e = getenv(var);
    const int32_t at = e ? atoi(e) - 1 : -1;
    if (at >= 0 && at < n)
        for (int32_t k = 0; k < n; k++)
            if (r[k].team == _selTeamNumber && k != at) {
                const GRow x = r[k];
                r[k] = r[at];
                r[at] = x;
                break;
            }
#else
    (void)r; (void)n; (void)var;
#endif
}

static void log_group(const char *what, int32_t g, int32_t mine, const GRow *r, int32_t n)
{
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-rest] %s group %d%s:", what, g + 1, mine ? " (played)" : "");
    for (int32_t k = 0; k < n; k++)
        fprintf(stderr, " %04X %dpts", (unsigned)r[k].team, (int)r[k].pts);
    fprintf(stderr, "\n");
#else
    (void)what; (void)g; (void)mine; (void)r; (void)n;
#endif
}

/* Round 4 decided (both groups' tables): the winners in, the runners-up into round 5 -- simulated
 * unless the coach's team is one of them. */
static void afc_decide4(GRow (*r)[AFC_R4N])
{
    for (int32_t g = 0; g < AFC_R4G; g++) {
        log_group("AFC round 4", g, g == g_natAfc.r4Mine, r[g], AFC_R4N);
        g_natAfc.qual[2 * AFC_R3G + g] = r[g][0].team;
        g_natAfc.r5[g] = r[g][1].team;
    }
    if (ranked_above(g_natAfc.r5[1], g_natAfc.r5[0])) {
        const uint16_t x = g_natAfc.r5[0];
        g_natAfc.r5[0] = g_natAfc.r5[1];
        g_natAfc.r5[1] = x;
    }
    g_natAfc.ic = 0;
    if ((g_natAfc.r5[0] != _selTeamNumber && g_natAfc.r5[1] != _selTeamNumber) || !afc_coach()) {
        g_natAfc.ic = sim_two_legs((uint8_t)COMPID_asiaWorldCupQualification, g_natAfc.r5[0], g_natAfc.r5[1], 2);
        g_natAfc.done = 1;
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-rest] AFC round 5: %04X v %04X -> %04X\n", (unsigned)g_natAfc.r5[0],
                (unsigned)g_natAfc.r5[1], (unsigned)g_natAfc.ic);
#endif
    }
}

/* Round 3 decided: the top 2 in, the 3rd and 4th drawn into round 4 (pots of 2 by ranking) --
 * simulated, at one venue, unless the coach's team is in it. */
static void afc_decide3(GRow (*r)[AFC_R3N])
{
    uint16_t t[2 * AFC_R3G];
    uint8_t size[AFC_R4G];
    for (int32_t g = 0; g < AFC_R3G; g++) {
        if (g == g_natAfc.r3Mine)
            test_place(r[g], AFC_R3N, "SWOS_TEST_AFC_PLACE");
        log_group("AFC round 3", g, g == g_natAfc.r3Mine, r[g], AFC_R3N);
        g_natAfc.qual[2 * g] = r[g][0].team;
        g_natAfc.qual[2 * g + 1] = r[g][1].team;
        t[2 * g] = r[g][2].team;
        t[2 * g + 1] = r[g][3].team;
    }
    for (int32_t i = 1; i < 2 * AFC_R3G; i++)
        for (int32_t j = i; j > 0 && ranked_above(t[j], t[j - 1]); j--) {
            const uint16_t x = t[j];
            t[j] = t[j - 1];
            t[j - 1] = x;
        }
    draw_into(t, 2 * AFC_R3G, AFC_R4G, &g_natAfc.r4[0][0], AFC_R4N, size);
    g_natAfc.r4Mine = afc_coach() ? (uint8_t)group_of(&g_natAfc.r4[0][0], AFC_R4G, AFC_R4N, _selTeamNumber) : 0xFF;
    if (g_natAfc.r4Mine != 0xFF)
        return;                             /* (the coach's group of 3 to play: afc_round4) */
    GRow r4[AFC_R4G][AFC_R4N];
    for (int32_t g = 0; g < AFC_R4G; g++)
        sim_group_at(g_natAfc.r4[g], AFC_R4N, 1, (uint8_t)COMPID_asiaWorldCupQualification, 1, r4[g]);
    afc_decide4(r4);
}

int32_t NatAfc_Qualified(uint16_t *eight, uint16_t *icTeam)
{
    if (!g_natAfc.done || g_natAfc.season2 != cur())
        return 0;
    memcpy(eight, g_natAfc.qual, sizeof g_natAfc.qual);
    *icTeam = g_natAfc.ic;
    return 2 * AFC_R3G + AFC_R4G;
}

void NatAfc_PickList(void)
{
    if (g_natAfc.season1 == cur()) {
        if (g_natAfc.coachR1 && g_natAfc.coachR1 != 2) {    /* (round 1 to play or lost: friendlies) */
            _careerCupPickList[0] = (void *)_friendlyCopy;
            _careerCupPickList[1] = (void *)(uintptr_t)-2;
            _careerCupPickList[2] = (void *)(uintptr_t)-1;
            _careerCupPickList[3] = 0;
            _careerCupPickList[4] = 0;
            return;
        }
        if (g_natAfc.coachR1 == 2) {                        /* (won: the group in slot 1) */
            _careerCupPickList[0] = (void *)_friendlyCopy;
            _careerCupPickList[1] = (void *)(uintptr_t)-2;
            _careerCupPickList[2] = (void *)_asiaWorldCupQualificationCopy;
            _careerCupPickList[3] = (void *)(uintptr_t)-1;
            _careerCupPickList[4] = 0;
            return;
        }
    }
    _careerCupPickList[0] = (void *)_asiaWorldCupQualificationCopy;
    _careerCupPickList[1] = (void *)(uintptr_t)-2;
    _careerCupPickList[2] = (void *)_friendlyCopy;
    if (g_natAfc.season2 == cur() && g_natAfc.done && g_natAfc.inWc && g_natAfc.stage2 != 5) {
        _careerCupPickList[3] = (void *)_worldCup2Copy;
        _careerCupPickList[4] = (void *)(uintptr_t)-1;
        return;
    }
    if (afc_r4_here()) {                    /* (round 4 in slot 2: played, its rows there -- also
                                             *  in round 5 and after a way out, to the season's end) */
        _careerCupPickList[3] = (void *)_oceaniaWorldCupQualificationCopy;
        _careerCupPickList[4] = (void *)(uintptr_t)-1;
        return;
    }
    _careerCupPickList[3] = (void *)(uintptr_t)-1;
    _careerCupPickList[4] = 0;
}

void NatAfc_RestoreRecord(void)
{
    if (NatAfc_Season() && !(g_natAfc.season1 == cur() && (g_natAfc.coachR1 == 1 || g_natAfc.coachR1 == 3)))
        afc_make_record();
}

/* Round 1 decided (NatRest_Step): won -- the group into slot 1; lost -- the coach's group with the
 * real winner simulated, the season friendlies only. */
static void afc_r1_decided(void)
{
    uint16_t w = 0;
    for (int32_t p = 0; p < AFC_R1 / 2; p++)
        if (g_natAfc.r1[p] == _selTeamNumber || g_natAfc.r1[AFC_R1 - 1 - p] == _selTeamNumber)
            w = g_natAfc.r1Win[p];
    const int32_t g = g_natAfc.r2Mine;
    if (w == _selTeamNumber) {
        g_natAfc.coachR1 = 2;
        s_memo = MEMO_R1_WON;
        afc_make_record();
        NatAfc_PickList();
        NatQual_IntoSlot(_asiaWorldCupQualificationCopy, 1);
        return;
    }
    g_natAfc.coachR1 = 3;
    if (g < AFC_R2G) {
        for (int32_t i = 0; i < AFC_R2N; i++)
            if (g_natAfc.r2[g][i] == _selTeamNumber)
                g_natAfc.r2[g][i] = w;
        afc_r2_sim(g);
    }
    g_natAfc.r2Mine = 0xFF;
    g_natAfc.r2Done = 1;
    s_memo = MEMO_OUT;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-rest] the career's team %04X out in AFC's first round\n", (unsigned)_selTeamNumber);
#endif
}

static void afc_r5_decided(void)
{
    if (g_natAfc.ic == _selTeamNumber)
        NatIc_Enter();
    else
        coach_decided(1);
}

void NatAfc_CareerLeagueEnded(void)
{
    if (!NatAfc_Season() || (uint8_t)_diyCompetitionStart.base.field_2E != COMPID_asiaWorldCupQualification)
        return;
    if (g_natAfc.season1 == cur() && g_natAfc.r2Mine < AFC_R2G && !g_natAfc.r2Done) {
        GRow r[AFC_R2N];
        const int32_t g = g_natAfc.r2Mine;
        if (!read_group(r, AFC_R2N))
            return;
        test_place(r, AFC_R2N, "SWOS_TEST_AFC_R2");
        g_natAfc.r2Qual[2 * g] = r[0].team;
        g_natAfc.r2Qual[2 * g + 1] = r[1].team;
        g_natAfc.r2Done = 1;
        s_memo = (uint8_t)(r[0].team == _selTeamNumber || r[1].team == _selTeamNumber ? MEMO_NEXT_SEASON : MEMO_OUT);
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-rest] AFC round 2 (played): %04X %04X through\n", (unsigned)r[0].team,
                (unsigned)r[1].team);
#endif
        return;
    }
    if (g_natAfc.season2 != cur() || g_natAfc.r3Mine >= AFC_R3G || g_natAfc.done)
        return;
    if (g_natAfc.stage2 == 0) {             /* round 3 over */
        GRow r[AFC_R3G][AFC_R3N];
        if (!read_group(r[g_natAfc.r3Mine], AFC_R3N))
            return;
        for (int32_t g = 0; g < AFC_R3G; g++)
            if (g != g_natAfc.r3Mine)
                sim_group(g_natAfc.r3[g], AFC_R3N, 2, (uint8_t)COMPID_asiaWorldCupQualification, r[g]);
        afc_decide3(r);
        if (g_natAfc.r4Mine < AFC_R4G) {    /* the coach's group of 3 into slot 2, from next week */
            GRow r4[AFC_R4N];
            const int32_t o = 1 - g_natAfc.r4Mine;
            sim_group_at(g_natAfc.r4[o], AFC_R4N, 1, (uint8_t)COMPID_asiaWorldCupQualification, 1, r4);
            g_natAfc.qual[2 * AFC_R3G + o] = r4[0].team;
            g_natAfc.r5[o] = r4[1].team;
            log_group("AFC round 4", o, 0, r4, AFC_R4N);
            g_natAfc.stage2 = 4;            /* (into slot 2 at the next calendar step) */
            s_memo = MEMO_AFC_R4;
            return;
        }
        coach_decided(0);
        return;
    }
    if (g_natAfc.stage2 == 1 && g_natAfc.r4Mine < AFC_R4G) {     /* round 4 over (slot 2) */
        GRow r[AFC_R4N];
        const int32_t g = g_natAfc.r4Mine;
        if (!read_group(r, AFC_R4N))
            return;
        test_place(r, AFC_R4N, "SWOS_TEST_AFC_R4");
        log_group("AFC round 4", g, 1, r, AFC_R4N);
        g_natAfc.qual[2 * AFC_R3G + g] = r[0].team;
        g_natAfc.r5[g] = r[1].team;
        if (ranked_above(g_natAfc.r5[1], g_natAfc.r5[0])) {
            const uint16_t x = g_natAfc.r5[0];
            g_natAfc.r5[0] = g_natAfc.r5[1];
            g_natAfc.r5[1] = x;
        }
        if (g_natAfc.r5[0] == _selTeamNumber || g_natAfc.r5[1] == _selTeamNumber) {
            g_natAfc.stage2 = 2;
            s_memo = MEMO_AFC_R5;
            build_tie_later(KIND_AFC_R5, ST_SEMI);
            return;
        }
        g_natAfc.ic = sim_two_legs((uint8_t)COMPID_asiaWorldCupQualification, g_natAfc.r5[0], g_natAfc.r5[1], 2);
        g_natAfc.done = 1;
        coach_decided(0);
    }
}

/* ==== OFC ==== */

static int32_t ofc_coach(void)
{
    return coach_on() && team_conf(_selTeamNumber) == 5;
}

int32_t NatOfc_Season(void)
{
    return ofc_coach() && g_natOfc.season == cur() && (g_natOfc.coachR1 || g_natOfc.r2Mine < OFC_R2G);
}

static void ofc_make_record(void)
{
    if (g_natOfc.r2Mine < OFC_R2G)
        make_league(_oceaniaWorldCupQualificationCopy, (uint8_t)COMPID_oceaniaWorldCupQualification, 85,
                    g_natOfc.r2[g_natOfc.r2Mine], OFC_R2N, 1, 2);
}

/* A round-2 group simulated (one venue, once): its top 2 into round 3 (1A, 2B, 1B, 2A). */
static void ofc_r2_place(int32_t g, const GRow *r)
{
    g_natOfc.r3[2 * g] = r[0].team;
    g_natOfc.r3[3 - 2 * g] = r[1].team;
}

static void ofc_r2_sim(int32_t g)
{
    GRow r[OFC_R2N];
    sim_group_at(g_natOfc.r2[g], OFC_R2N, 1, (uint8_t)COMPID_oceaniaWorldCupQualification, 1, r);
    log_group("OFC round 2", g, 0, r, OFC_R2N);
    ofc_r2_place(g, r);
}

/* Round 3's ties not the coach's simulated (the semi-finals first); done when the final is. */
static void ofc_r3_sim(void)
{
    for (int32_t s = 0; s < 2; s++) {
        const uint16_t a = g_natOfc.r3[2 * s], b = g_natOfc.r3[2 * s + 1];
        if (!g_natOfc.r3Semi[s] && ((a != _selTeamNumber && b != _selTeamNumber) || !ofc_coach()))
            g_natOfc.r3Semi[s] = sim_neutral(a, b, 4);
    }
    if (g_natOfc.r3Semi[0] && g_natOfc.r3Semi[1] && !g_natOfc.qual &&
        ((g_natOfc.r3Semi[0] != _selTeamNumber && g_natOfc.r3Semi[1] != _selTeamNumber) || !ofc_coach())) {
        g_natOfc.qual = sim_neutral(g_natOfc.r3Semi[0], g_natOfc.r3Semi[1], 2);
        g_natOfc.ic = other(g_natOfc.r3Semi[0], g_natOfc.r3Semi[1], g_natOfc.qual);
    }
    g_natOfc.done = g_natOfc.qual != 0;
#ifdef SWOS_SDL_BUILD
    if (g_natOfc.done)
        fprintf(stderr, "[nat-rest] OFC round 3: %04X v %04X, %04X v %04X -> %04X qualified, %04X to the play-off\n",
                (unsigned)g_natOfc.r3[0], (unsigned)g_natOfc.r3[1], (unsigned)g_natOfc.r3[2],
                (unsigned)g_natOfc.r3[3], (unsigned)g_natOfc.qual, (unsigned)g_natOfc.ic);
#endif
}

void NatOfc_SeasonStart(void)
{
    uint16_t t[16];
    uint8_t size[OFC_R2G];
    const int32_t coach = ofc_coach();
    if (NatComps_Step() != 3)
        return;
    memset(&g_natOfc, 0, sizeof g_natOfc);
    g_natOfc.season = 0xFF;
    g_natOfc.r2Mine = 0xFF;
    const int32_t n = conf_teams(5, t, 16);
    if (n != 7 + 4)
        return;
#ifdef SWOS_SDL_BUILD
    if (coach && getenv("SWOS_TEST_OFC_R1"))    /* (the rigs: the coach's team in round 1, for the lowest) */
        for (int32_t i = 0; i < 7; i++)
            if (t[i] == _selTeamNumber) {
                const uint16_t x = t[n - 1];
                t[n - 1] = t[i];
                t[i] = x;
                break;
            }
#endif
    g_natOfc.season = cur();
    memcpy(g_natOfc.r1, &t[7], sizeof g_natOfc.r1);
    for (int32_t p = 0; p < 2; p++) {
        const uint16_t a = g_natOfc.r1[p], b = g_natOfc.r1[3 - p];
        if (coach && (a == _selTeamNumber || b == _selTeamNumber))
            g_natOfc.coachR1 = 1;
        else
            g_natOfc.r1Semi[p] = sim_neutral(a, b, 4);
    }
    if (g_natOfc.coachR1)
        g_natOfc.r1Win = _selTeamNumber;    /* (for the draw: the coach's, until it is played) */
    else
        g_natOfc.r1Win = sim_neutral(g_natOfc.r1Semi[0], g_natOfc.r1Semi[1], 2);
    t[7] = g_natOfc.r1Win;
    draw_into(t, 8, OFC_R2G, &g_natOfc.r2[0][0], OFC_R2N, size);
    g_natOfc.r2Mine = coach ? (uint8_t)group_of(&g_natOfc.r2[0][0], OFC_R2G, OFC_R2N, _selTeamNumber) : 0xFF;
    for (int32_t g = 0; g < OFC_R2G; g++)
        if (g != g_natOfc.r2Mine)
            ofc_r2_sim(g);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-rest] OFC World Cup %u qualifying%s\n", (unsigned)(World_SeasonYear(_seasonPlaying) + 1),
            g_natOfc.coachR1 ? ": the career's team in round 1" : g_natOfc.r2Mine != 0xFF ?
            ": the career's group plays round 2" : " (simulated)");
#endif
    if (g_natOfc.r2Mine == 0xFF) {
        g_natOfc.r2Done = 1;
        ofc_r3_sim();
        return;
    }
    if (!g_natOfc.coachR1)
        ofc_make_record();
}

int32_t NatOfc_Qualified(uint16_t *one, uint16_t *icTeam)
{
    if (!g_natOfc.done || g_natOfc.season != cur())
        return 0;
    one[0] = g_natOfc.qual;
    *icTeam = g_natOfc.ic;
    return 1;
}

void NatOfc_PickList(void)
{
    const int32_t wc = g_natOfc.done && g_natOfc.inWc;
    if (g_natOfc.coachR1 && g_natOfc.coachR1 != 2) {        /* (round 1 to play or lost: friendlies) */
        _careerCupPickList[0] = (void *)_friendlyCopy;
        _careerCupPickList[1] = (void *)(uintptr_t)-2;
        _careerCupPickList[2] = (void *)(uintptr_t)-1;
        _careerCupPickList[3] = 0;
        _careerCupPickList[4] = 0;
        return;
    }
    if (g_natOfc.coachR1 == 2) {                            /* (won: the group in slot 1) */
        _careerCupPickList[0] = (void *)_friendlyCopy;
        _careerCupPickList[1] = (void *)(uintptr_t)-2;
        _careerCupPickList[2] = (void *)_oceaniaWorldCupQualificationCopy;
        _careerCupPickList[3] = wc ? (void *)_worldCup2Copy : (void *)(uintptr_t)-1;
        _careerCupPickList[4] = wc ? (void *)(uintptr_t)-1 : 0;
        return;
    }
    _careerCupPickList[0] = (void *)_oceaniaWorldCupQualificationCopy;
    _careerCupPickList[1] = (void *)(uintptr_t)-2;
    _careerCupPickList[2] = (void *)_friendlyCopy;
    _careerCupPickList[3] = wc ? (void *)_worldCup2Copy : (void *)(uintptr_t)-1;
    _careerCupPickList[4] = wc ? (void *)(uintptr_t)-1 : 0;
}

void NatOfc_RestoreRecord(void)
{
    if (NatOfc_Season() && !(g_natOfc.coachR1 == 1 || g_natOfc.coachR1 == 3))
        ofc_make_record();
}

/* The coach's single matches decided (NatRest_Step): stage 1-2 round 1's semi-final and final,
 * 3-4 round 3's. */
static void ofc_step(uint8_t stage, uint16_t week)
{
    if (stage == 1 || stage == 2) {
        const int32_t won = stage == 1 ? (g_natOfc.r1Semi[0] == _selTeamNumber || g_natOfc.r1Semi[1] == _selTeamNumber)
                                       : g_natOfc.r1Win == _selTeamNumber;
        if (won && stage == 1) {
            s_memo = MEMO_OFC_R1_FINAL;
            build_tie(KIND_OFC_R1, ST_FINAL, (uint16_t)(week + 2));
            return;
        }
        if (won) {                          /* round 1 won: the group into slot 1 */
            g_natOfc.coachR1 = 2;
            s_memo = MEMO_R1_WON;
            ofc_make_record();
            NatOfc_PickList();
            NatQual_IntoSlot(_oceaniaWorldCupQualificationCopy, 1);
            return;
        }
        if (stage == 1)
            g_natOfc.r1Win = sim_neutral(g_natOfc.r1Semi[0], g_natOfc.r1Semi[1], 2);
        g_natOfc.coachR1 = 3;
        if (g_natOfc.r2Mine < OFC_R2G) {
            const int32_t g = g_natOfc.r2Mine;
            for (int32_t i = 0; i < OFC_R2N; i++)
                if (g_natOfc.r2[g][i] == _selTeamNumber)
                    g_natOfc.r2[g][i] = g_natOfc.r1Win;
            g_natOfc.r2Mine = 0xFF;
            ofc_r2_sim(g);
        }
        g_natOfc.r2Done = 1;
        ofc_r3_sim();
        coach_decided(0);
        return;
    }
    if (stage == 3) {                       /* round 3's semi-final */
        if (g_natOfc.r3Semi[0] == _selTeamNumber || g_natOfc.r3Semi[1] == _selTeamNumber) {
            s_memo = MEMO_OFC_FINAL;
            build_tie(KIND_OFC_R3, ST_FINAL, (uint16_t)(week + 2));
            return;
        }
        ofc_r3_sim();
        coach_decided(0);
        return;
    }
    if (g_natOfc.ic == _selTeamNumber)      /* the final lost: the inter-confederation play-off */
        NatIc_Enter();
    else
        coach_decided(0);
}

void NatOfc_CareerLeagueEnded(void)
{
    if (!NatOfc_Season() || g_natOfc.r2Done || g_natOfc.r2Mine >= OFC_R2G ||
        (uint8_t)_diyCompetitionStart.base.field_2E != COMPID_oceaniaWorldCupQualification)
        return;
    GRow r[OFC_R2N];
    const int32_t g = g_natOfc.r2Mine;
    if (!read_group(r, OFC_R2N))
        return;
    test_place(r, OFC_R2N, "SWOS_TEST_OFC_PLACE");
    log_group("OFC round 2", g, 1, r, OFC_R2N);
    ofc_r2_place(g, r);
    g_natOfc.r2Done = 1;
    for (int32_t s = 0; s < 4; s++)
        if (g_natOfc.r3[s] == _selTeamNumber) {
            ofc_r3_sim();                   /* (the other semi-final) */
            s_memo = MEMO_OFC_SEMI;
            build_tie_later(KIND_OFC_R3, ST_SEMI);
            return;
        }
    ofc_r3_sim();
    coach_decided(0);
}

static void afc_r4_into_slot(uint16_t week)
{
    g_natAfc.stage2 = 1;
    g_natAfc.r4Week = (uint8_t)(week + 2 > 117 ? 117 : week + 2);
    afc_r4_record();
    NatAfc_PickList();
    NatQual_IntoSlot(_oceaniaWorldCupQualificationCopy, 2);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-rest] AFC round 4: the career's group of 3 plays it from week %u\n", (unsigned)g_natAfc.r4Week);
#endif
}

/* ==== the continental cups' qualifying (include/nat_wcrest.h; phase 2, step B) ==== */

NatCupqState g_natCupq = { .season = 0xFF, .mine = 0xFF, .gcSeason = 0xFF };

enum { CQ_AFCON = 0, CQ_GOLD = 1, CQ_ASIAN = 2, CQ_COPA = 3, CQ_OFC = 4 };

typedef struct CqSpec {
    int8_t  conf;                           /* the ranking's confederation */
    uint8_t groups;                         /* the group stage's groups of 4 */
    uint8_t compId, region;                 /* the coach's group's record (a qualifying league) */
    uint8_t thirds;                         /* best thirds through */
} CqSpec;

static const CqSpec kCq[5] = {
    { 1, 12, COMPID_africaWorldCupQualification,       81, 0 },
    { 3,  8, COMPID_northAmericaWorldCupQualification, 83, 0 },
    { 4, 10, COMPID_asiaWorldCupQualification,         84, 4 },
    { 2,  0, 0, 82, 0 },
    { 5,  1, COMPID_oceaniaWorldCupQualification,      85, 0 },
};
static char kCqName[5][2][28] = {
    { "AFCON QUALIFYING", "AFCON QUALIFIER" }, { "GOLD CUP QUALIFYING", "G.C. QUALIFIER" },
    { "ASIAN CUP QUALIFYING", "A.C. QUALIFIER" }, { "", "" },
    { "OFC NATIONS CUP QUALIFYING", "OFC QUALIFIER" },
};

static uint8_t *cq_copy(void)              /* the coach's group's record: its confederation's World Cup
                                             * qualifying copy -- unused in a cup's season */
{
    switch (g_natCupq.cup) {
    case CQ_AFCON: return _africaWorldCupQualificationCopy;
    case CQ_GOLD:  return _northAmericaWorldCupQualificationCopy;
    case CQ_ASIAN: return _asiaWorldCupQualificationCopy;
    default:       return _oceaniaWorldCupQualificationCopy;
    }
}

static void cq_make_record(void)
{
    const CqSpec *k = &kCq[g_natCupq.cup];
    CompetitionCup *rec = (CompetitionCup *)cq_copy();
    make_league(cq_copy(), k->compId, k->region, g_natCupq.grp[g_natCupq.mine], 4, g_natCupq.legs, 2);
    rec->name[0] = kCqName[g_natCupq.cup][0];
    rec->name[1] = kCqName[g_natCupq.cup][1];
}

int32_t NatCupq_Season(void)
{
    return coach_on() && g_natCupq.season == cur() && g_natCupq.cup != CQ_COPA &&
           (g_natCupq.coachR1 || g_natCupq.mine != 0xFF);
}

/* The draw (best-ranked first): the lowest in two-legged ties (OFC: the 4 lowest in one group, played
 * once), the rest and the winners in groups of 4 from pots; every tie not the coach's simulated. */
static int32_t cq_draw(int32_t coach)
{
    const CqSpec *k = &kCq[g_natCupq.cup];
    uint16_t t[64];
    const int32_t n = conf_teams(k->conf, t, 64);
    g_natCupq.coachR1 = 0;
    g_natCupq.mine = 0xFF;
    if (g_natCupq.cup == CQ_OFC) {
        if (n < 5)
            return 0;
        g_natCupq.groups = 1;
        g_natCupq.ties = 0;
        g_natCupq.legs = 1;
        memcpy(g_natCupq.grp[0], &t[n - 4], 4 * sizeof t[0]);
        g_natCupq.nField = (uint8_t)(n - 4 > 7 ? 7 : n - 4);    /* (the direct places; + the winner) */
        memcpy(g_natCupq.field, t, (uint32_t)g_natCupq.nField * sizeof t[0]);
        if (coach)
            g_natCupq.mine = (uint8_t)group_of(&g_natCupq.grp[0][0], 1, 4, _selTeamNumber);
        return 1;
    }
    int32_t groups = k->groups;
    if (n < 4 * groups)
        groups = n / 4;
    int32_t ties = n - 4 * groups;
    if (2 * ties > CUPQ_R1 || groups < 1)
        return 0;
    g_natCupq.groups = (uint8_t)groups;
    g_natCupq.ties = (uint8_t)ties;
    g_natCupq.legs = 2;
    const int32_t direct = n - 2 * ties;
#ifdef SWOS_SDL_BUILD
    if (coach && ties && getenv("SWOS_TEST_CUPQ_R1"))   /* (the rigs: the coach's team the lowest) */
        for (int32_t i = 0; i < direct; i++)
            if (t[i] == _selTeamNumber) {
                const uint16_t x = t[n - 1];
                t[n - 1] = t[i];
                t[i] = x;
                break;
            }
#endif
    memcpy(g_natCupq.r1, &t[direct], (uint32_t)(2 * ties) * sizeof t[0]);
    for (int32_t p = 0; p < ties; p++) {
        const uint16_t a = g_natCupq.r1[p], b = g_natCupq.r1[2 * ties - 1 - p];
        if (coach && (a == _selTeamNumber || b == _selTeamNumber)) {
            g_natCupq.coachR1 = 1;
            g_natCupq.r1Win[p] = _selTeamNumber;    /* (for the draw: the coach's, until it is played) */
        } else
            g_natCupq.r1Win[p] = sim_two_legs(k->compId, a, b, 2 * ties);
    }
    memcpy(&t[direct], g_natCupq.r1Win, (uint32_t)ties * sizeof t[0]);
    {
        uint8_t size[CUPQ_MAXG];
        draw_into(t, 4 * groups, groups, &g_natCupq.grp[0][0], 4, size);
    }
    if (coach)
        g_natCupq.mine = (uint8_t)group_of(&g_natCupq.grp[0][0], groups, 4, _selTeamNumber);
    return 1;
}

/* The field from the groups' tables (r[g], the coach's read from its league): the winners and
 * runners-up, the best thirds; OFC: the direct places and the group's winner. */
static void cq_decide(GRow (*r)[4])
{
    const CqSpec *k = &kCq[g_natCupq.cup];
    if (g_natCupq.cup == CQ_OFC) {
        g_natCupq.field[g_natCupq.nField++] = r[0][0].team;
    } else {
        GRow th[CUPQ_MAXG];
        int32_t n = 0;
        for (int32_t g = 0; g < g_natCupq.groups; g++) {
            g_natCupq.field[n++] = r[g][0].team;
            g_natCupq.field[n++] = r[g][1].team;
            th[g] = r[g][2];
        }
        grow_sort(th, g_natCupq.groups);
        for (int32_t i = 0; i < k->thirds && i < g_natCupq.groups; i++)
            g_natCupq.field[n++] = th[i].team;
        g_natCupq.nField = (uint8_t)n;
    }
    g_natCupq.done = 1;
    g_natCupq.in = 0;
    for (int32_t i = 0; i < g_natCupq.nField; i++)
        g_natCupq.in |= g_natCupq.field[i] == _selTeamNumber;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-cupq] %s decided: %d teams%s\n", kCqName[g_natCupq.cup][0], (int)g_natCupq.nField,
            g_natCupq.in ? " (the career's team in it)" : "");
#endif
}

/* Every group but `own` (its table in r[own] already) simulated, then the field. */
static void cq_sim_and_decide(int32_t own, GRow (*r)[4])
{
    for (int32_t g = 0; g < g_natCupq.groups; g++)
        if (g != own)
            sim_group_at(g_natCupq.grp[g], 4, g_natCupq.legs, kCq[g_natCupq.cup].compId,
                         g_natCupq.cup == CQ_OFC, r[g]);
    cq_decide(r);
}

int32_t NatCupq_SeasonStart(int32_t cup, uint16_t *out, int32_t *n)
{
    *n = 0;
    if (cup < 0 || cup > CQ_OFC || cup == CQ_COPA)
        return 0;
    {
        const uint8_t gs = g_natCupq.gcSeason;
        uint16_t six[6];
        memcpy(six, g_natCupq.gcSix, sizeof six);
        memset(&g_natCupq, 0, sizeof g_natCupq);
        g_natCupq.gcSeason = gs;
        memcpy(g_natCupq.gcSix, six, sizeof six);
    }
    g_natCupq.season = cur();
    g_natCupq.cup = (uint8_t)cup;
    const int32_t coach = coach_on() && team_conf(_selTeamNumber) == kCq[cup].conf;
    if (!cq_draw(coach)) {
        g_natCupq.season = 0xFF;
        g_natCupq.mine = 0xFF;
        return 0;
    }
    if (!g_natCupq.coachR1 && g_natCupq.mine == 0xFF) {     /* (not in it: the field now) */
        GRow r[CUPQ_MAXG][4];
        cq_sim_and_decide(-1, r);
        memcpy(out, g_natCupq.field, (uint32_t)g_natCupq.nField * sizeof out[0]);
        *n = g_natCupq.nField;
        return 1;
    }
    if (!g_natCupq.coachR1)
        cq_make_record();
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-cupq] %s: %d ties, %d groups of 4 -- the career's team %s\n", kCqName[cup][0],
            (int)g_natCupq.ties, (int)g_natCupq.groups,
            g_natCupq.coachR1 ? "in the preliminary round" : "in a group");
#endif
    return 2;
}

void NatCupq_PickList(void)
{
    void *cupRec = NatComps_CupCopy(g_natCupq.cup);
    const int32_t in = g_natCupq.done && g_natCupq.in;
    if (g_natCupq.coachR1 == 1 || g_natCupq.coachR1 == 3) {    /* (its tie to play, or lost) */
        _careerCupPickList[0] = (void *)_friendlyCopy;
        _careerCupPickList[1] = (void *)(uintptr_t)-2;
        _careerCupPickList[2] = (void *)(uintptr_t)-1;
        _careerCupPickList[3] = 0;
        _careerCupPickList[4] = 0;
        return;
    }
    if (g_natCupq.coachR1 == 2) {           /* (won: friendlies first, the group in slot 1) */
        _careerCupPickList[0] = (void *)_friendlyCopy;
        _careerCupPickList[1] = (void *)(uintptr_t)-2;
        _careerCupPickList[2] = (void *)cq_copy();
    } else {
        _careerCupPickList[0] = (void *)cq_copy();
        _careerCupPickList[1] = (void *)(uintptr_t)-2;
        _careerCupPickList[2] = (void *)_friendlyCopy;
    }
    _careerCupPickList[3] = in ? cupRec : (void *)(uintptr_t)-1;
    _careerCupPickList[4] = in ? (void *)(uintptr_t)-1 : 0;
}

void NatCupq_RestoreRecord(void)
{
    if (NatCupq_Season() && g_natCupq.mine != 0xFF && g_natCupq.coachR1 != 1 && g_natCupq.coachR1 != 3)
        cq_make_record();
}

/* The coach's preliminary tie decided (NatRest_Step): won -- its group into slot 1; lost -- out. */
static void cq_r1_decided(void)
{
    uint16_t w = 0;
    for (int32_t p = 0; p < g_natCupq.ties; p++)
        if (g_natCupq.r1[p] == _selTeamNumber || g_natCupq.r1[2 * g_natCupq.ties - 1 - p] == _selTeamNumber)
            w = g_natCupq.r1Win[p];
    if (w == _selTeamNumber) {
        g_natCupq.coachR1 = 2;
        s_memo = MEMO_R1_WON;
        cq_make_record();
        NatCupq_PickList();
        NatQual_IntoSlot(cq_copy(), 1);
        return;
    }
    g_natCupq.coachR1 = 3;
    if (g_natCupq.mine < CUPQ_MAXG)
        for (int32_t i = 0; i < 4; i++)
            if (g_natCupq.grp[g_natCupq.mine][i] == _selTeamNumber)
                g_natCupq.grp[g_natCupq.mine][i] = w;
    g_natCupq.mine = 0xFF;
    {
        GRow r[CUPQ_MAXG][4];
        cq_sim_and_decide(-1, r);
    }
    s_memo = MEMO_CUP_OUT;
}

void NatCupq_CareerLeagueEnded(void)
{
    GRow r[CUPQ_MAXG][4];
    if (!NatCupq_Season() || g_natCupq.done || g_natCupq.mine >= CUPQ_MAXG ||
        (uint8_t)_diyCompetitionStart.base.field_2E != kCq[g_natCupq.cup].compId)
        return;
    if (!read_group(r[g_natCupq.mine], 4))
        return;
    test_place(r[g_natCupq.mine], 4, "SWOS_TEST_CUPQ_PLACE");
    log_group(kCqName[g_natCupq.cup][0], g_natCupq.mine, 1, r[g_natCupq.mine], 4);
    cq_sim_and_decide(g_natCupq.mine, r);
    if (g_natCupq.in && NatComps_CupQualified(g_natCupq.field, g_natCupq.nField)) {
        s_memo = MEMO_CUP_IN;
        NatCupq_PickList();                 /* (the cup the season's third: saved with the list) */
        NatQual_IntoSeason((uint8_t *)NatComps_CupCopy(g_natCupq.cup));
    } else
        s_memo = MEMO_CUP_OUT;
}

/* ---- the Copa's 6 CONCACAF teams: the Gold Cup's best, by how far they got, then the ranking ---- */

/* The career team's Gold Cup last season, from its record: 5 won, 4 final, 3 semi-final, 2
 * quarter-final, 1 the groups; 0 not played. */
static int32_t gc_own_stage(void)
{
    extern uint8_t _seasonInformationsArray[];
    if (_currentSeasonShowing == 0)
        return 0;
    const SeasonInformations *si = (const SeasonInformations *)(_seasonInformationsArray +
        (uint32_t)(_currentSeasonShowing - 1) * (uint32_t)sizeof(SeasonInformations));
    const uint8_t *ln[4] = { si->leagueStrPtr, si->strPtr1, si->strPtr2, si->strPtr3 };
    const int8_t cd[4] = { si->comp1Result, si->comp2Result, si->comp3Result, si->comp4Result };
    if (si->clubNo != _selTeamNumber)
        return 0;
    for (int32_t i = 0; i < 4; i++)
        if (ln[i] && strcmp((const char *)ln[i], "GOLD CUP") == 0) {
            const int32_t c = cd[i];
            return c == 1 ? 5 : c == 2 || c == -100 ? 4 : c == -101 || c == -103 || c == -105 ? 3 :
                   c == -102 ? 2 : 1;
        }
    return 0;
}

/* The Gold Cup's finals simulated (16: 4 groups of 4 from pots, played once; quarter-finals 1A-2B,
 * 1B-2A, 1C-2D, 1D-2C; semi-finals; the final): each team's stage as gc_own_stage's. */
static void gc_sim(const uint16_t *f, uint8_t *stage)
{
    uint16_t t[16], grp[4][4];
    GRow r[4][4];
    uint16_t q[8], s[4], fin[2];
    memcpy(t, f, sizeof t);
    for (int32_t i = 1; i < 16; i++)
        for (int32_t j = i; j > 0 && ranked_above(t[j], t[j - 1]); j--) {
            const uint16_t x = t[j];
            t[j] = t[j - 1];
            t[j - 1] = x;
        }
    {
        uint8_t size[4];
        draw_into(t, 16, 4, &grp[0][0], 4, size);
    }
    for (int32_t g = 0; g < 4; g++)
        sim_group_at(grp[g], 4, 1, (uint8_t)COMPID_northAmericanCup, 1, r[g]);
    static const uint8_t kQ[4][4] = { { 0, 0, 1, 1 }, { 1, 0, 0, 1 }, { 2, 0, 3, 1 }, { 3, 0, 2, 1 } };
    for (int32_t i = 0; i < 4; i++) {
        q[2 * i] = r[kQ[i][0]][kQ[i][1]].team;
        q[2 * i + 1] = r[kQ[i][2]][kQ[i][3]].team;
    }
    for (int32_t i = 0; i < 16; i++)
        stage[i] = 1;
    for (int32_t i = 0; i < 4; i++)
        s[i] = sim_neutral(q[2 * i], q[2 * i + 1], 8);
    for (int32_t i = 0; i < 2; i++)
        fin[i] = sim_neutral(s[2 * i], s[2 * i + 1], 4);
    const uint16_t win = sim_neutral(fin[0], fin[1], 2);
    for (int32_t i = 0; i < 16; i++) {
        for (int32_t k = 0; k < 8; k++)
            if (q[k] == f[i])
                stage[i] = 2;
        for (int32_t k = 0; k < 4; k++)
            if (s[k] == f[i])
                stage[i] = 3;
        for (int32_t k = 0; k < 2; k++)
            if (fin[k] == f[i])
                stage[i] = 4;
        if (win == f[i])
            stage[i] = 5;
    }
}

int32_t NatCupq_CopaField(uint16_t *out)
{
    if (!NatComps_On() || !NatRank_Ensure())
        return 0;
    if (g_natCupq.gcSeason != cur()) {      /* (once a season: the flags and the fill ask both) */
        uint16_t gc[16];
        uint8_t stage[16];
        int32_t n = 0;
        if (g_natCupq.cup == CQ_GOLD && g_natCupq.season == (uint8_t)(cur() - 1) && g_natCupq.done &&
            g_natCupq.nField == 16) {
            memcpy(gc, g_natCupq.field, sizeof gc);     /* (last season's, the career's coach's) */
            n = 16;
        } else {                            /* (not played by this career: simulated now) */
            const NatCupqState keep = g_natCupq;
            GRow r[CUPQ_MAXG][4];
            g_natCupq.cup = CQ_GOLD;
            if (cq_draw(0)) {
                cq_sim_and_decide(-1, r);
                if (g_natCupq.nField == 16) {
                    memcpy(gc, g_natCupq.field, sizeof gc);
                    n = 16;
                }
            }
            g_natCupq = keep;
        }
        if (n != 16)
            return 0;
        gc_sim(gc, stage);
        {
            const int32_t own = gc_own_stage();         /* (the career's own run, as played) */
            for (int32_t i = 0; i < 16; i++)
                if (gc[i] == _selTeamNumber && own)
                    stage[i] = (uint8_t)own;
        }
        for (int32_t i = 1; i < 16; i++)    /* (how far, then the ranking) */
            for (int32_t j = i; j > 0 && (stage[j] > stage[j - 1] ||
                                          (stage[j] == stage[j - 1] && ranked_above(gc[j], gc[j - 1]))); j--) {
                const uint16_t x = gc[j];
                const uint8_t y = stage[j];
                gc[j] = gc[j - 1];
                stage[j] = stage[j - 1];
                gc[j - 1] = x;
                stage[j - 1] = y;
            }
        memcpy(g_natCupq.gcSix, gc, sizeof g_natCupq.gcSix);
        g_natCupq.gcSeason = cur();
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-cupq] the Copa America's 6 from the Gold Cup: %04X %04X %04X %04X %04X %04X\n",
                (unsigned)gc[0], (unsigned)gc[1], (unsigned)gc[2], (unsigned)gc[3], (unsigned)gc[4],
                (unsigned)gc[5]);
#endif
    }
    {
        int32_t n = conf_teams(2, out, 10);             /* (CONMEBOL's 10) */
        if (n != 10)
            return 0;
        memcpy(&out[10], g_natCupq.gcSix, sizeof g_natCupq.gcSix);
        return 16;
    }
}

char *NatCupq_TieName(int32_t shortName)
{
    return kCqName[g_natCupq.cup <= CQ_OFC ? g_natCupq.cup : 0][shortName ? 1 : 0];
}

/* ==== the UEFA Nations League (include/nat_wcrest.h; phase 6) ==== */

NatNlState g_natNl = { .season = 0xFF, .mine = 0xFF };

extern uint8_t _ecQualifyingGroup1Copy[];
static char kNlName[4][2][20] = {
    { "NATIONS LEAGUE A", "N. LEAGUE A" }, { "NATIONS LEAGUE B", "N. LEAGUE B" },
    { "NATIONS LEAGUE C", "N. LEAGUE C" }, { "NATIONS LEAGUE D", "N. LEAGUE D" },
};
static char kNl0[] = "NATIONS LEAGUE";

static int32_t nl_league(int32_t g) { return g < 12 ? g / 4 : 3; }
static int32_t nl_size(int32_t g)   { return g < 12 ? 4 : 3; }

int32_t NatNl_Season(void)
{
    return coach_on() && team_conf(_selTeamNumber) == 0 && g_natNl.season == cur() && g_natNl.mine < NL_GROUPS;
}

static void nl_make_record(void)
{
    const int32_t g = g_natNl.mine, l = nl_league(g);
    CompetitionCup *rec = (CompetitionCup *)_ecQualifyingGroup1Copy;
    make_league(_ecQualifyingGroup1Copy, (uint8_t)COMPID_ecQualifyingGroup1, 80, g_natNl.grp[g], nl_size(g), 2,
                l == 0 ? 2 : 1);
    rec->name[0] = kNlName[l][0];
    rec->name[1] = kNlName[l][1];
}

/* A league's teams best-ranked first, drawn into its groups from pots. */
static void nl_draw(void)
{
    static const uint8_t kFirst[4] = { 0, 16, 32, 48 }, kN[4] = { 16, 16, 16, 6 }, kG[4] = { 4, 4, 4, 2 },
                         kG0[4] = { 0, 4, 8, 12 };
    memset(g_natNl.grp, 0, sizeof g_natNl.grp);
    for (int32_t l = 0; l < 4; l++) {
        uint16_t t[16];
        uint8_t size[4];
        const int32_t n = kN[l];
        memcpy(t, &g_natNl.lg[kFirst[l]], (uint32_t)n * sizeof t[0]);
        for (int32_t i = 1; i < n; i++)
            for (int32_t j = i; j > 0 && ranked_above(t[j], t[j - 1]); j--) {
                const uint16_t x = t[j];
                t[j] = t[j - 1];
                t[j - 1] = x;
            }
        draw_into(t, n, kG[l], &g_natNl.grp[kG0[l]][0], 4, size);
    }
}

void NatNl_SeasonStart(void)
{
    if (!coach_on() || team_conf(_selTeamNumber) != 0)
        return;
    if (!g_natNl.init) {                    /* (the career's first edition: by the ranking) */
        uint16_t t[64];
        if (conf_teams(0, t, 64) != NL_TEAMS)
            return;
        memcpy(g_natNl.lg, t, sizeof g_natNl.lg);
        g_natNl.init = 1;
    }
    g_natNl.season = cur();
    g_natNl.done = 0;
    g_natNl.coachStage = 0;
    memset(g_natNl.qf, 0, sizeof g_natNl.qf);
    memset(g_natNl.qfWin, 0, sizeof g_natNl.qfWin);
    memset(g_natNl.sfWin, 0, sizeof g_natNl.sfWin);
    g_natNl.winner = 0;
    nl_draw();
    g_natNl.mine = (uint8_t)group_of(&g_natNl.grp[0][0], NL_GROUPS, 4, _selTeamNumber);
    if (g_natNl.mine < NL_GROUPS)
        nl_make_record();
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-nl] Nations League %u/%02u: the career's team in %s, group %d\n",
            (unsigned)World_SeasonYear(_seasonPlaying), (unsigned)((World_SeasonYear(_seasonPlaying) + 1) % 100),
            g_natNl.mine < NL_GROUPS ? kNlName[nl_league(g_natNl.mine)][0] : "none",
            (int)(g_natNl.mine < NL_GROUPS ? g_natNl.mine % 4 + 1 : 0));
#endif
}

void NatNl_PickList(void)
{
    _careerCupPickList[0] = (void *)_ecQualifyingGroup1Copy;
    _careerCupPickList[1] = (void *)(uintptr_t)-2;
    _careerCupPickList[2] = (void *)_friendlyCopy;
    _careerCupPickList[3] = (void *)(uintptr_t)-1;
    _careerCupPickList[4] = 0;
}

void NatNl_RestoreRecord(void)
{
    if (NatNl_Season())
        nl_make_record();
}

/* League A's knockouts from `from` on (0 the quarter-finals, 1 the semi-finals, 2 the final),
 * every tie not the coach's simulated (the coach's: its winner already set). */
static void nl_sim_ko(int32_t from)
{
    if (from <= 0)
        for (int32_t k = 0; k < 4; k++)
            if (!g_natNl.qfWin[k])
                g_natNl.qfWin[k] = sim_two_legs((uint8_t)COMPID_natRestPlayoff, g_natNl.qf[2 * k],
                                                g_natNl.qf[2 * k + 1], 8);
    if (from <= 1)
        for (int32_t k = 0; k < 2; k++)
            if (!g_natNl.sfWin[k])
                g_natNl.sfWin[k] = sim_neutral(g_natNl.qfWin[2 * k], g_natNl.qfWin[2 * k + 1], 4);
    if (!g_natNl.winner)
        g_natNl.winner = sim_neutral(g_natNl.sfWin[0], g_natNl.sfWin[1], 2);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-nl] League A finals: %04X %04X -> %04X\n", (unsigned)g_natNl.sfWin[0],
            (unsigned)g_natNl.sfWin[1], (unsigned)g_natNl.winner);
#endif
}

static int32_t in_pair(const uint16_t *p, uint16_t t) { return p[0] == t || p[1] == t; }

/* The groups over (r[g], the coach's read from its league): League A's quarter-finals drawn, the next
 * edition's leagues (promotion and relegation) into lg. */
static void nl_decide(GRow (*r)[4])
{
    for (int32_t g = 0; g < NL_GROUPS; g++)     /* (the tables, for VIEW WORLD) */
        for (int32_t i = 0; i < 4; i++) {
            const int32_t in = i < nl_size(g);
            g_natNl.tabTeam[g][i] = in ? r[g][i].team : 0;
            g_natNl.tabPl[g][i] = (uint8_t)(in ? r[g][i].played : 0);
            g_natNl.tabGf[g][i] = (uint8_t)(in ? r[g][i].gf : 0);
            g_natNl.tabGa[g][i] = (uint8_t)(in ? r[g][i].ga : 0);
            g_natNl.tabPts[g][i] = (uint8_t)(in ? r[g][i].pts : 0);
        }
    uint16_t a[16], b[16], c[16], d[6], fourthC[4];
    GRow c4[4];
    int32_t na = 0, nb = 0, nc = 0, nd = 0;
    static const uint8_t kQ[4][2] = { { 0, 1 }, { 1, 0 }, { 2, 3 }, { 3, 2 } };     /* 1X v 2Y */
    for (int32_t k = 0; k < 4; k++) {
        g_natNl.qf[2 * k] = r[kQ[k][0]][0].team;
        g_natNl.qf[2 * k + 1] = r[kQ[k][1]][1].team;
    }
    for (int32_t g = 0; g < 4; g++) {       /* A: its 4th places down */
        for (int32_t i = 0; i < 3; i++)
            a[na++] = r[g][i].team;
        b[nb++] = r[g][3].team;
    }
    for (int32_t g = 4; g < 8; g++) {       /* B: winners up, 4th places down */
        a[na++] = r[g][0].team;
        for (int32_t i = 1; i < 3; i++)
            b[nb++] = r[g][i].team;
        c[nc++] = r[g][3].team;
    }
    for (int32_t g = 8; g < 12; g++) {      /* C: winners up, the 2 worst 4th places down */
        b[nb++] = r[g][0].team;
        for (int32_t i = 1; i < 3; i++)
            c[nc++] = r[g][i].team;
        c4[g - 8] = r[g][3];
    }
    grow_sort(c4, 4);
    for (int32_t i = 0; i < 4; i++)
        fourthC[i] = c4[i].team;
    c[nc++] = fourthC[0];
    c[nc++] = fourthC[1];
    d[nd++] = fourthC[2];
    d[nd++] = fourthC[3];
    for (int32_t g = 12; g < 14; g++) {     /* D: winners up */
        c[nc++] = r[g][0].team;
        for (int32_t i = 1; i < 3; i++)
            d[nd++] = r[g][i].team;
    }
    if (na == 16 && nb == 16 && nc == 16 && nd == 6) {
        memcpy(&g_natNl.lg[0], a, sizeof a);
        memcpy(&g_natNl.lg[16], b, sizeof b);
        memcpy(&g_natNl.lg[32], c, sizeof c);
        memcpy(&g_natNl.lg[48], d, sizeof d);
    }
    g_natNl.done = 1;
}

/* The coach's league in the next edition: 0-3 (A-D); -1 not in it. */
static int32_t nl_next_league(void)
{
    for (int32_t i = 0; i < NL_TEAMS; i++)
        if (g_natNl.lg[i] == _selTeamNumber)
            return i < 16 ? 0 : i < 32 ? 1 : i < 48 ? 2 : 3;
    return -1;
}

void NatNl_CareerLeagueEnded(void)
{
    GRow r[NL_GROUPS][4];
    if (!NatNl_Season() || g_natNl.done ||
        (uint8_t)_diyCompetitionStart.base.field_2E != COMPID_ecQualifyingGroup1)
        return;
    const int32_t mine = g_natNl.mine, was = nl_league(mine);
    if (!read_group(r[mine], nl_size(mine)))
        return;
    test_place(r[mine], nl_size(mine), "SWOS_TEST_NL_PLACE");
    log_group(kNlName[was][0], mine % 4, 1, r[mine], nl_size(mine));
    for (int32_t g = 0; g < NL_GROUPS; g++)
        if (g != mine)
            sim_group_at(g_natNl.grp[g], nl_size(g), 2, (uint8_t)COMPID_ecQualifyingGroup1, 0, r[g]);
    nl_decide(r);
    for (int32_t k = 0; k < 4; k++)
        if (in_pair(&g_natNl.qf[2 * k], _selTeamNumber)) {
            g_natNl.coachStage = 1;         /* (its quarter-final from the next step) */
            s_memo = MEMO_NL_QF;
            build_tie_later(KIND_NL_QF, ST_SEMI);
            return;
        }
    nl_sim_ko(0);
    {
        const int32_t now = nl_next_league();
        s_nlMemoLeague = (uint8_t)now;
        s_memo = now < 0 || now == was ? MEMO_NONE : now < was ? MEMO_NL_UP : MEMO_NL_DOWN;
    }
}

/* The coach's tie played (NatRest_Step): the next round, or the rest simulated. */
static void nl_after(uint8_t kind, uint8_t stage, uint16_t week)
{
    if (kind == KIND_NL_QF) {
        int32_t k = 0;
        for (int32_t i = 0; i < 4; i++)
            if (in_pair(&g_natNl.qf[2 * i], _selTeamNumber))
                k = i;
        for (int32_t i = 0; i < 4; i++)
            if (i != k && !g_natNl.qfWin[i])
                g_natNl.qfWin[i] = sim_two_legs((uint8_t)COMPID_natRestPlayoff, g_natNl.qf[2 * i],
                                                g_natNl.qf[2 * i + 1], 8);
        if (g_natNl.qfWin[k] == _selTeamNumber) {
            g_natNl.coachStage = 2;
            s_memo = MEMO_NL_SF;
            build_tie(KIND_NL_FIN, ST_SEMI, (uint16_t)(week + 2));
            return;
        }
        g_natNl.coachStage = 0;
        nl_sim_ko(1);
        return;
    }
    if (stage == ST_SEMI) {
        const int32_t k = in_pair(&g_natNl.qfWin[2], _selTeamNumber);
        if (!g_natNl.sfWin[1 - k])
            g_natNl.sfWin[1 - k] = sim_neutral(g_natNl.qfWin[2 * (1 - k)], g_natNl.qfWin[2 * (1 - k) + 1], 4);
        if (g_natNl.sfWin[k] == _selTeamNumber) {
            g_natNl.coachStage = 3;
            s_memo = MEMO_NL_F;
            build_tie(KIND_NL_FIN, ST_FINAL, (uint16_t)(week + 1));
            return;
        }
        g_natNl.coachStage = 0;
        nl_sim_ko(2);
        return;
    }
    g_natNl.coachStage = 0;
    if (g_natNl.winner == _selTeamNumber)
        s_memo = MEMO_NL_WON;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-nl] League A final (played): won by %04X\n", (unsigned)g_natNl.winner);
#endif
}

char *NatNl_TieName(void) { return kNl0; }

const char *NatNl_RecordLine(int8_t *code)
{
    if (!NatNl_Season() || !g_natNl.done || g_natNl.mine >= 4)
        return 0;
    const uint16_t me = _selTeamNumber;
    int32_t k = 0;
    while (k < 8 && g_natNl.qf[k] != me)
        k++;
    if (k == 8)
        return 0;                           /* (3rd or 4th in its group: no knockouts) */
    k /= 2;
    if (g_natNl.winner)
        *code = g_natNl.winner == me ? 1 : in_pair(g_natNl.sfWin, me) ? 2 :
                g_natNl.qfWin[k] == me ? -101 : -102;   /* WINNERS, RUNNER-UP, REACHED SEMI- / QUARTER-FINAL */
    else
        *code = -104;                       /* (STILL IN COMPETITION) */
    return kNl0;
}

const char *NatRest_GroupAbbrev(uint8_t compId)
{
    static const char *const kCq3[5] = { "ANQ", "GCQ", "ACQ", 0, "OCQ" };   /* (CQ_*: the cup) */
    if (NatNl_Season() && compId == COMPID_ecQualifyingGroup1)
        return "NL";
    if (NatCupq_Season() && g_natCupq.cup < 5 && kCq[g_natCupq.cup].compId && compId == kCq[g_natCupq.cup].compId)
        return kCq3[g_natCupq.cup];
    return 0;
}
