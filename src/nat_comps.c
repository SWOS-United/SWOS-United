/*
 * nat_comps.c -- World 2026-27's national competitions (include/nat_comps.h).
 *
 * Phase 2 of the owner's spec: the cycle by the season's year, the 24-team European
 * Championship and the five continental cups in today's formats. Everything here is reached only
 * through NatComps_On(): 96/97 and Europe 1984-85 keep the game's own 20-season table
 * (_careerTeamFlagsByRegionTable), their own Euro and their own continental cups.
 */
#include "nat_comps.h"

#include "comp_identity.h"
#include "endian_helpers.h"
#include "game_types.h"
#include "nat_qual.h"
#include "nat_rank.h"
#include "nat_wcq.h"
#include "nat_wcrest.h"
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
extern uint8_t  _worldCup2Copy[];               /* the career's World Cup record (48 in this world) */
extern uint16_t _qualifyingStage1PendingFlag0;  /* the World Cup's: the team is in its finals */
extern uint16_t _worldCupHostTeam;              /* the World Cup's host (none here) */

enum { kFirstYear = 2026, kEuroTeams = 24, kWorldCupTeams = 48 };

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
    if (step == 2)                  /* (Europe's World Cup qualifying is in the World Cup's season: nat_wcq.c;
                                     *  its 2028/29 is a Nations League season, as 2026/27) */
        return region == 80 ? kNone : kWcQualifying;
    if (region != 80 && NatRank_Ensure()) { /* (the continental cups: by the team's confederation --
                                             *  Australia's is the AFC's --, a CONCACAF team in the
                                             *  Copa's season only when it is in the Copa's field) */
        extern int32_t NatComps_CoachCupSeason(void);
        const int32_t f = NatComps_CoachCupSeason();
        if (f >= 0)
            return f ? kTournament : kNone;
    }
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

/* The draw of a tournament of `groups` groups of 4 whose list holds its teams best-ranked first:
 * four pots by ranking (the first `groups`, the next `groups`, ...), one team of each in every
 * group, in random order -- written group by group (A's four, then B's...), the order the first
 * stage takes them in (diy_competition.c isDrawnEuro). By the game's generator (Rand2: 0..255). */
static void draw_pots(uint8_t *list, int32_t groups)
{
    extern uint16_t Rand2(void);
    uint16_t ranked[kWorldCupTeams];
    const int32_t n = 4 * groups;
    for (int32_t i = 0; i < n; i++)
        ranked[i] = BE_READ_U16(list + 2 * i);
    for (int32_t pot = 0; pot < 4; pot++) {
        uint16_t *p = &ranked[pot * groups];
        for (int32_t i = groups - 1; i > 0; i--) {
            const int32_t j = (int32_t)(((uint32_t)Rand2() * (uint32_t)(i + 1)) >> 8);
            const uint16_t x = p[i];
            p[i] = p[j];
            p[j] = x;
        }
        for (int32_t g = 0; g < groups; g++)
            BE_WRITE_U16(list + 2 * (g * 4 + pot), p[g]);
    }
}

/* The Euro's 24 into the career's record: `teams` (n of them, any order), best-ranked first for the
 * pots, then drawn (draw_pots). 1 when all 24 are in and the career's team among them. */
static int32_t fill_euro_list(const uint16_t *teams, int32_t n, const char *how)
{
    CompetitionTournament *ec = (CompetitionTournament *)_europeanChampionships2Copy;
    uint8_t *list = (uint8_t *)comp_team_seed_list((Competition *)ec);
    uint16_t t[kEuroTeams];
    int32_t in = 0;

    if (!list || n > kEuroTeams)
        return 0;
    euro_format(ec);
    for (int32_t i = 0; i < n; i++)
        t[i] = teams[i];
    for (int32_t i = 1; i < n; i++)         /* (best-ranked first: points, then the team word) */
        for (int32_t j = i; j > 0; j--) {
            const int32_t pa = NatRank_Points(t[j - 1]), pb = NatRank_Points(t[j]);
            if (pa > pb || (pa == pb && t[j - 1] < t[j]))
                break;
            const uint16_t x = t[j - 1];
            t[j - 1] = t[j];
            t[j] = x;
        }
    for (int32_t i = 0; i < n; i++) {
        BE_WRITE_U16(list + 2 * i, t[i]);
        in |= t[i] == _selTeamNumber;
    }
    if (n == kEuroTeams)
        draw_pots(list, 6);
    for (int32_t i = n; i < 32; i++)
        BE_WRITE_U16(list + 2 * i, 0);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-comps] Euro %u: %d teams %s%s:", (unsigned)(World_SeasonYear(_seasonPlaying) + 1),
            (int)n, how, in ? " (the career's team in it)" : "");
    for (int32_t i = 0; i < n; i++)
        fprintf(stderr, " %04X", (unsigned)BE_READ_U16(list + 2 * i));
    fprintf(stderr, "\n");
#else
    (void)how;
#endif
    return n == kEuroTeams && in;
}

int32_t NatComps_FillEuroWith(const uint16_t *teams, int32_t n)
{
    return fill_euro_list(teams, n, "by qualifying");
}

int32_t NatComps_FillEuro(void)
{
    uint16_t t[kEuroTeams];
    uint8_t taken[NATRANK_MAX];
    int32_t n = 0;

    if (!NatRank_Ensure())
        return 0;
    memset(taken, 0, sizeof taken);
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
        t[n++] = g_natRank.e[best].team;
    }
    return fill_euro_list(t, n, "by ranking");
}

