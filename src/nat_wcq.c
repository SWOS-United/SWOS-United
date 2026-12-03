/*
 * nat_wcq.c -- World 2026-27's World Cup qualifying, UEFA (include/nat_wcq.h; the owner's spec,
 * "World 2026-27 National Competitions", phase 4; docs/NATIONAL_COMPETITIONS_2627.md).
 *
 * The draw at the World Cup season's start: the UEFA teams best-ranked first in pots of 12, one of
 * each pot a group, the last pot's 6 into 6 groups, which then have 5 (UEFA's 2026 qualifying: six
 * groups of 5, six of 4). A European coach's group is one of the 8 WORLD CUP QUALIFYING GROUP
 * records the game names (groups 9-12 swap labels with one of them, as the Euro's do): its league
 * is played home and away; the others are simulated when it ends (nat_qual.c's match). The 12
 * winners qualify. The 12 runners-up and the 4 best thirds -- compared a game, on their matches
 * against places 1-4 (a simulated group of 5 drops the fifth's; the coach's group of 5 is read as a
 * whole) -- are ranked into 4 pots of 4 and drawn into 4 paths, one of each pot: semi-finals pot 1 v
 * pot 4 and pot 2 v pot 3 at the better-ranked's, the final at the better-ranked's. The coach's
 * semi-final and final are played in slot 4 (COMPID_natWcqPlayoff), the week after the match
 * before; the 16 then go into the World Cup (NatComps_FillWorldCup), which joins the season
 * (its third slot) when the coach's team is one of them. A memo from the president says how it
 * went at the hub.
 */
#include "nat_wcq.h"
#include "nat_wcrest.h"

#include "comp_identity.h"
#include "diy_competition.h"
#include "endian_helpers.h"
#include "game_types.h"
#include "nat_comps.h"
#include "nat_qual.h"
#include "nat_rank.h"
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
extern Competition *_worldCupQualifyingGroupsTable[8];
extern uint8_t  _friendlyCopy[];
extern uint8_t  _worldCup2Copy[];
extern void    *_careerCupPickList[];
extern uint8_t *_currentCompetitionPtr;
extern uint8_t *_diyCompetitionPtr;
extern uint32_t *_diyCompetitionTablePtr;
extern DIYCompetitionEx _diyCompetitionStart;

NatWcqState g_natWcq = { 0xFF };

enum { MEMO_NONE, MEMO_IN, MEMO_OUT, MEMO_PLAYOFF, MEMO_SEMI };
enum { TIE_NONE, TIE_SEMI, TIE_SEMI_PLAYED, TIE_FINAL, TIE_FINAL_PLAYED, TIE_OVER };

void NatWcq_Reset(void)
{
    memset(&g_natWcq, 0, sizeof g_natWcq);
    g_natWcq.season = 0xFF;
    g_natWcq.mine = 0xFF;
}

int32_t NatWcq_Season(void)
{
    return NatComps_On() && _isNationalSelector && g_natWcq.season == (uint8_t)_currentSeasonShowing &&
           g_natWcq.mine < 8;
}

static int32_t in_qual(void)
{
    for (int32_t i = 0; i < WCQ_UEFA; i++)
        if (g_natWcq.qual[i] == _selTeamNumber)
            return 1;
    return 0;
}

int32_t NatWcq_Qualified(uint16_t *out)
{
    if (g_natWcq.season != (uint8_t)_currentSeasonShowing || !g_natWcq.done)
        return 0;
    for (int32_t i = 0; i < WCQ_UEFA; i++)
        if (!g_natWcq.qual[i])
            return 0;
    memcpy(out, g_natWcq.qual, sizeof g_natWcq.qual);
    return WCQ_UEFA;
}

/* ---- the draw ---- */

/* `n` UEFA teams best-ranked first into the groups: full pots of 12, then the rest into as many
 * random groups. The group holding `me` (-1 none) returned; -1 if it cannot be put in a record. */
static int32_t draw_groups(const uint16_t *uefa, int32_t n, uint16_t me)
{
    const int32_t base = n / WCQ_GROUPS, extra = n % WCQ_GROUPS;
    int32_t mine = -1;
    for (int32_t p = 0; p < base && p < WCQ_GROUP_MAX; p++) {
        uint16_t pot[WCQ_GROUPS];
        memcpy(pot, &uefa[p * WCQ_GROUPS], sizeof pot);
        NatQual_Shuffle(pot, WCQ_GROUPS);
        for (int32_t g = 0; g < WCQ_GROUPS; g++) {
            g_natWcq.team[g][p] = pot[g];
            if (pot[g] == me)
                mine = g;
        }
    }
    for (int32_t g = 0; g < WCQ_GROUPS; g++)
        g_natWcq.size[g] = (uint8_t)base;
    if (extra && base < WCQ_GROUP_MAX) {
        uint8_t chosen[WCQ_GROUPS];
        uint16_t pot[WCQ_GROUPS];
        int32_t k = 0;
        memset(chosen, 0, sizeof chosen);
        memcpy(pot, &uefa[base * WCQ_GROUPS], (uint32_t)extra * sizeof pot[0]);
        while (k < extra) {
            const int32_t g = (int32_t)NatQual_Below(WCQ_GROUPS);
            if (!chosen[g]) {
                chosen[g] = 1;
                k++;
            }
        }
        NatQual_Shuffle(pot, extra);
        k = 0;
        for (int32_t g = 0; g < WCQ_GROUPS; g++)
            if (chosen[g]) {
                g_natWcq.team[g][base] = pot[k];
                g_natWcq.size[g] = (uint8_t)(base + 1);
                if (pot[k] == me)
                    mine = g;
                k++;
            }
    }
    if (mine >= 8) {                        /* (a record of the 8 the game names: groups 9-12 swap) */
        const int32_t o = (int32_t)NatQual_Below(8);
        uint16_t t[WCQ_GROUP_MAX];
        const uint8_t s = g_natWcq.size[o];
        memcpy(t, g_natWcq.team[o], sizeof t);
        memcpy(g_natWcq.team[o], g_natWcq.team[mine], sizeof t);
        memcpy(g_natWcq.team[mine], t, sizeof t);
        g_natWcq.size[o] = g_natWcq.size[mine];
        g_natWcq.size[mine] = s;
        mine = o;
    }
    return mine;
}

