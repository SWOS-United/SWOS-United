/*
 * nat_qual.c -- World 2026-27's Euro qualifying (include/nat_qual.h; the owner's spec, phase 4).
 *
 * The draw: the UEFA teams best-ranked first, in pots of 10 -- one of each pot a group, the last
 * pot's 3 into 3 groups, which then have 6 (53 teams: 7 groups of 5, 3 of 6, as UEFA's own). The
 * coach's group is always one of 6: the game's league engine plays even groups only (the original
 * drew none odd either: setupWorldCupQualifyingGroups' d5). Its record is an E.C. QUALIFYING GROUP
 * (one of the first 8: the labels are arbitrary, the game has 8 named), played home and away.
 *
 * When it ends the other groups are played unseen -- each match by FIFA's expected result
 * (NatRank_Expected, the home side 100 points up): goals from 6 tries each, so a strong side
 * scores 2-3, a weak one under 1 -- and the ranking moves for every match (a qualifier's weight).
 * Places by points, goal difference, goals, then ranking. The best thirds are compared by points,
 * goal difference and goals A GAME (groups of 5 and 6 alike; UEFA drops the matches against the
 * sixth instead). The 8 best play 4 single ties, the best against the worst, at the better's home;
 * a draw is decided on penalties by the expected result. The coach's own tie is PLAYED: a single
 * match with extra time and penalties in slot 4 (as ic2026.c's), the week after the group's last
 * match; the Euro joins the season once it is decided (NatQual_Step).
 *
 * The hub then says how it went, once, as a memo from the president (NatQual_ShowMemo): qualified,
 * the play-off to play, or out (the season over, or only friendlies left).
 */
#include "nat_qual.h"

#include "comp_identity.h"
#include "diy_competition.h"
#include "endian_helpers.h"
#include "game_types.h"
#include "nat_comps.h"
#include "nat_rank.h"
#include "random.h"
#include "world.h"
#include "career_teams.h"   /* AppendTeamsToSelectionFromTmdOrTeamFile */

#include <string.h>
#ifdef SWOS_SDL_BUILD
#include <stdio.h>
#include <stdlib.h>
#endif

extern uint16_t _selTeamNumber;
extern uint16_t _isNationalSelector;
extern uint16_t _currentSeasonShowing;
extern uint8_t  _seasonPlaying;
extern uint16_t _qualifyingStage1PendingFlag1, _qualifyingStage2PendingFlag1;
extern Competition *_ecQualifyingGroupsTable[8];
extern uint8_t  _friendlyCopy[];
extern uint8_t  _europeanChampionships2Copy[];
extern void    *_careerCupPickList[];
extern uint8_t *_currentCompetitionPtr;
extern uint8_t *_careerCompetitionSlotPtrTable[];
extern DIYCompetitionEx _diyCompetitionStart;
extern CompetitionSlotBuffer _primaryCompetitionBuf;
extern CompetitionSlotBuffer _tertiaryCompetitionContextBuf;
extern uint8_t *GetCurrentSeasonPointer(void);
extern void Career_SetCurrentCompetitionSlot(uint8_t *comp, uint16_t slot, uint16_t divisionIndex,
                                             uint16_t hasSelectedTeams);
extern void Career_LoadCompetitionSlotStateFromBuffer(uint8_t *slot);
extern void Career_StoreCompetitionSlotStateToBuffer(uint8_t *slot);
extern void Career_RetireSlotCalendarEntries(uint8_t slot);
extern void DIY_BuildTeamSelectionPointerCache(void);
extern void DIY_UpdateCompetitionProgressOrAdvanceSlot(uint8_t *blk);
extern CompetitionSlotBuffer _diyCompetitionContextBuf;
extern uint8_t *_diyCompetitionPtr;
extern uint32_t *_diyCompetitionTablePtr;
extern uint16_t _competitionSlotUpdatedFlag;
extern Playoffs _div1Playoffs;

NatQualState g_natQual = { 0xFF };

/* (shared with nat_wcq.c, the World Cup's qualifying: nat_qual.h) */
#define below     NatQual_Below
#define shuffle   NatQual_Shuffle
#define sim_match NatQual_SimMatch
#define read_own  NatQual_ReadOwn
#define rows_left NatQual_RowsLeft

enum { kHome = 10000 };                     /* the home side's edge, hundredths of a ranking point */

void NatQual_Reset(void)
{
    memset(&g_natQual, 0, sizeof g_natQual);
    g_natQual.season = 0xFF;
}

int32_t NatQual_EuroSeason(void)
{
    return NatComps_On() && _isNationalSelector && g_natQual.season == (uint8_t)_currentSeasonShowing &&
           (uint8_t)(_selTeamNumber >> 8) == 80;
}

