/*
 * world_winners.c -- the SEASON WINNERS page (include/world_winners.h; the SWOS 96/97 Mod's
 * winners.py and gplay.c gp_wn_c, its titles fmtgame.win_lines' as scripts/world_import.py
 * bakes them: LeaguePlayoffs.winners).
 *
 * Each title of the viewed division is a block: its name and ':', then its winner (yellow), IN
 * PROGRESS or TO BE PLAYED, a blank line between blocks, five to a page; a title with nothing to
 * show this season is left out (a play-off without its contest: decided at the season end, so
 * shown TO BE PLAYED only in the career club's own league). Then, on a page of its own, the last
 * season: WINNERS 2026-27: and the titles of the division the career club played in, as its
 * season end decided them (g_leagueWinners). Its sources, as the Mod's:
 *   'L' hh dd   the table's 1st once it has played hh matches;
 *   'S' k hh dd stage table k's 1st once the league has played hh days (the stage bank);
 *   'K' pi      play-off pi's contest of the career club, its last tie's winner;
 *   'D' s pi ss stage title s decided mid-season, else as 'K' (in progress after ss days);
 *   'Q' r pi    a title_seed play-off, as 'K' -- or its champion when one club won both tournaments;
 *   'T' pi tt   tie tt's winner of play-off pi (the MLS's conference finals);
 *   'P' k       the Italian rules' contest of the career club (1, 2: the club relegated, 3);
 *   'C'         the state championship's winner.
 * A division whose baked titles have no table line ('L' / 'S': world_import.py makes one only for a
 * division with play-offs -- the Premier League, Ghana's, Liechtenstein's had none, so no WINNERS
 * row at all) gets one here: its table's 1st once every match day is played (division_line).
 */
#include "slot_goals.h"
#include "ballon_dor.h"
#include "world_winners.h"
#include "world.h"
#include "world_playoff.h"
#include "world_cups.h"
#include "world_supercup.h"
#include "league_playoffs.h"
#include "game_types.h"
#include "comp_identity.h"
#include "diy_competition.h"
#include "career_teams.h"
#include "conti_view.h"         /* STAT > SUMMARY */
#include "menu_system.h"
#include "menus.h"           /* ModRow_Show */
#include "mod_api.h"         /* MODCOMP_* */
#include "conti_view.h"      /* ContiView_StatWinners */
#include "nat_wcrest.h"      /* NatNl_WinnerThisSeason */
#undef STR_COLOR_MASK                   /* (menu_data.h's enum names them too) */
#undef STR_FLAGS_MASK
#undef YELLOW_GREEN_BLACK_15
#include "menu_data.h"

/* Prevent GCC from converting byte loops to memcpy/memset (no libc on the Amiga) */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

extern uint8_t  _seasonPlaying;
extern uint16_t _selTeamNumber;
extern uint16_t _gameType;
extern MenuEntry _menuEntries[];
extern uint8_t _currentMenu[];
extern TeamFileEx _careerTeam;
extern DIYCompetitionEx _diyCompetitionStart;

#define WN_LINES   14                   /* (fmtpage.LINES) */
#define WN_BLOCKS  5
#define WN_TEXT    48
#define WN_ALL     (8 * WN_LINES)       /* the pages' lines */
#define WN_YELLOW  15                   /* (fmtpage.WN_COLOUR: the winners' lines; titles white) */

static const char kTitle[] = "WINNERS ", kTbp[] = "TO BE PLAYED", kInc[] = "IN PROGRESS";

static char    s_text[WN_ALL][WN_TEXT];
static uint8_t s_colour[WN_ALL];
static int32_t s_nlines, s_page;
static int32_t finals_known(void);
static WorldFinals s_ending;                    /* (the season ending: g_worldFinals at the next one) */
static const WorldFinal *final_of(uint8_t country, uint8_t kind, uint8_t division);
static const char *record_name(Competition *rec, int32_t division);
static char    s_header[24];
static char    s_lineBuf[WN_LINES][WN_TEXT];

/* ---- The viewed contest ---- */

static DIYCompetitionEx *viewed(void) { return &_diyCompetitionStart; }

static const LeaguePlayoffs *country_rules(uint8_t country)
{
    int32_t count = 0;
    const LeaguePlayoffs *all = World_LeaguePlayoffs(&count);
    for (int32_t i = 0; i < count; i++)
        if (all[i].country == country)
            return &all[i];
    return 0;
}

/* A team file whose _competitionsTable entry is a country's list of leagues: not the custom teams'
 * (72) nor a continent's national teams (80..85: &_europeTable and the like, a table, not a list --
 * read as one, STATS of Euro 2028's groups crashed; the owner, 2026-11-28). A world's new countries
 * come after those (World 2026-27's 86..98: Liechtenstein, Moldova ...) and have leagues like any
 * other: `< CN_EUROPE` alone left their leagues without WINNERS (Playa, 2026-12-04). */
static int32_t league_file(uint8_t file)
{
    return file != CN_CUSTOM && (file < CN_EUROPE || file > CN_OCEANIA);
}

static const TeamFile *row_team(const DIYCompetitionEx *c, int32_t k)
{
    const DIYTeamStats *st = (const DIYTeamStats *)((const uint8_t *)&c->base +
                                                    c->matchData.league.teamEntryOffsets[k] + DIY_STANDINGS_OFFSET);
    return &((const TeamFileEx *)diy_resolve_team(st->teamSelOffset))->team;
}