static void decide_groups(const NatQualRow *own);
static void decide_paths(void);

int32_t NatWcq_DrawUefa(void)
{
    static NatRankEntry snap[NATRANK_MAX];
    uint16_t uefa[WCQ_GROUPS * WCQ_GROUP_MAX];
    int32_t nu = 0, coach = 0;
    const int32_t n = NatRank_Snapshot(snap);

    NatWcq_Reset();
    for (int32_t i = 0; i < n; i++)
        if (snap[i].conf == 0 && !snap[i].banned) {
            if (nu == WCQ_GROUPS * WCQ_GROUP_MAX)
                return 0;
            coach |= _isNationalSelector && snap[i].team == _selTeamNumber;
            uefa[nu++] = snap[i].team;
        }
    if (nu < 4 * WCQ_GROUPS)
        return 0;
    const int32_t mine = draw_groups(uefa, nu, coach ? _selTeamNumber : 0xFFFF);
    if (coach && mine < 0)
        return 0;
    g_natWcq.season = (uint8_t)_currentSeasonShowing;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-wcq] World Cup %u qualifying, UEFA: %d teams in %d groups%s",
            (unsigned)(World_SeasonYear(_seasonPlaying) + 1), (int)nu, WCQ_GROUPS, coach ? "" : " (simulated)\n");
    if (coach)
        fprintf(stderr, ", the career's %d (%d teams)\n", mine + 1, (int)g_natWcq.size[mine]);
    for (int32_t g = 0; g < WCQ_GROUPS; g++) {
        fprintf(stderr, "[nat-wcq]   group %d:", g + 1);
        for (int32_t i = 0; i < g_natWcq.size[g]; i++)
            fprintf(stderr, " %04X", (unsigned)g_natWcq.team[g][i]);
        fprintf(stderr, "\n");
    }
#endif
    if (!coach) {                           /* (another confederation's coach: all of it now) */
        decide_groups((const NatQualRow *)0);
        decide_paths();
        return 1;
    }
    g_natWcq.mine = (uint8_t)mine;

    /* the coach's group: the record's team count (byte 13, as the Euro's) and its list, the coach
     * first as the game's own draw puts it; home and away (byte 10, the league's meetings) */
    CompetitionCup *rec = (CompetitionCup *)_worldCupQualifyingGroupsTable[mine];
    int32_t w = 1;
    rec->header.roundStringBase = (int8_t)g_natWcq.size[mine];
    BE_WRITE_U16(&rec->teamSeedList[0], _selTeamNumber);
    for (int32_t i = 0; i < g_natWcq.size[mine]; i++)
        if (g_natWcq.team[mine][i] != _selTeamNumber)
            BE_WRITE_U16(&rec->teamSeedList[w++], g_natWcq.team[mine][i]);
    return 1;
}

void NatWcq_PickList(void)
{
    _careerCupPickList[0] = (void *)_worldCupQualifyingGroupsTable[g_natWcq.mine];
    _careerCupPickList[1] = (void *)(uintptr_t)-2;
    _careerCupPickList[2] = (void *)_friendlyCopy;
    if (g_natWcq.tie == TIE_OVER || (g_natWcq.done && g_natWcq.tie == TIE_NONE)) {
        if (in_qual()) {
            _careerCupPickList[3] = (void *)_worldCup2Copy;
            _careerCupPickList[4] = (void *)(uintptr_t)-1;
            return;
        }
    }
    _careerCupPickList[3] = (void *)(uintptr_t)-1;
    _careerCupPickList[4] = 0;
}

/* ---- the groups ---- */

static void add(NatQualRow *r, int32_t gf, int32_t ga)
{
    r->played++;
    r->gf = (int16_t)(r->gf + gf);
    r->ga = (int16_t)(r->ga + ga);
    r->pts = (int16_t)(r->pts + (gf > ga ? 3 : gf == ga ? 1 : 0));
}

static int32_t better(const NatQualRow *a, const NatQualRow *b)    /* a placed above b */
{
    if (a->pts != b->pts)
        return a->pts > b->pts;
    if (a->gf - a->ga != b->gf - b->ga)
        return a->gf - a->ga > b->gf - b->ga;
    if (a->gf != b->gf)
        return a->gf > b->gf;
    return NatRank_Points(a->team) > NatRank_Points(b->team);
}

static void sort_rows(NatQualRow *r, int32_t n)
{
    for (int32_t i = 1; i < n; i++)
        for (int32_t j = i; j > 0 && better(&r[j], &r[j - 1]); j--) {
            const NatQualRow x = r[j];
            r[j] = r[j - 1];
            r[j - 1] = x;
        }
}

/* A third's record a game, x1000: points, goal difference, goals; then the ranking. */
static int32_t third_better(const NatQualRow *a, const NatQualRow *b)
{
    const int32_t na = a->played ? a->played : 1, nb = b->played ? b->played : 1;
    const int32_t pa = a->pts * 1000 / na, pb = b->pts * 1000 / nb;
    const int32_t da = (a->gf - a->ga) * 1000 / na, db = (b->gf - b->ga) * 1000 / nb;
    const int32_t fa = a->gf * 1000 / na, fb = b->gf * 1000 / nb;
    if (pa != pb)
        return pa > pb;
    if (da != db)
        return da > db;
    if (fa != fb)
        return fa > fb;
    return NatRank_Points(a->team) > NatRank_Points(b->team);
}

static int32_t ranked_above(uint16_t a, uint16_t b)
{
    const int32_t pa = NatRank_Points(a), pb = NatRank_Points(b);
    return pa != pb ? pa > pb : a < b;
}

#ifdef SWOS_SDL_BUILD
static int32_t test_switch(const char *name)
{
    const char *e = getenv(name);
    return e && e[0] >= '1' && e[0] <= '9' ? e[0] - '0' : 0;
}
#endif

/* The groups decided: `own` the coach's table by place (0: every group simulated). The winners
 * into qual[0..11], the 12 runners-up and the 4 best thirds drawn into the paths. */