/* ---- the continental cups (the owner's spec, "Continental cups"; phase 2, step A) ----
 *
 * Outside Europe each confederation's championship in today's format, in its real season (cup_step):
 *
 *   cup                 record (the career's copy)   teams  format
 *   Africa Cup of Nat.  _africanNationsCupCopy        24     6 groups of 4, the 4 best thirds, last 16
 *   Gold Cup            _northAmericanCupCopy         16     4 groups of 4, quarter-finals
 *   Asian Cup           _asianCupCopy                 24     as AFCON
 *   Copa America        _copaAmericaCopy              16     10 CONMEBOL + 6 CONCACAF, as the Gold Cup
 *   OFC Nations Cup     _oceaniaCupCopy               8      2 groups of 4, semi-finals
 *
 * No third-place match anywhere. A confederation is the ranking's (FIFA's: Australia plays the Asian
 * Cup), not the team file's. The field: the best-ranked of the confederation until qualifying is
 * built (step B), the Copa's 6 CONCACAF teams the best-ranked until the Gold Cup decides them. Filled
 * at the cup season's start for the coach's cup only (the others are never played), its list drawn
 * from pots by ranking in group order (diy_competition.c isDrawnEuro); the slot's state holds it from
 * there, and a load puts the record's format and names back (NatComps_CupRestore). The Oceania cup
 * is the game's 4-team league: its copy is rebuilt as a tournament (career_comp_copies.c sizes it). */

extern uint8_t _africanNationsCupCopy[], _northAmericanCupCopy[], _asianCupCopy[], _copaAmericaCopy[],
               _oceaniaCupCopy[];
extern CompetitionTournament _asianCup;
static int32_t best_of(int32_t conf, const uint8_t *taken);
static int32_t rank_index(uint16_t team);

enum { kUefa = 0, kCaf = 1, kConmebol = 2, kConcacaf = 3, kAfc = 4, kOfc = 5 };
enum { kCupAfcon = 0, kCupGold, kCupAsian, kCupCopa, kCupOfc, kCups };

typedef struct CupSpec {
    uint8_t *copy;
    uint8_t  compId, region, teams, groups, stages;
    char    *name0, *name1;
} CupSpec;

static char kAfconName[] = "AFRICA CUP OF NATIONS", kAfconShort[] = "AFCON";
static char kGoldName[] = "GOLD CUP";
static char kAsianName[] = "ASIAN CUP";
static char kCopaName[] = "COPA AMERICA";
static char kOfcName[] = "OFC NATIONS CUP", kOfcShort[] = "OFC CUP";

static const CupSpec *cup_spec(int32_t cup)
{
    static CupSpec s[kCups];
    if (!s[0].copy) {
        const CupSpec t[kCups] = {
            { _africanNationsCupCopy, COMPID_africanNationsCup, 81, 24, 6, 5, kAfconName, kAfconShort },
            { _northAmericanCupCopy,  COMPID_northAmericanCup,  83, 16, 4, 4, kGoldName,  kGoldName },
            { _asianCupCopy,          COMPID_asianCup,          84, 24, 6, 5, kAsianName, kAsianName },
            { _copaAmericaCopy,       COMPID_copaAmerica,       82, 16, 4, 4, kCopaName,  kCopaName },
            { _oceaniaCupCopy,        COMPID_oceaniaCup,        85,  8, 2, 3, kOfcName,   kOfcShort },
        };
        memcpy(s, t, sizeof s);
    }
    return &s[cup];
}

/* The cup's record in the career's copy: its format (groups of 4, the knockouts after them; one
 * match each, extra time and penalties), its names, its list read (byte 7: the list is the record's,
 * not the region file's -- Career_InitCompetitionTeamSelectionFromAltTableHeaderSpec). The OFC's
 * copy gets a tournament's header first (the Asian Cup's, renumbered). */
static void cup_format(int32_t cup)
{
    const CupSpec *c = cup_spec(cup);
    CompetitionTournament *r = (CompetitionTournament *)c->copy;
    if (cup == kCupOfc) {
        memcpy(r, &_asianCup, sizeof *r);
        r->header.comp.compId = (int8_t)c->compId;
        r->header.comp.teamNumber = (int8_t)c->region;
    }
    r->header.comp.reserved2 = 41;          /* (CompetitionTournament's teamSeedList, as the Euro's) */
    r->header.comp.seedReorderFlag = 0;
    r->header.roundStringBase = (int8_t)c->stages;
    for (int32_t i = 0; i < 6; i++) {
        const int32_t k = i < c->stages ? 1 << (c->stages - i) : 1;   /* (16 8 4 2 after 24's groups) */
        if (i == 0) {
            r->header.rounds[0].teamCount = (int8_t)c->teams;
            r->header.rounds[0].groupCount = (int8_t)c->groups;
            r->header.rounds[0].teamGroupCount = 4;
        } else if (i < c->stages) {
            r->header.rounds[i].teamCount = (int8_t)k;
            r->header.rounds[i].groupCount = 0;
            r->header.rounds[i].teamGroupCount = (int8_t)k;
        } else {                            /* (the champion, then the record's end mark) */
            r->header.rounds[i].teamCount = 1;
            r->header.rounds[i].groupCount = 1;
            r->header.rounds[i].teamGroupCount = 1;
        }
        r->roundRuleFlags[i] = (int8_t)(i == 0 || i >= c->stages ? 0 : 0x14);
    }
    r->name[0] = c->name0;
    r->name[1] = c->name1;
}