uint32_t below(uint32_t n)           /* 0..n-1 by the game's generator (Rand2: 0..255) */
{
    return ((uint32_t)Rand2() * n) >> 8;
}

void shuffle(uint16_t *a, int32_t n)
{
    for (int32_t i = n - 1; i > 0; i--) {
        const int32_t j = (int32_t)below((uint32_t)(i + 1));
        const uint16_t x = a[i];
        a[i] = a[j];
        a[j] = x;
    }
}

/* ---- the draw ---- */

int32_t NatQual_DrawEuro(void)
{
    static NatRankEntry snap[NATRANK_MAX];
    uint16_t uefa[NATQ_GROUPS * NATQ_GROUP_MAX];
    int32_t nu = 0, me = -1;
    const int32_t n = NatRank_Snapshot(snap);

    NatQual_Reset();
    for (int32_t i = 0; i < n; i++)
        if (snap[i].conf == 0 && !snap[i].banned) {
            if (nu == NATQ_GROUPS * NATQ_GROUP_MAX)
                return 0;
            if (snap[i].team == _selTeamNumber)
                me = nu;
            uefa[nu++] = snap[i].team;
        }
    if (me < 0 || nu < 4 * NATQ_GROUPS)
        return 0;

    const int32_t base = nu / NATQ_GROUPS, extra = nu % NATQ_GROUPS;
    int32_t mine = -1;
    for (int32_t p = 0; p < base; p++) {    /* the full pots: one of each a group */
        uint16_t pot[NATQ_GROUPS];
        memcpy(pot, &uefa[p * NATQ_GROUPS], sizeof pot);
        shuffle(pot, NATQ_GROUPS);
        for (int32_t g = 0; g < NATQ_GROUPS; g++) {
            g_natQual.team[g][p] = pot[g];
            if (pot[g] == _selTeamNumber)
                mine = g;
        }
    }
    for (int32_t g = 0; g < NATQ_GROUPS; g++)
        g_natQual.size[g] = (uint8_t)base;
    if (extra) {                            /* the last pot: `extra` groups get one more */
        uint8_t chosen[NATQ_GROUPS];
        uint16_t pot[NATQ_GROUPS];
        int32_t k = 0;
        memset(chosen, 0, sizeof chosen);
        memcpy(pot, &uefa[base * NATQ_GROUPS], (uint32_t)extra * sizeof pot[0]);
        if (mine >= 0) {                    /* (the coach's group even: the league engine's) */
            if (base & 1) {
                chosen[mine] = 1;
                k = 1;
            } else
                chosen[mine] = 2;           /* (kept out) */
        } else if (!(base & 1))
            return 0;                       /* (the coach in the last pot of an even base: odd) */
        while (k < extra) {
            const int32_t g = (int32_t)below(NATQ_GROUPS);
            if (!chosen[g]) {
                chosen[g] = 1;
                k++;
            }
        }
        shuffle(pot, extra);
        k = 0;
        for (int32_t g = 0; g < NATQ_GROUPS; g++)
            if (chosen[g] == 1) {
                g_natQual.team[g][base] = pot[k];
                g_natQual.size[g] = (uint8_t)(base + 1);
                if (pot[k] == _selTeamNumber)
                    mine = g;
                k++;
            }
    }
    if (mine < 0 || (g_natQual.size[mine] & 1) || g_natQual.size[mine] > NATQ_GROUP_MAX)
        return 0;
    if (mine >= 8) {                        /* (a record of the 8 the game names: groups 9-10 swap) */
        const int32_t o = (int32_t)below(8);
        uint16_t t[NATQ_GROUP_MAX];
        const uint8_t s = g_natQual.size[o];
        memcpy(t, g_natQual.team[o], sizeof t);
        memcpy(g_natQual.team[o], g_natQual.team[mine], sizeof t);
        memcpy(g_natQual.team[mine], t, sizeof t);
        g_natQual.size[o] = g_natQual.size[mine];
        g_natQual.size[mine] = s;
        mine = o;
    }
    g_natQual.mine = (uint8_t)mine;
    g_natQual.season = (uint8_t)_currentSeasonShowing;

    /* the coach's group: the record's team count (a type-0 group record's byte 13, the cup layout's
     * roundStringBase -- as setupWorldCupQualifyingGroups writes group 8's) and its list, the coach
     * first as the game's own draw puts it */
    CompetitionCup *rec = (CompetitionCup *)_ecQualifyingGroupsTable[mine];
    int32_t w = 1;
    rec->header.roundStringBase = (int8_t)g_natQual.size[mine];
    BE_WRITE_U16(&rec->teamSeedList[0], _selTeamNumber);
    for (int32_t i = 0; i < g_natQual.size[mine]; i++)
        if (g_natQual.team[mine][i] != _selTeamNumber)
            BE_WRITE_U16(&rec->teamSeedList[w++], g_natQual.team[mine][i]);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-qual] Euro %u qualifying: %d UEFA teams in %d groups, the career's %d (%d teams)\n",
            (unsigned)(World_SeasonYear(_seasonPlaying) + 1), (int)nu, NATQ_GROUPS,
            mine + 1, (int)g_natQual.size[mine]);
    for (int32_t g = 0; g < NATQ_GROUPS; g++) {
        fprintf(stderr, "[nat-qual]   group %d:", g + 1);
        for (int32_t i = 0; i < g_natQual.size[g]; i++)
            fprintf(stderr, " %04X", (unsigned)g_natQual.team[g][i]);
        fprintf(stderr, "\n");
    }