static void decide_groups(const NatQualRow *own)
{
    NatQualRow table[WCQ_GROUPS][WCQ_GROUP_MAX], thirds[WCQ_GROUPS];

    for (int32_t g = 0; g < WCQ_GROUPS; g++) {
        NatQualRow *r = table[g];
        const int32_t n = g_natWcq.size[g];
        int8_t hostGf[WCQ_GROUP_MAX][WCQ_GROUP_MAX], hostGa[WCQ_GROUP_MAX][WCQ_GROUP_MAX];
        if (own && g == g_natWcq.mine) {
            memcpy(r, own, sizeof table[g]);
            thirds[g] = r[2];
            continue;
        }
        memset(r, 0, sizeof table[g]);
        for (int32_t i = 0; i < n; i++)
            r[i].team = g_natWcq.team[g][i];
        for (int32_t leg = 0; leg < 2; leg++)
            for (int32_t i = 0; i < n; i++)
                for (int32_t j = i + 1; j < n; j++) {
                    const int32_t h = leg ? j : i, v = leg ? i : j;
                    int32_t gh, gv;
                    NatQual_SimMatch(r[h].team, r[v].team, &gh, &gv);
                    NatRank_Result(COMPID_worldCupQualifyingGroup1, r[h].team, r[v].team, (uint16_t)gh,
                                   (uint16_t)gv, 0, 0, 0);
                    hostGf[h][v] = (int8_t)gh;          /* (h's goals hosting v, and v's there) */
                    hostGa[h][v] = (int8_t)gv;
                    add(&r[h], gh, gv);
                    add(&r[v], gv, gh);
                }
        {
            uint16_t order[WCQ_GROUP_MAX];
            for (int32_t i = 0; i < n; i++)
                order[i] = r[i].team;
            sort_rows(r, n);
            thirds[g] = r[2];
            if (n == 5) {                   /* the third's record against places 1-4 only */
                int32_t t3 = -1, t5 = -1;
                for (int32_t i = 0; i < n; i++) {
                    if (order[i] == r[2].team) t3 = i;
                    if (order[i] == r[4].team) t5 = i;
                }
                if (t3 >= 0 && t5 >= 0) {   /* both legs between the third and the fifth undone */
                    NatQualRow *x = &thirds[g];
                    const int32_t f1 = hostGf[t3][t5], a1 = hostGa[t3][t5];     /* (the third at home) */
                    const int32_t f2 = hostGa[t5][t3], a2 = hostGf[t5][t3];     /* (away) */
                    x->played = (int16_t)(x->played - 2);
                    x->gf = (int16_t)(x->gf - f1 - f2);
                    x->ga = (int16_t)(x->ga - a1 - a2);
                    x->pts = (int16_t)(x->pts - (f1 > a1 ? 3 : f1 == a1) - (f2 > a2 ? 3 : f2 == a2));
                }
            }
        }
    }
#ifdef SWOS_SDL_BUILD
    if (own) {      /* SWOS_TEST_WCQ_PLAYOFF=1 (the rigs): the coach's team second (the play-off); =2 third
                     * and among the 4 best; =3 fourth (out) */
        const int32_t sw = test_switch("SWOS_TEST_WCQ_PLAYOFF");
        NatQualRow *r = table[g_natWcq.mine];
        const int32_t at = sw == 1 ? 1 : sw == 2 ? 2 : 3;
        if (sw >= 1 && sw <= 3)
            for (int32_t i = 0; i < g_natWcq.size[g_natWcq.mine]; i++)
                if (r[i].team == _selTeamNumber && i != at) {
                    const NatQualRow x = r[i];
                    r[i] = r[at];
                    r[at] = x;
                    break;
                }
        thirds[g_natWcq.mine] = r[2];
    }
#endif
    for (int32_t g = 0; g < WCQ_GROUPS; g++) {
        for (int32_t i = 0; i < g_natWcq.size[g]; i++)
            for (int32_t k = 0; k < g_natWcq.size[g]; k++)
                if (table[g][i].team == g_natWcq.team[g][k])
                    g_natWcq.place[g][k] = (uint8_t)(i + 1);
        g_natWcq.qual[g] = table[g][0].team;
    }
    for (int32_t i = 1; i < WCQ_GROUPS; i++)                  /* (the best thirds first) */
        for (int32_t j = i; j > 0 && third_better(&thirds[j], &thirds[j - 1]); j--) {
            const NatQualRow x = thirds[j];
            thirds[j] = thirds[j - 1];
            thirds[j - 1] = x;
        }
#ifdef SWOS_SDL_BUILD
    if (own && test_switch("SWOS_TEST_WCQ_PLAYOFF") == 2)
        for (int32_t i = 4; i < WCQ_GROUPS; i++)              /* (and among the 4 best) */
            if (thirds[i].team == _selTeamNumber) {
                const NatQualRow x = thirds[i];
                thirds[i] = thirds[3];
                thirds[3] = x;
            }
#endif
    {   /* the 16: by ranking into 4 pots of 4, one of each a path */
        uint16_t po[16];
        int32_t k = 0;
        for (int32_t g = 0; g < WCQ_GROUPS; g++)
            po[k++] = table[g][1].team;
        for (int32_t i = 0; i < 4; i++)
            po[k++] = thirds[i].team;
        for (int32_t i = 1; i < 16; i++)
            for (int32_t j = i; j > 0 && ranked_above(po[j], po[j - 1]); j--) {
                const uint16_t x = po[j];
                po[j] = po[j - 1];
                po[j - 1] = x;
            }
        for (int32_t p = 0; p < 4; p++)
            NatQual_Shuffle(&po[4 * p], 4);
        for (int32_t p = 0; p < WCQ_PATHS; p++) {
            g_natWcq.path[p][0] = po[p];            /* pot 1 v pot 4 */
            g_natWcq.path[p][1] = po[12 + p];
            g_natWcq.path[p][2] = po[4 + p];        /* pot 2 v pot 3 */
            g_natWcq.path[p][3] = po[8 + p];
        }
    }
    g_natWcq.done = 1;
#ifdef SWOS_SDL_BUILD
    for (int32_t g = 0; g < WCQ_GROUPS; g++) {
        fprintf(stderr, "[nat-wcq] group %d%s:", g + 1, own && g == g_natWcq.mine ? " (played)" : "");
        for (int32_t i = 0; i < g_natWcq.size[g]; i++)
            fprintf(stderr, " %04X %dpts %d-%d", (unsigned)table[g][i].team, (int)table[g][i].pts,
                    (int)table[g][i].gf, (int)table[g][i].ga);
        fprintf(stderr, "\n");
    }
    fprintf(stderr, "[nat-wcq] best thirds: %04X %04X %04X %04X\n", (unsigned)thirds[0].team,
            (unsigned)thirds[1].team, (unsigned)thirds[2].team, (unsigned)thirds[3].team);
#endif
}