static int32_t team_conf(uint16_t team)
{
    const int32_t i = rank_index(team);
    return i < 0 ? -1 : (int32_t)g_natRank.e[i].conf;
}

/* The `n` best-ranked teams of confederation `conf` not yet taken, appended to t[] (*nt of them). */
static void take_best(int32_t conf, int32_t n, uint8_t *taken, uint16_t *t, int32_t *nt)
{
    for (int32_t k = 0; k < n; k++) {
        const int32_t b = best_of(conf, taken);
        if (b < 0)
            return;
        taken[b] = 1;
        t[(*nt)++] = g_natRank.e[b].team;
    }
}

/* The cup's field by the ranking (step A): the confederation's best-ranked, the Copa's 10 + 6. */
static int32_t cup_field(int32_t cup, uint16_t *t)
{
    static const int8_t kConf[kCups] = { kCaf, kConcacaf, kAfc, kConmebol, kOfc };
    uint8_t taken[NATRANK_MAX];
    int32_t n = 0;
    memset(taken, 0, sizeof taken);
    if (cup == kCupCopa && (n = NatCupq_CopaField(t)) == 16)
        return n;                           /* (step B: the Gold Cup's 6 -- nat_wcrest.c) */
    n = 0;
    if (cup == kCupCopa) {
        take_best(kConmebol, 10, taken, t, &n);
        take_best(kConcacaf, 6, taken, t, &n);
    } else
        take_best(kConf[cup], cup_spec(cup)->teams, taken, t, &n);
    return n;
}

/* The cup the coach's team plays this season (by its confederation and the cycle); -1 none. */
static int32_t coach_cup(void)
{
    const int32_t conf = team_conf(_selTeamNumber), step = NatComps_Step();
    switch (conf) {
    case kCaf:      return step == 0 ? kCupAfcon : -1;
    case kConcacaf: return step == 0 ? kCupGold : step == 1 ? kCupCopa : -1;
    case kAfc:      return step == 1 ? kCupAsian : -1;
    case kConmebol: return step == 1 ? kCupCopa : -1;
    case kOfc:      return step == 1 ? kCupOfc : -1;
    default:        return -1;
    }
}

static int32_t s_cup = -1, s_cupIn;         /* this season's: the coach's cup, his team in its field */

/* The cup filled: format, the field best-ranked first, drawn from pots (draw_pots), the coach's
 * place noted. */
static void cup_fill_list(int32_t cup, const uint16_t *teams, int32_t n, const char *how)
{
    const CupSpec *c = cup_spec(cup);
    uint16_t t[kEuroTeams];
    uint8_t *list = (uint8_t *)((CompetitionTournament *)c->copy)->teamSeedList;
    if (n > kEuroTeams)
        n = kEuroTeams;
    memcpy(t, teams, (uint32_t)n * sizeof t[0]);
    cup_format(cup);
    for (int32_t i = 1; i < n; i++)         /* (best-ranked first: points, then the team word) */
        for (int32_t j = i; j > 0; j--) {
            const int32_t pa = NatRank_Points(t[j - 1]), pb = NatRank_Points(t[j]);
            if (pa > pb || (pa == pb && t[j - 1] < t[j]))
                break;
            const uint16_t x = t[j - 1];
            t[j - 1] = t[j];
            t[j] = x;
        }
    s_cupIn = 0;
    for (int32_t i = 0; i < n; i++) {
        BE_WRITE_U16(list + 2 * i, t[i]);
        s_cupIn |= t[i] == _selTeamNumber;
    }
    if (n == c->teams)
        draw_pots(list, c->groups);
    else
        s_cupIn = 0;                        /* (a field short of its size is not played) */
    for (int32_t i = n; i < 32; i++)
        BE_WRITE_U16(list + 2 * i, 0);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-comps] %s %u: %d teams %s%s:", c->name0,
            (unsigned)(World_SeasonYear(_seasonPlaying) + 1), (int)n, how, s_cupIn ? " (the career's team in it)" : "");
    for (int32_t i = 0; i < n; i++)
        fprintf(stderr, " %04X", (unsigned)BE_READ_U16(list + 2 * i));
    fprintf(stderr, "\n");
#else
    (void)how;
#endif
}

/* The season's flags: a CONCACAF team in the Copa plays a tournament in the Copa's season too. */
static int32_t cup_season_extra(void)
{
    uint16_t t[kEuroTeams];
    if (!NatRank_Ensure() || coach_cup() != kCupCopa || team_conf(_selTeamNumber) != kConcacaf)
        return 0;
    const int32_t n = cup_field(kCupCopa, t);
    for (int32_t i = 0; i < n; i++)
        if (t[i] == _selTeamNumber)
            return 1;
    return 0;
}

/* 1 the coach's cup is played this season (his team may still be out of its field), 0 none, -1 no
 * confederation known (the team file's cycle then). */
int32_t NatComps_CoachCupSeason(void)
{
    const int32_t conf = team_conf(_selTeamNumber), cup = coach_cup();
    if (conf < 0)
        return -1;
    if (cup < 0)
        return 0;
    return cup == kCupCopa && conf == kConcacaf ? cup_season_extra() : 1;
}

/* A cup's copy back to its template, as a career's start and a load make it (the save's copy
 * lists are read by the template's layout: save_format_json.c comp_copy_teamlists) -- so a career
 * saved and loaded again saves what the one that went on saves. */
