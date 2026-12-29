/*
 * ballon_dor.c -- the Ballon d'Or (include/ballon_dor.h): World 2026-27 careers only.
 *
 * Points are kept in tenths. Nothing here draws the game's random numbers or changes a team: the
 * year's events are counted beside the game, the award reads every club through
 * Career_ForEachWorldClub (the team-file buffer put back as it was), and the summer's
 * international tournaments of a club career are drawn with this file's own generator.
 */
#include "ballon_dor.h"
#include "menu_system.h"      /* MenuEntry: Bdo_HolderMark */
#include "world.h"
#include "comp_identity.h"
#include "league_phase.h"
#include "nat_rank.h"
#include "mod_api.h"            /* MODCOMP_* */
#include "diy_competition.h"    /* DIY_STANDINGS_OFFSET, diy_resolve_team */
#include "game_types.h"
#include "career_params.h"      /* CAREER_MAX_SEASONS */
#include "blitter.h"            /* FillRectangle: the small trophy */

#include <stdio.h>     /* (both targets: the Amiga's from include/amiga_libc) */
#include <stdlib.h>
#include <string.h>

/* Prevent GCC from converting byte loops to memcpy/memset (no libc on the Amiga) */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

BdoState g_bdo;

#if SWOS_WORLDS
extern SeasonInformations _seasonInformationsArray[];

extern uint16_t _gameType, _isNationalSelector, _selTeamNumber;
extern volatile uint16_t _seasonUpdateInProgress;
extern uint8_t  _seasonPlaying;
extern uint8_t *_currentCompetitionPtr;
extern uint8_t  _currentMatchPlayers[];
extern TeamFileEx _careerTeam;
extern DIYCompetitionEx _diyCompetitionStart;
extern uint8_t  _teamSelectionKeyCache[];
extern uint16_t _teamSelectionKeyCacheCount, _teamSelectionKeyCacheIndex;
extern uint8_t  _nationalTeams[];
extern uint16_t _numNationalTeams;
extern int32_t  Career_ForEachWorldClub(int32_t (*each)(const TeamFileEx *club, void *ctx), void *ctx);

/* ---- the weights ---- */

/* The competitions a point is counted in, and each one's weight (tenths). */
enum {
    C_LEAGUE, C_CUP, C_CL, C_EL, C_UECL, C_CONTI_CLUB,  /* club football */
    C_WC, C_NAT_FINALS, C_NL, C_NAT_OTHER               /* national teams' */
};
static const uint8_t kClassMult[BDO_CLASSES] = { 10, 8, 15, 12, 10, 12, 20, 16, 12, 10 };

/* A goal by position (0 GK, 1 RB, 2 LB, 3 D, 4 RW, 5 LW, 6 M, 7 A) and a clean sheet. */
static const uint8_t kGoalPts[8] = { 15, 15, 15, 15, 12, 12, 12, 10 };
/* (more for clean sheets and trophies, the owner 2026-12-23: a keeper, a defender or a midfielder
 *  should win it now and then -- keepers 12 -> 18, defenders 8 -> 12, central midfield 0 -> 3) */
static const uint8_t kCleanPts[8] = { 18, 12, 12, 12, 0, 0, 3, 0 };
#define TROPHY_WEIGHT 120               /* per cent: every trophy's points (was 100) */
#define TROPHY_WEIGHT_NOT_ATTACK 130    /* per cent, on top: a keeper's, a defender's, a central midfielder's */
#define APPEARANCE_PTS  5               /* a competition played in */

/* Trophies: the winner's, the final's loser's (points, before the league's weight for domestic ones). */
static int32_t trophy_points(uint8_t kind, uint8_t place)
{
    static const struct { uint8_t kind; int16_t won, lost; } k[] = {
        { BDO_T_LEAGUE, 80, 0 }, { BDO_T_LOWER_LEAGUE, 15, 0 }, { BDO_T_CUP, 30, 0 }, { BDO_T_LEAGUE_CUP, 15, 0 },
        { BDO_T_CL, 120, 0 }, { BDO_T_EL, 60, 0 }, { BDO_T_UECL, 35, 0 },
        { BDO_T_WC, 150, 60 }, { BDO_T_EURO, 100, 40 }, { BDO_T_COPA, 100, 40 },
        { BDO_T_AFCON, 60, 25 }, { BDO_T_ASIAN, 60, 25 }, { BDO_T_GOLD, 60, 25 }, { BDO_T_NL, 40, 15 },
    };
    for (uint32_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (k[i].kind == kind)
            return place == 1 ? k[i].won : place == 2 ? k[i].lost : 0;
    return 0;
}

static int32_t domestic(uint8_t kind)
{
    return kind >= BDO_T_LEAGUE && kind <= BDO_T_LEAGUE_CUP;
}

/* ---- small helpers ---- */

static int32_t position_of(const PlayerFile *p)
{
    return (p->positionAndFace & PF_POSITION_MASK) >> 5;
}

static void copy_name(char *out, const int8_t *name, int32_t cap)
{
    int32_t i = 0;
    while (i < cap - 1 && name[i])
        out[i] = (char)name[i], i++;
    while (i > 0 && out[i - 1] == ' ')
        i--;
    out[i] = 0;
}

static int32_t same_name(const char *a, const int8_t *b)
{
    char t[23];
    copy_name(t, b, (int32_t)sizeof t);
    for (int32_t i = 0; i < 23; i++) {
        if (a[i] != t[i])
            return 0;
        if (!a[i])
            return 1;
    }
    return 1;
}

static uint16_t team_id(const TeamFile *t)
{
    return PACK_BE_U16(t->countryNumber, t->teamOrdinal);
}

static int32_t global_of(const TeamFile *t)
{
    const int32_t g = t->globalTeamNumber;
    return g >= 0 && g < GLOBAL_TEAM_NUMBERS ? g : -1;
}

static int32_t national_file(uint8_t file)
{
    return file >= CN_EUROPE && file <= CN_OCEANIA;
}

/* ---- on / reset ---- */

int32_t Bdo_On(void)
{
    return World_Current() == WORLD_2627 && _gameType == 4;
}

void Bdo_Reset(void)
{
    uint8_t *p = (uint8_t *)&g_bdo;
    for (uint32_t i = 0; i < sizeof g_bdo; i++)
        p[i] = 0;
    g_bdo.holder.season = 0xFF;
    g_gbSeasonN = 0;                    /* (the Golden Boot's season) */
    g_gbCandN = 0;
}

/* ---- the year's events ---- */

/* The competition being played: its class (C_*), -1 for one that counts for nothing (a friendly). */
static int32_t current_class(const TeamFile *anyTeam)
{
    const DIYCompetitionEx *c = &_diyCompetitionStart;
    const uint8_t id = (uint8_t)c->base.field_2E;
    if (anyTeam && national_file(anyTeam->countryNumber)) {
        if (comp_is_tour_or_friendly(id) || id == COMPID_invitationTournament)
            return -1;
        if (id == COMPID_worldCup || id == COMPID_worldCup2)
            return C_WC;
        if (id == COMPID_europeanChampionships || id == COMPID_europeanChampionships2 || comp_is_continental_cup(id))
            return C_NAT_FINALS;
        return C_NAT_OTHER;
    }
    {
        const uint8_t (*places)[4];
        int32_t n;
        CompetitionLeaguePhase *cups = World_LeaguePhaseCups(&places, &n);
        for (int32_t k = 0; k < 3; k++)
            if (id == k || (cups && id == comp_id(&cups[k])) || id == COMPID_uefaTieChampionsLeague + k)
                return C_CL + k;
    }
    if (id == COMPID_copaLibertadores || id == COMPID_contiTie || id == COMPID_contiMain)
        return C_CONTI_CLUB;
    if (comp_is_tour_or_friendly(id))
        return -1;
    return c->base.competitionType == 0 ? C_LEAGUE : C_CUP;
}

/* A player's entry: found, or made (NULL when the ledger is full of busier players). */
static BdoEntry *entry_of(const TeamFile *team, const PlayerFile *p, int32_t make)
{
    for (uint16_t i = 0; i < g_bdo.nLedger; i++) {
        BdoEntry *e = &g_bdo.ledger[i];
        if (e->nationality == (uint8_t)p->nationality && same_name(e->name, p->playerName)) {
            if (!national_file(team->countryNumber))
                e->team = team_id(team);
            return e;
        }
    }
    if (!make)
        return 0;
    BdoEntry *e;
    if (g_bdo.nLedger < BDO_LEDGER)
        e = &g_bdo.ledger[g_bdo.nLedger++];
    else {                              /* (full: the one with the least in it goes) */
        int32_t least = 0x7FFFFFFF;
        e = 0;
        for (uint16_t i = 0; i < g_bdo.nLedger; i++) {
            int32_t sum = 0;
            for (int32_t c = 0; c < BDO_CLASSES; c++)
                sum += g_bdo.ledger[i].goals[c] * 4 + g_bdo.ledger[i].cleanSheets[c] * 2 + g_bdo.ledger[i].apps[c];
            if (sum < least)
                least = sum, e = &g_bdo.ledger[i];
        }
        if (!e || least > 1)
            return 0;
    }
    uint8_t *b = (uint8_t *)e;
    for (uint32_t i = 0; i < sizeof *e; i++)
        b[i] = 0;
    copy_name(e->name, p->playerName, (int32_t)sizeof e->name);
    e->nationality = (uint8_t)p->nationality;
    e->team = national_file(team->countryNumber) ? 0 : team_id(team);
    return e;
}

static int32_t counting(void)
{
    return Bdo_On() && !_seasonUpdateInProgress;
}

static void add8(uint8_t *v, int32_t n)
{
    const int32_t s = *v + n;
    *v = (uint8_t)(s > 255 ? 255 : s);
}

static int32_t gb_class_counted(int32_t c);
static int32_t gb_named_this_season(void);
static void    gb_scored(const PlayerFile *p, int32_t c, uint8_t goals, uint16_t column);

void Bdo_Scored(const TeamFile *team, const PlayerFile *p, uint8_t goals, uint16_t column)
{
    if (!Bdo_On() || !goals || !p->playerName[0])
        return;
    const int32_t c = current_class(team);
    if (c >= 0 && gb_class_counted(c) && !(_seasonUpdateInProgress && gb_named_this_season()))
        gb_scored(p, c, goals, column);     /* (the Golden Boot's season: its European and international goals) */
    if (!counting())
        return;
    BdoEntry *e = c < 0 ? 0 : entry_of(team, p, 1);
    if (e)
        add8(&e->goals[c], goals);
}

/* The starters of a side: the line-up's first 11 (the career club: the match's, others: the file's). */
static const PlayerFile *starter(const TeamFileEx *t, int32_t i)
{
    const uint8_t idx = t == &_careerTeam ? _currentMatchPlayers[i] : t->team.playerNumbers[i];
    if (t != &_careerTeam && idx >= 16)
        return 0;
    return &t->players[idx];
}

static void side(const TeamFileEx *t, uint16_t against, int32_t c)
{
    for (int32_t i = 0; i < 11; i++) {
        const PlayerFile *p = starter(t, i);
        if (!p || !p->playerName[0])
            continue;
        BdoEntry *e = entry_of(&t->team, p, 1);
        if (!e)
            continue;
        add8(&e->apps[c], 1);
        if (!against && kCleanPts[position_of(p)])
            add8(&e->cleanSheets[c], 1);
    }
    if (c == C_LEAGUE) {
        const int32_t g = global_of(&t->team);
        if (g >= 0)
            add8(&g_bdo.tracked[g], 1);
    }
}

void Bdo_Match(const TeamFileEx *t1, const TeamFileEx *t2, uint16_t g1, uint16_t g2)
{
    if (!counting() || !t1 || !t2)
        return;
    const int32_t c = current_class(&t1->team);
    if (c < 0)
        return;
    side(t1, g2, c);
    side(t2, g1, c);
}

/* ---- the season end ---- */

/* The calendar year a season ends in (a European season's May, a calendar year's December). */
static uint16_t season_end_year(void)
{
    return (uint16_t)(World_SeasonYear(_seasonPlaying) + 1);
}

static void add_trophy(uint16_t team, uint8_t kind, uint8_t place, uint16_t year)
{
    if (team == 0xFFFF || !team || g_bdo.nTrophies >= BDO_TROPHIES)
        return;
    BdoTrophy *t = &g_bdo.trophies[g_bdo.nTrophies++];
    t->team = team;
    t->kind = kind;
    t->place = place;
    t->year = year;
}

static void gb_league(const DIYCompetitionEx *c, int32_t n, uint8_t division);

void Bdo_LeagueFinished(uint8_t division)
{
    if (!Bdo_On())
        return;
    const DIYCompetitionEx *c = &_diyCompetitionStart;
    const int32_t n = c->base.numTeams;
    if (c->base.competitionType != 0 || n < 2 || n > 255)
        return;
    for (int32_t k = 0; k < n; k++) {
        const DIYTeamStats *st = (const DIYTeamStats *)((const uint8_t *)&c->base +
                                                        c->matchData.league.teamEntryOffsets[k] + DIY_STANDINGS_OFFSET);
        const TeamFile *t = &((const TeamFileEx *)diy_resolve_team(st->teamSelOffset))->team;
        const int32_t g = global_of(t);
        if (g < 0 || national_file(t->countryNumber))
            continue;
        BdoSeasonLine *l = &g_bdo.last[g];
        l->place = (uint8_t)(k + 1);
        l->teams = (uint8_t)n;
        l->division = division;
        l->played = (uint8_t)(st->gamesPlayed > 255 ? 255 : st->gamesPlayed);
        l->goalsFor = (uint8_t)(st->goalsFor > 255 ? 255 : st->goalsFor);
        l->goalsAgainst = (uint8_t)(st->goalsAgainst > 255 ? 255 : st->goalsAgainst);
        if (k == 0 && st->gamesPlayed && division <= 1)     /* (the top two divisions' titles) */
            add_trophy(team_id(t), division == 0 ? BDO_T_LEAGUE : BDO_T_LOWER_LEAGUE, 1, season_end_year());
    }
    gb_league(c, n, division);              /* (the Golden Boot: its scorers) */
}

void Bdo_Won(uint8_t modKind, uint8_t division, uint16_t team)
{
    if (!Bdo_On() || modKind == MODCOMP_LEAGUE)
        return;
    (void)division;
    add_trophy(team, modKind == MODCOMP_THIRD_CUP ? BDO_T_LEAGUE_CUP : BDO_T_CUP, 1, season_end_year());
}

void Bdo_ContinentalWon(int32_t tier, uint16_t team)
{
    if (!Bdo_On() || tier < 0 || tier > 2)
        return;
    add_trophy(team, (uint8_t)(BDO_T_CL + tier), 1, season_end_year());
}

/* ---- the summer's international tournaments ---- */

static uint32_t s_rng;
static uint32_t rng(void)
{
    s_rng = s_rng * 1103515245u + 12345u;
    return (s_rng >> 8) & 0xFFFF;
}

static NatRankEntry s_rank[NATRANK_MAX];

/* The summer's finals, for the Golden Boot's estimate of a country's goals: the matches each nation played
 * in them (3 in its group and one a round it won, the final's loser one more) and whether one was the
 * World Cup. Filled at the season's end, read by the naming in the same update. */
static uint8_t s_gbFinalsGames[NATIONALITY_CODES], s_gbFinalsWc[NATIONALITY_CODES];
static int32_t nationality_of_team(uint16_t team);
static uint16_t s_koTeam[64];
static uint8_t s_koWins[64], s_koN;
static int32_t ko_slot(uint16_t team)
{
    for (int32_t i = 0; i < s_koN; i++)
        if (s_koTeam[i] == team)
            return i;
    return -1;
}

/* The field: a confederation's best (conf 0xFF: the world's), up to n, the ranking's order. */
static int32_t field_of(int32_t nRank, uint8_t conf, int32_t n, uint16_t *out)
{
    int32_t k = 0;
    uint8_t used[NATRANK_MAX];
    for (int32_t i = 0; i < nRank; i++)
        used[i] = 0;
    while (k < n) {
        int32_t best = -1;
        for (int32_t i = 0; i < nRank; i++)
            if (!used[i] && !s_rank[i].banned && (conf == 0xFF || s_rank[i].conf == conf) &&
                (best < 0 || s_rank[i].points > s_rank[best].points))
                best = i;
        if (best < 0)
            break;
        used[best] = 1;
        out[k++] = s_rank[best].team;
    }
    return k;
}

static int32_t points_of(int32_t nRank, uint16_t team)
{
    for (int32_t i = 0; i < nRank; i++)
        if (s_rank[i].team == team)
            return s_rank[i].points;
    return 0;
}

/* A knockout of the field, drawn at random: the winner and the final's loser. */
static void knockout(int32_t nRank, uint16_t *field, int32_t n, uint16_t *winner, uint16_t *runnerUp)
{
    int32_t size = 1;
    while (size * 2 <= n)
        size *= 2;
    n = size;
    s_koN = (uint8_t)(n < 64 ? n : 64);
    for (int32_t i = 0; i < s_koN; i++) {
        s_koTeam[i] = field[i];
        s_koWins[i] = 0;
    }
    for (int32_t i = n - 1; i > 0; i--) {         /* (the draw) */
        const int32_t j = (int32_t)(rng() % (uint32_t)(i + 1));
        const uint16_t t = field[i];
        field[i] = field[j];
        field[j] = t;
    }
    *winner = *runnerUp = 0;
    while (n > 1) {
        for (int32_t i = 0; i < n / 2; i++) {
            const uint16_t a = field[2 * i], b = field[2 * i + 1];
            const int32_t we = NatRank_Expected(points_of(nRank, a) - points_of(nRank, b));   /* x 10000 */
            const int32_t aWins = (int32_t)(rng() % 10000u) < we;
            field[i] = aWins ? a : b;
            { const int32_t at = ko_slot(field[i]); if (at >= 0) s_koWins[at]++; }
            if (n == 2)
                *runnerUp = aWins ? b : a;
        }
        n /= 2;
    }
    *winner = field[0];
}

static void tournament(int32_t nRank, uint8_t kind, uint8_t conf, int32_t teams, uint16_t year)
{
    uint16_t field[64], w, ru;
    const int32_t n = field_of(nRank, conf, teams, field);
    if (n < 2)
        return;
    knockout(nRank, field, n, &w, &ru);
    add_trophy(w, kind, 1, year);
    add_trophy(ru, kind, 2, year);
    if (kind != BDO_T_NL)
        for (int32_t i = 0; i < s_koN; i++) {
            const int32_t nat = nationality_of_team(s_koTeam[i]);
            if (nat < 0 || nat >= NATIONALITY_CODES)
                continue;
            const int32_t games = 3 + s_koWins[i] + (s_koTeam[i] == ru);
            if (games > s_gbFinalsGames[nat])
                s_gbFinalsGames[nat] = (uint8_t)games;
            if (kind == BDO_T_WC)
                s_gbFinalsWc[nat] = 1;
        }
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[ballon] %u summer: tournament %u won by %04X, final lost by %04X (background)\n",
            (unsigned)year, (unsigned)kind, (unsigned)w, (unsigned)ru);
#endif
}