#endif
    return 1;
}

static int32_t in_euro(void)
{
    for (int32_t i = 0; i < NATQ_EURO; i++)
        if (g_natQual.euro[i] == _selTeamNumber)
            return 1;
    return 0;
}

void NatQual_PickList(void)
{
    _careerCupPickList[0] = (void *)_ecQualifyingGroupsTable[g_natQual.mine];
    _careerCupPickList[1] = (void *)(uintptr_t)-2;
    _careerCupPickList[2] = (void *)_friendlyCopy;
    if (g_natQual.done && in_euro()) {
        _careerCupPickList[3] = (void *)_europeanChampionships2Copy;
        _careerCupPickList[4] = (void *)(uintptr_t)-1;
    } else {
        _careerCupPickList[3] = (void *)(uintptr_t)-1;
        _careerCupPickList[4] = 0;
    }
}

/* ---- the other groups, the thirds, the play-off ---- */

typedef NatQualRow Row;

void sim_match(uint16_t home, uint16_t away, int32_t *gh, int32_t *ga)
{
    NatQual_SimMatchEdge(home, away, kHome, gh, ga);
}

/* The same with the home side's edge given (0: a neutral venue). */
void NatQual_SimMatchEdge(uint16_t home, uint16_t away, int32_t edge, int32_t *gh, int32_t *ga)
{
    const int32_t we = NatRank_Expected(NatRank_Points(home) - NatRank_Points(away) + edge);
    const uint32_t lh = 400 + 22 * (uint32_t)we / 100, la = 400 + 22 * (uint32_t)(10000 - we) / 100;
    const uint32_t ph = lh * 256 / 6000, pa = la * 256 / 6000;    /* (goals: 6 tries of lambda/6) */
    *gh = *ga = 0;
    for (int32_t t = 0; t < 6; t++) {
        *gh += Rand2() < ph;
        *ga += Rand2() < pa;
    }
}

static void add(Row *r, int32_t gf, int32_t ga)
{
    r->played++;
    r->gf = (int16_t)(r->gf + gf);
    r->ga = (int16_t)(r->ga + ga);
    r->pts = (int16_t)(r->pts + (gf > ga ? 3 : gf == ga ? 1 : 0));
}

static int32_t better(const Row *a, const Row *b)     /* a placed above b */
{
    if (a->pts != b->pts)
        return a->pts > b->pts;
    if (a->gf - a->ga != b->gf - b->ga)
        return a->gf - a->ga > b->gf - b->ga;
    if (a->gf != b->gf)
        return a->gf > b->gf;
    return NatRank_Points(a->team) > NatRank_Points(b->team);
}

static void sort_rows(Row *r, int32_t n)
{
    for (int32_t i = 1; i < n; i++)
        for (int32_t j = i; j > 0 && better(&r[j], &r[j - 1]); j--) {
            const Row x = r[j];
            r[j] = r[j - 1];
            r[j - 1] = x;
        }
}

/* The coach's group as its league ended: the DIY competition's table, by place (world_playoff.c
 * read_table's way). */
int32_t read_own(Row *out)
{
    DIYCompetitionEx *ex = &_diyCompetitionStart;
    const int32_t n = (uint16_t)ex->base.numTeams;
    for (int32_t k = 0; k < n && k < NATQ_GROUP_MAX; k++) {
        const DIYTeamStats *st = (const DIYTeamStats *)((uint8_t *)&ex->base +
                                 ex->matchData.league.teamEntryOffsets[k] + DIY_STANDINGS_OFFSET);
        const TeamFileEx *t = (const TeamFileEx *)diy_resolve_team(st->teamSelOffset);
        out[k].team = PACK_BE_U16(t->team.countryNumber, t->team.teamOrdinal);
        out[k].played = (int16_t)st->gamesPlayed;
        out[k].pts = (int16_t)st->points;
        out[k].gf = (int16_t)st->goalsFor;
        out[k].ga = (int16_t)st->goalsAgainst;
    }
    return n < NATQ_GROUP_MAX ? n : NATQ_GROUP_MAX;
}