static void cup_reset(int32_t cup)
{
    extern CompetitionCareer _careerContests[];
    uint8_t *copy = cup_spec(cup)->copy;
    for (const CompetitionCareer *e = _careerContests; (uintptr_t)e->competition != 0xFFFFFFFFu; e++)
        if ((uint8_t *)e->competitionCopy == copy) {
            memcpy(copy, e->competition, e->templateSize);
            return;
        }
}

void NatComps_CupSeasonStart(void)
{
    s_cup = -1;
    s_cupIn = 0;
    if (!NatComps_On())
        return;
    for (int32_t c = 0; c < kCups; c++)     /* (last season's cup over: its copy as loaded) */
        cup_reset(c);
    if (!NatRank_Ensure() || (s_cup = coach_cup()) < 0)
        return;
    {   /* (step B: the field from qualifying -- the coach's team in it, the finals filled when it is
         *  decided, NatComps_CupQualified; else now. The ranking's without a draw.) */
        uint16_t t[kEuroTeams];
        int32_t n = 0;
        const int32_t q = s_cup == kCupCopa ? 0 : NatCupq_SeasonStart(s_cup, t, &n);
        if (q == 2)
            return;                         /* (s_cupIn 0, the copy the template's till then) */
        if (q == 0)
            n = cup_field(s_cup, t);
        cup_fill_list(s_cup, t, n, q == 1 ? "by qualifying" : s_cup == kCupCopa ? "(the Gold Cup's 6)" : "by ranking");
    }
    if (!s_cupIn)
        cup_reset(s_cup);                   /* (not played: nothing kept) */
}

int32_t NatComps_CupQualified(const uint16_t *teams, int32_t n)
{
    if (!NatComps_On() || s_cup < 0)
        return 0;
    cup_fill_list(s_cup, teams, n, "by qualifying");
    if (!s_cupIn)
        cup_reset(s_cup);
    return s_cupIn;
}

void *NatComps_CupCopy(int32_t cup)
{
    return cup >= 0 && cup < kCups ? cup_spec(cup)->copy : 0;
}

const char *NatComps_CupShortName(int32_t cup)
{
    static const char *const k[kCups] = { "AFCON", "GOLD CUP", "ASIAN CUP", "COPA AMERICA", "OFC NATIONS CUP" };
    return cup >= 0 && cup < kCups ? k[cup] : "";
}

void *NatComps_CupRecord(int32_t *in)
{
    if (!NatComps_On() || s_cup < 0) {
        if (in)
            *in = 0;
        return 0;
    }
    if (in)
        *in = s_cupIn;
    return cup_spec(s_cup)->copy;
}

void NatComps_CupRestore(void)
{
    extern CompetitionSlotBuffer _primaryCompetitionBuf, _tertiaryCompetitionContextBuf;
    const DIYTournamentState *t = &_primaryCompetitionBuf.tourn;
    s_cup = NatComps_On() && NatRank_Ensure() ? coach_cup() : -1;
    s_cupIn = 0;
    if (s_cup >= 0 && t->header.field_2E != cup_spec(s_cup)->compId)
        t = &_tertiaryCompetitionContextBuf.tourn;      /* (after qualifying: the season's third) */
    if (s_cup < 0 || t->header.field_2E != cup_spec(s_cup)->compId)
        return;                             /* (not played: the copy is the template's) */
    /* the record as filled: its format, names, and its list -- the running tournament's teams, in
     * the order the list gave them (Career_InitCompetitionTeamSelectionFromAltTableHeaderSpec) */
    const CupSpec *c = cup_spec(s_cup);
    uint8_t *list = (uint8_t *)((CompetitionTournament *)c->copy)->teamSeedList;
    cup_format(s_cup);
    for (int32_t i = 0; i < 32; i++)
        BE_WRITE_U16(list + 2 * i, i < c->teams ? BE_READ_U16((const uint8_t *)&t->teamIds[i]) : 0);
    s_cupIn = 1;
}

int32_t NatComps_CupDrawn(uint8_t compId)
{
    return NatComps_On() && (compId == COMPID_africanNationsCup || compId == COMPID_northAmericanCup ||
                             compId == COMPID_asianCup || compId == COMPID_copaAmerica ||
                             compId == COMPID_oceaniaCup);
}

/* The 48-team World Cup (FIFA's since 2026; the owner's spec, phase 3): 12 groups of 4, the
 * winners, the runners-up and the 8 best thirds into a round of 32, then the round of 16,
 * quarter-finals, semi-finals, and a last stage of the four semi-finalists that plays the
 * third-place match and the final (one stage, so the tournament keeps the game's six -- a seventh
 * would change the saves' layout). An ordinary knockout round of 4: the semi-finals' losers first
 * (NatComps_WcKnockoutEnd), then their winners, kept in that order (NatComps_WcKnockoutDraw) -- tie
 * 0 the third-place match, tie 1 the final, the one the champion is taken from
 * (DIY_PlayCupMatchAndAdvance, NatComps_WcLastStage). After it, the one champion (the record's byte
 * 33, as the 32-team record's). */