static void gb_season_ends(void);

void Bdo_SeasonEnd(void)
{

    if (!Bdo_On())
        return;
    gb_season_ends();                   /* (the Golden Boot: the season ending, named after the update) */
    const uint16_t year = season_end_year();
    for (int32_t i = 0; i < NATIONALITY_CODES; i++)
        s_gbFinalsGames[i] = s_gbFinalsWc[i] = 0;
    const int32_t nRank = NatRank_Snapshot(s_rank);
    if (nRank < 8)
        return;
    s_rng = 0x5BD1E995u ^ ((uint32_t)year * 2654435761u) ^ (uint32_t)_selTeamNumber;
    /* (the real calendar: the World Cup 2030, 2034 ..; the Euro and the Copa America 2028, 2032 ..;
     *  the Nations League finals, the AFCON and the Gold Cup in odd years; the Asian Cup 2027, 2031 ..) */
    if (year % 4 == 2)
        tournament(nRank, BDO_T_WC, 0xFF, 32, year);
    if (year % 4 == 0) {
        tournament(nRank, BDO_T_EURO, 0, 16, year);
        tournament(nRank, BDO_T_COPA, 2, 8, year);
    }
    if (year % 2 == 1) {
        tournament(nRank, BDO_T_NL, 0, 8, year);
        tournament(nRank, BDO_T_AFCON, 1, 16, year);
        tournament(nRank, BDO_T_GOLD, 3, 8, year);
    }
    if (year % 4 == 3)
        tournament(nRank, BDO_T_ASIAN, 4, 16, year);
}

void Bdo_NationalWon(uint8_t compId, uint16_t team)
{
    if (!Bdo_On() || team == 0xFFFF || g_bdo.nReal >= 32)
        return;
    uint8_t kind = 0;
    if (compId == COMPID_worldCup || compId == COMPID_worldCup2)
        kind = BDO_T_WC;
    else if (compId == COMPID_europeanChampionships || compId == COMPID_europeanChampionships2)
        kind = BDO_T_EURO;
    else if (compId == COMPID_copaAmerica)
        kind = BDO_T_COPA;
    else if (compId == COMPID_africanNationsCup)
        kind = BDO_T_AFCON;
    else if (compId == COMPID_asianCup)
        kind = BDO_T_ASIAN;
    else if (compId == COMPID_northAmericanCup)
        kind = BDO_T_GOLD;
    if (!kind)
        return;
    BdoTrophy *t = &g_bdo.real[g_bdo.nReal++];
    t->team = team;
    t->kind = kind;
    t->place = 1;
    t->year = season_end_year();
}

/* ---- the award ---- */

/* The calendar: the entry to play next and the year it is in. */
static int32_t next_key(void)
{
    /* The calendar's next date: the key cache's entry at its index (the counts in an entry are not
     * always filled ahead -- 2027-28's were all 0 -- the dates are). */
    const uint8_t *c = _teamSelectionKeyCache;
    for (uint16_t i = 0; i < _teamSelectionKeyCacheCount; i++) {
        const TeamSelectionKeyCacheEntry *e = (const TeamSelectionKeyCacheEntry *)c;
        if (e->entryStride == 0)
            break;
        if (i == _teamSelectionKeyCacheIndex)
            return e->sortKey;
        c += e->entryStride;
    }
    return -1;
}

static uint16_t calendar_year(int32_t key)
{
    const Competition *c = (const Competition *)_currentCompetitionPtr;
    const int32_t calendarYear = c && (uint8_t)c->beginMonth < 40;
    return (uint16_t)(World_SeasonYear(_seasonPlaying) + calendarYear + key / 96);
}

/* The scan's figures. */
#define QUALITY_NONE 0xFF
typedef struct {
    uint8_t  quality[GLOBAL_TEAM_NUMBERS];   /* a club's starters' average price (QUALITY_NONE: no club) */
    uint8_t  division[GLOBAL_TEAM_NUMBERS];
    uint8_t  country[GLOBAL_TEAM_NUMBERS];   /* World_FileCountry */
    uint32_t countrySum[256];
    uint16_t countryN[256];
    uint8_t  weight[256];                    /* a top division's weight, percent (25..100) */
    uint8_t  top5[256];                      /* one of the world's five strongest top divisions */
    uint16_t natPrices[NATIONALITY_CODES][50];
    uint8_t  natCut[NATIONALITY_CODES];      /* the 23rd best price of a nationality */
} BdoScan;
static BdoScan *s_scan;

#define TOP_N 10
typedef struct {
    char     name[23];
    uint8_t  nationality, position;
    uint16_t team;
    char     club[18];
    int32_t  points, real, estimated, trophies;
    uint8_t  tracked;
    char     letters[4];        /* his main skills' letters (the announcement) */
    uint8_t  kit[5], face;      /* his club's home kit (type, stripes, basic, shorts, socks), his face */
} BdoCandidate;

static char    s_holderLetters[4];      /* the winner's, for his announcement */
static void    show_announcement(void);
static int32_t s_holderSkills;
static uint8_t s_holderKit[5], s_holderFace;
static BdoCandidate s_top[TOP_N];
static int32_t s_nTop;
static uint16_t s_year;

static int32_t avg_price(const TeamFileEx *club)
{
    int32_t sum = 0, n = 0;
    for (int32_t i = 0; i < 11; i++) {
        const uint8_t idx = club->team.playerNumbers[i];
        if (idx >= 16 || !club->players[idx].playerName[0])
            continue;
        sum += (uint8_t)club->players[idx].price;
        n++;
    }
    return n ? sum / n : 0;
}

static int32_t scan_a(const TeamFileEx *club, void *ctx)
{
    (void)ctx;
    const int32_t g = global_of(&club->team);
    if (g < 0)
        return 0;
    BdoScan *s = s_scan;
    const uint8_t country = World_FileCountry(club->team.countryNumber);
    s->quality[g] = (uint8_t)avg_price(club);
    s->division[g] = club->team.league;
    s->country[g] = country;
    if (club->team.league == 0) {
        s->countrySum[country] += s->quality[g];
        s->countryN[country]++;
    }
    for (int32_t i = 0; i < 16; i++) {
        const PlayerFile *p = &club->players[i];
        const uint8_t nat = (uint8_t)p->nationality, price = (uint8_t)p->price;
        if (p->playerName[0] && nat < NATIONALITY_CODES && price < 50 && s->natPrices[nat][price] < 0xFFFF)
            s->natPrices[nat][price]++;
    }
    return 0;
}

/* A league's weight, percent: its top division's quality between the world's weakest and best. */
static void weights(void)
{
    BdoScan *s = s_scan;
    int32_t lo = 0x7FFFFFFF, hi = 0;
    for (int32_t c = 0; c < 256; c++)
        if (s->countryN[c]) {
            const int32_t q = (int32_t)(s->countrySum[c] * 10 / s->countryN[c]);
            lo = q < lo ? q : lo;
            hi = q > hi ? q : hi;
        }
    for (int32_t c = 0; c < 256; c++) {
        int32_t w = 25;
        if (s->countryN[c] && hi > lo) {
            const int32_t q = (int32_t)(s->countrySum[c] * 10 / s->countryN[c]);
            const int32_t f = (q - lo) * 100 / (hi - lo);         /* 0..100 */
            w = 25 + 75 * f / 100;
        }
        s->weight[c] = (uint8_t)w;
        s->top5[c] = 0;
    }
    /* The five strongest leagues (the owner, 2026-12-23: the award goes to one of England's, Spain's,
     * Italy's, Germany's or France's players, as a rule -- by the clubs' own strength, not by name) */
    for (int32_t k = 0; k < 5; k++) {
        int32_t best = -1;
        for (int32_t c = 0; c < 256; c++)
            if (s->countryN[c] && !s->top5[c] && (best < 0 || s->countrySum[c] * s->countryN[best] >
                                                   s->countrySum[best] * s->countryN[c]))
                best = c;
        if (best < 0)
            break;
        s->top5[best] = 1;
    }
    for (int32_t n = 0; n < NATIONALITY_CODES; n++) {
        int32_t cum = 0, cut = 50;
        for (int32_t pr = 49; pr >= 0 && cum < 23; pr--) {
            cum += s->natPrices[n][pr];
            cut = pr;
        }
        s->natCut[n] = (uint8_t)(cum ? cut : 50);
    }
}

/* A club's division weight: its country's, halved a division down. */
static int32_t league_weight(int32_t g)
{
    if (g < 0 || s_scan->quality[g] == QUALITY_NONE)
        return 25;
    int32_t w = s_scan->weight[s_scan->country[g]];
    for (int32_t d = s_scan->division[g]; d > 0 && w > 1; d--)
        w /= 2;
    return w;
}

/* A club's season line: the last full season's, or (none yet: a career's first year) one made from
 * its strength among its division's clubs. */
static BdoSeasonLine line_of(int32_t g)
{
    BdoSeasonLine l = g_bdo.last[g];
    if (l.place)
        return l;
    const BdoScan *s = s_scan;
    int32_t n = 0, better = 0;
    for (int32_t i = 0; i < GLOBAL_TEAM_NUMBERS; i++)
        if (s->quality[i] != QUALITY_NONE && s->country[i] == s->country[g] && s->division[i] == s->division[g]) {
            n++;
            better += s->quality[i] > s->quality[g] || (s->quality[i] == s->quality[g] && i < g);
        }
    if (n < 2)
        n = 2;
    l.teams = (uint8_t)(n > 255 ? 255 : n);
    l.place = (uint8_t)(better + 1);
    l.division = s->division[g];
    l.played = (uint8_t)((n - 1) * 2 > 255 ? 255 : (n - 1) * 2);
    {   /* (the top scores about 2 a match, the bottom about 1; lets in the other way round) */
        const int32_t f = (n - 1 - better) * 100 / (n - 1);    /* 100 the best */
        l.goalsFor = (uint8_t)((l.played * (100 + f)) / 100 > 255 ? 255 : (l.played * (100 + f)) / 100);
        l.goalsAgainst = (uint8_t)((l.played * (200 - f)) / 100 > 255 ? 255 : (l.played * (200 - f)) / 100);
    }
    return l;
}

/* The chance (x 1000) of letting in none, for `ga` goals in `played` matches: e^-x, x = ga/played. */
static int32_t clean_chance(int32_t ga, int32_t played)
{
    if (played <= 0)
        return 0;
    const int32_t x = ga * 1000 / played;               /* x 1000 */
    /* 1 / (1 + x + x^2/2 + x^3/6) */
    const int32_t d = 1000 + x + x * x / 2000 + x * x / 1000 * x / 6000;
    return 1000 * 1000 / d;
}

static int32_t share_weight(const PlayerFile *p)
{
    static const uint8_t kPos[8] = { 0, 1, 1, 1, 4, 4, 3, 6 };
    const int32_t shooting = ((uint8_t)p->velocityHeading >> 4) & 7, finishing = (uint8_t)p->speedFinishing & 7;
    return kPos[position_of(p)] * (2 + shooting + finishing);
}

/* A starter's estimated league season (tenths of points, before the year's blend). */
static int32_t estimate(const TeamFileEx *club, int32_t g, int32_t slot, const BdoSeasonLine *l)
{
    const uint8_t pi = club->team.playerNumbers[slot];
    if (pi >= 16)
        return 0;
    const PlayerFile *p = &club->players[pi];
    int32_t total = 0;
    for (int32_t i = 0; i < 11; i++) {
        const uint8_t idx = club->team.playerNumbers[i];
        if (idx < 16)
            total += share_weight(&club->players[idx]);
    }
    const int32_t pos = position_of(p);
    /* goals x 100 */
    int32_t share = total ? share_weight(p) * 1000 / total : 0;            /* x 1000 */
    if (share > 350)            /* (a side's one striker scores no more than about a third of its goals) */
        share = 350;
    const int32_t goals100 = l->goalsFor * 90 * share / 1000;
    const int32_t clean100 = l->played * clean_chance(l->goalsAgainst, l->played) / 10;
    int32_t pts = goals100 * kGoalPts[pos] / 10 + clean100 * kCleanPts[pos] / 10;   /* tenths */
    pts = pts * league_weight(g) / 100;
    return pts + APPEARANCE_PTS * 10;
}

/* The national teams: nationality of one. */
static int32_t nationality_of_team(uint16_t team)
{
    const NationalTeamRecord *r = (const NationalTeamRecord *)_nationalTeams;
    for (uint16_t i = 0; i < _numNationalTeams; i++, r++)
        if (PACK_BE_U16(r->countryNumber, r->teamOrdinal) == team)
            return r->nationalityCode;
    return -1;
}

/* The year's trophies (the real national winners in place of the background's). */
static int32_t trophy_counts(const BdoTrophy *t)
{
    if (t->year != s_year)
        return 0;
    if (t->kind >= BDO_T_WC)
        for (uint16_t i = 0; i < g_bdo.nReal; i++)
            if (g_bdo.real[i].kind == t->kind && g_bdo.real[i].year == t->year)
                return 0;               /* (played for real: the real list's) */
    return 1;
}

static int32_t player_trophies(const TeamFileEx *club, int32_t g, const PlayerFile *p, int32_t starterSlot)
{
    int32_t pts = 0;
    const uint16_t id = team_id(&club->team);
    for (int32_t pass = 0; pass < 2; pass++) {
        const BdoTrophy *list = pass ? g_bdo.real : g_bdo.trophies;
        const uint16_t n = pass ? g_bdo.nReal : g_bdo.nTrophies;
        for (uint16_t i = 0; i < n; i++) {
            const BdoTrophy *t = &list[i];
            if (!pass && !trophy_counts(t))
                continue;
            if (pass && t->year != s_year)
                continue;
            int32_t v = trophy_points(t->kind, t->place) * 10;
            if (t->kind >= BDO_T_WC) {                  /* a nation's: its best 23 */
                const int32_t nat = nationality_of_team(t->team);
                if (nat < 0 || nat != (uint8_t)p->nationality || (uint8_t)p->price < s_scan->natCut[nat])
                    continue;
            } else {
                if (t->team != id)
                    continue;
                if (domestic(t->kind))
                    v = v * league_weight(g) / 100;
                if (starterSlot < 0)
                    v /= 3;                             /* (the bench) */
            }
            pts += v;
        }
    }
    pts = pts * TROPHY_WEIGHT / 100;
    {
        const int32_t pos = position_of(p);
        if (pos <= 3 || pos == 6)
            pts = pts * TROPHY_WEIGHT_NOT_ATTACK / 100;
    }
    return pts;
}