static uint16_t row_played(const DIYCompetitionEx *c, int32_t k)
{
    const DIYTeamStats *st = (const DIYTeamStats *)((const uint8_t *)&c->base +
                                                    c->matchData.league.teamEntryOffsets[k] + DIY_STANDINGS_OFFSET);
    return st->gamesPlayed;
}


/* The viewed contest as a world's league: its country (World_FileCountry), its division (0xFE a
 * state championship), its league's record (0 for a state championship). 0: not a league's. */
static int32_t viewed_league(uint8_t *country, uint8_t *division, Competition **primaryOut)
{
    const DIYCompetitionEx *c = viewed();
    *primaryOut = 0;
    if (!World_Current() || _gameType != 4)
        return 0;
    if ((uint8_t)c->base.field_2E == COMPID_stateContest) {
        *division = 0xFE;
        *country = World_FileCountry((uint8_t)_careerTeam.team.countryNumber);
        return 1;
    }
    if (c->base.competitionType != 0 || c->base.numTeams < 2)
        return 0;
    const TeamFile *t = row_team(c, 0);
    if (!league_file(t->countryNumber))
        return 0;
    {   /* (its country's league, not a contest of its clubs: a continental cup's group) */
        extern void *_competitionsTable[];
        void **entry = (void **)_competitionsTable[t->countryNumber];
        Competition *primary = entry ? (Competition *)entry[0] : 0;
        if (!primary || (intptr_t)primary == -1 || (uint8_t)primary->compId != (uint8_t)c->base.field_2E)
            return 0;
        *primaryOut = primary;
    }
    *division = t->league;
    *country = World_FileCountry(t->countryNumber);
    return 1;
}

/* The viewed contest's titles: its country's rules, the division (0xFE a state championship). */
static const LeaguePlayoffs *viewed_titles(uint8_t *division)
{
    uint8_t country = 0;
    Competition *primary;
    return viewed_league(&country, division, &primary) ? country_rules(country) : 0;
}

/* The division's table among the baked titles ('L' / 'S'). */
static int32_t table_listed(const LeaguePlayoffs *lp, uint8_t division)
{
    for (int32_t i = 0; lp && i < lp->nwinners; i++)
        if (lp->winners[i].division == division && (lp->winners[i].src[0] == 'L' || lp->winners[i].src[0] == 'S'))
            return 1;
    return 0;
}

/* The viewed league division's own table line when its titles have none: 1 (its name the
 * contest's), 0 none -- a state championship, not a league's, or one already baked. */
static int32_t division_line(void)
{
    uint8_t country = 0, division = 0;
    Competition *primary;
    if (!viewed_league(&country, &division, &primary) || division == 0xFE)
        return 0;
    return !table_listed(country_rules(country), division);
}

/* Its winner this season: the table's 1st once the league is over, else IN PROGRESS / TO BE
 * PLAYED. Over: a split league (league_split.c) when its day count -- leagueMatchProgress, a day
 * each there -- reaches its days; any other when the 1st has played everyone playEachTeam times,
 * as the baked 'L' (in an ordinary league leagueMatchProgress counts halves, not days). */
static const char *division_winner(void)
{
    const DIYCompetitionEx *c = viewed();
    const uint16_t played = row_played(c, 0);
    int32_t over;
    if (c->leagueSplit.magic == LEAGUE_SPLIT_MAGIC && c->leagueSplit.compId == (uint8_t)c->base.field_2E)
        over = c->leagueTotalMatches && c->leagueMatchProgress >= c->leagueTotalMatches;
    else {
        const int32_t rounds = c->base.playEachTeam > 0 ? c->base.playEachTeam : 1;
        over = played && played >= (c->base.numTeams - 1) * rounds;
    }
    if (over)
        return (const char *)row_team(c, 0)->teamName;
    return played ? kInc : kTbp;
}

int32_t WorldWinners_Viewed(uint8_t *competitionId, int32_t *league, uint8_t *division)
{
    const DIYCompetitionEx *c = viewed();
    if (c->base.numTeams < 1)
        return -1;
    *competitionId = (uint8_t)c->base.field_2E;
    *league = 0;
    *division = 0;
    if (c->base.competitionType == 0 && c->base.numTeams >= 2) {
        const TeamFile *t = row_team(c, 0);
        extern void *_competitionsTable[];  /* (its country's league, not a cup's group: viewed_titles) */
        if (!league_file(t->countryNumber))
            return 0;
        void **entry = (void **)_competitionsTable[t->countryNumber];
        const Competition *primary = entry ? (const Competition *)entry[0] : 0;
        if (primary && (intptr_t)primary != -1 && (uint8_t)primary->compId == *competitionId) {
            *league = 1;
            *division = t->league;
        }
    }
    return 0;
}

static int32_t count_titles(const LeaguePlayoffs *lp, uint8_t division)
{
    int32_t n = 0;
    for (int32_t i = 0; lp && i < lp->nwinners; i++)
        n += lp->winners[i].division == division;
    return n;
}

/* A club of the viewed contest (its rows). */
static int32_t is_row(uint16_t team)
{
    const DIYCompetitionEx *c = viewed();
    for (int32_t k = 0; k < c->base.numTeams && k < 64; k++) {
        const TeamFile *t = row_team(c, k);
        if (PACK_BE_U16(t->countryNumber, t->teamOrdinal) == team)
            return 1;
    }
    return 0;
}

