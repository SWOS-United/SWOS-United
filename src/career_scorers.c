/*
 * career_scorers.c -- a career's goals by player and the TOP SCORERS screen (include/career_scorers.h).
 */
#include "career_scorers.h"
#include "career_params.h"
#include "endian_helpers.h"
#include "play_match_menu.h"    /* GAME_TYPE_CAREER */

/* Prevent GCC from converting byte loops to memcpy/memset (no libc on the Amiga) */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

extern uint16_t _gameType;
extern uint16_t _selTeamNumber;
extern uint16_t _currentSeasonShowing;
extern uint16_t _careerNumPlayers;
extern uint8_t  _careerTeam[];
extern uint8_t  _aSeveral[];
extern SeasonInformations _seasonInformationsArray[];
extern uint8_t *GetPlayerAtIndex(uint16_t teamNumber, uint16_t playerIndex);

/* In the order of their last goals: of two level, the one who got there first stands first. */
static CareerScorer s_all[CAREER_SCORERS_MAX];
static uint16_t s_n;

void CareerScorers_Reset(void) { s_n = 0; }
int32_t CareerScorers_Count(void) { return s_n; }
const CareerScorer *CareerScorers_At(int32_t i) { return i >= 0 && i < s_n ? &s_all[i] : 0; }

static void copy(char *d, const char *s, int32_t size)
{
    int32_t k = 0;
    for (; k < size - 1 && s[k]; k++)
        d[k] = s[k];
    for (; k < size; k++)
        d[k] = 0;
}

static int32_t same_name(const char *a, const char *b)      /* (a kept, b to its size) */
{
    for (int32_t k = 0; k < (int32_t)sizeof s_all[0].player - 1; k++) {
        if (a[k] != b[k])
            return 0;
        if (!a[k])
            return 1;
    }
    return 1;
}

static int32_t same_nat(uint8_t a, uint8_t b)
{
    return a == b || a == CAREER_SCORERS_NAT_ANY || b == CAREER_SCORERS_NAT_ANY;
}

static void take_out(uint16_t i)
{
    for (; i + 1 < s_n; i++)
        s_all[i] = s_all[i + 1];
    s_n--;
}

void CareerScorers_Add(uint16_t team, const char *club, const char *player, uint8_t nationality, uint16_t goals)
{
    CareerScorer e;
    uint16_t i = 0;
    if (!goals || !player[0])
        return;
    while (i < s_n && !(s_all[i].team == team && same_nat(s_all[i].nationality, nationality) &&
                        same_name(s_all[i].player, player)))
        i++;
    if (i < s_n) {
        e = s_all[i];
        e.goals = (uint16_t)(e.goals + goals > 0xFFFF ? 0xFFFF : e.goals + goals);
        if (nationality != CAREER_SCORERS_NAT_ANY)
            e.nationality = nationality;
        take_out(i);
    } else {
        if (s_n == CAREER_SCORERS_MAX) {        /* (full: the fewest goals go, the oldest of them) */
            uint16_t least = 0;
            for (i = 1; i < s_n; i++)
                if (s_all[i].goals < s_all[least].goals)
                    least = i;
            take_out(least);
        }
        copy(e.player, player, (int32_t)sizeof e.player);
        copy(e.club, club, (int32_t)sizeof e.club);
        e.team = team;
        e.goals = goals;
        e.nationality = nationality;
    }
    s_all[s_n++] = e;
}

static void add_player(const TeamFile *team, uint16_t number, const PlayerFile *p, uint16_t goals)
{
    char club[18];                      /* (a 17-byte name may have no NUL) */
    for (int32_t i = 0; i < 17; i++)
        club[i] = (char)team->teamName[i];
    club[17] = 0;
    CareerScorers_Add(number, club, (const char *)p->playerName, (uint8_t)p->nationality, goals);
}

void CareerScorers_Scored(const TeamFile *team, const PlayerFile *p, uint8_t goals)
{
    const uint16_t number = PACK_BE_U16(team->countryNumber, team->teamOrdinal);
    if (_gameType == GAME_TYPE_CAREER && number == _selTeamNumber)
        add_player(team, number, p, goals);
}