static void wc_format(CompetitionWorldCup48 *wc)
{
    static const int8_t kRounds[6][3] = { { 48, 12, 4 }, { 32, 0, 32 }, { 16, 0, 16 }, { 8, 0, 8 },
                                          { 4, 0, 4 }, { 4, 0, 4 } };
    static const int8_t kRules[6] = { 0, 20, 20, 20, 20, 20 };
    wc->header.roundStringBase = 6;         /* (the stage count: InitDIYLeagueFromRecord reads it so) */
    for (int32_t r = 0; r < 6; r++) {
        wc->header.rounds[r].teamCount = kRounds[r][0];
        wc->header.rounds[r].groupCount = kRounds[r][1];
        wc->header.rounds[r].teamGroupCount = kRounds[r][2];
    }
    wc->header.reserved = 1;
    memcpy(wc->roundRuleFlags, kRules, sizeof kRules);
}

/* Each confederation's places until qualifying is built (phases 4-5): its direct places by the
 * ranking, then the 2 best-ranked of the next in line of the play-off confederations (CAF 1, AFC 1,
 * CONCACAF 2, CONMEBOL 1, OFC 1: FIFA's inter-confederation play-off for the last 2). */
static const uint8_t kWcDirect[6]  = { 16, 9, 6, 6, 8, 1 };    /* UEFA CAF CONMEBOL CONCACAF AFC OFC */
static const uint8_t kWcPlayoff[6] = { 0, 1, 1, 2, 1, 1 };

/* The best-ranked team of confederation `conf` not yet taken; -1 none. */
static int32_t best_of(int32_t conf, const uint8_t *taken)
{
    int32_t best = -1;
    for (int32_t i = 0; i < g_natRank.n; i++) {
        const NatRankEntry *e = &g_natRank.e[i];
        if (taken[i] || e->banned || (int32_t)e->conf != conf)
            continue;
        if (best < 0 || e->points > g_natRank.e[best].points ||
            (e->points == g_natRank.e[best].points && e->team < g_natRank.e[best].team))
            best = i;
    }
    return best;
}

/* The team's index in the ranking; -1 none. */
static int32_t rank_index(uint16_t team)
{
    for (int32_t i = 0; i < g_natRank.n; i++)
        if (g_natRank.e[i].team == team)
            return i;
    return -1;
}

/* The World Cup's field: the direct places -- from qualifying where a confederation's is decided
 * this season (UEFA's, CAF's, CONMEBOL's: nat_wcq.c, nat_wcrest.c), else by ranking -- into
 * pick (n of them, `taken` marked), and the inter-confederation play-off's six in the order
 * kWcPlayoff gives them (CAF, CONMEBOL, CONCACAF x2, AFC, OFC): a confederation's from its
 * qualifying where decided, else its best-ranked left. */
static void wc_field(int32_t *pick, int32_t *np, uint8_t *taken, uint16_t *ic, uint8_t *icConf, int32_t *nIc)
{
    uint16_t fixed[6][WCQ_UEFA], po[6][2];
    int32_t nf[6];
    int32_t n = 0, k6 = 0;
    memset(nf, 0, sizeof nf);
    memset(po, 0, sizeof po);
    nf[0] = NatWcq_Qualified(fixed[0]);
    nf[2] = NatCm_Qualified(fixed[2], &po[2][0]);
    nf[1] = NatCaf_Qualified(fixed[1], &po[1][0]);
    nf[3] = NatCc_Qualified(fixed[3], po[3]);
    nf[4] = NatAfc_Qualified(fixed[4], &po[4][0]);
    nf[5] = NatOfc_Qualified(fixed[5], &po[5][0]);
    memset(taken, 0, NATRANK_MAX);
    for (int32_t c = 0; c < 6; c++) {
        if (nf[c]) {
            for (int32_t k = 0; k < nf[c]; k++) {
                const int32_t i = rank_index(fixed[c][k]);
                if (i >= 0 && !taken[i]) {
                    taken[i] = 1;
                    pick[n++] = i;
                }
            }
            for (int32_t i = 0; i < g_natRank.n; i++)   /* (the rest of it out of the field) */
                if ((int32_t)g_natRank.e[i].conf == c)
                    taken[i] = 1;
            continue;
        }
        for (int32_t k = 0; k < kWcDirect[c]; k++) {
            const int32_t b = best_of(c, taken);
            if (b < 0)
                break;
            taken[b] = 1;
            pick[n++] = b;
        }
    }
    for (int32_t c = 0; c < 6; c++)
        for (int32_t k = 0; k < kWcPlayoff[c]; k++) {
            int32_t b;
            if (nf[c])
                b = po[c][k] ? rank_index(po[c][k]) : -1;
            else {
                b = best_of(c, taken);
                if (b >= 0)
                    taken[b] = 1;
            }
            if (b >= 0) {
                ic[k6] = g_natRank.e[b].team;
                icConf[k6++] = (uint8_t)c;
            }
        }
    *np = n;
    *nIc = k6;
}

int32_t NatComps_IcField(uint16_t *six, uint8_t *conf)
{
    static uint8_t taken[NATRANK_MAX];
    int32_t pick[kWorldCupTeams], n = 0, k = 0;
    if (!NatRank_Ensure())
        return 0;
    wc_field(pick, &n, taken, six, conf, &k);
    return k;
}