static const char *team_name(uint16_t team)
{
    const TeamFileEx *t = GetTeamPointer(team);
    return t ? (const char *)t->team.teamName : 0;
}

/* ---- Sources ---- */

static int32_t hex(const char *p) { return p[0] <= '9' ? p[0] - '0' : p[0] - 'A' + 10; }
static int32_t hex2(const char *p) { return hex(p) << 4 | hex(p + 1); }

static const LeagueStageBank *bank(uint8_t country)
{
    for (int32_t i = 0; i < LEAGUE_STAGE_BANKS; i++)
        if (g_leagueStages[i].used && g_leagueStages[i].key == country)
            return &g_leagueStages[i];
    return 0;
}

/* 'Q' without the career club's contest: the champion when one club has won both tournaments
 * (A = table 0, C = table 3 under rule 1, table 1 under rule 2), else none. */
static int32_t title_double(uint8_t country, int32_t rule, uint16_t *team)
{
    const LeagueStageBank *b = bank(country);
    const int32_t c = rule == 1 ? 3 : 1;
    if ((rule == 1 || rule == 2) && b && (b->fresh & 1) && (b->fresh >> c & 1) && b->n[0] && b->n[c] &&
        b->r[0][0].team == b->r[c][0].team) {
        *team = b->r[0][0].team;
        return 1;
    }
    return -1;
}

/* This season: the winner's name, kInc / kTbp, or 0 (no line). */
static const char *this_season(uint8_t country, const char *src)
{
    const DIYCompetitionEx *c = viewed();
    const char *none = kTbp;
    uint16_t team = 0;
    int32_t r = -1;
    switch (src[0]) {
    case 'L': {                                 /* (shown in any league: its table is live) */
        const uint16_t played = row_played(c, 0);
        if (played >= hex2(src + 1)) {
            const TeamFile *t = row_team(c, 0);
            return (const char *)t->teamName;
        }
        return played ? kInc : kTbp;
    }
    case 'C':
        if (c->base.winnerTeam != 0xFFFF)
            return team_name(c->base.winnerTeam);
        for (int32_t k = 0; k < c->base.numTeams && k < 64; k++)
            if (c->leagueStandings[k].gamesPlayed)
                return kInc;
        return kTbp;
    case 'P':
        r = WorldPlayoff_ItalianResult(hex(src + 1), &team);
        return r > 0 ? team_name(team) : r == 0 ? kInc : 0;
    case 'S': {
        const LeagueStageBank *b = bank(country);
        const int32_t k = hex(src + 1), days = hex2(src + 2);
        if (c->leagueMatchProgress >= days) {
            if (b && k < LEAGUE_STAGE_TABLES && (b->fresh >> k & 1) && b->n[k])
                return team_name(b->r[k][0].team);
        } else if (c->leagueMatchProgress)
            none = kInc;
        break;
    }
    case 'D': {
        const int32_t st = hex(src + 1), pi = hex2(src + 2), ss = hex2(src + 4);
        const WorldStageTitle *x = WorldPlayoff_StageTitle(st);
        if (x && x->done && x->pidx1 == pi + 1)
            return team_name(x->team[0]);
        r = WorldPlayoff_WinnerOf(pi, -1, &team);
        if (r < 0 && ss != 0xFF && c->leagueMatchProgress > ss)
            none = kInc;
        break;
    }
    case 'K':
        r = WorldPlayoff_WinnerOf(hex2(src + 1), -1, &team);
        break;
    case 'Q':
        r = WorldPlayoff_WinnerOf(hex2(src + 2), -1, &team);
        if (r < 0)
            r = title_double(country, hex(src + 1), &team);
        break;
    case 'T':
        r = WorldPlayoff_WinnerOf(hex2(src + 1), hex2(src + 3), &team);
        break;
    default:
        return 0;
    }
    if (r > 0)
        return team_name(team);
    if (r == 0)
        return kInc;
    return is_row(_selTeamNumber) ? none : 0;  /* (the career club's league: to be played) */
}

/* The last season (g_leagueWinners): its entry's winner, or 0. */
static const char *last_season(const char *src)
{
    const LeagueWinners *w = &g_leagueWinners;
    int32_t type, idx;
    switch (src[0]) {
    case 'K': type = 'K'; idx = hex2(src + 1); break;
    case 'D': type = 'K'; idx = hex2(src + 2); break;
    case 'Q': type = 'K'; idx = hex2(src + 2); break;
    case 'T': type = 0x80 | (hex2(src + 1) & 0x7F); idx = hex2(src + 3); break;
    case 'L': type = 'L'; idx = hex2(src + 3); break;
    case 'S': type = 'L'; idx = hex2(src + 4); break;
    default: return 0;
    }
    for (int32_t i = 0; i < w->n && i < LEAGUE_WINNERS_MAX; i++)
        if (w->e[i].type == type && w->e[i].idx == idx)
            return team_name(w->e[i].team);
    return 0;
}

static int32_t last_known(void)
{
    return g_leagueWinners.season && (uint8_t)(g_leagueWinners.season + 1) == (uint8_t)(g_worldCups.seasons + 1);
}

/* The career's own league viewed (any division; the Mod's winners.py: slot 0's contest): this
 * season's national Super Cup line (world_supercup.c, gplay.c sc_wline_c) -- its name, its winner
 * (0: to be played). 0: none. */