/* The coach's path, 0..3; -1 not in the play-off. */
static int32_t my_path(void)
{
    for (int32_t p = 0; p < WCQ_PATHS; p++)
        for (int32_t i = 0; i < 4; i++)
            if (g_natWcq.path[p][i] == _selTeamNumber)
                return p;
    return -1;
}

static uint16_t final_home(int32_t p)
{
    const uint16_t a = g_natWcq.semiWin[p][0], b = g_natWcq.semiWin[p][1];
    return ranked_above(a, b) ? a : b;
}

/* The paths simulated, all but the coach's own ties (left 0). */
static void decide_paths(void)
{
    const int32_t mine = my_path();
    for (int32_t p = 0; p < WCQ_PATHS; p++) {
        for (int32_t s = 0; s < 2; s++) {
            const uint16_t h = g_natWcq.path[p][2 * s], v = g_natWcq.path[p][2 * s + 1];
            if (p == mine && (h == _selTeamNumber || v == _selTeamNumber))
                continue;
            g_natWcq.semiWin[p][s] = NatQual_SimTie(COMPID_natWcqPlayoff, h, v, 0, 0, 4);
        }
        if (p == mine)
            continue;
        const uint16_t h = final_home(p);
        const uint16_t v = h == g_natWcq.semiWin[p][0] ? g_natWcq.semiWin[p][1] : g_natWcq.semiWin[p][0];
        g_natWcq.qual[WCQ_GROUPS + p] = NatQual_SimTie(COMPID_natWcqPlayoff, h, v, 0, 0, 2);
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-wcq] path %c: %04X v %04X, %04X v %04X -> final %04X v %04X -> %04X\n", 'A' + p,
                (unsigned)g_natWcq.path[p][0], (unsigned)g_natWcq.path[p][1], (unsigned)g_natWcq.path[p][2],
                (unsigned)g_natWcq.path[p][3], (unsigned)h, (unsigned)v, (unsigned)g_natWcq.qual[WCQ_GROUPS + p]);
#endif
    }
}

/* ---- the coach's ties (slot 4) ---- */

static CompetitionCup s_tie;
static char kTieName0[] = "WORLD CUP QUALIFYING PLAY-OFF", kTieName1[] = "W.C. PLAY-OFF";

/* The coach's current tie's teams, home first; 0 none. */
static int32_t tie_teams(uint16_t *h, uint16_t *v)
{
    const int32_t p = my_path();
    if (p < 0)
        return 0;
    if (g_natWcq.tie == TIE_SEMI || g_natWcq.tie == TIE_SEMI_PLAYED) {
        const int32_t s = g_natWcq.path[p][2] == _selTeamNumber || g_natWcq.path[p][3] == _selTeamNumber;
        *h = g_natWcq.path[p][2 * s];
        *v = g_natWcq.path[p][2 * s + 1];
        return 1;
    }
    if (g_natWcq.tie == TIE_OVER) {         /* (the last tie played: the final, else the semi-final) */
        const int32_t fin = g_natWcq.semiWin[p][0] == _selTeamNumber || g_natWcq.semiWin[p][1] == _selTeamNumber;
        if (!fin) {
            const int32_t s = g_natWcq.path[p][2] == _selTeamNumber || g_natWcq.path[p][3] == _selTeamNumber;
            *h = g_natWcq.path[p][2 * s];
            *v = g_natWcq.path[p][2 * s + 1];
            return 1;
        }
    }
    if (g_natWcq.tie == TIE_FINAL || g_natWcq.tie == TIE_FINAL_PLAYED || g_natWcq.tie == TIE_OVER) {
        *h = final_home(p);
        *v = *h == g_natWcq.semiWin[p][0] ? g_natWcq.semiWin[p][1] : g_natWcq.semiWin[p][0];
        return 1;
    }
    return 0;
}

static void make_tie_record(void)
{
    uint16_t h, v;
    if (!tie_teams(&h, &v)) {
        memset(&s_tie, 0, sizeof s_tie);
        return;
    }
    NatQual_MakeTie(&s_tie, (uint8_t)COMPID_natWcqPlayoff, g_natWcq.tieWeek, kTieName0, kTieName1, h, v);
}

static void build_tie(uint8_t which, uint16_t week)
{
    uint16_t h, v;
    g_natWcq.tie = which;
    g_natWcq.tieWeek = (uint8_t)week;
    if (!tie_teams(&h, &v))
        return;
    make_tie_record();
    NatQual_PutTie(&s_tie, h, v);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-wcq] the career's play-off %s: %04X v %04X, week %u (played)\n",
            which == TIE_SEMI ? "semi-final" : "final", (unsigned)h, (unsigned)v, (unsigned)week);
#endif
}

/* Decided -- the coach's ties too: the World Cup drawn and, the coach's team in it, put in the
 * season; the notice. */
static void qualifying_decided(void)
{
#ifdef SWOS_SDL_BUILD
    if (test_switch("SWOS_TEST_WCQ_QUALIFY") && !in_qual())    /* (the rigs: in, whatever it gave) */
        g_natWcq.qual[WCQ_UEFA - 1] = _selTeamNumber;
#endif
    const int32_t in = in_qual();
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-wcq] the career's team %04X %s\n", (unsigned)_selTeamNumber,
            in ? "qualified: the World Cup joins the season" : "did not qualify");