static int32_t fill_world_cup(void)
{
    CompetitionWorldCup48 *wc = (CompetitionWorldCup48 *)_worldCup2Copy;
    uint8_t *list = (uint8_t *)comp_team_seed_list((Competition *)wc);
    static uint8_t taken[NATRANK_MAX];
    int32_t pick[kWorldCupTeams + 6], n = 0, in = 0, nIc = 0;
    uint16_t ic[6], icWin[2];
    uint8_t icConf[6];

    if (!NatRank_Ensure() || !list)
        return 0;
    wc_format(wc);
    wc_field(pick, &n, taken, ic, icConf, &nIc);
    /* the inter-confederation play-off: its 2 winners (played or simulated: nat_wcrest.c) */
    for (int32_t q = 0, w = NatIc_Winners(ic, icConf, nIc, icWin); q < w && n < kWorldCupTeams; q++) {
        const int32_t i = rank_index(icWin[q]);
        if (i >= 0)
            pick[n++] = i;
    }
    /* best-ranked first (the pots), then the draw */
    for (int32_t i = 1; i < n; i++) {
        const int32_t x = pick[i];
        int32_t j = i - 1;
        while (j >= 0 && g_natRank.e[pick[j]].points < g_natRank.e[x].points) {
            pick[j + 1] = pick[j];
            j--;
        }
        pick[j + 1] = x;
    }
    for (int32_t i = 0; i < n; i++) {
        BE_WRITE_U16(list + 2 * i, g_natRank.e[pick[i]].team);
        in |= g_natRank.e[pick[i]].team == _selTeamNumber;
    }
    if (n == kWorldCupTeams)
        draw_pots(list, 12);
    for (int32_t i = n; i < kWorldCupTeams; i++)
        BE_WRITE_U16(list + 2 * i, 0);
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-comps] World Cup %u: %d teams%s, groups:", (unsigned)(World_SeasonYear(_seasonPlaying) + 1),
            (int)n, in ? " (the career's team in it)" : "");
    for (int32_t i = 0; i < n; i++)
        fprintf(stderr, "%s%04X", i % 4 ? " " : (i ? " | " : " "), (unsigned)BE_READ_U16(list + 2 * i));
    fprintf(stderr, "\n");
#endif
    return n == kWorldCupTeams && in;
}

int32_t NatComps_FillWorldCup(void)
{
    return fill_world_cup();
}

/* ---- the 48-team World Cup's knockout bracket (phase 3, step 3) ----
 *
 * After the group stage the engine leaves the tournament's list in merit order
 * (DIY_BuildSeededBracketAndUpdateScores: its bonuses by place): the 12 winners (group A..L), the 12
 * runners-up (A..L), the 8 best thirds (points, goal difference, goals: the best first), then the 16
 * out. The round of 32 is drawn from it here, the spec's rule (the owner, 2026-11-26): each third
 * meets a group winner of another group, in a fixed order (the thirds best first, the winners A..L);
 * the other 4 winners meet runners-up, the other 8 runners-up each other, never two of one group.
 * The 16 ties are then put in pairs whose 4 teams are of 4 groups: tie 2b and 2b+1's winners meet in
 * the round of 16 (the knockouts keep the order: NatComps_WcKnockoutDraw), so no team meets one of
 * its own group before the quarter-finals. A search in a fixed order: no random number, the same
 * tables give the same bracket. */

static int32_t is_wc48(const DIYTournamentState *t)
{
    return NatComps_On() && t->header.field_2E == COMPID_worldCup2 && t->slots[0].numTeams == 48 &&
           t->slots[0].groups == 12;
}

static uint8_t s_wIdx[12], s_wGrp[12], s_rIdx[12], s_rGrp[12], s_tIdx[8], s_tGrp[8];
static uint8_t s_wUsed[12], s_rUsed[12];
static uint8_t s_tieA[16], s_tieB[16], s_tieGa[16], s_tieGb[16], s_nTie;
static uint8_t s_inBlock[16], s_blk[8][2], s_nBlk;
static int32_t s_nodes;

static int32_t blocks(void)
{
    int32_t a = -1;
    if (++s_nodes > 200000)
        return 0;
    for (int32_t i = 0; i < 16 && a < 0; i++)
        if (!s_inBlock[i])
            a = i;
    if (a < 0)
        return 1;
    s_inBlock[a] = 1;
    for (int32_t b = a + 1; b < 16; b++) {
        if (s_inBlock[b] || s_tieGa[b] == s_tieGa[a] || s_tieGa[b] == s_tieGb[a] ||
            s_tieGb[b] == s_tieGa[a] || s_tieGb[b] == s_tieGb[a])
            continue;
        s_inBlock[b] = 1;
        s_blk[s_nBlk][0] = (uint8_t)a;
        s_blk[s_nBlk][1] = (uint8_t)b;
        s_nBlk++;
        if (blocks())
            return 1;
        s_nBlk--;
        s_inBlock[b] = 0;
    }
    s_inBlock[a] = 0;
    return 0;
}

static void tie_push(uint8_t a, uint8_t ga, uint8_t b, uint8_t gb)
{
    s_tieA[s_nTie] = a; s_tieGa[s_nTie] = ga;
    s_tieB[s_nTie] = b; s_tieGb[s_nTie] = gb;
    s_nTie++;
}

static int32_t runners_up(void)            /* the runners-up left: each other */
{
    int32_t a = -1;
    if (++s_nodes > 200000)
        return 0;
    for (int32_t i = 0; i < 12 && a < 0; i++)
        if (!s_rUsed[i])
            a = i;
    if (a < 0)
        return blocks();
    s_rUsed[a] = 1;
    for (int32_t b = a + 1; b < 12; b++) {
        if (s_rUsed[b] || s_rGrp[b] == s_rGrp[a])
            continue;
        s_rUsed[b] = 1;
        tie_push(s_rIdx[a], s_rGrp[a], s_rIdx[b], s_rGrp[b]);
        if (runners_up())
            return 1;
        s_nTie--;
        s_rUsed[b] = 0;
    }
    s_rUsed[a] = 0;
    return 0;
}