static const char *supercup_line(uint16_t *winner)
{
    const DIYCompetitionEx *c = viewed();
    if (!World_Current() || _gameType != 4 || c->base.competitionType != 0 || c->base.numTeams < 2)
        return 0;
    const TeamFile *t = row_team(c, 0);
    if (!league_file(t->countryNumber))   /* (a national team's group: no league, below) */
        return 0;
    extern void *_competitionsTable[];
    void **entry = (void **)_competitionsTable[t->countryNumber];
    const Competition *primary = entry ? (const Competition *)entry[0] : 0;
    if (!primary || (intptr_t)primary == -1 || (uint8_t)primary->compId != (uint8_t)c->base.field_2E ||
        World_FileCountry(t->countryNumber) != World_FileCountry((uint8_t)_careerTeam.team.countryNumber))
        return 0;
    return SuperCup_WinnersLine(winner);
}

/* ---- The page's text ---- */

static void put(const char *a, const char *b, uint8_t colour)
{
    if (s_nlines >= WN_ALL)
        return;
    char *d = s_text[s_nlines];
    int32_t n = 0;
    while (a && *a && n < WN_TEXT - 2) d[n++] = *a++;
    while (b && *b && n < WN_TEXT - 1) d[n++] = *b++;
    d[n] = 0;
    s_colour[s_nlines++] = colour;
}

static void season_title(char *d, uint8_t season)
{
    uint32_t year = World_SeasonYear(season), n = 0;
    const char *p = kTitle;
    while (*p) d[n++] = *p++;
    d[n++] = (char)('0' + year / 1000); d[n++] = (char)('0' + year / 100 % 10);
    d[n++] = (char)('0' + year / 10 % 10); d[n++] = (char)('0' + year % 10);
    d[n++] = '-';
    d[n++] = (char)('0' + (year + 1) / 10 % 10); d[n++] = (char)('0' + (year + 1) % 10);
    d[n] = 0;
}

/* Last season's _seasonPlaying: a year's last two digits, 0 after 99 (career_init.c) -- not
 * _seasonPlaying - 1, which made 255 of World 2026-27's 2030-31 (0): "WINNERS 2185-86". */
static uint8_t previous_season(void)
{
    return (uint8_t)(_seasonPlaying ? _seasonPlaying - 1 : 99);
}

/* A block: its title and winner, on this page or (five blocks on it) the next. */
static int32_t s_blocks;
static void block(const char *title, const char *winner)
{
    if (s_blocks == WN_BLOCKS) {
        while (s_nlines % WN_LINES) put(0, 0, 0);
        s_blocks = 0;
    } else if (s_blocks)
        put(0, 0, 0);
    put(title, ":", 0);
    put(winner, 0, WN_YELLOW);
    s_blocks++;
}

/* A continental club cup viewed (its STATS): Europe's three (the game's contests: this season's
 * winner when it is over, last season's from g_worldFinals) or a confederation's (conti_view.c).
 * 1: the page built. */
#define WORLD_FINALS_CONTI 0xFF     /* (g_worldFinals' country of a European cup: division its id) */
static int32_t conti_page(void)
{
    static char name[40], now[24], last[24];
    const DIYCompetitionEx *c = viewed();
    const uint8_t id = (uint8_t)c->base.field_2E;
    int32_t state = 0;
    if (!World_Current() || _gameType != 4)
        return 0;
    if (id <= COMPID_uefaCup) {
        uint32_t k = 0;
        for (const uint8_t *p = c->base.competitionName; *p && *p != '*' && k + 1 < sizeof name; p++)
            name[k++] = (char)*p;
        name[k] = 0;
        now[0] = last[0] = 0;
        if ((uint16_t)c->base.resultCode != 0xFFFF) {
            const uint16_t w = (uint16_t)c->base.resultCode;
            const char *t = team_name(w);
            k = 0;
            while (t && t[k] && k + 1 < sizeof now) { now[k] = t[k]; k++; }
            now[k] = 0;
            state = 2;
        } else
            state = 1;
        const WorldFinal *f = finals_known() ? final_of(WORLD_FINALS_CONTI, MODCOMP_CONTINENTAL, id) : 0;
        if (f) {
            const char *t = team_name(f->team);
            k = 0;
            while (t && t[k] && k + 1 < sizeof last) { last[k] = t[k]; k++; }
            last[k] = 0;
        }
    } else if (!ContiView_StatWinners(name, sizeof name, now, sizeof now, &state, last, sizeof last))
        return 0;
    if (!name[0])
        return 0;
    s_nlines = s_blocks = 0;
    block(name, state == 2 ? now : state ? kInc : kTbp);
    if (last[0]) {
        while (s_nlines % WN_LINES) put(0, 0, 0);
        s_blocks = 0;
        char head[24];
        season_title(head, previous_season());
        block(head, "");
        block(name, last);
    }
    return 1;
}

/* A national coach's contest viewed: this season's decided competitions (the viewed one first while
 * it is not), the Nations League's winner; then last season's. 1: the page built. */