static int32_t real_league(const BdoEntry *e, int32_t pos, int32_t g)
{
    const int32_t v = (e->goals[C_LEAGUE] * kGoalPts[pos] + e->cleanSheets[C_LEAGUE] * kCleanPts[pos]) * kClassMult[C_LEAGUE];
    return v * league_weight(g) / 100 + (e->apps[C_LEAGUE] ? APPEARANCE_PTS * 10 : 0);
}

static int32_t real_points(const BdoEntry *e, int32_t pos, int32_t g)
{
    int32_t pts = 0;
    for (int32_t c = 0; c < BDO_CLASSES; c++) {
        int32_t v = (e->goals[c] * kGoalPts[pos] + e->cleanSheets[c] * kCleanPts[pos]) * kClassMult[c];
        if (c == C_LEAGUE || c == C_CUP)
            v = v * league_weight(g) / 100;
        pts += v + (e->apps[c] ? APPEARANCE_PTS * 10 : 0);
    }
    return pts;
}

static void consider(const TeamFileEx *club, const PlayerFile *p, int32_t total, int32_t real, int32_t est,
                     int32_t trophies)
{
    int32_t at = s_nTop;
    while (at > 0 && s_top[at - 1].points < total)
        at--;
    if (at >= TOP_N)
        return;
    if (s_nTop < TOP_N)
        s_nTop++;
    for (int32_t i = s_nTop - 1; i > at; i--)
        s_top[i] = s_top[i - 1];
    BdoCandidate *c = &s_top[at];
    copy_name(c->name, p->playerName, (int32_t)sizeof c->name);
    copy_name(c->club, club->team.teamName, (int32_t)sizeof c->club);
    c->nationality = (uint8_t)p->nationality;
    c->position = (uint8_t)position_of(p);
    c->team = team_id(&club->team);
    c->points = total;
    c->real = real;
    c->estimated = est;
    c->trophies = trophies;
    c->tracked = global_of(&club->team) >= 0 ? g_bdo.tracked[global_of(&club->team)] : 0;
    Bdo_MainSkills(p, 0, c->letters);
    c->kit[0] = club->team.prShirtType;
    c->kit[1] = club->team.prStripesColor;
    c->kit[2] = club->team.prBasicColor;
    c->kit[3] = club->team.prShortsColor;
    c->kit[4] = club->team.prSocksColor;
    c->face = (uint8_t)((p->positionAndFace & PF_FACE_MASK) >> PF_FACE_SHIFT);
}

/* The ledger by name, for the scan. */
#define HASH_BUCKETS 1024
static int16_t s_head[HASH_BUCKETS], s_next[BDO_LEDGER];
static uint8_t s_claimed[BDO_LEDGER];   /* (an entry a player of its own club answers to) */
static int32_t s_pass;                  /* scan B: 0 the yardstick, 1 the vote */
/* (the fully played leagues: their best 20 real league points, their best 20 estimates -- the vote is
 *  at the top, so the estimate is scaled to the top, not to the average) */
#define CAL_TOP 5
#define CAL_GROUPS 4                    /* keepers, defenders, midfield and wings, strikers */
static int32_t s_calReal[CAL_GROUPS][CAL_TOP], s_calEst[CAL_GROUPS][CAL_TOP];
static int32_t s_calN[CAL_GROUPS];
static int32_t s_calScale[CAL_GROUPS];  /* x 1000 */

static int32_t cal_group(int32_t pos)
{
    return pos == 0 ? 0 : pos <= 3 ? 1 : pos <= 6 ? 2 : 3;
}

static void cal_keep(int32_t *top, int32_t v)
{
    int32_t at = CAL_TOP;
    while (at > 0 && top[at - 1] < v)
        at--;
    if (at >= CAL_TOP)
        return;
    for (int32_t i = CAL_TOP - 1; i > at; i--)
        top[i] = top[i - 1];
    top[at] = v;
}


static int32_t name_hash(const char *name, uint8_t nat)
{
    uint32_t h = nat;
    for (int32_t i = 0; name[i]; i++)
        h = h * 31u + (uint8_t)name[i];
    return (int32_t)(h % HASH_BUCKETS);
}

static void hash_ledger(void)
{
    for (int32_t i = 0; i < HASH_BUCKETS; i++)
        s_head[i] = -1;
    for (int32_t k = g_bdo.nLedger - 1; k >= 0; k--) {
        const int32_t h = name_hash(g_bdo.ledger[k].name, g_bdo.ledger[k].nationality);
        s_next[k] = s_head[h];
        s_head[h] = (int16_t)k;
    }
}

/* The voters' bias (the owner, 2026-12-23): the better player, and the five strongest leagues --
 * never a door shut on the rest. By his value (the squad screens' figure): from x0.55 at nothing to
 * x1.00 at 4.5M; x1.15 at 4.5M, rising to x1.50 at 13.25M and above. A top division of the five
 * strongest leagues: x1.20. */
#define BDO_VALUE_LINE 4500                 /* thousands */
static int32_t value_factor(const PlayerFile *p)
{
    extern uint16_t _avgTeamValueBases[];   /* (the value in thousands by band) */
    extern int8_t _avgTeamValues[];         /* (the band by price index) */
    int32_t v = 0;
    if ((uint8_t)p->price <= 49) {
        const int32_t band = (uint8_t)_avgTeamValues[(uint8_t)p->price];
        v = band >= 1 && band <= 91 ? _avgTeamValueBases[band] : 0;
    }
    if (v < BDO_VALUE_LINE)
        return 55 + 45 * v / BDO_VALUE_LINE;
    const int32_t f = 115 + (v - BDO_VALUE_LINE) / 250;
    return f > 150 ? 150 : f;
}

static int32_t biased(int32_t points, const PlayerFile *p, int32_t g)
{
    points = points * value_factor(p) / 100;
    if (g >= 0 && s_scan->quality[g] != QUALITY_NONE && s_scan->division[g] == 0 && s_scan->top5[s_scan->country[g]])
        points = points * 120 / 100;
    return points;
}

static int32_t scan_b(const TeamFileEx *club, void *ctx)
{
    (void)ctx;
    const int32_t g = global_of(&club->team);
    if (g < 0)
        return 0;
    const BdoSeasonLine l = line_of(g);
    /* (the part of the year its league was not played with players: 1000 none of it was) */
    const int32_t expected = l.teams > 1 ? (l.teams - 1) * 2 : 34;
    int32_t untracked = 1000 - g_bdo.tracked[g] * 1000 / (expected ? expected : 1);
    untracked = untracked < 0 ? 0 : untracked;
    for (int32_t i = 0; i < 16; i++) {
        const PlayerFile *p = &club->players[i];
        if (!p->playerName[0])
            continue;
        int32_t slot = -1;
        for (int32_t s = 0; s < 11; s++)
            if (club->team.playerNumbers[s] == i)
                slot = s;
        const int32_t pos = position_of(p);
        /* His entry: the one made at his club; else (moved in the year) one made elsewhere that no
         * player there answers to -- never a namesake's (two JOAO PEDROs of Brazil, 2026) */
        const BdoEntry *e = 0;
        {
            char nm[23];
            const uint16_t id = team_id(&club->team);
            int32_t own = -1, other = -1;
            copy_name(nm, p->playerName, (int32_t)sizeof nm);
            for (int32_t k = s_head[name_hash(nm, (uint8_t)p->nationality)]; k >= 0; k = s_next[k])
                if (g_bdo.ledger[k].nationality == (uint8_t)p->nationality && same_name(g_bdo.ledger[k].name, p->playerName)) {
                    if (g_bdo.ledger[k].team == id)
                        own = k;
                    else if (other < 0 && !s_claimed[k])
                        other = k;
                }
            if (s_pass == 0) {
                if (own >= 0)
                    s_claimed[own] = 1;
            } else
                e = own >= 0 ? &g_bdo.ledger[own] : other >= 0 ? &g_bdo.ledger[other] : 0;
            if (s_pass == 0) {      /* the yardstick: a league played out, its starters' real against the estimate */
                if (own >= 0 && slot >= 0 && untracked <= 600) {   /* (40 per cent of its season or more) */
                    const int32_t cg = cal_group(pos);
                    cal_keep(s_calReal[cg], real_league(&g_bdo.ledger[own], pos, g));
                    cal_keep(s_calEst[cg], estimate(club, g, slot, &l) * (1000 - untracked) / 1000);
                    s_calN[cg]++;
                }
                continue;
            }
        }
        /* No one wins it two years running (the owner, 2026-12-23): last year's winner -- the holder
         * still, when this year's is voted -- is left out of this vote, wherever he plays now */
        if (g_bdo.holder.year && g_bdo.holder.year + 1 == s_year &&
            (uint8_t)p->nationality == g_bdo.holder.nationality && same_name(g_bdo.holder.name, p->playerName)) {
#ifdef SWOS_SDL_BUILD
            static uint16_t s_saidYear;     /* (once a vote: he can be met in more than one squad) */
            if (s_saidYear != s_year) {
                s_saidYear = s_year;
                fprintf(stderr, "[ballon] %u: %s left out -- last year's winner\n", (unsigned)s_year, g_bdo.holder.name);
            }
#endif
            continue;
        }
        const int32_t real = e ? real_points(e, pos, g) : 0;
        const int32_t est = slot >= 0 ? estimate(club, g, slot, &l) * untracked / 1000 * s_calScale[cal_group(pos)] / 1000 : 0;
        const int32_t tro = player_trophies(club, g, p, slot);
        consider(club, p, biased(real + est + tro, p, g), real, est, tro);
    }
    return 0;
}

/* The winner was the career's: his club is its club, or it is his country's national team. */
static int32_t managed_by_career(uint16_t team, uint8_t nationality, uint16_t clubNo)
{
    if (!clubNo)
        return 0;
    if (team == clubNo)
        return 1;
    return national_file((uint8_t)(clubNo >> 8)) && nationality_of_team(clubNo) == (int32_t)nationality;
}

static void name_winner(void)
{
    BdoHolder *h = &g_bdo.holder;
    const BdoCandidate *w = &s_top[0];
    for (int32_t i = 0; i < 23; i++)
        h->name[i] = w->name[i];
    for (int32_t i = 0; i < 18; i++)
        h->club[i] = w->club[i];
    h->nationality = w->nationality;
    h->team = w->team;
    h->position = w->position;
    h->points = w->points / 10;
    h->year = s_year;
    h->season = _seasonPlaying;
    {   /* (whose: the career's club or national team when he is named -- his trophy too, the owner,
         * 2026-12-23, even if he is sold the day after; and the record's season it is named in) */
        extern uint8_t *GetCurrentSeasonPointer(void);
        const SeasonInformations *si = (const SeasonInformations *)GetCurrentSeasonPointer();
        const int32_t idx = si ? (int32_t)(si - _seasonInformationsArray) : -1;
        h->recordSeason = idx >= 0 && idx < CAREER_MAX_SEASONS ? (uint8_t)idx : 0xFF;
        h->yours = si ? (uint8_t)managed_by_career(h->team, h->nationality, si->clubNo) : 0;
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[ballon] %u: %s of %04x named in record season %d; the career's team %04x: %s\n",
                (unsigned)s_year, h->name, (unsigned)h->team, (int)idx, si ? (unsigned)si->clubNo : 0u,
                h->yours ? "YOURS" : "not yours");
#endif
    }
    /* (on PLAYER RECORDS from now: the list has him when the announcement's CONTINUE is pressed) */
    if (g_bdo.nWinners == BDO_WINNERS) {
        for (int32_t i = 1; i < BDO_WINNERS; i++)
            g_bdo.winners[i - 1] = g_bdo.winners[i];
        g_bdo.nWinners--;
    }
    g_bdo.winners[g_bdo.nWinners++] = *h;
    for (int32_t i = 0; i < 4; i++)
        s_holderLetters[i] = w->letters[i];
    for (int32_t i = 0; i < 5; i++)
        s_holderKit[i] = w->kit[i];
    s_holderFace = w->face;
    s_holderSkills = 0;
    while (s_holderSkills < 3 && w->letters[s_holderSkills])
        s_holderSkills++;
}

int32_t Bdo_YearEnd(void)
{
    if (!Bdo_On())
        return 0;
    const int32_t key = next_key();
    if (key < 0)
        return 0;
    const uint16_t nextYear = calendar_year(key);
#ifdef SWOS_SDL_BUILD
    {
        static uint16_t seen;
        if (nextYear != seen)
            fprintf(stderr, "[ballon] calendar: next match key %d, season %u (%u), year %u, last named %u\n", (int)key,
                    (unsigned)_seasonPlaying, (unsigned)World_SeasonYear(_seasonPlaying), (unsigned)nextYear,
                    (unsigned)g_bdo.lastYear);
        seen = nextYear;
    }
#endif
    if (!g_bdo.lastYear) {                  /* (a career's start: the year it starts in is the first) */
        g_bdo.lastYear = (uint16_t)(nextYear - 1);
        return 0;
    }
    if (nextYear <= g_bdo.lastYear + 1)
        return 0;
    s_year = (uint16_t)(nextYear - 1);
    g_bdo.lastYear = s_year;

    static BdoScan scan;
    s_scan = &scan;
    {
        uint8_t *b = (uint8_t *)&scan;
        for (uint32_t i = 0; i < sizeof scan; i++)
            b[i] = 0;
        for (int32_t i = 0; i < GLOBAL_TEAM_NUMBERS; i++)
            scan.quality[i] = QUALITY_NONE;
    }
    s_nTop = 0;
    if (Career_ForEachWorldClub(scan_a, 0) <= 0)
        return 0;
    weights();
    hash_ledger();
    for (int32_t k = 0; k < BDO_LEDGER; k++)
        s_claimed[k] = 0;
    for (int32_t cg = 0; cg < CAL_GROUPS; cg++) {
        for (int32_t k = 0; k < CAL_TOP; k++)
            s_calReal[cg][k] = s_calEst[cg][k] = 0;
        s_calN[cg] = 0;
    }
    s_pass = 0;                             /* the yardstick, and who answers to which entry */
    Career_ForEachWorldClub(scan_b, 0);
    for (int32_t cg = 0; cg < CAL_GROUPS; cg++) {
        int64_t calReal = 0, calEst = 0;
        for (int32_t k = 0; k < CAL_TOP; k++) {
            calReal += s_calReal[cg][k];
            calEst += s_calEst[cg][k];
        }
        s_calScale[cg] = 1000;
        if (s_calN[cg] >= 4 * CAL_TOP && calEst > 0) {   /* (enough sides to see a top) */
            /* calReal * 1000 / calEst held to 500..3000 -- found by multiplying, not dividing: the
             * Amiga build has no 64-bit divide (-nostdlib, no libgcc). The same number exactly. */
            const int64_t num = calReal * 1000;
            int32_t lo = 500, hi = 3000;
            while (lo < hi) {
                const int32_t mid = (lo + hi + 1) / 2;
                if ((int64_t)mid * calEst <= num)
                    lo = mid;
                else
                    hi = mid - 1;
            }
            s_calScale[cg] = lo;
        }
    }
    s_pass = 1;
    Career_ForEachWorldClub(scan_b, 0);
    if (!s_nTop)
        return 0;
    name_winner();
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[ballon] %u BALLON D'OR: %s (%s, position %u) %d points\n", (unsigned)s_year,
            g_bdo.holder.name, g_bdo.holder.club, (unsigned)g_bdo.holder.position, (int)g_bdo.holder.points);
    for (int32_t i = 0; i < s_nTop; i++)
        fprintf(stderr, "[ballon]   %2d. %-22s %-17s pos %u nat %3u  %5d = real %5d + estimated %5d + trophies %5d"
                "  (club %04X: %u league matches tracked)\n",
                (int)(i + 1), s_top[i].name, s_top[i].club, (unsigned)s_top[i].position, (unsigned)s_top[i].nationality,
                (int)(s_top[i].points / 10), (int)(s_top[i].real / 10), (int)(s_top[i].estimated / 10),
                (int)(s_top[i].trophies / 10), (unsigned)s_top[i].team, (unsigned)s_top[i].tracked);
    {
        int32_t lw = 0;
        for (int32_t c = 0; c < 256; c++)
            if (scan.countryN[c] && scan.weight[c] >= 60)
                fprintf(stderr, "%s[ballon]   league %u weight %u%%%s", lw++ % 4 ? "  " : "\n", (unsigned)c,
                        (unsigned)scan.weight[c], scan.top5[c] ? " (top five)" : "");
        fprintf(stderr, "\n[ballon]   estimate scales: keepers %d (%d), defenders %d (%d), midfield %d (%d), strikers %d (%d) -- per mille (starters seen)",
                (int)s_calScale[0], (int)s_calN[0], (int)s_calScale[1], (int)s_calN[1], (int)s_calScale[2], (int)s_calN[2],
                (int)s_calScale[3], (int)s_calN[3]);
        fprintf(stderr, "\n[ballon]   ledger %u players, %u trophies\n", (unsigned)g_bdo.nLedger,
                (unsigned)g_bdo.nTrophies);
    }