/* A third's record a game, x1000: points, goal difference, goals (groups of 5 and 6 alike). */
static int32_t third_better(const Row *a, const Row *b)
{
    const int32_t pa = a->pts * 1000 / a->played, pb = b->pts * 1000 / b->played;
    const int32_t da = (a->gf - a->ga) * 1000 / a->played, db = (b->gf - b->ga) * 1000 / b->played;
    const int32_t fa = a->gf * 1000 / a->played, fb = b->gf * 1000 / b->played;
    if (pa != pb)
        return pa > pb;
    if (da != db)
        return da > db;
    if (fa != fb)
        return fa > fb;
    return NatRank_Points(a->team) > NatRank_Points(b->team);
}

/* A finals record (the Euro, the World Cup) put in the season's third slot, the current slot's
 * state kept (the pick list: the caller's, first). */
void NatQual_IntoSeason(uint8_t *rec)
{
    const uint16_t a = _tertiaryCompetitionContextBuf.tourn.header.slotStateA;
    const uint16_t b = _tertiaryCompetitionContextBuf.tourn.header.slotStateB;
    const uint16_t c = _tertiaryCompetitionContextBuf.tourn.header.slotStateC;
    Career_SetCurrentCompetitionSlot(rec, 2, 0, 0);
    ((SeasonInformations *)GetCurrentSeasonPointer())->strPtr2 =
        ((DIYCompetition *)_careerCompetitionSlotPtrTable[2])->namePtr;
    _tertiaryCompetitionContextBuf.tourn.header.slotStateC = c;
    _tertiaryCompetitionContextBuf.tourn.header.slotStateB = b;
    _tertiaryCompetitionContextBuf.tourn.header.slotStateA = a;
    Career_LoadCompetitionSlotStateFromBuffer((uint8_t *)&_primaryCompetitionBuf);  /* (as it was) */
}

/* A record put in slot 1 or 2 mid-season (a group after a won preliminary round, a second group),
 * the slot's earlier rows kept by name; the current slot's state kept (the pick list: the
 * caller's, first). */
void NatQual_IntoSlot(uint8_t *rec, uint16_t slot)
{
    extern CompetitionSlotBuffer _competitionContextBuf;
    extern void Career_RetireSlotCalendarEntries(uint8_t slot);
    CompetitionSlotBuffer *buf = slot == 1 ? &_competitionContextBuf : &_tertiaryCompetitionContextBuf;
    const uint16_t a = buf->tourn.header.slotStateA, b = buf->tourn.header.slotStateB,
                   c = buf->tourn.header.slotStateC;
    Career_RetireSlotCalendarEntries((uint8_t)slot);
    Career_SetCurrentCompetitionSlot(rec, slot, 0, 0);
    if (slot == 1)
        ((SeasonInformations *)GetCurrentSeasonPointer())->strPtr1 =
            ((DIYCompetition *)_careerCompetitionSlotPtrTable[1])->namePtr;
    else
        ((SeasonInformations *)GetCurrentSeasonPointer())->strPtr2 =
            ((DIYCompetition *)_careerCompetitionSlotPtrTable[2])->namePtr;
    buf->tourn.header.slotStateC = c;
    buf->tourn.header.slotStateB = b;
    buf->tourn.header.slotStateA = a;
    Career_LoadCompetitionSlotStateFromBuffer((uint8_t *)&_primaryCompetitionBuf);  /* (as it was) */
}

void NatQual_MakeTie2(CompetitionCup *rec, uint8_t compId, uint16_t week, char *name0, char *name1,
                      uint16_t home, uint16_t away)
{
    NatQual_MakeTie(rec, compId, week, name0, name1, home, away);
    rec->header.comp.endMonth = (int8_t)(week + 2);
    rec->roundRuleFlags[0] = (int8_t)0x94;     /* (two legs, extra time, penalties: uefa_coef.c's) */
}

static void euro_into_season(void)
{
    NatQual_PickList();                     /* (the Euro the season's third: saved with the list) */
    NatQual_IntoSeason(_europeanChampionships2Copy);
}

/* ---- the notices ---- */

enum { MEMO_NONE, MEMO_IN, MEMO_OUT, MEMO_PLAYOFF };

/* Calendar rows left after the current one: none -- the season is over for the coach. */
int32_t rows_left(void)
{
    extern uint16_t _teamSelectionKeyCacheCount, _teamSelectionKeyCacheIndex;
    return _teamSelectionKeyCacheIndex + 1 < _teamSelectionKeyCacheCount;
}