static int32_t nat_page(void)
{
    extern uint16_t _isNationalSelector;
    if (!World_Current() || _gameType != 4 || !_isNationalSelector)
        return 0;
    const DIYCompetitionEx *c = viewed();
    const NatWinners *w = &g_natWinners;
    const uint8_t id = (uint8_t)c->base.field_2E;
    const int32_t nowKnown = w->season == (uint8_t)(_seasonPlaying + 1);
    s_nlines = s_blocks = 0;
    int32_t listed = 0;
    for (uint8_t i = 0; nowKnown && i < w->nNow; i++)
        listed |= w->now[i].compId == id;
    if (!listed && id < 240 && id != COMPID_tour && id != COMPID_friendly) {
        static char name[36];
        uint32_t k = 0;
        for (; c->base.competitionName[k] && c->base.competitionName[k] != '*' && k + 1 < sizeof name; k++)
            name[k] = (char)c->base.competitionName[k];
        name[k] = 0;
        const char *st = c->base.competitionType == 0 ? division_winner()
                       : (uint16_t)c->base.resultCode != 0xFFFF ? team_name((uint16_t)c->base.resultCode) : kInc;
        if (name[0])
            block(name, st);
    }
    for (uint8_t i = 0; nowKnown && i < w->nNow; i++)
        block(w->now[i].name, team_name(w->now[i].team));
    {   /* (the Nations League: this season's edition, once its final is decided) */
        const uint16_t nl = NatNl_WinnerThisSeason();
        if (nl)
            block("UEFA NATIONS LEAGUE", team_name(nl));
    }
    if (w->nLast) {
        while (s_nlines % WN_LINES) put(0, 0, 0);
        s_blocks = 0;
        char head[24];
        season_title(head, previous_season());
        block(head, "");
        for (uint8_t i = 0; i < w->nLast; i++)
            block(w->last[i].name, team_name(w->last[i].team));
    }
    return s_nlines > 0;
}

static void build(void)
{
    if (nat_page())
        return;
    if (conti_page())
        return;
    uint8_t division = 0;
    const LeaguePlayoffs *lp = viewed_titles(&division);
    const DIYCompetitionEx *c = viewed();
    uint16_t scWinner = 0;
    const char *sc = supercup_line(&scWinner);
    const int32_t own = division_line();
    s_nlines = s_blocks = 0;
    if (!lp && !sc && !own)
        return;
    if (own)                                    /* (the division's table first, as the baked ones) */
        block((const char *)c->base.competitionName, division_winner());
    for (int32_t i = 0; lp && i < lp->nwinners; i++) {
        const LeagueWinLine *l = &lp->winners[i];
        if (l->division != division)
            continue;
        const char *w = this_season(lp->country, l->src);
        if (w)
            block(l->title ? l->title : (const char *)c->base.competitionName, w);
    }
    if (sc)                                     /* (this season's national Super Cup: the Mod's 'U' line) */
        block(sc, scWinner ? team_name(scWinner) : kTbp);
    /* the last season, a page of its own: the career country's division the career club played in
     * ('M', its play-offs' titles from the rules), any other league's viewed division (its table's
     * 1st, g_worldFinals); then the country's cups (g_worldFinals) */
    uint8_t vc = 0, vd = 0;
    Competition *primary = 0;
    const int32_t league = viewed_league(&vc, &vd, &primary) && vd != 0xFE;
    const int32_t career = lp && last_known() && lp->country == World_FileCountry((uint8_t)_careerTeam.team.countryNumber);
    const int32_t finals = league && finals_known();
    if (!career && !finals)
        return;
    int32_t md = -1;
    for (int32_t i = 0; career && i < g_leagueWinners.n; i++)
        if (g_leagueWinners.e[i].type == 'M')
            md = g_leagueWinners.e[i].idx;
    if (md < 0)
        md = division;
    const int32_t at = s_nlines, blocks = s_blocks;
    if (s_nlines) {
        while (s_nlines % WN_LINES) put(0, 0, 0);
    }
    s_blocks = 0;
    char head[24];
    season_title(head, previous_season());
    block(head, "");
    int32_t any = 0;
    const char *divName = md == division ? (const char *)c->base.competitionName
                        : primary ? record_name(primary, md) : 0;
    if (!career && md != 0xFE) {                /* (another country's: its final table's 1st) */
        const WorldFinal *f = final_of(vc, MODCOMP_LEAGUE, (uint8_t)md);
        if (f && divName) {
            block(divName, team_name(f->team));
            any = 1;
        }
    }
    if (career && md != 0xFE && !table_listed(lp, (uint8_t)md)) {  /* (its table, as division_line: the
                                                             *  rules keep every division's 1st, 'L') */
        const char *name = divName;
        char src[8] = { 'L', 'F', 'F', 0, 0, 0 };
        src[3] = "0123456789ABCDEF"[(md >> 4) & 15];
        src[4] = "0123456789ABCDEF"[md & 15];
        const char *w = name ? last_season(src) : 0;
        if (w) {
            block(name, w);
            any = 1;
        }
    }
    for (int32_t i = 0; career && i < lp->nwinners; i++) {
        const LeagueWinLine *l = &lp->winners[i];
        if (l->division != md || !l->title)
            continue;
        const char *w = last_season(l->src);
        if (w) {
            block(l->title, w);
            any = 1;
        }
    }
    if (finals) {                               /* (the country's domestic cups) */
        extern void *_competitionsTable[];
        void **entry = (void **)_competitionsTable[vc];
        const uint8_t kinds[2] = { MODCOMP_SECOND_CUP, MODCOMP_THIRD_CUP };
        for (int32_t k = 0; entry && k < 2 && (intptr_t)entry[2] != -1; k++) {
            const WorldFinal *f = final_of(vc, kinds[k], 0);
            const char *name = record_name((Competition *)entry[2 + k], 0);
            if (f && name) {
                block(name, team_name(f->team));
                any = 1;
            }
        }
    }
    if (!any) {                                 /* (no title of the last season known: no such page) */
        s_nlines = at;
        s_blocks = blocks;
    }
}