#endif
    /* (a new year: its events from nothing; the trophies of the year just named go) */
    g_bdo.nLedger = 0;
    for (int32_t i = 0; i < GLOBAL_TEAM_NUMBERS; i++)
        g_bdo.tracked[i] = 0;
    {
        uint16_t k = 0;
        for (uint16_t i = 0; i < g_bdo.nTrophies; i++)
            if (g_bdo.trophies[i].year > s_year)
                g_bdo.trophies[k++] = g_bdo.trophies[i];
        g_bdo.nTrophies = k;
        k = 0;
        for (uint16_t i = 0; i < g_bdo.nReal; i++)
            if (g_bdo.real[i].year > s_year)
                g_bdo.real[k++] = g_bdo.real[i];
        g_bdo.nReal = k;
    }
    show_announcement();                    /* (the screen: CONTINUE, then on to the match) */
    return 1;
}

/* ==== The Golden Boot (the owner, 2026-12-23) ==========================================================
 * Named once a season, at its end: the season's best scorer, his club's goals and his country's, ranked
 * by WEIGHTED points (the owner: a goal at the very top counts for more) -- a league goal at its league's
 * weight (the five strongest top divisions x2.0, the next 16 x1.5, every other x1.0; halved a division
 * down), a domestic cup's the same, the Champions League x2.0, the Europa League x1.75, the Conference
 * League x1.5 (another continent's club cups x1.75), the World Cup x2.0, a continental championship
 * x1.75, other internationals x1.0 -- and shown in plain goals.
 * The goals are the game's own: every league of the world is worked out with scorers in the season end's
 * update, and its teams' goal counters are read as each one finishes (Bdo_LeagueFinished: GoldenBoot_
 * League), the live copies (the career's club, Europe's clubs) once it is done. A season's European and
 * international goals by competition are counted as they are scored (Bdo_Scored: g_gbSeason). In a club
 * career no international is played with scorers: a player's goals for his country are estimated -- 10
 * internationals a season, and his nation's matches in the summer's finals when it played in them, at
 * its rate (its ranking: 1.2 to 2.8 goals a match, the finals at four fifths of it), his share of its best 11 by value (a third of it among the next 12) -- 0 outside its best 23;
 * his country's line is not shown without a goal. Then the screen (goldenBootMenu) at the next menu
 * between matches. Nothing here draws the game's random numbers. */
#include "player_records.h"

extern int32_t Career_PeekTeam(uint16_t teamId, TeamFileEx *out);

/* the weights (per cent) */
static const uint8_t kGbClassW[BDO_CLASSES] = { 100, 100, 200, 175, 150, 175, 200, 175, 100, 100 };
#define GB_TOP5_W  200
#define GB_NEXT_W  150
#define GB_REST_W  100
#define GB_NEXT_N  16                   /* (the top divisions ranked 6th to 21st) */

GbSeasonGoals g_gbSeason[GB_SEASON_GOALS];
uint16_t      g_gbSeasonN;
GbCandidate   g_gbCand[GB_CANDIDATES];
uint16_t      g_gbCandN;

static uint8_t   s_gbCountryW[256];     /* a top division's weight (per cent); 0 not known */
static int32_t   s_gbWeightsReady;
#define GB_NAT_TOP 23
typedef struct {
    uint8_t price[GB_NAT_TOP];
    uint8_t weight[GB_NAT_TOP];         /* share_weight */
    uint8_t n;
} GbNation;
static GbNation *s_gbNat;               /* [NATIONALITY_CODES] */
static int32_t   s_gbNatPts[NATIONALITY_CODES];   /* the ranking's points (hundredths); 0 none */
static int32_t   s_gbPtsLo, s_gbPtsHi;
static uint8_t   s_gbSeason = 0xFF;     /* the season ending (_seasonPlaying), from Bdo_SeasonEnd */
static uint16_t  s_gbYear;
static uint8_t   s_gbCalendar, s_gbRecord = 0xFF;
static int32_t   s_gbPending;           /* named, not yet announced */
static GoldenBootWinner s_gbWinner;     /* the one announced */
static uint8_t   s_gbClubKit[5], s_gbNatKit[5], s_gbFace, s_gbHasNatKit;
static char      s_gbNatName[18];

/* ---- the season's European and international goals ---- */

static int32_t gb_class_counted(int32_t c)
{
    return c >= C_CL;                   /* (a club's continental cups and the national teams' matches) */
}

static void gb_scored(const PlayerFile *p, int32_t c, uint8_t goals, uint16_t column)
{
    char nm[23];
    copy_name(nm, p->playerName, (int32_t)sizeof nm);
    GbSeasonGoals *e = 0;
    for (uint16_t i = 0; i < g_gbSeasonN && !e; i++)
        if (g_gbSeason[i].nationality == (uint8_t)p->nationality && same_name(g_gbSeason[i].name, p->playerName))
            e = &g_gbSeason[i];
    if (!e) {
        if (g_gbSeasonN >= GB_SEASON_GOALS)
            return;
        e = &g_gbSeason[g_gbSeasonN++];
        uint8_t *b = (uint8_t *)e;
        for (uint32_t i = 0; i < sizeof *e; i++)
            b[i] = 0;
        for (int32_t i = 0; i < 23; i++)
            e->name[i] = nm[i];
        e->nationality = (uint8_t)p->nationality;
    }
    add8(&e->goals[c], goals);
    if (c >= C_CL && c <= C_CONTI_CLUB && column < 4)
        add8(&e->inColumn[column], goals);
}

static const GbSeasonGoals *gb_season_of(const char *name, uint8_t nat)
{
    for (uint16_t i = 0; i < g_gbSeasonN; i++)
        if (g_gbSeason[i].nationality == nat && strcmp(g_gbSeason[i].name, name) == 0)
            return &g_gbSeason[i];
    return 0;
}

/* ---- the weights ---- */

/* The top divisions' weights, by their clubs' strength (the Ballon d'Or's scan): once a season. */
static void gb_weights(void)
{
    static BdoScan scan;
    s_scan = &scan;
    uint8_t *b = (uint8_t *)&scan;
    for (uint32_t i = 0; i < sizeof scan; i++)
        b[i] = 0;
    for (int32_t i = 0; i < GLOBAL_TEAM_NUMBERS; i++)
        scan.quality[i] = QUALITY_NONE;
    for (int32_t c = 0; c < 256; c++)
        s_gbCountryW[c] = 0;
    s_gbWeightsReady = 0;
    if (Career_ForEachWorldClub(scan_a, 0) <= 0)
        return;
    weights();
    uint8_t ranked[256];
    for (int32_t c = 0; c < 256; c++)
        ranked[c] = 0;
    for (int32_t k = 0; k < 5 + GB_NEXT_N; k++) {
        int32_t best = -1;
        for (int32_t c = 0; c < 256; c++)
            if (scan.countryN[c] && !ranked[c] && (best < 0 || scan.countrySum[c] * scan.countryN[best] >
                                                   scan.countrySum[best] * scan.countryN[c]))
                best = c;
        if (best < 0)
            break;
        ranked[best] = 1;
        s_gbCountryW[best] = (uint8_t)(k < 5 ? GB_TOP5_W : GB_NEXT_W);
    }
    for (int32_t c = 0; c < 256; c++)
        if (scan.countryN[c] && !s_gbCountryW[c])
            s_gbCountryW[c] = GB_REST_W;
    s_gbWeightsReady = 1;
}

static int32_t gb_league_w(uint8_t country, uint8_t division)
{
    int32_t w = s_gbCountryW[country] ? s_gbCountryW[country] : GB_REST_W;
    for (int32_t d = division; d > 0 && w > 1; d--)
        w /= 2;
    return w;
}

/* A candidate's club goals and points (x 100). A goal counter is the competition's SLOT, not its
 * kind, and a continental goal may or may not be in one (a live copy's counters have them, a team
 * file's not): his continental goals are counted by competition as they were scored (g_gbSeason),
 * with the counter each went into -- taken out of that counter, so each goal is counted once (the
 * owner, 2026-12-24: Jonathan David's Copa del Rey goals were taken for his Champions League ones).
 * The counters' rest at his league's weight, the continental at their competitions'. */
static void gb_club(const GbCandidate *c, int32_t *goals, int32_t *pts)
{
    const int32_t lw = gb_league_w(c->country, c->division);
    int32_t domestic = 0, cont = 0, contPts = 0;
    const GbSeasonGoals *s = gb_season_of(c->name, c->nationality);
    for (int32_t k = 0; k < 4; k++) {
        const int32_t in = s ? s->inColumn[k] : 0;
        domestic += c->g[k] > in ? c->g[k] - in : 0;
    }
    if (s)
        for (int32_t k = C_CL; k <= C_CONTI_CLUB; k++) {
            cont += s->goals[k];
            contPts += s->goals[k] * kGbClassW[k];
        }
    *goals = domestic + cont;
    *pts = domestic * lw + contPts;
}

/* ---- the candidates: every scorer seen, the best GB_CANDIDATES kept ---- */

static int32_t gb_cand_pts(const GbCandidate *c)
{
    int32_t g, p;
    gb_club(c, &g, &p);
    return p;
}

/* division < 0: a cup's clubs -- a scorer seen already keeps his league's division, a new one the
 * club's file's. */
static void gb_seen(const TeamFileEx *tx, int32_t division)
{
    const uint16_t id = team_id(&tx->team);
    const uint8_t country = World_FileCountry(tx->team.countryNumber);
    for (int32_t i = 0; i < 16; i++) {
        const PlayerFile *p = &tx->players[i];
        if (!p->playerName[0] || !(p->goalStats[0] | p->goalStats[1] | p->goalStats[2] | p->goalStats[3]))
            continue;
        GbCandidate *c = 0;
        for (uint16_t k = 0; k < g_gbCandN && !c; k++)
            if (g_gbCand[k].team == id && g_gbCand[k].nationality == (uint8_t)p->nationality &&
                same_name(g_gbCand[k].name, p->playerName))
                c = &g_gbCand[k];
        GbCandidate n;
        if (!c) {
            uint8_t *b = (uint8_t *)&n;
            for (uint32_t k = 0; k < sizeof n; k++)
                b[k] = 0;
            copy_name(n.name, p->playerName, (int32_t)sizeof n.name);
            n.nationality = (uint8_t)p->nationality;
            n.team = id;
            c = &n;
        }
        copy_name(c->club, tx->team.teamName, (int32_t)sizeof c->club);
        c->country = country;
        if (division >= 0 || c == &n)
            c->division = (uint8_t)(division >= 0 ? division : tx->team.league);
        c->position = (uint8_t)position_of(p);
        c->face = (uint8_t)((p->positionAndFace & PF_FACE_MASK) >> PF_FACE_SHIFT);
        c->kit[0] = tx->team.prShirtType;
        c->kit[1] = tx->team.prStripesColor;
        c->kit[2] = tx->team.prBasicColor;
        c->kit[3] = tx->team.prShortsColor;
        c->kit[4] = tx->team.prSocksColor;
        c->price = (uint8_t)p->price;
        c->share = (uint8_t)share_weight(p);
        for (int32_t k = 0; k < 4; k++)
            c->g[k] = p->goalStats[k] > c->g[k] ? p->goalStats[k] : c->g[k];
        if (c != &n)
            continue;
        if (g_gbCandN < GB_CANDIDATES) {
            g_gbCand[g_gbCandN++] = n;
            continue;
        }
        int32_t least = 0;              /* (full: the one with the fewest points goes, if fewer) */
        for (uint16_t k = 1; k < g_gbCandN; k++)
            if (gb_cand_pts(&g_gbCand[k]) < gb_cand_pts(&g_gbCand[least]))
                least = k;
        if (gb_cand_pts(&n) > gb_cand_pts(&g_gbCand[least]))
            g_gbCand[least] = n;
    }
}

/* A league finished (Bdo_LeagueFinished): its teams' scorers as they stand. */
static void gb_league(const DIYCompetitionEx *c, int32_t n, uint8_t division)
{
    if (!s_gbWeightsReady)
        return;                         /* (before the season end: the weights come with it) */
    for (int32_t k = 0; k < n; k++) {
        const DIYTeamStats *st = (const DIYTeamStats *)((const uint8_t *)&c->base +
                                                        c->matchData.league.teamEntryOffsets[k] + DIY_STANDINGS_OFFSET);
        const TeamFileEx *tx = (const TeamFileEx *)diy_resolve_team(st->teamSelOffset);
        if (tx && !national_file(tx->team.countryNumber))
            gb_seen(tx, division);
    }
}

/* The live clubs' goals, and the career's country's from its file (its counters are the season's). A
 * club's file elsewhere keeps the counters of the last season the career was in its country, never
 * cleared since: never read (the owner, 2026-12-24: Raphinha's 47, 5 and 15 for Inter, the same five
 * seasons running, from the season the manager left Italy). */
extern int32_t Career_ForEachClubLive;
static int32_t s_gbLiveCountry = -1;
static int32_t gb_scan_live(const TeamFileEx *club, void *ctx)
{
    (void)ctx;
    if (Career_ForEachClubLive || World_FileCountry(club->team.countryNumber) == s_gbLiveCountry)
        gb_seen(club, club->team.league);
    return 0;
}

/* ---- his country's goals ---- */

static int32_t gb_scan_nat(const TeamFileEx *club, void *ctx)
{
    (void)ctx;
    for (int32_t i = 0; i < 16; i++) {
        const PlayerFile *p = &club->players[i];
        const uint8_t nat = (uint8_t)p->nationality, price = (uint8_t)p->price;
        if (!p->playerName[0] || nat >= NATIONALITY_CODES || position_of(p) == 0)
            continue;
        GbNation *g = &s_gbNat[nat];
        int32_t at = g->n;
        while (at > 0 && g->price[at - 1] < price)
            at--;
        if (at >= GB_NAT_TOP)
            continue;
        if (g->n < GB_NAT_TOP)
            g->n++;
        for (int32_t k = g->n - 1; k > at; k--) {
            g->price[k] = g->price[k - 1];
            g->weight[k] = g->weight[k - 1];
        }
        g->price[at] = price;
        g->weight[at] = (uint8_t)share_weight(p);
    }
    return 0;
}

/* A figure 80..120 (per cent) of a name and the season: the estimates' variety. */
static int32_t gb_vary(const char *name, uint8_t nat, int32_t salt)
{
    uint32_t h = 2166136261u ^ nat ^ ((uint32_t)s_gbYear * 2654435761u) ^ (uint32_t)salt;
    for (int32_t i = 0; name[i]; i++)
        h = (h ^ (uint8_t)name[i]) * 16777619u;
    return 80 + (int32_t)((h >> 8) % 41u);
}

static const char *gb_nat_code(int32_t nat);
/* His country's goals a match (x 100): 1.2 for the weakest to 2.8 for the strongest, by the year's points
 * (the owner, 2026-12-24: the estimates were light beside the real 2026 -- Kane, Mbappe, Haaland score
 * 8-15 a season for their countries; it was 1 to 2.2). */
static int32_t gb_nat_rate(uint8_t nat)
{
    const int32_t f = s_gbPtsHi > s_gbPtsLo ? (s_gbNatPts[nat] - s_gbPtsLo) * 100 / (s_gbPtsHi - s_gbPtsLo) : 50;
    return 120 + 160 * f / 100;
}

/* His country's matches this season: 10 ordinary internationals, and its matches in this summer's
 * finals when it played in them -- 3 in its group, one more a round it won (the World Cup's winner 8),
 * every nation in the field, not only the winner (the owner, 2026-12-24; it was 6 for the winner alone).
 * `finalsW` that tournament's weight. The finals are scored at four fifths of the rate (stronger sides). */
enum { GB_NAT_MATCHES = 10 };
static int32_t gb_nat_finals(uint8_t nat, int32_t *finalsW)
{
    *finalsW = kGbClassW[nat < NATIONALITY_CODES && s_gbFinalsWc[nat] ? C_WC : C_NAT_FINALS];
    return nat < NATIONALITY_CODES ? s_gbFinalsGames[nat] : 0;
}

/* A club player's estimated goals for his country this season and their points (x 100), for the part of
 * its ordinary internationals and of its finals NOT played with scorers in the career (`left*` x 1000:
 * all of them, 1000, when none were). */