/* A memo from the president, alone (no chairman scene): two lines, %b the coach's team. */
void NatQual_Memo(char *l1, char *l2)
{
    extern void *_clubMessagesTable[];
    extern volatile uint16_t _currentMessage;
    extern uintptr_t _plNameForMessage[];
    extern void ShowMenu(uint8_t *packedMenu);
    extern uint8_t _chairmanMemosMenu[];
    extern TeamFileEx _careerTeam;
    void *t0 = _clubMessagesTable[0], *t1 = _clubMessagesTable[1];
    const uintptr_t name = _plNameForMessage[0];
    const uint16_t msg = _currentMessage;
    _clubMessagesTable[0] = l1;             /* message 1's two lines ours for this one memo (as */
    _clubMessagesTable[1] = l2;             /*  world_finance.c's ffp_memo) */
    _plNameForMessage[0] = (uintptr_t)_careerTeam.team.teamName;
    _currentMessage = 1;
    ShowMenu(_chairmanMemosMenu);           /* the memo alone: not ShowChairmanMessage, which plays
                                             * the PC chairman's scene first (the owner, 2026-11-30) */
    _clubMessagesTable[0] = t0;
    _clubMessagesTable[1] = t1;
    _plNameForMessage[0] = name;
    _currentMessage = msg;
}

void NatQual_ShowMemo(void)
{
    static char inA[] = "CONGRATULATIONS! %b HAVE QUALIFIED";
    static char inB[] = "FOR THE EUROPEAN CHAMPIONSHIPS.";
    static char poA[] = "%b FINISHED AMONG THE BEST THIRDS:";
    static char poB[] = "ONE PLAY-OFF MATCH FOR A PLACE AT THE EURO.";
    static char outA[] = "YOU DID NOT QUALIFY FOR THE EUROS.";
    static char outB[] = "YOUR SEASON IS OVER.";
    static char outC[] = "ONLY FRIENDLIES ARE LEFT THIS SEASON.";
    const uint8_t memo = g_natQual.memo;
    g_natQual.memo = MEMO_NONE;
    if (memo == MEMO_NONE || !NatQual_EuroSeason())
        return;
    char *l1, *l2;
    switch (memo) {
    case MEMO_IN:      l1 = inA;  l2 = inB; break;
    case MEMO_PLAYOFF: l1 = poA;  l2 = poB; break;
    default:           l1 = outA; l2 = rows_left() ? outC : outB; break;
    }
    NatQual_Memo(l1, l2);
}

/* ---- the coach's play-off tie (slot 4, as ic2026.c's) ---- */

static CompetitionCup s_tie;
static char kTieName0[] = "E.C. QUALIFYING PLAY-OFF", kTieName1[] = "E.C. PLAY-OFF";

static int32_t my_tie(void)                 /* the coach's tie, 0..3; -1 not in the play-off */
{
    for (int32_t t = 0; t < NATQ_THIRDS / 2; t++)
        if (g_natQual.playoff[2 * t] == _selTeamNumber || g_natQual.playoff[2 * t + 1] == _selTeamNumber)
            return t;
    return -1;
}

/* A single tie's record (one match, extra time, penalties: roundRuleFlags 0x14), home side first,
 * in week `week` -- as ic2026.c's, from the first division's play-off record. */
void NatQual_MakeTie(CompetitionCup *rec, uint8_t compId, uint16_t week, char *name0, char *name1,
                     uint16_t home, uint16_t away)
{
    uint8_t *z = (uint8_t *)rec;
    for (uint32_t i = 0; i < sizeof *rec; i++)
        z[i] = 0;
    rec->header.comp = _div1Playoffs.comp;
    rec->header.comp.compId = compId;
    rec->header.comp.teamNumber = -1;
    rec->header.comp.isPlayoff = 0;
    rec->header.comp.reserved1 = 15;
    rec->header.comp.reserved2 = 21;
    rec->header.comp.seedReorderFlag = 1;
    rec->header.comp.beginMonth = (int8_t)week;
    rec->header.comp.endMonth = (int8_t)week;
    rec->header.teams = 2;
    rec->header.awayGoalsMode = 0;
    rec->header.subsAndPointsForWin = _div1Playoffs.subsAndMaxSubs;
    rec->header.roundStringBase = 1;
    rec->roundRuleFlags[0] = (int8_t)0x14;
    rec->name[0] = name0;
    rec->name[1] = name1;
    rec->teamSeedList[0].countryNumber = (uint8_t)(home >> 8);
    rec->teamSeedList[0].teamOrdinal = (uint8_t)home;
    rec->teamSeedList[1].countryNumber = (uint8_t)(away >> 8);
    rec->teamSeedList[1].teamOrdinal = (uint8_t)away;
}