static int32_t winners_left(void)          /* the 4 winners no third met: a runner-up each */
{
    int32_t w = -1;
    if (++s_nodes > 200000)
        return 0;
    for (int32_t i = 0; i < 12 && w < 0; i++)
        if (!s_wUsed[i])
            w = i;
    if (w < 0)
        return runners_up();
    s_wUsed[w] = 1;
    for (int32_t r = 0; r < 12; r++) {
        if (s_rUsed[r] || s_rGrp[r] == s_wGrp[w])
            continue;
        s_rUsed[r] = 1;
        tie_push(s_wIdx[w], s_wGrp[w], s_rIdx[r], s_rGrp[r]);
        if (winners_left())
            return 1;
        s_nTie--;
        s_rUsed[r] = 0;
    }
    s_wUsed[w] = 0;
    return 0;
}

static int32_t thirds(int32_t i)           /* third i (the best first): the first winner it may meet */
{
    if (++s_nodes > 200000)
        return 0;
    if (i == 8)
        return winners_left();
    for (int32_t w = 0; w < 12; w++) {
        if (s_wUsed[w] || s_wGrp[w] == s_tGrp[i])
            continue;
        s_wUsed[w] = 1;
        tie_push(s_wIdx[w], s_wGrp[w], s_tIdx[i], s_tGrp[i]);
        if (thirds(i + 1))
            return 1;
        s_nTie--;
        s_wUsed[w] = 0;
    }
    return 0;
}

void NatComps_WcGroupsEnd(uint8_t *diy, int32_t after)
{
    DIYTournamentState *t = (DIYTournamentState *)diy;
    if (!after || !is_wc48(t) || t->header.roundComplete != 0)
        return;
    uint8_t *list = t->teamIndexOrder;
    for (int32_t i = 0; i < 12; i++) {
        s_wIdx[i] = list[i];
        s_wGrp[i] = t->groupMap[list[i]];
        s_rIdx[i] = list[12 + i];
        s_rGrp[i] = t->groupMap[list[12 + i]];
    }
    for (int32_t i = 0; i < 8; i++) {
        s_tIdx[i] = list[24 + i];
        s_tGrp[i] = t->groupMap[list[24 + i]];
    }
    memset(s_wUsed, 0, sizeof s_wUsed);
    memset(s_rUsed, 0, sizeof s_rUsed);
    memset(s_inBlock, 0, sizeof s_inBlock);
    s_nTie = s_nBlk = 0;
    s_nodes = 0;
    if (!thirds(0)) {                       /* (cannot happen with 12 groups; the engine's order kept) */
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[nat-comps] World Cup: no bracket found (%d steps), the engine's order kept\n",
                (int)s_nodes);
#endif
        return;
    }
    for (int32_t b = 0; b < 8; b++)
        for (int32_t k = 0; k < 2; k++) {
            const int32_t tie = s_blk[b][k];
            list[4 * b + 2 * k] = s_tieA[tie];
            list[4 * b + 2 * k + 1] = s_tieB[tie];
        }
    /* (places 32..47, the teams out, as they were: the list stays the 48, once each) */
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-comps] World Cup round of 32 (%d steps):", (int)s_nodes);
    for (int32_t i = 0; i < 32; i++)
        fprintf(stderr, "%s%04X%c", i % 2 ? "-" : (i % 4 ? " " : " | "),
                (unsigned)BE_READ_U16((const uint8_t *)&t->teamIds[list[i]]), 'A' + t->groupMap[list[i]]);
    fprintf(stderr, "\n");
#endif
}

int32_t NatComps_WcKnockoutDraw(uint8_t *diy, uint16_t numTeams, uint16_t doubled)
{
    const DIYTournamentState *t = (const DIYTournamentState *)diy;
    /* the round of 32 to the last stage keep the bracket: the last stage's four losers first
     * (NatComps_WcKnockoutEnd) -- the third-place match, then the final */
    return is_wc48(t) && t->header.roundComplete != 0 && !doubled && numTeams >= 4 && numTeams <= 32;
}

void NatComps_WcKnockoutEnd(uint8_t *diy)
{
    DIYTournamentState *t = (DIYTournamentState *)diy;
    /* the semi-finals just ended (the stage before the last): their winners [0..1], their losers
     * [2..3] -> the losers first, so the last stage plays the third-place match, then the final.
     * Once, at the stage's end (the next stage's start may be passed more than once). */
    if (!is_wc48(t) || t->header.roundComplete + 2 != t->header.totalMatchesInRound)
        return;
    uint8_t *l = t->teamIndexOrder;
    const uint8_t w0 = l[0], w1 = l[1];
    l[0] = l[2];
    l[1] = l[3];
    l[2] = w0;
    l[3] = w1;
}

int32_t NatComps_WcTournament(const uint8_t *diy)
{
    return is_wc48((const DIYTournamentState *)diy);
}

int32_t NatComps_WcFinalPlace(const uint8_t *tourn, uint16_t team)
{
    extern DIYTournamentState _diyFileBufferCopy;
    extern DIYCompetitionEx _diyCompetitionStart;
    const DIYTournamentState *t = (const DIYTournamentState *)tourn;
    if (!is_wc48(t) || t->header.currentRoundIndex == 0 ||   /* (not over) */
        t->header.roundComplete + 1 != t->header.totalMatchesInRound)
        return 0;
    /* the last stage's image: the working buffer's is the live stage, a career slot's its snapshot
     * (as FindTeamInDIY reads them) */
    const DIYCompetitionEx *st = tourn == (const uint8_t *)&_diyFileBufferCopy
        ? &_diyCompetitionStart
        : (const DIYCompetitionEx *)(tourn + offsetof(CompetitionSlotBuffer, stageSnapshot));
    return NatComps_WcStagePlace((const uint8_t *)st, team);
}