static void gb_nat_estimate(const GbCandidate *c, int32_t leftOther, int32_t leftFinals, int32_t *goals, int32_t *pts)
{
    *goals = *pts = 0;
    const uint8_t nat = c->nationality;
    if (nat >= NATIONALITY_CODES || !s_gbNatPts[nat] || c->position == 0)
        return;
    const GbNation *g = &s_gbNat[nat];
    /* His share of the goals: his weight SQUARED against his country's best 11's -- a country's goals
     * go mostly to its best finisher (a Kane takes some 40% of England's), not spread across every
     * attacker and midfielder (the owner, 2026-12-23: 3, 3 and 2 a season were light) */
    int32_t sum11 = 0, rank = 0;
    for (int32_t k = 0; k < g->n && k < 11; k++)
        sum11 += (int32_t)g->weight[k] * g->weight[k];
    while (rank < g->n && g->price[rank] > c->price)
        rank++;
    if (rank >= g->n || !sum11)
        return;                         /* (outside his country's best 23: no caps) */
    int32_t share = (int32_t)c->share * c->share * 1500 / sum11;   /* x 1000 (and half again: a country's */
    share = share > 450 ? 450 : share;                              /*  main striker's ~35%) */
    if (rank >= 11)
        share /= 3;
    int32_t finalsW;
    const int32_t finals = gb_nat_finals(nat, &finalsW), rate = gb_nat_rate(nat);   /* (goals a match x 100) */
    const int32_t v = gb_vary(c->name, nat, 1);
    const int32_t other1000 = GB_NAT_MATCHES * rate * share * 9 / 1000 * v / 100 * leftOther / 1000;   /* x 1000 */
    const int32_t finals1000 = finals * rate * 4 / 5 * share * 9 / 1000 * v / 100 * leftFinals / 1000;
    const int32_t og = (other1000 + 500) / 1000, fg = (finals1000 + 500) / 1000;
    *goals = og + fg;
    *pts = og * kGbClassW[C_NAT_OTHER] + fg * finalsW;
}

/* His goals for his country this season and their points: the real ones (counted as scored) and an
 * estimate for the rest of its season. A club career plays only some internationals (a few qualifiers;
 * the background's tournaments have no scorers): its country's real goals, against the goals its season
 * would bring, say how much of that season is left to estimate (the owner, 2026-12-23: Kane 0 for
 * England, which had played two qualifiers he did not score in). */
static int32_t s_gbNatPlayed;               /* (any country's: the log's) */
static const char *gb_nat_code(int32_t nat)     /* (the log's) */
{
    extern uint8_t _shortCountryNames[];
    static char code[4];
    for (int32_t i = 0; i < 3; i++)
        code[i] = (char)_shortCountryNames[nat * 3 + i];
    code[3] = 0;
    return code;
}
static uint8_t s_gbNatReal[NATIONALITY_CODES];   /* 1 its ordinary internationals', 2 its finals' */
static uint16_t s_gbNatGoals[NATIONALITY_CODES][2]; /* its real goals: ordinary internationals, finals */
static void gb_nat(const GbCandidate *c, int32_t *goals, int32_t *pts)
{
    const uint8_t nat = c->nationality;
    int32_t left[2] = { 1000, 1000 };
    if (nat < NATIONALITY_CODES) {
        int32_t finalsW;
        const int32_t expect[2] = { GB_NAT_MATCHES * gb_nat_rate(nat), gb_nat_finals(nat, &finalsW) * gb_nat_rate(nat) * 4 / 5 };
        for (int32_t k = 0; k < 2; k++)
            if (s_gbNatGoals[nat][k])
                left[k] = expect[k] > s_gbNatGoals[nat][k] * 100 ?
                          1000 - s_gbNatGoals[nat][k] * 100 * 1000 / expect[k] : 0;
    }
    gb_nat_estimate(c, left[0], left[1], goals, pts);
    const GbSeasonGoals *s = nat < NATIONALITY_CODES && s_gbNatReal[nat] ? gb_season_of(c->name, nat) : 0;
    if (s)
        for (int32_t k = C_WC; k <= C_NAT_OTHER; k++) {
            *goals += s->goals[k];
            *pts += s->goals[k] * kGbClassW[k];
        }
}

/* ---- the season ---- */

/* The season ends (Bdo_SeasonEnd, before the update): which season, and the weights for its leagues. */
static void gb_season_ends(void)
{
    extern uint8_t *GetCurrentSeasonPointer(void);
    const Competition *c = (const Competition *)_currentCompetitionPtr;
    s_gbSeason = _seasonPlaying;
    s_gbYear = World_SeasonYear(_seasonPlaying);
    s_gbCalendar = (uint8_t)(c && (uint8_t)c->beginMonth < 40);
    const SeasonInformations *si = (const SeasonInformations *)GetCurrentSeasonPointer();
    const int32_t idx = si ? (int32_t)(si - _seasonInformationsArray) : -1;
    s_gbRecord = idx >= 0 && idx < CAREER_MAX_SEASONS ? (uint8_t)idx : 0xFF;
    if (GoldenBoot_WinnerCount() && GoldenBoot_Winner(0)->year == s_gbYear) {
        s_gbSeason = 0xFF;              /* (named already: at FINISH SEASON, GoldenBoot_FinishSeason) */
        s_gbWeightsReady = 0;
        return;
    }
    gb_weights();
    s_gbLiveCountry = national_file(_careerTeam.team.countryNumber) ? -1 :
                      (int32_t)World_FileCountry(_careerTeam.team.countryNumber);
    if (s_gbWeightsReady)               /* (the live clubs before the update clears a thing: the career's */
        Career_ForEachWorldClub(gb_scan_live, 0);   /*  country's cups' goals with them) */
}

typedef struct { const GbCandidate *c; int32_t clubGoals, clubPts, natGoals, natPts; } GbRanked;

void GoldenBoot_SeasonEnd(void)
{
    if (!Bdo_On() || s_gbSeason == 0xFF)
        return;
    static GbNation nations[NATIONALITY_CODES];
    s_gbNat = nations;
    {
        uint8_t *b = (uint8_t *)nations;
        for (uint32_t i = 0; i < sizeof nations; i++)
            b[i] = 0;
    }
    /* (no scan of the clubs' goals here: they were read as the update began (gb_season_ends) and as each
     * league and cup ended; by now the team cache can hold a club's copy from seasons ago -- Raphinha's
     * same 47 for Inter, season after season -- the owner, 2026-12-24) */
    Career_ForEachWorldClub(gb_scan_nat, 0);
    {   /* (the nations' strength: the ranking) */
        const int32_t nRank = NatRank_Snapshot(s_rank);
        s_gbPtsLo = 0x7FFFFFFF;
        s_gbPtsHi = 0;
        for (int32_t n = 0; n < NATIONALITY_CODES; n++)
            s_gbNatPts[n] = 0;
        for (int32_t i = 0; i < nRank; i++) {
            const int32_t nat = nationality_of_team(s_rank[i].team);
            if (nat < 0 || nat >= NATIONALITY_CODES)
                continue;
            s_gbNatPts[nat] = s_rank[i].points > 0 ? s_rank[i].points : 1;
            s_gbPtsLo = s_gbNatPts[nat] < s_gbPtsLo ? s_gbNatPts[nat] : s_gbPtsLo;
            s_gbPtsHi = s_gbNatPts[nat] > s_gbPtsHi ? s_gbNatPts[nat] : s_gbPtsHi;
        }
    }
    s_gbNatPlayed = 0;
    for (int32_t k = 0; k < NATIONALITY_CODES; k++)
        s_gbNatReal[k] = 0, s_gbNatGoals[k][0] = s_gbNatGoals[k][1] = 0;
    for (uint16_t i = 0; i < g_gbSeasonN; i++) {
        const GbSeasonGoals *s = &g_gbSeason[i];
        for (int32_t k = C_WC; k <= C_NAT_OTHER; k++)
            if (s->goals[k] && s->nationality < NATIONALITY_CODES) {
                s_gbNatPlayed = 1;
                s_gbNatReal[s->nationality] |= (uint8_t)(k <= C_NAT_FINALS ? 2 : 1);
                s_gbNatGoals[s->nationality][k <= C_NAT_FINALS ? 1 : 0] += s->goals[k];
            }
    }
    for (int32_t k = 0; k < NATIONALITY_CODES; k++)
        if (s_gbNatReal[k])
            fprintf(stderr, "[goldenboot] %s: %u real goals in its internationals, %u in finals (the rest estimated)\n",
                    gb_nat_code(k), s_gbNatGoals[k][0], s_gbNatGoals[k][1]);
    {   /* (the summer's finals each nation played: the estimate's extra matches) */
        int32_t any = 0;
        for (int32_t k = 0; k < NATIONALITY_CODES; k++)
            if (s_gbFinalsGames[k]) {
                fprintf(stderr, "%s %s %u%s", any ? "," : "[goldenboot] the summer's finals' matches:",
                        gb_nat_code(k), (unsigned)s_gbFinalsGames[k], s_gbFinalsWc[k] ? " (WC)" : "");
                any = 1;
            }
        if (any)
            fprintf(stderr, "\n");
    }
    /* the ranking: points, then goals */
    GbRanked top[10];
    int32_t nTop = 0;
    for (uint16_t i = 0; i < g_gbCandN; i++) {
        GbRanked r;
        r.c = &g_gbCand[i];
        gb_club(r.c, &r.clubGoals, &r.clubPts);
        gb_nat(r.c, &r.natGoals, &r.natPts);
        const int32_t pts = r.clubPts + r.natPts, goals = r.clubGoals + r.natGoals;
        int32_t at = nTop;
        while (at > 0 && (top[at - 1].clubPts + top[at - 1].natPts < pts ||
                          (top[at - 1].clubPts + top[at - 1].natPts == pts &&
                           top[at - 1].clubGoals + top[at - 1].natGoals < goals)))
            at--;
        if (at >= 10)
            continue;
        if (nTop < 10)
            nTop++;
        for (int32_t k = nTop - 1; k > at; k--)
            top[k] = top[k - 1];
        top[at] = r;
    }
    const uint8_t season = s_gbSeason;
    s_gbSeason = 0xFF;                  /* (once a season) */
    s_gbWeightsReady = 0;
    if (!nTop) {
        g_gbCandN = g_gbSeasonN = 0;
        return;
    }
    const GbRanked *wr = &top[0];
    const GbCandidate *w = wr->c;
    GoldenBootWinner *gw = &s_gbWinner;
    {
        uint8_t *b = (uint8_t *)gw;
        for (uint32_t i = 0; i < sizeof *gw; i++)
            b[i] = 0;
    }
    for (int32_t i = 0; i < 23; i++)
        gw->name[i] = w->name[i];
    for (int32_t i = 0; i < 18; i++)
        gw->club[i] = w->club[i];
    gw->nationality = w->nationality;
    gw->year = s_gbYear;
    gw->calendar = s_gbCalendar;
    gw->clubGoals = (uint16_t)wr->clubGoals;
    gw->nationalGoals = (uint16_t)wr->natGoals;
    gw->team = w->team;
    gw->position = w->position;
    gw->recordSeason = s_gbRecord;
    gw->nationalTeam = 0xFFFF;
    {
        const NationalTeamRecord *r = (const NationalTeamRecord *)_nationalTeams;
        for (uint16_t i = 0; i < _numNationalTeams; i++, r++)
            if (r->nationalityCode == w->nationality) {
                gw->nationalTeam = PACK_BE_U16(r->countryNumber, r->teamOrdinal);
                break;
            }
    }
    {
        const uint16_t clubNo = s_gbRecord != 0xFF ? _seasonInformationsArray[s_gbRecord].clubNo : 0;
        gw->yours = (uint8_t)managed_by_career(gw->team, gw->nationality, clubNo);
    }
    GoldenBoot_Add(gw);
    /* (the screen's kits: his club's home kit and, with goals for it, his country's) */
    for (int32_t i = 0; i < 5; i++)
        s_gbClubKit[i] = w->kit[i];
    s_gbFace = w->face;
    s_gbHasNatKit = 0;
    s_gbNatName[0] = 0;
    if (gw->nationalTeam != 0xFFFF && gw->nationalGoals) {
        static TeamFileEx nt;
        if (Career_PeekTeam(gw->nationalTeam, &nt)) {
            s_gbNatKit[0] = nt.team.prShirtType;
            s_gbNatKit[1] = nt.team.prStripesColor;
            s_gbNatKit[2] = nt.team.prBasicColor;
            s_gbNatKit[3] = nt.team.prShortsColor;
            s_gbNatKit[4] = nt.team.prSocksColor;
            s_gbHasNatKit = 1;
            copy_name(s_gbNatName, nt.team.teamName, (int32_t)sizeof s_gbNatName);
        }
    }
    s_gbPending = 1;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[goldenboot] season %u (%u): %s (%s) %d club + %d national = %d goals, %d points; record "
            "season %d, %s; %u scorers kept, %u with European/international goals, internationals %s\n",
            (unsigned)season, (unsigned)s_gbYear, gw->name, gw->club, (int)gw->clubGoals, (int)gw->nationalGoals,
            (int)(gw->clubGoals + gw->nationalGoals), (int)((wr->clubPts + wr->natPts) / 100), (int)s_gbRecord,
            gw->yours ? "YOURS" : "not yours", (unsigned)g_gbCandN, (unsigned)g_gbSeasonN,
            s_gbNatPlayed ? "played (real)" : "not played (estimated)");
    for (int32_t i = 0; i < nTop; i++) {
        const GbSeasonGoals *s = gb_season_of(top[i].c->name, top[i].c->nationality);
        int32_t cont = 0;
        for (int32_t k = C_CL; s && k <= C_CONTI_CLUB; k++)
            cont += s->goals[k];
        fprintf(stderr, "[goldenboot]   %2d. %-22s %-17s nat %3u div %u (x%d.%02d)  club %3d (counters %u %u %u %u, "
                "continental %d of them in counters %d) "
                "national %3d  total %3d  points %4d\n", (int)(i + 1), top[i].c->name, top[i].c->club, (unsigned)top[i].c->nationality,
                (unsigned)top[i].c->division, (int)(gb_league_w(top[i].c->country, top[i].c->division) / 100),
                (int)(gb_league_w(top[i].c->country, top[i].c->division) % 100), (int)top[i].clubGoals,
                (unsigned)top[i].c->g[0], (unsigned)top[i].c->g[1], (unsigned)top[i].c->g[2], (unsigned)top[i].c->g[3],
                (int)cont, s ? (int)(s->inColumn[0] + s->inColumn[1] + s->inColumn[2] + s->inColumn[3]) : 0,
                (int)top[i].natGoals, (int)(top[i].clubGoals + top[i].natGoals),
                (int)((top[i].clubPts + top[i].natPts) / 100));
    }
#else
    (void)season;
#endif
    g_gbCandN = g_gbSeasonN = 0;        /* (the next season's from nothing) */
}

/* The season playing's Golden Boot named already (at FINISH SEASON; a save from its options screen:
 * not -- the update names it then, its matches counted). */
static int32_t gb_named_this_season(void)
{
    return GoldenBoot_WinnerCount() && GoldenBoot_Winner(0)->year == World_SeasonYear(_seasonPlaying);
}

/* A domestic cup played out in the season's update (career_season.c careerCompetitionFinished): its
 * clubs' cup goals, as they stand (the selection is the cup's). */
extern uint16_t _numSelectedTeams;

void GoldenBoot_CupFinished(void)
{
    if (!Bdo_On() || !s_gbWeightsReady)
        return;
    for (uint16_t i = 0; i < _numSelectedTeams && i < SELECTED_TEAMS_MAX; i++)
        if (_selectedTeams[i].team.teamName[0] && !national_file(_selectedTeams[i].team.countryNumber))
            gb_seen(&_selectedTeams[i], -1);
}

static void gb_show_announcement(void);

int32_t GoldenBoot_Announce(void)
{
    if (!s_gbPending || !Bdo_On())
        return 0;
    s_gbPending = 0;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[goldenboot] announced (season %u playing)\n", (unsigned)_seasonPlaying);
#endif
    gb_show_announcement();
    return 1;
}

int32_t Bdo_RecordWon(int32_t season)
{
    if (!Bdo_On() || season < 0 || season >= CAREER_MAX_SEASONS)
        return 0;
    for (uint16_t i = 0; i < g_bdo.nWinners; i++) {
        const BdoHolder *w = &g_bdo.winners[i];
        /* (an older save's: the season of his year, and whether that season's club was his) */
        const int32_t s = w->recordSeason != 0xFF ? w->recordSeason : (int32_t)w->year - (int32_t)World_FirstYear();
        if (s != season)
            continue;
        if (w->yours != 0xFF ? w->yours
                             : managed_by_career(w->team, w->nationality, _seasonInformationsArray[season].clubNo))
            return 1;
    }
    return 0;
}