void CareerScorers_FromRecords(void)
{
    const int32_t now = (int32_t)_currentSeasonShowing;
    uint16_t counted = 0;
    CareerScorers_Reset();
    for (int32_t pass = 0; pass < 2; pass++) {
        /* the seasons before; then this one's goals, or its record when its counters are cleared */
        for (int32_t s = pass ? now : 0; s < (pass ? now + 1 : now) && s < CAREER_MAX_SEASONS; s++) {
            const SeasonInformations *si = &_seasonInformationsArray[s];
            if (pass)
                for (uint16_t i = 0; i < _careerNumPlayers; i++) {
                    const PlayerFile *p = (const PlayerFile *)(GetPlayerAtIndex(_selTeamNumber, i) + sizeof(TeamFile));
                    const uint16_t g = (uint16_t)(p->goalStats[0] + p->goalStats[1] + p->goalStats[2] + p->goalStats[3]);
                    if (g)
                        add_player((const TeamFile *)_careerTeam, _selTeamNumber, p, g);
                    counted = (uint16_t)(counted + g);
                }
            if (counted || !si->clubName[0] || !si->bestScorerNumGoals ||
                same_name((const char *)si->bestScorerName, (const char *)_aSeveral))
                continue;
            CareerScorers_Add(si->clubNo, (const char *)si->clubName, (const char *)si->bestScorerName,
                              CAREER_SCORERS_NAT_ANY, si->bestScorerNumGoals);
            CareerScorers_Add(si->clubNo, (const char *)si->clubName, (const char *)si->secondScorerName,
                              CAREER_SCORERS_NAT_ANY, si->bestScorerNumGoals);
        }
    }
}

#if defined(SWOS_SDL_BUILD)

#include "display.h"
#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "micro_font.h"
#include "team_db.h"

#include <stdio.h>
#include <string.h>

extern void SetExitMenuFlag(void);
extern void DrawMultipleItems(uint16_t maxItems, MenuEntry *firstEntry);
extern uint8_t _managerNameBuffer[], _managerSurnameBuffer[];

/* The menu's entries, in the order topScorersMenu.json lists them. */
enum { TS_header, TS_exit, TS_text, TS_list, TS_cell };

/* Where things stand, in the menu's coordinates (320 wide; EXIT at 210). */
enum { ROWS = 10, Y_HEAD = -2, Y_LIST = 8, H_ROW = 18, H_STEP = 20,
       X_PLACE = 4, W_PLACE = 18, X_FLAG = X_PLACE + W_PLACE + 1, W_FLAG = 20, X_NAME = X_FLAG + W_FLAG + 1,
       X_CLUB = 198, W_NUMBER = 34, X_NAT = X_CLUB + W_NUMBER + 1, X_TOTAL = X_NAT + W_NUMBER + 1 };

enum { CENTRED = 0, LEFT = 0x8000, WHITE = 2, YELLOW = 15 };

typedef struct Row {
    const CareerScorer *best;           /* of his teams, the one he scored most for: a club before a country
                                         * (his name; the row lists every team: draw_teams) */
    uint8_t  nationality;
    uint32_t club, nat;
} Row;

static Row     s_row[ROWS];
static int32_t s_rows, s_loaded;
static char    s_head[64];

/* The nationality's flag on the lobby's sheet (SWOS 2020's); the game's nationality numbers. */
static const char *const k_iso2[] = {
    [0] = "AL", "AT", "BE", "BG", "HR", "CY", "CZ", "DK", "GB-ENG", "EE",
    [10] = "FO", "FI", "FR", "DE", "GR", "HU", "IS", "IL", "IT", "LV",
    [20] = "LT", "LU", "MT", "NL", "GB-NIR", "NO", "PL", "PT", "RO", "RU",
    [30] = "SM", "GB-SCT", "SI", "SE", "TR", "UA", "GB-WLS", "RS", "BY", "SK",
    [40] = "ES", "AM", "BA", "AZ", "GE", "CH", "IE", "MK", "TM", "LI",
    [50] = "MD", "CR", "SV", "GT", "HN", "BS", "MX", "PA", "US", NULL,
    [60] = "NI", "BM", "JM", "TT", "CA", "BB", NULL, "VC", "AR", "BO",
    [70] = "BR", "CL", "CO", "EC", "PY", "SR", "UY", "VE", "GY", "PE",
    [80] = "DZ", "ZA", "BW", "BF", "BI", "LS", "CD", "ZM", "GH", "SN",
    [90] = "CI", "TN", "ML", "MG", "CM", "TD", "UG", "LR", "MZ", "KE",
    [100] = "SD", "SZ", "AO", "TG", "ZW", "EG", "TZ", "NG", "ET", "GA",
    [110] = "SL", NULL, "CG", "GN", NULL, "MA", "GM", "MW", "JP", "TW",
    [120] = "IN", "BD", "BN", "IQ", "JO", "LK", "SY", "KR", "IR", "VN",
    [130] = "MY", "SA", "YE", "KW", "LA", "KP", "OM", "PK", "PH", "CN",
    [140] = "SG", "MU", "MM", "PG", "TJ", "UZ", "QA", "AE", "AU", "NZ",
    [150] = "FJ", "SB", NULL, "DE", "RU", "DE", "ME", "XK", "AD", "GI",
    [160] = "KZ", "KG", "BZ", "HT", "CW", "AW", "DO", "CU", "PR", "GD",
    [170] = "FR", "FR", "FR", "AG", "KN", "LC", "MS", "KY", "CV", "GW",
    [180] = "GQ", "MR", "NE", "RW", "KM", "CF", "SS", "ER", "SO", "NA",
    [190] = "LY", "DJ", "ST", "RE", "YT", "LB", "PS", "BH", "HK", "TH",
    [200] = "ID", "KH", "AF", "NP", "MO", "MN", "MV", "TL", "GU", "NC",
    [210] = "PF", "VU", "WS", "TO", "BT", "SC", "AI", "VG", "DM", "TC",
    [220] = "VI", "AS", "CK",
};