/* That record put in the season's fifth slot (slot 4) and its calendar, the current slot kept. */
void NatQual_PutTie(CompetitionCup *rec, uint16_t home, uint16_t away)
{
    _diyCompetitionTablePtr = (uint32_t *)0;
    Career_RetireSlotCalendarEntries(4);
    Career_SetCurrentCompetitionSlot((uint8_t *)rec, 4, 0, 0);
    {
        uint8_t *ctx = (uint8_t *)&_diyCompetitionContextBuf;
        uint16_t ids[2];
        BE_WRITE_U16(&ids[0], home);
        BE_WRITE_U16(&ids[1], away);
        AppendTeamsToSelectionFromTmdOrTeamFile(((DIYCompetitionEx *)ctx)->cupTeamIds, ids, 2);
        Career_LoadCompetitionSlotStateFromBuffer(ctx);
        DIY_BuildTeamSelectionPointerCache();
        DIY_UpdateCompetitionProgressOrAdvanceSlot((uint8_t *)&_diyCompetitionStart);
        Career_StoreCompetitionSlotStateToBuffer(ctx);
        _competitionSlotUpdatedFlag = 1;
        _diyCompetitionContextBuf.tourn.header.slotStateA = _primaryCompetitionBuf.tourn.header.slotStateA;
        _diyCompetitionContextBuf.tourn.header.slotStateB = _primaryCompetitionBuf.tourn.header.slotStateB;
        _diyCompetitionContextBuf.tourn.header.slotStateC = _primaryCompetitionBuf.tourn.header.slotStateC;
    }
    Career_LoadCompetitionSlotStateFromBuffer((uint8_t *)&_primaryCompetitionBuf);  /* (as it was) */
}

/* The week the calendar is at (the entry just played). */
uint16_t NatQual_Week(void)
{
    extern uint8_t _teamSelectionKeyCache[];
    extern uint16_t _teamSelectionKeyCacheOffset;
    return ((TeamSelectionKeyCacheEntry *)(_teamSelectionKeyCache + _teamSelectionKeyCacheOffset))->sortKey;
}

/* A simulated single tie: its goals, a draw on penalties by the expected result; the ranking moved.
 * The winner. */
uint16_t NatQual_SimTie(uint8_t compId, uint16_t h, uint16_t v, uint8_t *goalsH, uint8_t *goalsV,
                        int32_t stageTeams)
{
    return NatQual_SimTieEdge(compId, h, v, kHome, goalsH, goalsV, stageTeams);
}

uint16_t NatQual_SimTieEdge(uint8_t compId, uint16_t h, uint16_t v, int32_t edge, uint8_t *goalsH,
                            uint8_t *goalsV, int32_t stageTeams)
{
    int32_t gh, gv, pens = 0;
    NatQual_SimMatchEdge(h, v, edge, &gh, &gv);
    if (gh == gv) {
        const int32_t we = NatRank_Expected(NatRank_Points(h) - NatRank_Points(v));
        pens = (int32_t)below(10000) < we ? 1 : 2;
    }
    NatRank_Result(compId, h, v, (uint16_t)gh, (uint16_t)gv, pens, 1, stageTeams);
    if (goalsH)
        *goalsH = (uint8_t)gh;
    if (goalsV)
        *goalsV = (uint8_t)gv;
    return gh > gv || pens == 1 ? h : v;
}

static void make_tie_record(void)
{
    const int32_t t = my_tie();
    if (t < 0) {
        memset(&s_tie, 0, sizeof s_tie);
        return;
    }
    NatQual_MakeTie(&s_tie, (uint8_t)COMPID_natQualPlayoff, g_natQual.tieWeek, kTieName0, kTieName1,
                    g_natQual.playoff[2 * t], g_natQual.playoff[2 * t + 1]);   /* (the better third at home) */
}

static void build_tie(uint16_t week)
{
    const int32_t t = my_tie();
    g_natQual.tie = 1;
    g_natQual.tieWeek = (uint8_t)week;
    make_tie_record();
    NatQual_PutTie(&s_tie, g_natQual.playoff[2 * t], g_natQual.playoff[2 * t + 1]);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-qual] the career's play-off tie: %04X v %04X, week %u (played)\n",
            (unsigned)g_natQual.playoff[2 * t], (unsigned)g_natQual.playoff[2 * t + 1], (unsigned)week);
#endif
}