/* The small Ballon d'Or: the announcement's gold football, no base, 12 x 12 at 1x -- on PLAYER RECORDS,
 * TROPHY ROOM and MANAGEMENT RECORD (the owner, 2026-12-29; it was a ball on a rock and plinth). Too
 * small for seams: flat panels, neighbours told apart by tone, the tones between two colours
 * checkered. */
static const char *const kSmallBall[BDO_BALL_H] = {
    "....6f56....",
    "..ffff6565..",
    ".f6ffff6664.",
    ".666ff56664.",
    "6fff66556644",
    "6fff66656644",
    "6fff66655544",
    "55f566555544",
    ".5565655554.",
    ".5556565544.",
    "..44544444..",
    "....4444....",
};

void Bdo_DrawSmallBall(int32_t cx, int32_t top)
{
    for (int32_t y = 0; y < BDO_BALL_H; y++)
        for (int32_t x = 0; x < BDO_BALL_W; x++) {
            const char ch = kSmallBall[y][x];
            const uint16_t c = ch == 'f' ? 15 : (ch >= '1' && ch <= '9') ? (uint16_t)(ch - '0') : 0;
            if (c)
                FillRectangle((uint16_t)(cx - BDO_BALL_W / 2 + x), (uint16_t)(top + y), 1, 1, c);
        }
}

int32_t Bdo_WinnerCount(void)
{
    return Bdo_On() ? g_bdo.nWinners : 0;
}

const BdoHolder *Bdo_Winner(int32_t newest)
{
    if (newest < 0 || newest >= Bdo_WinnerCount())
        return 0;
    return &g_bdo.winners[g_bdo.nWinners - 1 - newest];
}

const BdoHolder *Bdo_Holder(void)
{
    /* (his until the next winner is named -- across the season's end: "a passing of the torch", the
     *  owner 2026-12-23; it lasted to the season's end before) */
    if (!Bdo_On() || !g_bdo.holder.year)
        return 0;
    return &g_bdo.holder;
}

int32_t Bdo_IsHolder(const PlayerFile *p)
{
    const BdoHolder *h = Bdo_Holder();
    return h && (uint8_t)p->nationality == h->nationality && same_name(h->name, p->playerName);
}

/* ---- the holder's boost ---- */

extern void FormTopSkillsString(uint8_t *dst, PlayerFile *playerFile);

int32_t Bdo_MainSkills(const PlayerFile *p, uint8_t index[3], char letters[4])
{
    /* (the letters the game shows: FormTopSkillsString, which takes the player's record as GetPlayer
     *  gives it -- the team header's size before the PlayerFile) */
    uint8_t buf[8];
    for (int32_t i = 0; i < 8; i++)
        buf[i] = 0;
    FormTopSkillsString(buf, (PlayerFile *)((uint8_t *)p - sizeof(TeamFile)));
    int32_t n = 0;
    for (int32_t i = 0; i < 3 && buf[i]; i++) {
        static const char kLetters[] = "PVHTCSF";      /* PlayerInfo's order: passing .. finishing */
        int32_t k = 0;
        while (kLetters[k] && kLetters[k] != (char)(buf[i] & 0xDF))
            k++;
        if (!kLetters[k])
            continue;
        if (letters)
            letters[n] = kLetters[k];
        if (index)
            index[n] = (uint8_t)k;
        n++;
    }
    if (letters)
        letters[n] = 0;
    return n;
}

static const PlayerInfo *s_holderInfo[2];      /* (this match's holder on each side, or none) */

void Bdo_AdjustMatchSkills(int32_t side, uint16_t playerIdx, const PlayerFile *p, PlayerInfo *pi)
{
    side &= 1;
    if (s_holderInfo[side] == pi)
        s_holderInfo[side] = 0;
    if (!Bdo_IsHolder(p))
        return;
    s_holderInfo[side] = pi;
    if (playerIdx == 0) {                       /* (in goal: his keeper rating) */
        pi->goalieSkill = (int8_t)(pi->goalieSkill + 1);
#ifdef SWOS_SDL_BUILD
        if (getenv("SWOS_BDO_LOG"))
            fprintf(stderr, "[ballon] boost: side %d, keeper rating -> %d\n", (int)side, pi->goalieSkill);
#endif
        return;
    }
    uint8_t idx[3];
    const int32_t n = Bdo_MainSkills(p, idx, 0);
    int8_t *skills = &pi->passing;              /* passing, shooting, heading, tackling, ballControl, speed, finishing */
#ifdef SWOS_SDL_BUILD
    int8_t before[7];
    for (int32_t i = 0; i < 7; i++)
        before[i] = skills[i];
#endif
    for (int32_t i = 0; i < n; i++)
        if (skills[idx[i]] < 8)
            skills[idx[i]] = (int8_t)(skills[idx[i]] + 1);
#ifdef SWOS_SDL_BUILD
    if (getenv("SWOS_BDO_LOG"))     /* (test: the holder's match skills, PVHTCSF, before and after) */
        fprintf(stderr, "[ballon] boost: side %d, %d%d%d%d%d%d%d -> %d%d%d%d%d%d%d\n", (int)side, before[0], before[1],
                before[2], before[3], before[4], before[5], before[6], skills[0], skills[1], skills[2], skills[3],
                skills[4], skills[5], skills[6]);
#endif
}

int32_t Bdo_InfoIsHolder(const PlayerInfo *pi)
{
    return pi && (pi == s_holderInfo[0] || pi == s_holderInfo[1]);
}

int32_t Bdo_ViewResultBonus(const TeamFileEx *team)
{
    if (!team || !Bdo_Holder())
        return 0;
    for (int32_t i = 0; i < 16; i++)
        if (team->players[i].playerName[0] && Bdo_IsHolder(&team->players[i])) {
#ifdef SWOS_SDL_BUILD
            if (getenv("SWOS_BDO_LOG"))
                fprintf(stderr, "[ballon] boost: VIEW RESULT, %.17s +%d\n", (const char *)team->team.teamName,
                        BDO_VIEW_RESULT_BONUS);
#endif
            return BDO_VIEW_RESULT_BONUS;
        }
    return 0;
}

/* ---- the announcement (bin/data_json/menus/openswos/ballonDorMenu.json) ---- */

#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "text_render.h"
#include "blitter.h"
#include "color_sprites.h"

extern void *_charTables[];
extern void SetExitMenuFlag(void);

enum { BM_header, BM_name, BM_info, BM_figure, BM_skills, BM_boost, BM_awarded, BM_continue };

/* The celebration: the match's winning reaction (team 1's frames: sprite_data.c's
 * _team1WinningReactionFrames, each held 20 ticks), coloured in his club's home kit and his own skin
 * and hair when the announcement opens (ColorSprites_MenuPlayer). */
static const uint16_t kCelebFrames[2] = { 254, 230 };
static int32_t s_celebReady;
/* (each pose's drawn part, kept here: the menus' sprites are loaded back over the match's sheets) */
#define CELEB_MAX 40                    /* (a pose is about 12 x 20) */
static uint8_t s_celebPix[2][CELEB_MAX * CELEB_MAX];
static int32_t s_celebW[2], s_celebH[2];

static char s_bmHeader[48], s_bmName[40], s_bmInfo[64], s_bmSkill[4];
static char s_bmLetters[4];
static int32_t s_bmSkills;
static int32_t s_bmFrames;

/* The boost: five stars as the squad screen shows a five-star player's value (its sprite 0x7A), in
 * gold (the owner, 2026-12-23): its colour 12 yellow, its shade (8) orange -- menu palette entries. */
#define BDO_STARS_SPRITE 0x7A
extern uint8_t *_spriteGraphicsPtr;

/* A sprite's drawn part: its box in the sprite (the value sprites are wider than what they draw). */
static const SpriteGraphics *drawn_part(uint16_t idx, int32_t *x0, int32_t *y0, int32_t *w, int32_t *h)
{
    SpriteGraphics **t = (SpriteGraphics **)_spriteGraphicsPtr;
    const SpriteGraphics *g = t ? t[idx] : 0;
    if (!g || !g->sprData || g->pixWidth <= 0 || g->nlines <= 0 || g->pixWidth > 128 || g->nlines > 128)
        return 0;
    const int32_t pitch = g->wquads * 16;
    int32_t l = 999, r = -1, top = 999, b = -1;
    for (int32_t y = 0; y < g->nlines; y++)
        for (int32_t x = 0; x < g->pixWidth; x++)
            if (g->sprData[y * pitch + x]) {
                l = x < l ? x : l;
                r = x > r ? x : r;
                top = y < top ? y : top;
                b = y > b ? y : b;
            }
    if (r < 0)
        return 0;
    *x0 = l;
    *y0 = top;
    *w = r - l + 1;
    *h = b - top + 1;
    return g;
}

static int32_t stars_width(void)
{
    int32_t x0, y0, w = 40, h;
    drawn_part(BDO_STARS_SPRITE, &x0, &y0, &w, &h);
    return w;
}

static void ballonDorMenu_drawStars(void)
{
    const MenuEntry *b = CalcMenuEntryAddress(BM_boost);
    int32_t x0, y0, w, h;
    const SpriteGraphics *g = drawn_part(BDO_STARS_SPRITE, &x0, &y0, &w, &h);
    if (!g)
        return;
    /* (on the text's middle: the line's letters stand where the menu puts them -- menu_system.c's
     *  vertical centring of a text -- the stars on the same middle, not the box's) */
    const int32_t charH = *(const uint16_t *)((const uint8_t *)_charTables[0] + CHARTABLE_CHARHEIGHT);
    const int32_t diff = (int32_t)b->dwHeight - charH;
    const int32_t textY = b->y + (diff == 1 ? 1 : diff == 3 ? 2 : diff >> 1);
    const int32_t pitch = g->wquads * 16, top = textY + (charH - h) / 2;
    for (int32_t yy = 0; yy < h; yy++)
        for (int32_t xx = 0; xx < w; xx++) {
            const uint8_t c = g->sprData[(y0 + yy) * pitch + x0 + xx];
            if (c)
                FillRectangle((uint16_t)(b->x + xx), (uint16_t)(top + yy), 1, 1, c == 8 ? 6 : 15);
        }
}

/* The trophy beside him: the game's own two-handled gold cup (the season record's sprite 0xDF), not
 * the World Cup's -- too well known (the owner, 2026-12-23) -- four times its size, in its own gold. */

/* The two poses coloured (ColorSprites_MenuPlayer) and kept, then the menus' own sprites loaded back
 * as after every match (PrepareMenuBackground): the match's sheets are loaded where they are. */
/* Two poses coloured in a kit and kept (their drawn part, the shadow off, cut to what is left): 1 done. */
static int32_t capture_poses(const uint8_t kit[5], int32_t face, uint8_t pix[2][CELEB_MAX * CELEB_MAX],
                             int32_t pw[2], int32_t ph[2])
{
    if (!ColorSprites_MenuPlayer(kit, face, kCelebFrames, 2, 1))     /* (the Amiga's frames: see lift_prepare) */
        return 0;
    for (int32_t k = 0; k < 2; k++) {
        int32_t x0, y0, w, h;
        const SpriteGraphics *g = drawn_part(kCelebFrames[k], &x0, &y0, &w, &h);
        if (!g || w > CELEB_MAX || h > CELEB_MAX)
            return 0;
        const int32_t pitch = g->wquads * 16;
        for (int32_t y = 0; y < h; y++)
            for (int32_t x = 0; x < w; x++)
                pix[k][y * w + x] = g->sprData[(y0 + y) * pitch + x0 + x];
        /* (his shadow off -- colour 8, the bottom rows' smudge to his right: on a menu it falls on
         *  nothing; then the pose cut to what is left, so his size is his own, feet to hands) */
        for (int32_t y = h - 3; y < h; y++)
            for (int32_t x = 0; x < w; x++)
                if (y >= 0 && pix[k][y * w + x] == 8)
                    pix[k][y * w + x] = 0;
        int32_t l = w, r = -1, tp = h, b = -1;
        for (int32_t y = 0; y < h; y++)
            for (int32_t x = 0; x < w; x++)
                if (pix[k][y * w + x]) {
                    l = x < l ? x : l; r = x > r ? x : r; tp = y < tp ? y : tp; b = y > b ? y : b;
                }
        if (r < 0)
            return 0;
        const int32_t nw = r - l + 1, nh = b - tp + 1;
        for (int32_t y = 0; y < nh; y++)
            for (int32_t x = 0; x < nw; x++)
                pix[k][y * nw + x] = pix[k][(tp + y) * w + l + x];
        pw[k] = nw;
        ph[k] = nh;
    }
    return 1;
}

static void lift_prepare(void);

static void celebration_prepare(void)
{
    extern void PrepareMenuBackground(void);
    s_celebReady = capture_poses(s_holderKit, s_holderFace, s_celebPix, s_celebW, s_celebH);
    lift_prepare();
    PrepareMenuBackground();
}

/* HIM LIFTING THE BALLON D'OR (the owner, 2026-12-29: the ball beside him looked too big -- him
 * lifting a smaller one, animated, the pair centred on the screen). Built from the celebration's
 * arms-up pose (frame 254: 9 x 12, the hands in its outer columns, a row under the top of the head):
 * his arms taken off and drawn again straight up from the shoulders, a column in, in the pose's own
 * sleeve and skin, the hands holding the small gold football up from under its sides (Bdo_DrawSmallBall's
 * art at 2x: 24, his head's width and a half) over his head; the second frame the arms a row longer and the ball
 * a row higher -- the lift -- 20 ticks each, as his two poses were. Drawn at 4x like him. A pose not
 * as expected (another sprite set): his two poses as before, no ball. */
#define LIFT_SCALE 4
#define LIFT_BALL_SCALE 2
/* The lifted ball: its own 8 x 8 (at 2x: 16, a little under his head's width) -- the owner, 2026-12-29:
 * the 12 x 12 at 2x was as big as his head. The small ball's panels and tones, fewer pixels. */
#define LIFT_BALL_N 8
static const char *const kLiftBall[LIFT_BALL_N] = {
    "..6ff6..",
    ".fff6f6.",
    "6ff66566",
    "ff665564",
    "6f665544",
    "56665544",
    ".555544.",
    "..4444..",
};

/* ---- the holder's mark on the squad screens and lists: the lifted ball's 8 x 8, at 1x (a face's size),
 * after his price at the row's right, centred on its line -- the owner, 2026-12-29, in place of his row
 * green (by his face was tried; it is still where it goes on PLAY MATCH, whose pitch is right of the
 * prices). */

/* (the right edge of `text` as the menu draws it in entry `e`: its alignment, its font) */
static int32_t text_right(const struct MenuEntry *e, const uint8_t *text)
{
    extern void *_charTables[];
    const uint16_t flags = e->stringFlags;
    uint8_t *font = (uint8_t *)_charTables[((flags & 0xF0) >> 2) / 4];
    if (!text || !font)
        return e->x + e->dwWidth;
    const int32_t tw = GetTextWidth((uint8_t *)text, font);
    if (flags & 0x8000)
        return e->x + (e->background != NO_BACKGROUND ? 2 : 0) + tw;
    if (flags & 0x4000)
        return e->x + e->dwWidth - 1 - (e->background != NO_BACKGROUND ? 2 : 0);
    return e->x + (e->dwWidth >> 1) + (tw + 1) / 2;
}

static void draw_mark(const struct MenuEntry *face, const struct MenuEntry *right, const uint8_t *rightText)
{
    int32_t side = 1;
    if (!right || right->isInvisible)
        side = 0;           /* (no room at his row's right -- PLAY MATCH's pitch: by his face) */
    const struct MenuEntry *e = side ? right : face;
    if (!e)
        return;
    int32_t x = side ? text_right(e, rightText) + 3 : e->x - LIFT_BALL_N - 2;
    if (x < 0)
        x = 0;
#ifdef SWOS_SDL_BUILD
    {   /* (the screen's right edge in the menu's columns: a wide screen's margin too) */
        extern int _screen_width, _menu_draw_x_offset;
        if (x > _screen_width - _menu_draw_x_offset - LIFT_BALL_N)
            x = _screen_width - _menu_draw_x_offset - LIFT_BALL_N;
    }
#else
    if (x > 320 - LIFT_BALL_N)
        x = 320 - LIFT_BALL_N;
#endif
    /* (his middle on the text's: the row's text placed as the menu places it, DrawMenuItem) */
    int32_t top = e->y + ((int32_t)e->dwHeight - LIFT_BALL_N) / 2;
    {
        extern void *_charTables[];
        const uint8_t *font = (const uint8_t *)_charTables[((e->stringFlags & 0xF0) >> 2) / 4];
        if (font) {
            const int32_t ch = *(const uint16_t *)(font + CHARTABLE_CHARHEIGHT);
            const int32_t diff = (int32_t)e->dwHeight - ch;
            const int32_t textY = e->y + (diff == 1 ? 1 : diff == 3 ? 2 : (diff >> 1));
            top = textY + (ch - LIFT_BALL_N) / 2;
            if (ch < LIFT_BALL_N && ((LIFT_BALL_N - ch) & 1))
                top--;      /* (an odd difference: the ball's extra pixel above, not below) */
        }
    }
    for (int32_t y = 0; y < LIFT_BALL_N; y++)
        for (int32_t xx = 0; xx < LIFT_BALL_N; xx++) {
            const char ch = kLiftBall[y][xx];
            const uint16_t c = ch == 'f' ? 15 : (ch >= '1' && ch <= '9') ? (uint16_t)(ch - '0') : 0;
            if (c)
                FillRectangle((uint16_t)(x + xx), (uint16_t)(top + y), 1, 1, c);
        }
}