/* ---- The menu ---- */

static void fill(void);
void WorldWinnersMenuInit(void) { fill(); }

static void prev_page(void)
{
    if (s_page > 0) {
        s_page--;
        fill();
        DrawMenu();
    }
}

void WorldWinnersNextPage(void)
{
    if ((s_page + 1) * WN_LINES < s_nlines) {
        s_page++;
        fill();
        DrawMenu();
    }
}

#pragma pack(push, 1)
typedef struct {
    MenuCoords16    rc;
    MenuCmd_TextPtr text;
    uint16_t        end;
} WinnersLine;

typedef struct {
    MenuHeader hdr;
    MenuMark   markByteCoords;
    MenuEntry_Byte_Colors_TextPtr title;
    MenuMark   markWideCoords;
    WinnersLine line[WN_LINES];
    MenuMark   markByteCoords2;
    MenuEntry_Byte_Nav_Colors_TextPtr_OnSelect prev, next, exit;
    MenuMark   markEndMenu;
} Menu_WorldWinners;
#pragma pack(pop)

static char s_aPrev[] = "PREV. PAGE", s_aNext[] = "NEXT PAGE", s_aExit[] = "EXIT";

#define WN_LINE(i) { { 0, (int16_t)(22 + 11 * (i)), 304, 9 }, { MENU_CMD_TEXT_PTR, 0x0, s_lineBuf[i] }, MENU_CMD_END }
#define WN_FIRST 1                      /* (the lines' entries; then PREV, NEXT, EXIT) */
#define WN_PREV  (WN_FIRST + WN_LINES)

static Menu_WorldWinners s_winnersMenu = {
    { WorldWinnersMenuInit, 0, 0, WN_PREV + 2 },
    MENU_MARK_BYTE_COORDS,
    {
        { 92, 0, 120, 15 },
        { MENU_CMD_COLORS, 0x17 },
        { MENU_CMD_TEXT_PTR, 0x0, s_header },
        MENU_CMD_END
    },
    MENU_MARK_WIDE_COORDS,
    {
        WN_LINE(0), WN_LINE(1), WN_LINE(2), WN_LINE(3), WN_LINE(4), WN_LINE(5), WN_LINE(6),
        WN_LINE(7), WN_LINE(8), WN_LINE(9), WN_LINE(10), WN_LINE(11), WN_LINE(12), WN_LINE(13),
    },
    MENU_MARK_BYTE_COORDS,
    {
        { 0, -71, 96, 15 },
        { MENU_CMD_NAV, -1, WN_PREV + 2, -1, -1 },
        { MENU_CMD_COLORS, 0xE },
        { MENU_CMD_TEXT_PTR, 0x0, s_aPrev },
        { MENU_CMD_ONSELECT_FIRE, prev_page },
        MENU_CMD_END
    },
    {
        { -48, -71, 96, 15 },
        { MENU_CMD_NAV, WN_PREV + 2, -1, -1, -1 },
        { MENU_CMD_COLORS, 0xE },
        { MENU_CMD_TEXT_PTR, 0x0, s_aNext },
        { MENU_CMD_ONSELECT_FIRE, WorldWinnersNextPage },
        MENU_CMD_END
    },
    {
        { 104, -71, 96, 15 },
        { MENU_CMD_NAV, WN_PREV, WN_PREV + 1, -1, -1 },
        { MENU_CMD_COLORS, 0xC },
        { MENU_CMD_TEXT_PTR, 0x0, s_aExit },
        { MENU_CMD_ONSELECT_FIRE, SetExitMenuFlag },
        MENU_CMD_END
    },
    MENU_MARK_END_MENU
};

/* The page's lines into its entries, PREV / NEXT shown when there is a page that way. */
static void fill(void)
{
    for (int32_t i = 0; i < WN_LINES; i++) {
        const int32_t at = s_page * WN_LINES + i;
        MenuEntry *e = &_menuEntries[WN_FIRST + i];
        char *d = (char *)e->fg;
        const char *src = at < s_nlines ? s_text[at] : "";
        int32_t n = 0;
        while (src[n] && n < WN_TEXT - 1) { d[n] = src[n]; n++; }
        d[n] = 0;
        e->stringFlags = (uint16_t)((e->stringFlags & ~STR_COLOR_MASK) | (at < s_nlines ? s_colour[at] : 0));
    }
    const int32_t prev = s_page > 0, next = (s_page + 1) * WN_LINES < s_nlines;
    _menuEntries[WN_PREV].isInvisible = !prev;
    _menuEntries[WN_PREV + 1].isInvisible = !next;
    /* EXIT's way to the page buttons only to one shown; the cursor off a button just hidden (NEXT on the
     * last page: its selection frame stayed, round an empty box -- Playa, 2026-11-16) */
    _menuEntries[WN_PREV + 2].leftEntry = (int8_t)(prev ? WN_PREV : -1);
    _menuEntries[WN_PREV + 2].rightEntry = (int8_t)(next ? WN_PREV + 1 : -1);
    {
        extern uint8_t _currentMenu[];
        const Menu *menu = (const Menu *)(void *)_currentMenu;
        const int32_t cur = menu && menu->selectedEntry ? menu->selectedEntry->ordinal : -1;
        if ((cur == WN_PREV && !prev) || (cur == WN_PREV + 1 && !next))
            SetCurrentEntry((uint16_t)(cur == WN_PREV ? (next ? WN_PREV + 1 : WN_PREV + 2)
                                                      : (prev ? WN_PREV : WN_PREV + 2)));
    }
}