void NatQual_TieDecided(uint16_t team1, uint16_t team2, int32_t team2Won)
{
    const int32_t t = my_tie();
    if (g_natQual.tie != 1 || t < 0 || (uint8_t)_diyCompetitionStart.base.field_2E != COMPID_natQualPlayoff)
        return;
    const uint16_t h = g_natQual.playoff[2 * t], v = g_natQual.playoff[2 * t + 1];
    if (!((team1 == h && team2 == v) || (team1 == v && team2 == h)))
        return;
    const uint16_t w = team2Won ? team2 : team1;
    g_natQual.euro[20 + t] = w;
    g_natQual.tie = 2;                      /* (the Euro at the next step: NatQual_Step) */
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-qual] play-off (played): %04X v %04X -> %04X\n", (unsigned)h, (unsigned)v, (unsigned)w);
#endif
}

/* After the qualifying is decided -- the coach's tie too -- the Euro drawn and, the coach's team in it,
 * put in the season; the notice for the hub. */
static void qualifying_decided(void)
{
#ifdef SWOS_SDL_BUILD
    {   /* SWOS_TEST_EURO_QUALIFY=1 (the career rigs): the coach's team in the 24 whatever its group gave
         * -- in the last play-off winner's place -- so the Euro's way into the season can be tested */
        const char *e = getenv("SWOS_TEST_EURO_QUALIFY");
        if (e && e[0] == '1' && !in_euro())
            g_natQual.euro[NATQ_EURO - 1] = _selTeamNumber;
    }
#endif
    const int32_t in = in_euro();
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-qual] the career's team %04X %s\n", (unsigned)_selTeamNumber,
            in ? "qualified: the Euro joins the season" : "did not qualify");
#endif
    _qualifyingStage1PendingFlag1 = (uint16_t)in;
    g_natQual.memo = (uint8_t)(in ? MEMO_IN : MEMO_OUT);
    if (in && NatComps_FillEuroWith(g_natQual.euro, NATQ_EURO))
        euro_into_season();
}

void NatQual_Step(void)
{
    if (g_natQual.tie != 2 || !NatQual_EuroSeason())
        return;
    g_natQual.tie = 3;
    qualifying_decided();
}

int32_t NatQual_InSlot4(void)
{
    return _diyCompetitionPtr == (uint8_t *)&s_tie ? (g_natQual.tie == 1 ? 2 : 1) : 0;
}

void NatQual_RestoreSlot(void)
{
    /* the tie to play, and one played: its row stays on the career screen to the season's end, so
     * slot 4 keeps it (a save after the play-off loaded with slot 4 empty, and the screen crashed
     * drawing that row, 2026-12-01) -- the saved slot says so */
    extern CompetitionSlotBuffer _diyCompetitionContextBuf;
    if (g_natQual.tie == 0 || !NatQual_EuroSeason() ||
        (uint8_t)_diyCompetitionContextBuf.tourn.header.field_2E != COMPID_natQualPlayoff)
        return;
    make_tie_record();
    _diyCompetitionPtr = (uint8_t *)&s_tie;
    _diyCompetitionTablePtr = (uint32_t *)0;
}

int32_t NatQual_RoundStringIndex(uint8_t compId)
{
    return compId == COMPID_natQualPlayoff ? 8 : -1;     /* (FINAL: one match decides the place) */
}