/* After a row is drawn (the squad screens and the transfer lists draw each row with the same entries,
 * moved down, so its mark goes on at once). */
void Bdo_HolderMark(const PlayerFile *p, const struct MenuEntry *face, const struct MenuEntry *right,
                    const uint8_t *rightText)
{
    if (p && p->playerName[0] && Bdo_IsHolder(p))
        draw_mark(face, right, rightText);
}

static uint8_t s_liftPix[2][CELEB_MAX * CELEB_MAX];
static int32_t s_liftW, s_liftH[2], s_liftHand[2], s_lift;
static uint8_t s_handL, s_handR;

/* The lift built from an arms-up pose `p` (w x h) under a trophy `rows` rows tall (4 pixels a row):
 * two frames, each with the trophy's bottom `overlap[f]` rows over his head and the hands in columns 1
 * and 7, or 2 and 6 (`grip[f]`, his wrists under them); the frames, their heights and the hands' row;
 * 0 if the pose is not the one expected. */
static int32_t lift_build(const uint8_t *p, int32_t w, int32_t h, int32_t rows, const int8_t overlap[2],
                          const int8_t grip[2],
                          uint8_t out[2][CELEB_MAX * CELEB_MAX], int32_t outH[2], int32_t hand[2], uint8_t *handL,
                          uint8_t *handR)
{
    /* (the pose expected: hands in the corners' columns at row 1, sleeves under them, the shoulders a
     *  column in at rows 3-4, the head in the middle of row 0) */
    if (w != 9 || h != 12 || !p[1 * w + 0] || !p[1 * w + 8] || !p[2 * w + 0] ||
        !p[3 * w + 1] || !p[3 * w + 7] || p[0 * w + 0] || p[0 * w + 8] || !p[4])
        return 0;
    const uint8_t sleeve = p[2 * w + 0];
    *handL = p[1 * w + 0];
    *handR = p[1 * w + 8];
    for (int32_t f = 0; f < 2; f++) {
        const int32_t above = rows - overlap[f];    /* (rows over the pose: the trophy's, less its overlap) */
        const int32_t hh = h + above;
        if (w * hh > CELEB_MAX * CELEB_MAX)
            return 0;
        uint8_t *q = out[f];
        for (int32_t i = 0; i < w * hh; i++)
            q[i] = 0;
        for (int32_t y = 0; y < h; y++)
            for (int32_t x = 0; x < w; x++)
                q[(y + above) * w + x] = p[y * w + x];
        /* his arms off (the outer columns, rows 1-3), then up from the shoulders a column in */
        for (int32_t y = 1; y <= 3; y++)
            q[(y + above) * w + 0] = q[(y + above) * w + 8] = 0;
        hand[f] = rows - 1;                 /* (the hands under its sides, on its bottom row) */
        for (int32_t y = hand[f] + !grip[f]; y < above + 3; y++)   /* (down to the shoulders, the pose's row 3) */
            q[y * w + 1] = q[y * w + 7] = sleeve;
        outH[f] = hh;
    }
    return 1;
}

/* The Ballon d'Or's two frames (the owner, 2026-12-29, from his playtest's recording): down, the small
 * ball's bottom over his brow, above his eyes; up, a row higher, short sleeves under it; his hands at
 * its sides in both, in his arms' own columns. (Up with the hands a column in was tried, and reverted.) */
static const int8_t kBallOverlap[2] = { 3, 2 }, kBallGrip[2] = { 0, 0 };

static void lift_prepare(void)
{
    s_lift = s_celebReady && s_celebW[0] == 9 &&
             lift_build(s_celebPix[0], s_celebW[0], s_celebH[0], LIFT_BALL_N * LIFT_BALL_SCALE / LIFT_SCALE,
                        kBallOverlap, kBallGrip, s_liftPix, s_liftH, s_liftHand, &s_handL, &s_handR);
    s_liftW = s_celebW[0];
}

/* A lift drawn, his feet on `bottom`, centred on `cx`: him, the trophy (`trophy`: 0 the ball, 1 the
 * boot) over his head, then his hands over its sides. */
static void lift_draw(const uint8_t *pix, int32_t pw, int32_t ph, int32_t hand, uint8_t handL, uint8_t handR,
                      int32_t cx, int32_t bottom, int32_t trophy, int32_t grip)
{
    const int32_t left = cx - pw * LIFT_SCALE / 2, top = bottom - ph * LIFT_SCALE;
    for (int32_t yy = 0; yy < ph; yy++)
        for (int32_t xx = 0; xx < pw; xx++) {
            const uint8_t c = pix[yy * pw + xx];
            if (c)
                FillRectangle((uint16_t)(left + xx * LIFT_SCALE), (uint16_t)(top + yy * LIFT_SCALE), LIFT_SCALE,
                              LIFT_SCALE, c);
        }
    const int32_t handTop = top + hand * LIFT_SCALE;
    if (trophy)
        GoldenBoot_DrawSmall(cx, handTop + LIFT_SCALE, LIFT_BALL_SCALE);   /* (its sole on the hands' row) */
    else {
        const int32_t bs = LIFT_BALL_SCALE;
        for (int32_t y = 0; y < LIFT_BALL_N; y++)
            for (int32_t x = 0; x < LIFT_BALL_N; x++) {
                const char ch = kLiftBall[y][x];
                const uint16_t c = ch == 'f' ? 15 : (ch >= '1' && ch <= '9') ? (uint16_t)(ch - '0') : 0;
                if (c)
                    FillRectangle((uint16_t)(cx - LIFT_BALL_N * bs / 2 + x * bs), (uint16_t)(top + y * bs),
                                  (uint16_t)bs, (uint16_t)bs, c);
            }
    }
    FillRectangle((uint16_t)(left + (1 + grip) * LIFT_SCALE), (uint16_t)handTop, LIFT_SCALE, LIFT_SCALE, handL);
    FillRectangle((uint16_t)(left + (7 - grip) * LIFT_SCALE), (uint16_t)handTop, LIFT_SCALE, LIFT_SCALE, handR);
}

/* His feet's line and his middle: the figure's box's bottom, the screen's middle (the loader moves
 * a menu's entries to the middle of a wider screen: the figure's box says by how much). */
static void lift_layout(int32_t *cx, int32_t *bottom)
{
    const MenuEntry *f = CalcMenuEntryAddress(BM_figure);
    *cx = (f->x - 112) + 160;
    *bottom = f->y + f->dwHeight;
}

static void ballonDorMenu_drawFigure(void)
{
    if (!s_celebReady)
        return;
    const int32_t k = (s_bmFrames / 20) & 1;
    int32_t cx, bottom;
    lift_layout(&cx, &bottom);
    if (s_lift) {
        lift_draw(s_liftPix[k], s_liftW, s_liftH[k], s_liftHand[k], s_handL, s_handR, cx, bottom, 0, kBallGrip[k]);
        return;
    }
    const uint8_t *pix = s_celebPix[k];
    const int32_t pw = s_celebW[k], ph = s_celebH[k];
    const int32_t left = cx - pw * LIFT_SCALE / 2, top = bottom - ph * LIFT_SCALE;
    for (int32_t yy = 0; yy < ph; yy++)
        for (int32_t xx = 0; xx < pw; xx++) {
            const uint8_t c = pix[yy * pw + xx];
            if (c)
                FillRectangle((uint16_t)(left + xx * LIFT_SCALE), (uint16_t)(top + yy * LIFT_SCALE), LIFT_SCALE,
                              LIFT_SCALE, c);
        }
}

/* "AWARDED BY FRANCE FOOTBALL AND UEFA" under him, where the Golden Boot's AWARDED BY FIFA stands: the
 * France Football's mark to its left, UEFA's sign to its right, the three centred (the owner, 2026-12-29). */
#define BM_AWARDED "AWARDED BY FRANCE FOOTBALL AND UEFA"
#define BM_FF_W 46      /* (France Football's mark: trophy_room.c) */
#define BM_FF_H 14
#define BM_UEFA_W 11
#define BM_SIGN_GAP 6

static int32_t awarded_left(int32_t *tw)
{
    *tw = GetTextWidth((uint8_t *)BM_AWARDED, (uint8_t *)_charTables[0]);
    const int32_t total = BM_FF_W + BM_SIGN_GAP + *tw + BM_SIGN_GAP + BM_UEFA_W;
    return CalcMenuEntryAddress(BM_figure)->x - 112 + (320 - total) / 2;
}

static void ballonDorMenu_drawAwarded(void)
{
#ifdef SWOS_SDL_BUILD
    extern void TrophyRoom_DrawFranceFootballSign(int32_t x, int32_t y);
    extern void TrophyRoom_DrawUefaSign(int32_t x, int32_t y);
    const MenuEntry *a = CalcMenuEntryAddress(BM_awarded);
    int32_t tw;
    const int32_t x = awarded_left(&tw), mid = a->y + (int32_t)a->dwHeight / 2;
    TrophyRoom_DrawFranceFootballSign(x, mid - BM_FF_H / 2);
    TrophyRoom_DrawUefaSign(x + BM_FF_W + BM_SIGN_GAP + tw + BM_SIGN_GAP, mid - 11 / 2);
#endif
}

static void ballonDorMenu_OnInit(void)
{
    static const char *const kPos[8] = { "GK", "RB", "LB", "D", "RW", "LW", "M", "A" };
    const BdoHolder *h = &g_bdo.holder;
    snprintf(s_bmHeader, sizeof s_bmHeader, "%u BALLON D'OR WINNER ANNOUNCED", (unsigned)h->year);
    {   /* his name and his nationality as the squad screens write it: HARRY KANE (ENG) -- a first name
         * cut to its initial where the big font would not fit it */
        extern uint8_t _shortCountryNames[];
        char nat[4] = { 0 };
        if (h->nationality < NATIONALITY_CODES)
            for (int32_t i = 0; i < 3; i++)
                nat[i] = (char)_shortCountryNames[h->nationality * 3 + i];
        snprintf(s_bmName, sizeof s_bmName, nat[0] ? "%s (%s)" : "%s", h->name, nat);
        const char *sp = h->name;
        while (*sp && *sp != ' ')
            sp++;
        if (!*sp)
            sp = 0;
        if (sp && GetTextWidth((uint8_t *)s_bmName, (uint8_t *)_charTables[1]) > 300)
            snprintf(s_bmName, sizeof s_bmName, nat[0] ? "%c. %s (%s)" : "%c. %s", h->name[0], sp + 1, nat);
    }
    snprintf(s_bmInfo, sizeof s_bmInfo, "%s   %s   %ld POINTS", h->club, kPos[h->position & 7], (long)h->points);
    CalcMenuEntryAddress(BM_header)->fg = (uintptr_t)s_bmHeader;
    CalcMenuEntryAddress(BM_name)->fg = (uintptr_t)s_bmName;
    CalcMenuEntryAddress(BM_info)->fg = (uintptr_t)s_bmInfo;
    /* his three main skills as the squad screen writes them ("FHS"; a keeper: "GK"), the row centred
     * (the boost's five stars that stood to their right scrapped -- the owner, 2026-12-29; the boost
     * itself is as it was) */
    const int32_t keeper = (g_bdo.holder.position & 7) == 0;
    int32_t n = 0;
    if (keeper) {
        s_bmSkill[0] = 'G';
        s_bmSkill[1] = 'K';
        n = 2;
    } else
        for (; n < s_bmSkills && n < 3; n++)
            s_bmSkill[n] = s_bmLetters[n];
    s_bmSkill[n] = 0;
    {   /* one line, centred: CLUB  POS  POINTS  FHS */
        MenuEntry *in = CalcMenuEntryAddress(BM_info), *l = CalcMenuEntryAddress(BM_skills),
                  *b = CalcMenuEntryAddress(BM_boost);
        const int32_t iw = GetTextWidth((uint8_t *)s_bmInfo, (uint8_t *)_charTables[0]);
        const int32_t lw = GetTextWidth((uint8_t *)s_bmSkill, (uint8_t *)_charTables[0]);
        /* (the loader moves a menu's entries to the middle of a wider screen: the figure's box, which
         *  stays put, says by how much) */
        const int32_t shift = CalcMenuEntryAddress(BM_figure)->x - 112;
        int32_t x = shift + (320 - (iw + 10 + lw)) / 2;
        in->x = (int16_t)x;
        in->dwWidth = (uint16_t)iw;
        x += iw + 10;
        l->fg = (uintptr_t)s_bmSkill;
        l->x = (int16_t)x;
        l->dwWidth = (uint16_t)lw;
        b->isInvisible = 1;
    }
    {
        MenuEntry *a = CalcMenuEntryAddress(BM_awarded);
        int32_t tw;
        a->fg = (uintptr_t)BM_AWARDED;
        a->x = (int16_t)(awarded_left(&tw) + BM_FF_W + BM_SIGN_GAP);
        a->dwWidth = (uint16_t)tw;
    }
    SetCurrentEntry(BM_continue);
    s_bmFrames = 0;
}

static void ballonDorMenu_OnDraw(void)
{
    s_bmFrames++;                           /* (the celebration's clock) */
#ifdef SWOS_SDL_BUILD
    /* (test: SWOS_BDO_SHOT=1, a screenshot of each of the celebration's two poses) */
    if ((s_bmFrames == 4 || s_bmFrames == 24) && getenv("SWOS_BDO_SHOT")) {
        extern void Platform_RequestScreenshot(void);
        Platform_RequestScreenshot();
    }
#endif
}

static void ballonDorMenu_continue(void)
{
#ifdef SWOS_SDL_BUILD
    if (getenv("SWOS_BDO_SHOT") && s_bmFrames < 28)
        return;                             /* (the test's screenshot first) */
#endif
    SetExitMenuFlag();
}

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_bdoHandlers[] = {
    HANDLER(ballonDorMenu_OnInit), HANDLER(ballonDorMenu_OnDraw), HANDLER(ballonDorMenu_continue),
    HANDLER(ballonDorMenu_drawStars), HANDLER(ballonDorMenu_drawFigure), HANDLER(ballonDorMenu_drawAwarded),
};
#undef HANDLER

static void show_announcement(void)
{
    static int32_t registered;
    if (!registered) {
        registered = 1;
        MenuJson_RegisterSymbols(k_bdoHandlers, (int)(sizeof k_bdoHandlers / sizeof k_bdoHandlers[0]));
    }
    /* his letters, from his record as it is now (his club's file: the vote's) */
    s_bmSkills = 0;
    s_bmLetters[0] = 0;
    if ((g_bdo.holder.position & 7) == 0) {
        s_bmLetters[0] = 'G';
        s_bmLetters[1] = 'K';
        s_bmLetters[2] = 0;
        s_bmSkills = 1;
    } else
        s_bmSkills = s_holderSkills;
    if (s_bmSkills && (g_bdo.holder.position & 7) != 0)
        for (int32_t k = 0; k < 4; k++)
            s_bmLetters[k] = s_holderLetters[k];
    celebration_prepare();
    uint8_t *menu = MenuJson_Load("openswos/ballonDorMenu");
    if (!menu) {
        fprintf(stderr, "[ballon] cannot show the announcement\n");
        return;
    }
    ShowMenu(menu);
}

/* ==== The Golden Boot's announcement (the owner, 2026-12-23) ===========================================
 * The Ballon d'Or's screen as its template: "2026/27 GOLDEN BOOT WINNER ANNOUNCED"; his name and
 * nationality big; three lines -- his club, his country, TOTAL GOALS -- each "XX GOALS", five footballs
 * (the match ball's own sprite) beside them; his celebration beside the Golden Boot, the two the same
 * height, his kit his club's home kit, then his country's, and back, while the screen is up; "AWARDED BY
 * FIFA" and FIFA's sign above CONTINUE. */