/* A nationality's flag on the lobby's sheet, -1 for none (PLAYER RECORDS, player_records.c). */
int32_t CareerScorers_Flag(uint8_t nationality)
{
    extern int32_t OnlineMenus_CountryFlag(const char *iso2);
    const char *iso2 = nationality < sizeof k_iso2 / sizeof k_iso2[0] ? k_iso2[nationality] : NULL;
    return iso2 ? OnlineMenus_CountryFlag(iso2) : -1;
}

static MenuEntry *entry_at(int32_t ordinal)
{
    return CalcMenuEntryAddress((uint16_t)ordinal);
}

static int32_t national(uint16_t team)
{
    return (team >> 8) >= 80 && (team >> 8) <= 85;
}

/* A past season's best has no nationality in the record: his team's player of that name in the
 * database has (a player the career made, or bought from elsewhere, may stay without). */
static uint8_t look_up(const CareerScorer *g)
{
    if (national(g->team)) {            /* (a country's own player) */
        const TeamDbEntry *t = TeamDb_Team(g->team >> 8, g->team & 0xFF);
        for (int32_t i = 0; t && i < TEAM_PLAYERS; i++)
            if (same_name(g->player, (const char *)t->team.players[i].playerName))
                return (uint8_t)t->team.players[i].nationality;
    }
    for (uint16_t i = 0; i < _careerNumPlayers; i++) {
        const PlayerFile *p = (const PlayerFile *)(GetPlayerAtIndex(_selTeamNumber, i) + sizeof(TeamFile));
        if (same_name(g->player, (const char *)p->playerName))
            return (uint8_t)p->nationality;
    }
    for (int32_t c = 0; c < 100; c++) {
        const TeamDbEntry *t;
        for (int32_t k = 0; (t = TeamDb_Entry(c, k)) != NULL; k++)
            for (int32_t i = 0; i < TEAM_PLAYERS; i++)
                if (same_name(g->player, (const char *)t->team.players[i].playerName))
                    return (uint8_t)t->team.players[i].nationality;
    }
    return CAREER_SCORERS_NAT_ANY;
}

static int32_t same_player(const CareerScorer *a, const CareerScorer *b)
{
    return same_name(a->player, b->player) && same_nat(a->nationality, b->nationality);
}

/* Of his teams, the one to show. */
static int32_t better(const CareerScorer *a, const CareerScorer *b)
{
    if (national(a->team) != national(b->team))
        return national(b->team);
    return a->goals > b->goals;
}

static void load(void)
{
    s_rows = 0;
    for (uint16_t i = 0; i < s_n; i++)
        if (s_all[i].nationality == CAREER_SCORERS_NAT_ANY) {
            uint16_t k = 0;             /* (another entry of his knows it?) */
            while (k < s_n && !(s_all[k].nationality != CAREER_SCORERS_NAT_ANY && same_player(&s_all[k], &s_all[i])))
                k++;
            s_all[i].nationality = k < s_n ? s_all[k].nationality : look_up(&s_all[i]);
        }
    for (uint16_t i = 0; i < s_n; i++) {
        Row r = { &s_all[i], s_all[i].nationality, 0, 0 };
        uint16_t last = i;
        for (uint16_t k = 0; k < s_n; k++) {
            const CareerScorer *e = &s_all[k];
            if (!same_player(&s_all[i], e))
                continue;
            *(national(e->team) ? &r.nat : &r.club) += e->goals;
            if (better(e, r.best))
                r.best = e;
            if (k > last)
                last = k;
        }
        if (last != i)                  /* (once, at his last goal) */
            continue;
        int32_t at = s_rows;
        while (at > 0 && s_row[at - 1].club + s_row[at - 1].nat < r.club + r.nat)
            at--;
        if (at == ROWS)
            continue;
        if (s_rows < ROWS)
            s_rows++;
        for (int32_t k = s_rows - 1; k > at; k--)
            s_row[k] = s_row[k - 1];
        s_row[at] = r;
    }
    for (int32_t i = 0; i < s_rows; i++)
        fprintf(stderr, "[top-scorers] %d %s (%s, nat %d): %u + %u\n", (int)i + 1, s_row[i].best->player,
                s_row[i].best->club, (int)s_row[i].nationality, (unsigned)s_row[i].club, (unsigned)s_row[i].nat);
}