#endif
    _qualifyingStage1PendingFlag0 = (uint16_t)in;
    g_natWcq.memo = (uint8_t)(in ? MEMO_IN : MEMO_OUT);
    if (in && NatComps_FillWorldCup()) {
        NatWcq_PickList();                  /* (the World Cup the season's third: saved with the list) */
        NatQual_IntoSeason(_worldCup2Copy);
    }
}

void NatWcq_TieDecided(uint16_t team1, uint16_t team2, int32_t team2Won)
{
    uint16_t h, v;
    NatRest_TieDecided(team1, team2, team2Won);   /* (the CAF / inter-confederation ties: nat_wcrest.c) */
    if ((g_natWcq.tie != TIE_SEMI && g_natWcq.tie != TIE_FINAL) || !tie_teams(&h, &v) ||
        (uint8_t)_diyCompetitionStart.base.field_2E != COMPID_natWcqPlayoff)
        return;
    if (!((team1 == h && team2 == v) || (team1 == v && team2 == h)))
        return;
    const uint16_t w = team2Won ? team2 : team1;
    const int32_t p = my_path();
    if (g_natWcq.tie == TIE_SEMI) {
        g_natWcq.semiWin[p][g_natWcq.path[p][2] == h] = w;
        g_natWcq.tie = TIE_SEMI_PLAYED;
    } else {
        g_natWcq.qual[WCQ_GROUPS + p] = w;
        g_natWcq.tie = TIE_FINAL_PLAYED;
    }
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-wcq] play-off %s (played): %04X v %04X -> %04X\n",
            g_natWcq.tie == TIE_SEMI_PLAYED ? "semi-final" : "final", (unsigned)h, (unsigned)v, (unsigned)w);
#endif
}

void NatWcq_Step(uint16_t week)
{
    NatRest_Step(week);                     /* (the CAF / inter-confederation ties: nat_wcrest.c) */
    if (!NatWcq_Season())
        return;
    if (g_natWcq.tie == TIE_SEMI_PLAYED) {
        const int32_t p = my_path();
        if (g_natWcq.semiWin[p][0] == _selTeamNumber || g_natWcq.semiWin[p][1] == _selTeamNumber) {
            g_natWcq.memo = MEMO_SEMI;
            build_tie(TIE_FINAL, (uint16_t)(week + 1));
            return;
        }
        g_natWcq.qual[WCQ_GROUPS + p] = NatQual_SimTie(COMPID_natWcqPlayoff, final_home(p),   /* (the */
            final_home(p) == g_natWcq.semiWin[p][0] ? g_natWcq.semiWin[p][1] : g_natWcq.semiWin[p][0],  /* path's */
            0, 0, 2);                                                                           /* final) */
        g_natWcq.tie = TIE_OVER;
        qualifying_decided();
    } else if (g_natWcq.tie == TIE_FINAL_PLAYED) {
        g_natWcq.tie = TIE_OVER;
        qualifying_decided();
    }
}

int32_t NatWcq_InSlot4(void)
{
    if (NatRest_InSlot4())
        return NatRest_InSlot4();
    if (_diyCompetitionPtr != (uint8_t *)&s_tie)
        return 0;
    return g_natWcq.tie == TIE_SEMI || g_natWcq.tie == TIE_FINAL ? 2 : 1;
}

void NatWcq_RestoreSlot(void)
{
    extern CompetitionSlotBuffer _diyCompetitionContextBuf;
    NatRest_RestoreSlot();                  /* (the CAF / inter-confederation ties: nat_wcrest.c) */
    /* any tie the coach played this season: its row stays to the season's end (as nat_qual.c's) */
    if (g_natWcq.tie == TIE_NONE || !NatWcq_Season() ||
        (uint8_t)_diyCompetitionContextBuf.tourn.header.field_2E != COMPID_natWcqPlayoff)
        return;
    make_tie_record();
    _diyCompetitionPtr = (uint8_t *)&s_tie;
    _diyCompetitionTablePtr = (uint32_t *)0;
}

int32_t NatWcq_RoundStringIndex(uint8_t compId)
{
    if (compId == COMPID_natRestPlayoff)
        return NatRest_RoundStringIndex(compId);
    if (compId != COMPID_natWcqPlayoff)
        return -1;
    return g_natWcq.tie == TIE_SEMI || g_natWcq.tie == TIE_SEMI_PLAYED ? 7 : 8;   /* SEMI-FINAL, FINAL */
}

void NatWcq_CareerGroupEnded(void)
{
    NatQualRow own[WCQ_GROUP_MAX];
    NatCupq_CareerLeagueEnded();            /* (or a continental cup's qualifying group: nat_wcrest.c) */
    NatNl_CareerLeagueEnded();              /* (or the Nations League's group) */
    NatCm_CareerLeagueEnded();              /* (or CONMEBOL's league, the coach's: below) */
    NatCaf_CareerLeagueEnded();             /* (or CAF's group: nat_wcrest.c) */
    NatCc_CareerLeagueEnded();              /* (or CONCACAF's) */
    NatAfc_CareerLeagueEnded();             /* (or AFC's) */
    NatOfc_CareerLeagueEnded();             /* (or OFC's) */
    if (!NatWcq_Season() || g_natWcq.done ||
        _currentCompetitionPtr != (uint8_t *)_worldCupQualifyingGroupsTable[g_natWcq.mine])
        return;
    memset(own, 0, sizeof own);
    if (NatQual_ReadOwn(own) != g_natWcq.size[g_natWcq.mine])
        return;
    decide_groups(own);
    decide_paths();
    if (my_path() >= 0) {                   /* the coach's semi-final: the week after this match day */
        g_natWcq.memo = MEMO_PLAYOFF;
        build_tie(TIE_SEMI, (uint16_t)(NatQual_Week() + 1));
        return;
    }
    qualifying_decided();
}

void NatWcq_SeasonEndFlags(void)
{
    NatCm_SeasonEndFlags();
    NatRest_SeasonEndFlags();
    if (!NatWcq_Season() || !g_natWcq.done)
        return;
    if (in_qual())
        _qualifyingStage1PendingFlag0 = 1;
    else if (my_path() >= 0)
        _qualifyingStage2PendingFlag0 = 1;      /* (reached the play-off) */
}