#define BDO_PAIR_GAP 12                 /* (the player and the boot side by side, this apart) */
enum { GB_header, GB_name, GB_l1, GB_v1, GB_l2, GB_v2, GB_l3, GB_v3, GB_balls, GB_figure, GB_trophy, GB_fifa,
       GB_continue };

static uint8_t s_gbPix[2][2][CELEB_MAX * CELEB_MAX];   /* [club, country][pose] */
static int32_t s_gbRows = 1;           /* (the goal lines shown: 1 his club's alone, 3 with his country's) */
static int32_t s_gbW[2][2], s_gbH[2][2], s_gbKits;      /* (kits captured: 0 none, 1 the club's, 2 both) */
static int32_t s_gbBallW, s_gbBallH;
static char    s_gbHeader[48], s_gbName[40], s_gbL[3][24], s_gbV[3][16];
static int32_t s_gbFrames;
/* HIM LIFTING THE GOLDEN BOOT, as the Ballon d'Or's (the owner, 2026-12-29): the small boot at 2x (32 x 18,
 * the lifted ball's bulk) over his head, his hands under its sole, in each kit; else the pair as before */
/* (the boot's sole over his hair, 2 rows down, 1 up; his hands at its ends -- the owner, 2026-12-29) */
static const int8_t kBootOverlap[2] = { 2, 1 }, kBootGrip[2] = { 0, 0 };
#define GB_LIFT_ROWS ((GOLDEN_BOOT_SMALL_H * LIFT_BALL_SCALE + LIFT_SCALE - 1) / LIFT_SCALE)   /* (5) */
static uint8_t s_gbLiftPix[2][2][CELEB_MAX * CELEB_MAX];    /* [kit][frame] */
static int32_t s_gbLiftH[2][2], s_gbLiftHand[2][2], s_gbLift;
static uint8_t s_gbHandL[2], s_gbHandR[2];
#define GB_BALLS 5
#define GB_BALL_GAP 3
static int32_t s_gbBallScale = 1;

/* The footballs: drawn here (the game's balls are 4 x 4 and read as crosses), the text's height:
 * white (2), a black pentagon in the middle and the ring of panels round it (1), a grey edge and the
 * lower right in shade (9) (the owner, 2026-12-23: more like footballs, where they were). */
#define GB_BALL_N 9
static const char *const k_gbBall[GB_BALL_N] = {
    "..99999..",
    ".9112119.",
    "912222299",
    "922212299",
    "912111919",
    "922111299",
    "912222919",
    ".9112199.",
    "..99999..",
};

static void gb_ball_size(void)
{
    s_gbBallW = s_gbBallH = GB_BALL_N;
    s_gbBallScale = 1;
}

static void gb_prepare(void)
{
    extern void PrepareMenuBackground(void);
    s_gbKits = 0;
    if (capture_poses(s_gbClubKit, s_gbFace, s_gbPix[0], s_gbW[0], s_gbH[0])) {
        s_gbKits = 1;
        if (s_gbHasNatKit && capture_poses(s_gbNatKit, s_gbFace, s_gbPix[1], s_gbW[1], s_gbH[1]))
            s_gbKits = 2;
    }
    s_gbLift = s_gbKits > 0;
    for (int32_t k = 0; k < s_gbKits; k++)
        s_gbLift &= lift_build(s_gbPix[k][0], s_gbW[k][0], s_gbH[k][0], GB_LIFT_ROWS, kBootOverlap, kBootGrip,
                               s_gbLiftPix[k], s_gbLiftH[k],
                               s_gbLiftHand[k], &s_gbHandL[k], &s_gbHandR[k]);
    PrepareMenuBackground();
}

static int32_t gb_shift(void)
{
    return CalcMenuEntryAddress(GB_figure)->x - 112;     /* (the loader's wide-screen move) */
}

/* The pair's layout: the player's widest pose (both kits), a gap, the boot, both on one line. */
static void gb_layout(int32_t *pcx, int32_t *tcx, int32_t *bottom)
{
    const MenuEntry *t = CalcMenuEntryAddress(GB_trophy);
    int32_t pw = 0;
    for (int32_t k = 0; k < s_gbKits; k++)
        for (int32_t f = 0; f < 2; f++)
            pw = s_gbW[k][f] * 4 > pw ? s_gbW[k][f] * 4 : pw;
    const int32_t tw = GOLDEN_BOOT_ART_W * GOLDEN_BOOT_ART_SCALE;
    const int32_t gap = pw ? BDO_PAIR_GAP : 0;
    const int32_t left = gb_shift() + (320 - (pw + gap + tw)) / 2;
    *pcx = left + pw / 2;
    *tcx = left + pw + gap + tw / 2;
    *bottom = t->y + t->dwHeight;
}

static void goldenBootMenu_drawFigure(void)
{
    if (!s_gbKits)
        return;
    /* (the two poses 20 ticks each; the kit his club's for two celebrations, then his country's) */
    const int32_t pose = (s_gbFrames / 20) & 1, kit = s_gbKits == 2 && s_gbRows == 3 ? (s_gbFrames / 80) & 1 : 0;
    /* (his country's kit only beside his country's line: goals for his club alone, its kit alone) */
    int32_t pcx, tcx, bottom;
    gb_layout(&pcx, &tcx, &bottom);
    if (s_gbLift) {     /* (the lift, centred on the screen) */
        lift_draw(s_gbLiftPix[kit][pose], s_gbW[kit][0], s_gbLiftH[kit][pose], s_gbLiftHand[kit][pose], s_gbHandL[kit],
                  s_gbHandR[kit], gb_shift() + 160, bottom, 1, 0);
        return;
    }
    const int32_t w = s_gbW[kit][pose] * 4, h = s_gbH[kit][pose] * 4;
    const int32_t left = pcx - w / 2;
    for (int32_t yy = 0; yy < h; yy++)
        for (int32_t xx = 0; xx < w; xx++) {
            const uint8_t c = s_gbPix[kit][pose][(yy / 4) * s_gbW[kit][pose] + xx / 4];
            if (c)
                FillRectangle((uint16_t)(left + xx), (uint16_t)(bottom - h + yy), 1, 1, c);
        }
}

static void goldenBootMenu_drawTrophy(void)
{
    int32_t pcx, tcx, bottom;
    if (s_gbLift)
        return;         /* (lifted: goldenBootMenu_drawFigure draws it in his hands) */
    gb_layout(&pcx, &tcx, &bottom);
    GoldenBoot_DrawTrophy(tcx, bottom, 1);
}

/* The five footballs: the ball's drawn part, white and black in the menu's (its match colours: the
 * lightest of its two shades white, the rest the menu's darkest). */
static void goldenBootMenu_drawBalls(void)
{
    const MenuEntry *b = CalcMenuEntryAddress(GB_balls);
    if (!s_gbBallW)
        return;
    const int32_t bw = s_gbBallW * s_gbBallScale, bh = s_gbBallH * s_gbBallScale;
    /* (on the text's middle: the small font's 5 rows sit a row above the entry's middle -- the owner,
     * 2026-12-23: the balls a row low beside the text) */
    const int32_t top = b->y + ((int32_t)b->dwHeight - bh) / 2 - 1;
    for (int32_t n = 0; n < GB_BALLS; n++) {
        const int32_t left = b->x + n * (bw + GB_BALL_GAP);
        for (int32_t y = 0; y < s_gbBallH; y++)
            for (int32_t x = 0; x < s_gbBallW; x++) {
                const char ch = k_gbBall[y][x];
                const uint16_t ink = ch == '.' ? 0 : (uint16_t)(ch - '0'), c = ink;
                if (c)
                    FillRectangle((uint16_t)(left + x * s_gbBallScale), (uint16_t)(top + y * s_gbBallScale),
                                  s_gbBallScale, s_gbBallScale, ink);
            }
    }
}

static void goldenBootMenu_drawFifa(void)
{
#ifdef SWOS_SDL_BUILD
    extern void TrophyRoom_DrawFifaSign(int32_t x, int32_t y);
    const MenuEntry *f = CalcMenuEntryAddress(GB_fifa);
    const int32_t tw = GetTextWidth((uint8_t *)"AWARDED BY FIFA", (uint8_t *)_charTables[0]);
    const int32_t total = tw + 6 + 17;
    const int32_t x = gb_shift() + (320 - total) / 2;
    TrophyRoom_DrawFifaSign(x + tw + 6, f->y + ((int32_t)f->dwHeight - 9) / 2);
#endif
}

static void goldenBootMenu_OnInit(void)
{
    const GoldenBootWinner *w = &s_gbWinner;
    char season[12];
    GoldenBoot_SeasonLabel(w, 0, season, (int32_t)sizeof season);
    gb_ball_size();
    snprintf(s_gbHeader, sizeof s_gbHeader, "%s GOLDEN BOOT WINNER ANNOUNCED", season);
    {   /* his name and nationality as the Ballon d'Or's: KYLIAN MBAPPE (FRA), a first name cut to its
         * initial where the big font would not fit it */
        extern uint8_t _shortCountryNames[];
        char nat[4] = { 0 };
        if (w->nationality < NATIONALITY_CODES)
            for (int32_t i = 0; i < 3; i++)
                nat[i] = (char)_shortCountryNames[w->nationality * 3 + i];
        snprintf(s_gbName, sizeof s_gbName, nat[0] ? "%s (%s)" : "%s", w->name, nat);
        const char *sp = w->name;
        while (*sp && *sp != ' ')
            sp++;
        if (*sp && GetTextWidth((uint8_t *)s_gbName, (uint8_t *)_charTables[1]) > 300)
            snprintf(s_gbName, sizeof s_gbName, nat[0] ? "%c. %s (%s)" : "%c. %s", w->name[0], sp + 1, nat);
    }
    /* his club's line; his country's and the total only with a goal for his country (the owner) */
    const int32_t rows = w->nationalGoals ? 3 : 1;
    s_gbRows = rows;
    snprintf(s_gbL[0], sizeof s_gbL[0], "%s", w->club);
    snprintf(s_gbL[1], sizeof s_gbL[1], "%s", s_gbNatName[0] ? s_gbNatName : "NATIONAL TEAM");
    snprintf(s_gbL[2], sizeof s_gbL[2], "TOTAL GOALS");
    const uint32_t g[3] = { w->clubGoals, w->nationalGoals, (uint32_t)(w->clubGoals + w->nationalGoals) };
    for (int32_t i = 0; i < 3; i++)
        snprintf(s_gbV[i], sizeof s_gbV[i], "%u GOAL%s", (unsigned)g[i], g[i] == 1 ? "" : "S");
    CalcMenuEntryAddress(GB_header)->fg = (uintptr_t)s_gbHeader;
    CalcMenuEntryAddress(GB_name)->fg = (uintptr_t)s_gbName;
    {   /* the lines a block, centred: the names right-aligned to a column, the goals left-aligned after
         * it (the five footballs that stood to its right scrapped -- the owner, 2026-12-29) */
        int32_t lw = 0, vw = 0;
        for (int32_t i = 0; i < rows; i++) {
            const int32_t a = GetTextWidth((uint8_t *)s_gbL[i], (uint8_t *)_charTables[0]);
            const int32_t v = GetTextWidth((uint8_t *)s_gbV[i], (uint8_t *)_charTables[0]);
            lw = a > lw ? a : lw;
            vw = v > vw ? v : vw;
        }
        int32_t x = gb_shift() + (320 - (lw + 10 + vw)) / 2;
        for (int32_t i = 0; i < 3; i++) {
            MenuEntry *l = CalcMenuEntryAddress((uint16_t)(GB_l1 + 2 * i)), *v = CalcMenuEntryAddress((uint16_t)(GB_v1 + 2 * i));
            l->isInvisible = v->isInvisible = (uint16_t)(i >= rows);
            l->fg = (uintptr_t)s_gbL[i];
            l->x = (int16_t)x;
            l->dwWidth = (uint16_t)lw;
            v->fg = (uintptr_t)s_gbV[i];
            v->x = (int16_t)(x + lw + 10);
            v->dwWidth = (uint16_t)vw;
        }
        CalcMenuEntryAddress(GB_balls)->isInvisible = 1;
    }
    {   /* "AWARDED BY FIFA", the sign after it: the pair centred */
        MenuEntry *f = CalcMenuEntryAddress(GB_fifa);
        const int32_t tw = GetTextWidth((uint8_t *)"AWARDED BY FIFA", (uint8_t *)_charTables[0]);
        f->fg = (uintptr_t)"AWARDED BY FIFA";
        f->x = (int16_t)(gb_shift() + (320 - (tw + 6 + 17)) / 2);
        f->dwWidth = (uint16_t)tw;
    }
    SetCurrentEntry(GB_continue);
    s_gbFrames = 0;
}

static void goldenBootMenu_OnDraw(void)
{
    s_gbFrames++;                           /* (the celebration's and the kits' clock) */
#ifdef SWOS_SDL_BUILD
    /* (test: SWOS_BDO_SHOT=1, a screenshot in each kit) */
    if ((s_gbFrames == 4 || s_gbFrames == 84) && getenv("SWOS_BDO_SHOT")) {
        extern void Platform_RequestScreenshot(void);
        Platform_RequestScreenshot();
    }
#endif
}

static void goldenBootMenu_continue(void)
{
#ifdef SWOS_SDL_BUILD
    if (getenv("SWOS_BDO_SHOT") && s_gbFrames < 88)
        return;                             /* (the test's screenshots first) */
#endif
    SetExitMenuFlag();
}

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_gbHandlers[] = {
    HANDLER(goldenBootMenu_OnInit), HANDLER(goldenBootMenu_OnDraw), HANDLER(goldenBootMenu_continue),
    HANDLER(goldenBootMenu_drawBalls), HANDLER(goldenBootMenu_drawTrophy), HANDLER(goldenBootMenu_drawFigure),
    HANDLER(goldenBootMenu_drawFifa),
};
#undef HANDLER

static void gb_show_announcement(void)
{
    static int32_t registered;
    if (!registered) {
        registered = 1;
        MenuJson_RegisterSymbols(k_gbHandlers, (int)(sizeof k_gbHandlers / sizeof k_gbHandlers[0]));
    }
    gb_prepare();
    uint8_t *menu = MenuJson_Load("openswos/goldenBootMenu");
    if (!menu) {
        fprintf(stderr, "[goldenboot] cannot show the announcement\n");
        return;
    }
    ShowMenu(menu);
}

#else   /* !SWOS_WORLDS */

int32_t Bdo_On(void) { return 0; }
void    Bdo_Reset(void) {}
void    Bdo_Scored(const TeamFile *team, const PlayerFile *p, uint8_t goals, uint16_t column) { (void)team; (void)p; (void)goals; (void)column; }
void    Bdo_Match(const TeamFileEx *t1, const TeamFileEx *t2, uint16_t g1, uint16_t g2)
{ (void)t1; (void)t2; (void)g1; (void)g2; }
void    Bdo_LeagueFinished(uint8_t division) { (void)division; }
void    Bdo_Won(uint8_t modKind, uint8_t division, uint16_t team) { (void)modKind; (void)division; (void)team; }
void    Bdo_ContinentalWon(int32_t tier, uint16_t team) { (void)tier; (void)team; }
void    Bdo_SeasonEnd(void) {}
void    Bdo_NationalWon(uint8_t compId, uint16_t team) { (void)compId; (void)team; }
int32_t Bdo_YearEnd(void) { return 0; }
const BdoHolder *Bdo_Holder(void) { return 0; }
int32_t Bdo_WinnerCount(void) { return 0; }
int32_t Bdo_RecordWon(int32_t season) { (void)season; return 0; }
void Bdo_DrawSmallBall(int32_t cx, int32_t top) { (void)cx; (void)top; }
const BdoHolder *Bdo_Winner(int32_t newest) { (void)newest; return 0; }
void    GoldenBoot_SeasonEnd(void) {}
void    GoldenBoot_CupFinished(void) {}
int32_t GoldenBoot_Announce(void) { return 0; }
int32_t Bdo_IsHolder(const PlayerFile *p) { (void)p; return 0; }
int32_t Bdo_MainSkills(const PlayerFile *p, uint8_t index[3], char letters[4])
{ (void)p; (void)index; if (letters) letters[0] = 0; return 0; }
void    Bdo_AdjustMatchSkills(int32_t side, uint16_t playerIdx, const PlayerFile *p, PlayerInfo *pi)
{ (void)side; (void)playerIdx; (void)p; (void)pi; }
int32_t Bdo_InfoIsHolder(const PlayerInfo *pi) { (void)pi; return 0; }
int32_t Bdo_ViewResultBonus(const TeamFileEx *team) { (void)team; return 0; }
void Bdo_HolderMark(const PlayerFile *p, const struct MenuEntry *face, const struct MenuEntry *right,
                    const uint8_t *rightText) { (void)p; (void)face; (void)right; (void)rightText; }

#endif