int32_t WorldWinners_Pages(void) { return (s_nlines + WN_LINES - 1) / WN_LINES; }

void CompetitionStatsWinners(void)
{
    build();
    season_title(s_header, _seasonPlaying);
    s_page = 0;
    ShowMenu((uint8_t *)&s_winnersMenu);
}

/* The statistics menu (menu_data.c _competitionStatsMenu): entry 5 WINNERS, between VIEW SQUADS
 * (3) and EXIT (4), hidden with the way round it when the viewed contest has no titles. */
#define STATS_SCORERS 1
#define STATS_INFO    2
#define STATS_SQUADS  3
#define STATS_EXIT    4
#define STATS_WINNERS 5
#define STATS_SUMMARY 7     /* (SUMMARY: conti_view.c) */
#define STATS_MOD_ROW 6     /* (a mod's row: MODPOINT_COMPETITION_STATS, include/menus.h ModRow_Show) */
int32_t WorldWinners_Available(void)
{
    uint8_t division = 0;
    uint16_t w = 0;
    const LeaguePlayoffs *lp = viewed_titles(&division);
    if ((lp && count_titles(lp, division) > 0) || division_line() || supercup_line(&w))
        return 1;
    if (!World_Current() || _gameType != 4)
        return 0;
    {
        extern uint16_t _isNationalSelector;
        if (_isNationalSelector)            /* (a national coach's: any contest, nat_page) */
            return 1;
    }
    const uint8_t id = (uint8_t)viewed()->base.field_2E;
    if (id <= COMPID_uefaCup)
        return 1;
    static char a[40], b[24], d[24];
    int32_t st = 0;
    return ContiView_StatWinners(a, sizeof a, b, sizeof b, &st, d, sizeof d);
}

void CompetitionStatsInit(void)
{
    const int32_t on = WorldWinners_Available();
    _menuEntries[STATS_WINNERS].isInvisible = !on;
    {   /* HIGHEST SCORER LIST: a slot-4 contest's is its own goals' (slot_goals.c) -- none kept (a
         * contest of before 2026-12-18, or one without goals): no list, never the league's */
        extern uint16_t _diyUnknownWord_2C;
        extern uint8_t *_diyNameOfCompetitionPtr;
        if (_diyUnknownWord_2C == 4 && _gameType == 4 && World_Current() != WORLD_9697 &&
            !SlotGoals_Scorer((const char *)_diyNameOfCompetitionPtr, 0)) {
            _menuEntries[STATS_SCORERS].isInvisible = 1;
            _menuEntries[STATS_INFO].upEntry = -1;
            ((Menu *)_currentMenu)->selectedEntry = &_menuEntries[STATS_INFO];
        }
    }
    _menuEntries[STATS_SQUADS].downEntry = on ? STATS_WINNERS : STATS_EXIT;
    _menuEntries[STATS_EXIT].upEntry = on ? STATS_WINNERS : STATS_SQUADS;
    /* a mod's row (entry 6, MODPOINT_COMPETITION_STATS): after WINNERS, or in its place */
    if (ModRow_Show(STATS_MOD_ROW, MODROW_COMPETITION_STATS)) {
        const int32_t above = on ? STATS_WINNERS : STATS_SQUADS;
        _menuEntries[STATS_MOD_ROW].y = (uint16_t)(_menuEntries[0].y + (on ? 140 : 115));
        _menuEntries[above].downEntry = STATS_MOD_ROW;
        _menuEntries[STATS_MOD_ROW].upEntry = (int8_t)above;
        _menuEntries[STATS_MOD_ROW].downEntry = STATS_EXIT;
        _menuEntries[STATS_EXIT].upEntry = STATS_MOD_ROW;
    }
    /* SUMMARY (entry 7; a world's cups, SDL: conti_view.c -- the Mod 4.1's STAT > SUMMARY): below the
     * last row shown */
    if (((const Menu *)_currentMenu)->numEntries > STATS_SUMMARY) {
        const int32_t sum = ContiView_StatSummaryAvailable();
        _menuEntries[STATS_SUMMARY].isInvisible = !sum;
        if (sum) {
            const int32_t above = _menuEntries[STATS_EXIT].upEntry;
            _menuEntries[STATS_SUMMARY].fg = (uintptr_t)"SUMMARY";
            _menuEntries[STATS_SUMMARY].y = (uint16_t)(_menuEntries[above].y + 25);
            _menuEntries[above].downEntry = STATS_SUMMARY;
            _menuEntries[STATS_SUMMARY].upEntry = (int8_t)above;
            _menuEntries[STATS_SUMMARY].downEntry = STATS_EXIT;
            _menuEntries[STATS_EXIT].upEntry = STATS_SUMMARY;
        }
    }
}