void NatWcq_ShowMemo(void)
{
    static char inA[] = "CONGRATULATIONS! %b HAVE QUALIFIED";
    static char inB[] = "FOR THE WORLD CUP.";
    static char poA[] = "%b GO INTO THE WORLD CUP PLAY-OFFS:";
    static char poB[] = "A SEMI-FINAL AND A FINAL FOR A PLACE.";
    static char smA[] = "%b WON THE PLAY-OFF SEMI-FINAL:";
    static char smB[] = "ONE MORE MATCH FOR A PLACE AT THE WORLD CUP.";
    static char outA[] = "YOU DID NOT QUALIFY FOR THE WORLD CUP.";
    static char outB[] = "YOUR SEASON IS OVER.";
    static char outC[] = "ONLY FRIENDLIES ARE LEFT THIS SEASON.";
    const uint8_t memo = g_natWcq.memo;
    NatCm_ShowMemo();                       /* (CONMEBOL's, the coach's) */
    NatRest_ShowMemo();                     /* (CAF's, the inter-confederation play-off's) */
    g_natWcq.memo = MEMO_NONE;
    if (memo == MEMO_NONE || !NatWcq_Season())
        return;
    switch (memo) {
    case MEMO_IN:      NatQual_Memo(inA, inB); break;
    case MEMO_PLAYOFF: NatQual_Memo(poA, poB); break;
    case MEMO_SEMI:    NatQual_Memo(smA, smB); break;
    default:           NatQual_Memo(outA, NatQual_RowsLeft() ? outC : outB); break;
    }
}

/* ==== CONMEBOL: one league of 10, home and away, over two seasons (include/nat_wcq.h) ==== */

extern uint8_t _southAmericaWorldCupQualificationCopy[];
extern CompetitionSlotBuffer _primaryCompetitionBuf;
extern void Career_LoadCompetitionSlotStateFromBuffer(uint8_t *slot);
extern void Career_StoreCompetitionSlotStateToBuffer(uint8_t *slot);
extern void DIY_SortLeagueTableByStandings(void);
extern CompetitionCup _worldCupQualifyingGroup1;
extern const char _aWorldCupQualif_1[], _aWCQualifier_0[];

NatCmState g_natCm = { 0xFF, 0xFF };

enum { CM_MEMO_NONE, CM_MEMO_HALF, CM_MEMO_IN, CM_MEMO_OUT, CM_MEMO_PO_IN, CM_MEMO_PO_OUT };