int32_t NatComps_WcStagePlace(const uint8_t *stage, uint16_t team)
{
    const DIYCompetitionEx *st = (const DIYCompetitionEx *)stage;
    const uint8_t *g = st->teamGridPairings;
    const uint8_t *res = st->matchData.cup.cupRoundResults;
    for (int32_t tie = 0; tie < 2; tie++) {
        const uint16_t a = BE_READ_U16((const uint8_t *)&st->cupTeamIds[(int8_t)g[2 * tie]]);
        const uint16_t b = BE_READ_U16((const uint8_t *)&st->cupTeamIds[(int8_t)g[2 * tie + 1]]);
        if (team != a && team != b)
            continue;
        const int32_t won = (res[tie] & 1) ? team == b : team == a;   /* (bit 0: the second team won) */
        return tie == 1 ? (won ? 1 : 2) : (won ? 3 : 4);    /* (tie 1 the final, tie 0 third place) */
    }
    return 0;
}

int32_t NatComps_WcLastStage(void)
{
    extern DIYTournamentState _diyFileBufferCopy;
    const DIYTournamentState *t = &_diyFileBufferCopy;
    return is_wc48(t) && t->header.roundComplete + 1 == t->header.totalMatchesInRound;
}

void NatComps_SeasonStart(void)
{
    const uint8_t region = (uint8_t)(_selTeamNumber >> 8);
    _euroChampionshipQualTeam = 0xFFFF;     /* no host qualifies (the game does not say where) */
    _worldCupHostTeam = 0xFFFF;
    NatComps_CupSeasonStart();              /* (outside Europe: the continental cup, its season's) */
    if (region == 80 && (NatComps_Step() == 0 || NatComps_Step() == 2))
        NatNl_SeasonStart();                /* (Europe's after a tournament: the Nations League, nat_wcrest.c) */
    if (region == 80 && NatComps_Step() == cup_step(80)) {
        /* Euro qualifying, then the finals, in this one season (nat_qual.c): the Euro's teams once
         * the coach's group is over; without a draw (no ranking), the 24 best-ranked as before */
        _qualifyingStage1PendingFlag1 = 0;
        if (!NatQual_DrawEuro())
            _qualifyingStage1PendingFlag1 = (uint16_t)NatComps_FillEuro();
    }
    if (NatComps_Step() == 2) {             /* (CONMEBOL's league and CAF's groups, first half) */
        NatCm_SeasonStart();
        NatCaf_SeasonStart();
        NatCc_SeasonStart();
        NatAfc_SeasonStart();
    }
    if (NatComps_Step() == 3) {
        /* UEFA's qualifying in this season and CONMEBOL's second half (nat_wcq.c): the coach's group
         * or league played, the World Cup's 48 once it is over; the rest simulated now, and for any
         * other coach the 48 at once (the other confederations by ranking until phase 5) */
        _qualifyingStage1PendingFlag0 = 0;
        NatCm_SeasonStart();
        NatCaf_SeasonStart();
        NatCc_SeasonStart();
        NatAfc_SeasonStart();
        NatOfc_SeasonStart();
        NatWcq_DrawUefa();
        if (!NatWcq_Season() && !NatCm_Season() && !NatCaf_Season() && !NatCc_Season() && !NatAfc_Season() &&
            !NatOfc_Season())
            _qualifyingStage1PendingFlag0 = (uint16_t)NatComps_FillWorldCup();
    }
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[nat-comps] season %u/%02u: step %d, flags %02X for %04X\n",
            (unsigned)World_SeasonYear(_seasonPlaying), (unsigned)((World_SeasonYear(_seasonPlaying) + 1) % 100),
            (int)NatComps_Step(), (unsigned)NatComps_SeasonFlags(), (unsigned)_selTeamNumber);
#endif
}

/* ---- national job offers (the owner, 2026-11-30) ----
 *
 * In World 2026-27 every national team offers jobs whose nation has a squad in the clubs' database:
 * at least 4 goalkeepers and 30 outfield players of its nationality. The list is fixed
 * (src/nat_job_nations.c, written by scripts/worldgen/national_jobs.py: rerun it when the teams
 * change); those nations are the career intro's nationalities too. */

extern const uint8_t g_natJobNations[];
extern const int32_t g_natJobNationsCount;

int32_t NatComps_NationalityEligible(uint8_t nat)
{
    if (nat == 0xFF)
        return 0;
    for (int32_t i = 0; i < g_natJobNationsCount; i++)
        if (g_natJobNations[i] == nat)
            return 1;
    return 0;
}

int32_t NatComps_TeamEligible(uint16_t team)
{
    extern uint8_t _nationalTeams[];
    extern uint16_t _numNationalTeams;
    const NationalTeamRecord *r = (const NationalTeamRecord *)_nationalTeams;
    for (uint16_t i = 0; i < _numNationalTeams; i++, r++)
        if (PACK_BE_U16(r->countryNumber, r->teamOrdinal) == team)
            return NatComps_NationalityEligible(r->nationalityCode);
    return 0;
}