void NatQual_CareerGroupEnded(void)
{
    Row table[NATQ_GROUPS][NATQ_GROUP_MAX], thirds[NATQ_GROUPS];
    int32_t ne = 0, mine = -1;

    if (!NatQual_EuroSeason() || g_natQual.done ||
        _currentCompetitionPtr != (uint8_t *)_ecQualifyingGroupsTable[g_natQual.mine])
        return;
    for (int32_t g = 0; g < NATQ_GROUPS; g++) {
        Row *r = table[g];
        const int32_t n = g_natQual.size[g];
        if (g == g_natQual.mine) {
            if (read_own(r) != n)
                return;
            continue;
        }
        memset(r, 0, sizeof table[g]);
        for (int32_t i = 0; i < n; i++)
            r[i].team = g_natQual.team[g][i];
        for (int32_t leg = 0; leg < 2; leg++)
            for (int32_t i = 0; i < n; i++)
                for (int32_t j = i + 1; j < n; j++) {
                    const int32_t h = leg ? j : i, v = leg ? i : j;
                    int32_t gh, gv;
                    sim_match(r[h].team, r[v].team, &gh, &gv);
                    NatRank_Result(COMPID_ecQualifyingGroup1, r[h].team, r[v].team, (uint16_t)gh,
                                   (uint16_t)gv, 0, 0, 0);
                    add(&r[h], gh, gv);
                    add(&r[v], gv, gh);
                }
        sort_rows(r, n);
    }
#ifdef SWOS_SDL_BUILD
    {   /* SWOS_TEST_EURO_PLAYOFF=1 (the career rigs): the coach's team third in its group, so its
         * play-off tie is played (with the best thirds below); =2 fourth: out */
        const char *e = getenv("SWOS_TEST_EURO_PLAYOFF");
        Row *r = table[g_natQual.mine];
        const int32_t at = e && e[0] == '2' ? 3 : 2;
        if (e && (e[0] == '1' || e[0] == '2'))
            for (int32_t i = 0; i < g_natQual.size[g_natQual.mine]; i++)
                if (r[i].team == _selTeamNumber && i != at) {
                    const Row x = r[i];
                    r[i] = r[at];
                    r[at] = x;
                    break;
                }
    }
#endif
    for (int32_t g = 0; g < NATQ_GROUPS; g++) {
        for (int32_t i = 0; i < g_natQual.size[g]; i++)
            for (int32_t k = 0; k < g_natQual.size[g]; k++)
                if (table[g][i].team == g_natQual.team[g][k])
                    g_natQual.place[g][k] = (uint8_t)(i + 1);
        g_natQual.euro[ne++] = table[g][0].team;
        g_natQual.euro[ne++] = table[g][1].team;
        thirds[g] = table[g][2];
    }
    for (int32_t i = 1; i < NATQ_GROUPS; i++)                 /* (the best thirds first) */
        for (int32_t j = i; j > 0 && third_better(&thirds[j], &thirds[j - 1]); j--) {
            const Row x = thirds[j];
            thirds[j] = thirds[j - 1];
            thirds[j - 1] = x;
        }
#ifdef SWOS_SDL_BUILD
    if (getenv("SWOS_TEST_EURO_PLAYOFF") && getenv("SWOS_TEST_EURO_PLAYOFF")[0] == '1')
        for (int32_t i = NATQ_THIRDS; i < NATQ_GROUPS; i++)   /* (and among the 8 best) */
            if (thirds[i].team == _selTeamNumber) {
                const Row x = thirds[i];
                thirds[i] = thirds[NATQ_THIRDS - 1];
                thirds[NATQ_THIRDS - 1] = x;
            }
#endif
    for (int32_t t = 0; t < NATQ_THIRDS / 2; t++) {           /* 1-8, 2-7, 3-6, 4-5: the better at home */
        const uint16_t h = thirds[t].team, v = thirds[NATQ_THIRDS - 1 - t].team;
        g_natQual.playoff[2 * t] = h;
        g_natQual.playoff[2 * t + 1] = v;
        if (h == _selTeamNumber || v == _selTeamNumber) {      /* (the coach's: played, slot 4) */
            mine = t;
            g_natQual.euro[ne++] = 0;
            continue;
        }
        const uint16_t w = NatQual_SimTie(COMPID_ecQualifyingGroup1, h, v, &g_natQual.playoffGoals[2 * t],
                                          &g_natQual.playoffGoals[2 * t + 1], 8);
        g_natQual.euro[ne++] = w;
    }
    g_natQual.done = 1;
#ifdef SWOS_SDL_BUILD
    for (int32_t g = 0; g < NATQ_GROUPS; g++) {
        fprintf(stderr, "[nat-qual] group %d%s:", g + 1, g == g_natQual.mine ? " (played)" : "");
        for (int32_t i = 0; i < g_natQual.size[g]; i++)
            fprintf(stderr, " %04X %dpts %d-%d", (unsigned)table[g][i].team, (int)table[g][i].pts,
                    (int)table[g][i].gf, (int)table[g][i].ga);
        fprintf(stderr, "\n");
    }
    for (int32_t t = 0; t < NATQ_THIRDS / 2; t++)
        if (t != mine)
            fprintf(stderr, "[nat-qual] play-off: %04X %u-%u %04X -> %04X\n", (unsigned)g_natQual.playoff[2 * t],
                    (unsigned)g_natQual.playoffGoals[2 * t], (unsigned)g_natQual.playoffGoals[2 * t + 1],
                    (unsigned)g_natQual.playoff[2 * t + 1], (unsigned)g_natQual.euro[20 + t]);
#endif
    if (mine >= 0) {                        /* the coach's tie: the week after this match day */
        g_natQual.memo = MEMO_PLAYOFF;
        build_tie((uint16_t)(NatQual_Week() + 1));
        return;
    }
    qualifying_decided();
}

void NatQual_SeasonEndFlags(void)
{
    if (!NatQual_EuroSeason() || !g_natQual.done)
        return;
    if (in_euro())
        _qualifyingStage1PendingFlag1 = 1;
    else if (my_tie() >= 0)
        _qualifyingStage2PendingFlag1 = 1;      /* (reached the play-off) */
}