void NatCm_Reset(void)
{
    memset(&g_natCm, 0, sizeof g_natCm);
    g_natCm.season1 = g_natCm.season2 = 0xFF;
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

int32_t NatCm_Season(void)
{
    const uint8_t cur = (uint8_t)_currentSeasonShowing;
    return NatComps_On() && _isNationalSelector && g_natCm.coach &&
           (g_natCm.season1 == cur || g_natCm.season2 == cur);
}

/* The 10, best-ranked first. 1 when there are 10. */
static int32_t cm_pick_teams(void)
{
    static NatRankEntry snap[NATRANK_MAX];
    const int32_t n = NatRank_Snapshot(snap);
    int32_t k = 0;
    for (int32_t i = 0; i < n && k < CM_TEAMS; i++)
        if (snap[i].conf == 2 && !snap[i].banned)
            g_natCm.team[k++] = snap[i].team;
    return k == CM_TEAMS;
}

static int32_t cm_index(uint16_t team)
{
    for (int32_t i = 0; i < CM_TEAMS; i++)
        if (g_natCm.team[i] == team)
            return i;
    return -1;
}

static void cm_add(int32_t i, int32_t f, int32_t a)
{
    g_natCm.played[i]++;
    g_natCm.gf[i] = (int16_t)(g_natCm.gf[i] + f);
    g_natCm.ga[i] = (int16_t)(g_natCm.ga[i] + a);
    if (f > a) {
        g_natCm.won[i]++;
        g_natCm.pts[i] = (int16_t)(g_natCm.pts[i] + 3);
    } else if (f == a) {
        g_natCm.drawn[i]++;
        g_natCm.pts[i]++;
    } else
        g_natCm.lost[i]++;
}

/* A half simulated: each pair once. The first at the home of i or j by parity (kept in hosted);
 * the second the other way round. */
static void cm_sim_half(int32_t half)
{
    for (int32_t i = 0; i < CM_TEAMS; i++)
        for (int32_t j = i + 1; j < CM_TEAMS; j++) {
            int32_t h = (i + j) & 1 ? i : j;
            if (half == 2) {
                if (g_natCm.hosted[i] & (1u << j))
                    h = j;
                else if (g_natCm.hosted[j] & (1u << i))
                    h = i;
                else
                    h = h == i ? j : i;
            } else
                g_natCm.hosted[h] |= (uint16_t)(1u << (h == i ? j : i));
            const int32_t v = h == i ? j : i;
            int32_t gh, gv;
            NatQual_SimMatch(g_natCm.team[h], g_natCm.team[v], &gh, &gv);
            NatRank_Result(COMPID_southAmericaWorldCupQualification, g_natCm.team[h], g_natCm.team[v],
                           (uint16_t)gh, (uint16_t)gv, 0, 0, 0);
            cm_add(h, gh, gv);
            cm_add(v, gv, gh);
        }
    g_natCm.halves = (uint8_t)half;
}

static void cm_table(NatQualRow *r)
{
    for (int32_t i = 0; i < CM_TEAMS; i++) {
        r[i].team = g_natCm.team[i];
        r[i].played = g_natCm.played[i];
        r[i].pts = g_natCm.pts[i];
        r[i].gf = g_natCm.gf[i];
        r[i].ga = g_natCm.ga[i];
    }
    sort_rows(r, CM_TEAMS);
}

static void cm_log(const char *what)
{
#ifdef SWOS_SDL_BUILD
    NatQualRow r[CM_TEAMS];
    cm_table(r);
    fprintf(stderr, "[nat-wcq] CONMEBOL %s:", what);
    for (int32_t i = 0; i < CM_TEAMS; i++)
        fprintf(stderr, " %04X %dpts %d-%d (%d)", (unsigned)r[i].team, (int)r[i].pts, (int)r[i].gf, (int)r[i].ga,
                (int)r[i].played);
    fprintf(stderr, "\n");
#else
    (void)what;
#endif
}

/* The 6 and the 7th from the table. */
static void cm_decide(void)
{
    NatQualRow r[CM_TEAMS];
    cm_table(r);
#ifdef SWOS_SDL_BUILD
    {   /* SWOS_TEST_CM_PLACE=<n> (the rigs): the coach's team placed n-th */
        const char *e = getenv("SWOS_TEST_CM_PLACE");
        const int32_t at = e ? atoi(e) - 1 : -1;
        if (at >= 0 && at < CM_TEAMS)
            for (int32_t i = 0; i < CM_TEAMS; i++)
                if (r[i].team == _selTeamNumber && i != at) {
                    const NatQualRow x = r[i];
                    r[i] = r[at];
                    r[at] = x;
                    break;
                }
    }
#endif
    for (int32_t i = 0; i < CM_DIRECT; i++)
        g_natCm.qual[i] = r[i].team;
    g_natCm.playoff = r[CM_DIRECT].team;
    g_natCm.done = 1;
    cm_log("decided");
}

int32_t NatCm_Qualified(uint16_t *six, uint16_t *seventh)
{
    if (!g_natCm.done || g_natCm.season2 != (uint8_t)_currentSeasonShowing)
        return 0;
    memcpy(six, g_natCm.qual, sizeof g_natCm.qual);
    *seventh = g_natCm.playoff;
    return CM_DIRECT;
}

/* The coach's record: the SOUTH AMERICA qualification copy rewritten as a league of the 10 (a
 * WORLD CUP QUALIFYING GROUP's layout: type 0, byte 10 its meetings, byte 13 its teams, byte 14
 * the places marked as through), the coach first. */
static void cm_make_record(int32_t meetings)
{
    CompetitionCup *rec = (CompetitionCup *)_southAmericaWorldCupQualificationCopy;
    int32_t w = 1;
    *rec = _worldCupQualifyingGroup1;
    rec->header.comp.compId = (uint8_t)COMPID_southAmericaWorldCupQualification;
    rec->header.comp.teamNumber = 82;
    rec->header.teams = (int8_t)meetings;               /* (byte 10: CompLeagueHeader.rounds) */
    rec->header.roundStringBase = CM_TEAMS;             /* (divisions[0].teams) */
    rec->roundRuleFlags[0] = CM_DIRECT;                 /* (divisions[0].promoted) */
    rec->name[0] = (char *)_aWorldCupQualif_1;
    rec->name[1] = (char *)_aWCQualifier_0;
    memset(rec->teamSeedList, 0, sizeof rec->teamSeedList);
    BE_WRITE_U16(&rec->teamSeedList[0], _selTeamNumber);
    for (int32_t i = 0; i < CM_TEAMS; i++)
        if (g_natCm.team[i] != _selTeamNumber)
            BE_WRITE_U16(&rec->teamSeedList[w++], g_natCm.team[i]);
}

void NatCm_SeasonStart(void)
{
    const int32_t step = NatComps_Step();
    const uint8_t cur = (uint8_t)_currentSeasonShowing;
    const int32_t coach = _isNationalSelector && team_conf(_selTeamNumber) == 2;
    if (step == 2) {
        NatCm_Reset();
        if (!cm_pick_teams())
            return;
        g_natCm.season1 = cur;
        if (coach && cm_index(_selTeamNumber) >= 0) {
            g_natCm.coach = 1;
            cm_make_record(1);
#ifdef SWOS_SDL_BUILD
            fprintf(stderr, "[nat-wcq] CONMEBOL World Cup %u qualifying, first half: the career's team plays it\n",
                    (unsigned)(World_SeasonYear(_seasonPlaying) + 2));
#endif
            return;
        }
        cm_sim_half(1);
        cm_log("first half (simulated)");
    } else if (step == 3) {
        const int32_t first = g_natCm.season1 != 0xFF && g_natCm.halves == 1 && (uint8_t)(g_natCm.season1 + 1) == cur;
        if (!first) {
            NatCm_Reset();
            if (!cm_pick_teams())
                return;
        }
        g_natCm.season2 = cur;
        g_natCm.coach = 0;
        if (coach && cm_index(_selTeamNumber) >= 0) {
            g_natCm.coach = 1;
            cm_make_record(first ? 1 : 2);
#ifdef SWOS_SDL_BUILD
            fprintf(stderr, "[nat-wcq] CONMEBOL World Cup %u qualifying, %s: the career's team plays it\n",
                    (unsigned)(World_SeasonYear(_seasonPlaying) + 1), first ? "second half" : "home and away");
#endif
            return;
        }
        if (!first)
            cm_sim_half(1);
        cm_sim_half(2);
        cm_decide();
    }
}

void NatCm_PickList(void)
{
    _careerCupPickList[0] = (void *)_southAmericaWorldCupQualificationCopy;
    _careerCupPickList[1] = (void *)(uintptr_t)-2;
    _careerCupPickList[2] = (void *)_friendlyCopy;
    if (g_natCm.done && g_natCm.inWc && g_natCm.season2 == (uint8_t)_currentSeasonShowing) {
        _careerCupPickList[3] = (void *)_worldCup2Copy;
        _careerCupPickList[4] = (void *)(uintptr_t)-1;
        return;
    }
    _careerCupPickList[3] = (void *)(uintptr_t)-1;
    _careerCupPickList[4] = 0;
}

/* Its meetings this season: once each half; both in a World Cup season with no first half. */
static int32_t cm_meetings(void)
{
    const uint8_t cur = (uint8_t)_currentSeasonShowing;
    if (g_natCm.season1 == cur)
        return 1;
    return g_natCm.season1 != 0xFF && (uint8_t)(g_natCm.season1 + 1) == g_natCm.season2 ? 1 : 2;
}

void NatCm_RestoreRecord(void)
{
    if (NatCm_Season())
        cm_make_record(cm_meetings());
}

/* The coach's league table (the working buffer), every row's stats. */
static int32_t cm_read_own(int32_t write)
{
    DIYCompetitionEx *ex = &_diyCompetitionStart;
    const int32_t n = (uint16_t)ex->base.numTeams;
    int32_t seen = 0;
    if (n != CM_TEAMS)
        return 0;
    for (int32_t k = 0; k < n; k++) {
        DIYTeamStats *st = (DIYTeamStats *)((uint8_t *)&ex->base + ex->matchData.league.teamEntryOffsets[k] +
                                            DIY_STANDINGS_OFFSET);
        const TeamFileEx *t = (const TeamFileEx *)diy_resolve_team(st->teamSelOffset);
        const int32_t i = t ? cm_index(PACK_BE_U16(t->team.countryNumber, t->team.teamOrdinal)) : -1;
        if (i < 0)
            continue;
        if (write) {                        /* the first half's into the table */
            st->gamesPlayed = (uint16_t)g_natCm.played[i];
            st->wins = (uint16_t)g_natCm.won[i];
            st->draws = (uint16_t)g_natCm.drawn[i];
            st->losses = (uint16_t)g_natCm.lost[i];
            st->goalsFor = (uint16_t)g_natCm.gf[i];
            st->goalsAgainst = (uint16_t)g_natCm.ga[i];
            st->points = (uint16_t)g_natCm.pts[i];
        } else {
            g_natCm.played[i] = (int16_t)st->gamesPlayed;
            g_natCm.won[i] = (int16_t)st->wins;
            g_natCm.drawn[i] = (int16_t)st->draws;
            g_natCm.lost[i] = (int16_t)st->losses;
            g_natCm.gf[i] = (int16_t)st->goalsFor;
            g_natCm.ga[i] = (int16_t)st->goalsAgainst;
            g_natCm.pts[i] = (int16_t)st->points;
        }
        seen++;
    }
    return seen == CM_TEAMS;
}

void NatCm_SlotZeroSet(const uint8_t *comp)
{
    if (comp != _southAmericaWorldCupQualificationCopy || !NatCm_Season() ||
        g_natCm.season2 != (uint8_t)_currentSeasonShowing || g_natCm.halves != 1)
        return;
    Career_LoadCompetitionSlotStateFromBuffer((uint8_t *)&_primaryCompetitionBuf);
    if (cm_read_own(1)) {               /* (its teams resolve through the selection slot 0 just set) */
        DIY_SortLeagueTableByStandings();
        Career_StoreCompetitionSlotStateToBuffer((uint8_t *)&_primaryCompetitionBuf);
        cm_log("second half starts from");
    }
}

void NatCm_CareerLeagueEnded(void)
{
    const uint8_t cur = (uint8_t)_currentSeasonShowing;
    if (!NatCm_Season() || g_natCm.done || _currentCompetitionPtr != _southAmericaWorldCupQualificationCopy)
        return;
    if (!cm_read_own(0))
        return;
    if (cur == g_natCm.season1 && cur != g_natCm.season2) {
        g_natCm.halves = 1;
        g_natCm.memo = CM_MEMO_HALF;
        cm_log("first half (played)");
        return;
    }
    g_natCm.halves = 2;
    cm_decide();
    if (g_natCm.playoff == _selTeamNumber) {    /* the 7th: the inter-confederation play-off, played */
        NatIc_Enter();
        return;
    }
    {
        const int32_t in = NatComps_FillWorldCup();
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-wcq] the career's team %04X %s\n", (unsigned)_selTeamNumber,
                in ? "qualified: the World Cup joins the season" : "did not qualify");
#endif
        g_natCm.inWc = (uint8_t)in;
        _qualifyingStage1PendingFlag0 = (uint16_t)in;
        g_natCm.memo = (uint8_t)(g_natCm.playoff == _selTeamNumber ? (in ? CM_MEMO_PO_IN : CM_MEMO_PO_OUT)
                                                                 : (in ? CM_MEMO_IN : CM_MEMO_OUT));
        if (in) {
            NatCm_PickList();               /* (the World Cup the season's third: saved with the list) */
            NatQual_IntoSeason(_worldCup2Copy);
        }
    }
}