static void draw_text(int32_t x, int32_t y, int32_t w, const char *text, uint16_t flags)
{
    MenuEntry e = *entry_at(TS_text);
    e.x = (int16_t)(e.x + x);
    e.y = (int16_t)(e.y + y);
    e.dwWidth = (uint16_t)w;
    e.fg = (uintptr_t)text;
    e.stringFlags = flags;
    e.isInvisible = 0;
    DrawMultipleItems(1, &e);
}

static void draw_cell(int32_t x, int32_t y, int32_t w)
{
    MenuEntry e = *entry_at(TS_cell);
    e.x = (int16_t)(e.x + x);
    e.y = (int16_t)(e.y + y);
    e.dwWidth = (uint16_t)w;
    e.dwHeight = H_ROW;
    e.isInvisible = 0;
    DrawMultipleItems(1, &e);
}

/* (the micro font, as the TROPHY ROOM's seasons) The width drawn, or with !draw only measured. */
static int32_t draw_micro(int32_t x, int32_t y, const char *t, int32_t draw)
{
    extern volatile uintptr_t _frontbufferBasePtr;
    extern int _menu_draw_x_offset;
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr + _menu_draw_x_offset;
    const int32_t x0 = x;
    for (; *t; t++) {
        uint32_t g = 0;
        while (g < sizeof k_microFontGlyphs / sizeof k_microFontGlyphs[0] && k_microFontGlyphs[g].code != (uint8_t)*t)
            g++;
        if (g == sizeof k_microFontGlyphs / sizeof k_microFontGlyphs[0]) {
            x += 3;                     /* (a space) */
            continue;
        }
        for (int32_t j = 0; draw && j < MICRO_FONT_HEIGHT; j++)
            for (int32_t i = 0; i < k_microFontGlyphs[g].width; i++)
                if (k_microFontRows[j][k_microFontGlyphs[g].x + i] == '2')
                    fb[(size_t)(y + j) * FRONTBUFFER_ROW_STRIDE_BYTES + (size_t)(x + i)] = WHITE;
        x += k_microFontGlyphs[g].width + MICRO_FONT_GAP;
    }
    return x - x0;
}

/* Every team he scored for while managed: the clubs in the order he last scored for them (the
 * earliest left first), then the national teams; "..." when the cell holds no more. */
static void draw_teams(int32_t x, int32_t y, int32_t w, const CareerScorer *who)
{
    const int32_t more = draw_micro(0, 0, ", ...", 0);
    int32_t shown = 0;
    for (int32_t nat = 0; nat < 2; nat++)
        for (uint16_t k = 0; k < s_n; k++) {
            const CareerScorer *e = &s_all[k];
            if (national(e->team) != nat || !same_player(who, e) || !e->club[0])
                continue;
            int32_t left = 0;           /* (another of his teams still to come?) */
            for (int32_t n2 = nat; n2 < 2 && !left; n2++)
                for (uint16_t j = (uint16_t)(n2 == nat ? k + 1 : 0); j < s_n && !left; j++)
                    left = national(s_all[j].team) == n2 && same_player(who, &s_all[j]) && s_all[j].club[0];
            const int32_t sep = shown ? draw_micro(0, 0, ", ", 0) : 0;
            const int32_t need = sep + draw_micro(0, 0, e->club, 0) + (left ? more : 0);
            if (shown && need > w) {
                draw_micro(x, y, ", ...", 1);
                return;
            }
            if (shown)
                x += draw_micro(x, y, ", ", 1);
            x += draw_micro(x, y, e->club, 1);
            w -= need - (left ? more : 0);
            shown++;
        }
}