/* STAT > SUMMARY (competitionStatsMenu entry 7): conti_view.c */
void CompetitionStatsSummary(void)
{
    ContiView_ShowStatSummary();
}

/* ---- The last season's record (league_playoffs.c writes it) ---- */

void WorldWinners_SeasonDecided(void)
{
    if (g_leagueWinners.fresh) {
        g_leagueWinners.season = (uint8_t)(g_worldCups.seasons + 1);
        g_leagueWinners.fresh = 0;
    }
}

void WorldWinners_Reset(void)
{
    uint8_t *p = (uint8_t *)&g_leagueWinners;
    for (uint32_t i = 0; i < sizeof g_leagueWinners; i++)
        p[i] = 0;
    g_worldFinals.season = 0;
    g_worldFinals.n = 0;
    s_ending.season = 0;
    s_ending.n = 0;
    g_natWinners.season = g_natWinners.nNow = g_natWinners.nLast = 0;
}

/* ---- Every country's last season (g_worldFinals) ---- */

WorldFinals g_worldFinals;

NatWinners g_natWinners;

void WorldWinners_NationalWon(uint8_t compId, const int8_t *name, uint16_t team)
{
    extern uint16_t _isNationalSelector;
    if (!World_Current() || _gameType != 4 || !_isNationalSelector || team == 0xFFFF)
        return;
    if (compId == COMPID_tour || compId == COMPID_friendly || compId >= 240)   /* (friendlies; one ties) */
        return;
    if ((team >> 8) < 0x50 || (team >> 8) > 0x55)   /* (a national team's: the region files; not a club
                                                     *  league the season end plays out beside) */
        return;
    Bdo_NationalWon(compId, team);                  /* (the Ballon d'Or: a real tournament's winner) */
    NatWinners *w = &g_natWinners;
    const uint8_t season = (uint8_t)(_seasonPlaying + 1);
    if (w->season != season) {
        w->season = season;
        w->nNow = 0;
    }
    NatWinner *e = 0;
    for (uint8_t i = 0; i < w->nNow; i++)
        if (w->now[i].compId == compId)
            e = &w->now[i];
    if (!e) {
        if (w->nNow >= NAT_WINNERS_MAX)
            return;
        e = &w->now[w->nNow++];
    }
    e->compId = compId;
    e->team = team;
    uint32_t k = 0;
    for (; name && name[k] && name[k] != '*' && k + 1 < sizeof e->name; k++)
        e->name[k] = (char)name[k];
    e->name[k] = 0;
}

void WorldWinners_NewSeason(void)
{
    {   /* (a national career's: this season's become the last) */
        NatWinners *w = &g_natWinners;
        if (w->season && w->season != (uint8_t)(_seasonPlaying + 1)) {
            for (uint8_t i = 0; i < w->nNow; i++)
                w->last[i] = w->now[i];
            w->nLast = w->nNow;
            w->nNow = 0;
            w->season = (uint8_t)(_seasonPlaying + 1);
        }
    }
    if (!s_ending.season)
        return;
    g_worldFinals = s_ending;
    s_ending.season = 0;
    s_ending.n = 0;
}

void WorldWinners_KeepFinished(uint8_t country, uint8_t kind, uint8_t division, uint16_t cupWinner)
{
    if (!World_Current() || _gameType != 4)
        return;
    const uint8_t season = (uint8_t)(_seasonPlaying + 1);
    if (s_ending.season != season) {           /* (the first of this season's end) */
        s_ending.season = season;
        s_ending.n = 0;
    }
    uint16_t team = cupWinner;
    if (kind == MODCOMP_LEAGUE) {               /* (its final table, in the DIY league now) */
        const DIYCompetitionEx *c = viewed();
        if (c->base.competitionType != 0 || c->base.numTeams < 1 || !row_played(c, 0))
            return;
        const TeamFile *t = row_team(c, 0);
        team = PACK_BE_U16(t->countryNumber, t->teamOrdinal);
    }
    if (team == 0xFFFF)
        return;
    for (uint16_t i = 0; i < s_ending.n; i++) {
        WorldFinal *f = &s_ending.e[i];
        if (f->country == country && f->kind == kind && f->division == division) {
            f->team = team;                     /* (a competition finished twice: its last) */
            return;
        }
    }
    if (s_ending.n >= WORLD_FINALS_MAX)
        return;
    WorldFinal *f = &s_ending.e[s_ending.n++];
    f->country = country;
    f->kind = kind;
    f->division = division;
    f->team = team;
}

/* The last season's records known: the season before this one. */
static int32_t finals_known(void)
{
    return g_worldFinals.season && g_worldFinals.season == (uint8_t)((_seasonPlaying + 99) % 100 + 1);
}

static const WorldFinal *final_of(uint8_t country, uint8_t kind, uint8_t division)
{
    for (uint16_t i = 0; i < g_worldFinals.n; i++) {
        const WorldFinal *f = &g_worldFinals.e[i];
        if (f->country == country && f->kind == kind && f->division == division)
            return f;
    }
    return 0;
}

/* A competition record's name (a league's: its division's), 0 none. */
static const char *record_name(Competition *rec, int32_t division)
{
    if (!rec || (intptr_t)rec == -1)
        return 0;
    char **names = comp_name_table(rec);
    if (!names)
        return 0;
    return rec->type == 0 ? names[division * 2] : names[0];
}