void NatCm_SeasonEndFlags(void)
{
    if (!NatCm_Season() || !g_natCm.done || g_natCm.season2 != (uint8_t)_currentSeasonShowing)
        return;
    if (g_natCm.inWc)
        _qualifyingStage1PendingFlag0 = 1;
    else if (g_natCm.playoff == _selTeamNumber)
        _qualifyingStage2PendingFlag0 = 1;      /* (reached the inter-confederation play-off) */
}

void NatCm_ShowMemo(void)
{
    static char hA[] = "HALF OF THE WORLD CUP QUALIFYING IS PLAYED:";
    static char hB[] = "THE RETURN MATCHES COME NEXT SEASON.";
    static char inA[] = "CONGRATULATIONS! %b HAVE QUALIFIED";
    static char inB[] = "FOR THE WORLD CUP.";
    static char piA[] = "SEVENTH PLACE: %b QUALIFIED THROUGH";
    static char piB[] = "THE INTER-CONFEDERATION PLAY-OFF.";
    static char poA[] = "SEVENTH PLACE: %b LOST OUT IN THE";
    static char poB[] = "INTER-CONFEDERATION PLAY-OFF.";
    static char outA[] = "YOU DID NOT QUALIFY FOR THE WORLD CUP.";
    static char outB[] = "YOUR SEASON IS OVER.";
    static char outC[] = "ONLY FRIENDLIES ARE LEFT THIS SEASON.";
    const uint8_t memo = g_natCm.memo;
    g_natCm.memo = CM_MEMO_NONE;
    if (memo == CM_MEMO_NONE || !NatCm_Season())
        return;
    switch (memo) {
    case CM_MEMO_HALF:   NatQual_Memo(hA, hB); break;
    case CM_MEMO_IN:     NatQual_Memo(inA, inB); break;
    case CM_MEMO_PO_IN:  NatQual_Memo(piA, piB); break;
    case CM_MEMO_PO_OUT: NatQual_Memo(poA, poB); break;
    default:             NatQual_Memo(outA, NatQual_RowsLeft() ? outC : outB); break;
    }
}