/* (the list entry: everything but the header and EXIT) */
static void topScorersMenu_list(MenuEntry *self)
{
    extern int32_t OnlineMenus_CountryFlag(const char *iso2);
    extern void OnlineMenus_DrawFlag(int32_t flag, int32_t x, int32_t y);
    const MenuEntry *origin = entry_at(TS_text);
    char buf[16];
    (void)self;
    if (!s_rows) {
        draw_text(0, 90, 304, "NO GOALS YET", CENTRED | WHITE);
        return;
    }
    draw_text(X_CLUB, Y_HEAD, W_NUMBER, "CLUB", CENTRED | YELLOW);
    draw_text(X_NAT, Y_HEAD, W_NUMBER, "NAT", CENTRED | YELLOW);
    draw_text(X_TOTAL, Y_HEAD, W_NUMBER, "TOTAL", CENTRED | YELLOW);
    for (int32_t i = 0; i < s_rows; i++) {
        const Row *r = &s_row[i];
        const int32_t y = Y_LIST + i * H_STEP, ty = y + (H_ROW - 6) / 2;
        const char *iso2 = r->nationality < sizeof k_iso2 / sizeof k_iso2[0] ? k_iso2[r->nationality] : NULL;
        const int32_t flag = iso2 ? OnlineMenus_CountryFlag(iso2) : -1;
        draw_cell(X_PLACE, y, W_PLACE);
        draw_cell(X_FLAG, y, W_FLAG);
        draw_cell(X_NAME, y, X_CLUB - 1 - X_NAME);
        draw_cell(X_CLUB, y, W_NUMBER);
        draw_cell(X_NAT, y, W_NUMBER);
        draw_cell(X_TOTAL, y, W_NUMBER);
        snprintf(buf, sizeof buf, "%d", (int)i + 1);
        draw_text(X_PLACE, ty, W_PLACE, buf, CENTRED | WHITE);
        if (flag >= 0)
            OnlineMenus_DrawFlag(flag, origin->x + X_FLAG + (W_FLAG - 12) / 2, origin->y + y + (H_ROW - 8) / 2);
        draw_text(X_NAME + 4, y + 3, X_CLUB - X_NAME - 6, r->best->player, LEFT | WHITE);
        draw_teams(origin->x + X_NAME + 4, origin->y + y + 11, X_CLUB - X_NAME - 8, r->best);
        snprintf(buf, sizeof buf, "%u", (unsigned)r->club);
        draw_text(X_CLUB, ty, W_NUMBER, buf, CENTRED | WHITE);
        snprintf(buf, sizeof buf, "%u", (unsigned)r->nat);
        draw_text(X_NAT, ty, W_NUMBER, buf, CENTRED | WHITE);
        snprintf(buf, sizeof buf, "%u", (unsigned)(r->club + r->nat));
        draw_text(X_TOTAL, ty, W_NUMBER, buf, CENTRED | YELLOW);
    }
}

static void refresh(void)
{
    MenuEntry *h = entry_at(TS_header);
    snprintf(s_head, sizeof s_head, "TOP SCORERS OF %s %s", (const char *)_managerNameBuffer,
             (const char *)_managerSurnameBuffer);
    h->content = ENTRY_STRING;
    h->fg = (uintptr_t)s_head;
    entry_at(TS_list)->isInvisible = 0; /* (its before_draw draws: an invisible entry's never runs) */
}

static void topScorersMenu_OnInit(void)
{
    if (!s_loaded) {                    /* (opened by --menu: the data now) */
        s_loaded = 1;
        load();
    }
    refresh();
}
static void topScorersMenu_OnDraw(void) { refresh(); }
static void topScorersMenu_exit(void) { SetExitMenuFlag(); }

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(topScorersMenu_OnInit), HANDLER(topScorersMenu_OnDraw), HANDLER(topScorersMenu_exit),
    HANDLER(topScorersMenu_list),
};
#undef HANDLER

int32_t TopScorers_Available(void)
{
    return _gameType == GAME_TYPE_CAREER;
}

void TopScorers_Init(void)
{
    static int32_t registered;
    if (!registered) {
        registered = 1;
        MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    }
}

void TopScorers_Show(void)
{
    if (!TopScorers_Available())
        return;
    TopScorers_Init();
    load();
    s_loaded = 1;
    uint8_t *menu = MenuJson_Load(TOP_SCORERS_MENU_NAME);
    if (menu)
        ShowMenu(menu);
    else
        fprintf(stderr, "[top-scorers] cannot show %s\n", TOP_SCORERS_MENU_NAME);
    s_loaded = 0;
}

#else   /* the Amiga: no screen, no button */

int32_t TopScorers_Available(void) { return 0; }
void TopScorers_Init(void) {}
void TopScorers_Show(void) {}

#endif
