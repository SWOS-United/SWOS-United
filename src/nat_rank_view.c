/*
 * nat_rank_view.c -- VIEW COMPETITIONS' FIFA RANKING (include/nat_rank_view.h).
 *
 * World 2026-27's national ranking (nat_rank.c) as the career has it now -- before its first
 * international match, the base it starts from (FIFA's of 2026-11-25) -- best first, drawn as SWOS's
 * own league and group tables (Playa, 2026-11-29; the cells as conti_view.c's classic
 * group tables, after the game's diyLeagueTournamentMenu): an orange head row (the positions shown,
 * CONF., POINTS), a row a team -- its place, its name on red (the career's national team blue, a
 * banned one grey), its confederation, points and +/- (since the ranking the career started from)
 * on grey. 21 teams a page; the red scroll arrows (the
 * game's sprites 183/184) turn the page. The screen opens on the career's team's page. Viewing
 * changes nothing a save holds (NatRank_Snapshot).
 *
 * The menu is JSON only (bin/data_json/menus/openswos/natRankingMenu.json), flagged dos_redraw.
 */
#include "nat_rank_view.h"

#if defined(SWOS_SDL_BUILD) && SWOS_WORLDS

#include "nat_rank.h"
#include "game_types.h"
#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"

#include <stdio.h>
#include <string.h>

extern void SetExitMenuFlag(void);
extern void DrawMultipleItems(uint16_t maxItems, MenuEntry *firstEntry);
extern int32_t Career_PeekTeam(uint16_t teamId, TeamFileEx *out);   /* career_teams.c */
extern TeamFileEx _careerTeam;

/* The menu's entries, in the order natRankingMenu.json lists them. */
enum { NR_header, NR_exit, NR_scrollUp, NR_scrollDown, NR_tHead, NR_tText, NR_table };

/* The table's geometry: conti_view.c's classic tables' (CG_*), the columns centred on the screen. */
enum { T_TOP = 20, T_HEAD = 8, T_ROW = 6, T_STEP = 7, kRows = 21 };
/* (the name column narrowed for the +/- column: the owner, 2026-11-29; 100 holds the longest name) */
enum { X_PLACE = 31, X_NAME = 50, W_NAME = 100, X_CONF = 151, W_CONF = 52, X_PTS = 204, W_PTS = 46,
       X_DIFF = 251, W_DIFF = 46 };

static NatRankEntry s_rank[NATRANK_MAX];
static char         s_name[NATRANK_MAX][18];
static char         s_place[NATRANK_MAX][5];
static char         s_pts[NATRANK_MAX][12];
static char         s_diff[NATRANK_MAX][12];  /* (+/-: the points since the ranking the career started from) */
static int32_t      s_n, s_top, s_mine = -1, s_loaded;
static char         s_head[40];

static const char *const k_conf[6] = { "UEFA", "CAF", "CONMEBOL", "CONCACAF", "AFC", "OFC" };

static MenuEntry *entry_at(int32_t ordinal)
{
    return CalcMenuEntryAddress((uint16_t)ordinal);
}

static void nav(int32_t ordinal, int32_t up, int32_t down)
{
    MenuEntry *e = entry_at(ordinal);
    e->upEntry = (int8_t)up;
    e->downEntry = (int8_t)down;
    e->leftEntry = e->rightEntry = -1;
    e->directionLeft = e->directionRight = e->directionUp = e->directionDown = -1;
}

/* The career's national team: the one it coaches (its team file one of the six national ones). */
static uint16_t coached_team(void)
{
    const uint8_t c = _careerTeam.team.countryNumber;
    return c >= 80 && c <= 85 ? (uint16_t)((c << 8) | _careerTeam.team.teamOrdinal) : 0xFFFF;
}

static void load(void)
{
    const uint16_t mine = coached_team();
    s_n = NatRank_Snapshot(s_rank);
    s_mine = -1;
    for (int32_t i = 0; i < s_n; i++) {
        TeamFileEx t;
        int32_t k = 0;
        if (Career_PeekTeam(s_rank[i].team, &t))
            for (; k < 17 && t.team.teamName[k]; k++)
                s_name[i][k] = (char)t.team.teamName[k];
        s_name[i][k] = 0;
        if (!k)
            snprintf(s_name[i], sizeof s_name[i], "%u/%u", (unsigned)(s_rank[i].team >> 8),
                     (unsigned)(s_rank[i].team & 0xFF));
        snprintf(s_place[i], sizeof s_place[i], "%d", (int)(i + 1));
        snprintf(s_pts[i], sizeof s_pts[i], "%d.%02d", (int)(s_rank[i].points / 100),
                 (int)(s_rank[i].points % 100));
        {
            const int32_t base = NatRank_BasePoints(s_rank[i].team);
            const int32_t d = base < 0 ? 0 : s_rank[i].points - base;
            const int32_t ad = d < 0 ? -d : d;
            snprintf(s_diff[i], sizeof s_diff[i], "%s%d.%02d", d > 0 ? "+" : d < 0 ? "-" : "",
                     (int)(ad / 100), (int)(ad % 100));
        }
        if (s_rank[i].team == mine)
            s_mine = i;
    }
    s_top = s_mine >= 0 ? s_mine / kRows * kRows : 0;
    fprintf(stderr, "[nat-rank] FIFA RANKING: %d teams, %s, the career's team %d\n", (int)s_n,
            g_natRank.init ? "the career's" : "the base", (int)(s_mine + 1));
}

static void refresh(void)
{
    const int32_t last = s_top + kRows < s_n ? s_top + kRows : s_n;
    if (s_n)
        snprintf(s_head, sizeof s_head, "%d - %d OF %d%s", (int)(s_top + 1), (int)last, (int)s_n,
                 g_natRank.init ? "" : " (START)");
    else
        snprintf(s_head, sizeof s_head, "NO RANKING");
    entry_at(NR_scrollUp)->isInvisible = entry_at(NR_scrollDown)->isInvisible = s_n <= kRows;
    entry_at(NR_table)->isInvisible = 0;    /* (its before_draw draws the table: an invisible entry's never runs) */
}

/* (the table's entry: SWOS's league table drawn from the two cell templates, at the menu's (0, 0)) */
static void natRankingMenu_table(MenuEntry *self)
{
    (void)self;
    const MenuEntry *th = entry_at(NR_tHead), *tt = entry_at(NR_tText);
    MenuEntry cell[5];
#define CELL(i, tmpl, cx, cy, cw, ch, text, colour, flags) do { \
        cell[i] = *(tmpl); cell[i].isInvisible = 0; \
        cell[i].x = (int16_t)((tmpl)->x + (cx)); cell[i].y = (int16_t)((tmpl)->y + (cy)); \
        cell[i].dwWidth = (uint16_t)(cw); cell[i].dwHeight = (uint16_t)(ch); cell[i].fg = (uintptr_t)(text); \
        cell[i].stringFlags = (uint16_t)(flags); \
        if ((colour) >= 0) cell[i].bgColor = (uint16_t)((cell[i].bgColor & 0xFFF0) | (colour)); \
    } while (0)
    int16_t y = T_TOP;
    CELL(0, th, X_NAME, y, W_NAME, T_HEAD, s_head, 5, 0);
    CELL(1, th, X_CONF, y, W_CONF, T_HEAD, "CONF.", 5, 0);
    CELL(2, th, X_PTS, y, W_PTS, T_HEAD, "POINTS", 5, 0);
    CELL(3, th, X_DIFF, y, W_DIFF, T_HEAD, "+/-", 5, 0);
    DrawMultipleItems(4, cell);
    y += T_HEAD + 1;
    for (int32_t i = s_top; i < s_n && i < s_top + kRows; i++, y += T_STEP) {
        const NatRankEntry *e = &s_rank[i];
        /* (the name's cell: red as the game's computer teams, the career's own blue, a banned grey) */
        const int32_t colour = i == s_mine ? 11 : e->banned ? 7 : 10;
        CELL(0, tt, X_PLACE, y, 18, T_ROW, s_place[i], -1, 0);
        CELL(1, th, X_NAME, y, W_NAME, T_ROW, s_name[i], colour, 0x8000);
        CELL(2, th, X_CONF, y, W_CONF, T_ROW, e->conf < 6 ? k_conf[e->conf] : "-", 7, 0);
        CELL(3, th, X_PTS, y, W_PTS, T_ROW, s_pts[i], 7, 0);
        CELL(4, th, X_DIFF, y, W_DIFF, T_ROW, s_diff[i], 7, 0);
        DrawMultipleItems(5, cell);
    }
#undef CELL
}

static void page(int32_t dir)
{
    const int32_t to = s_top + dir * kRows;
    if (to >= 0 && to < s_n)
        s_top = to;
    refresh();
}

static void natRankingMenu_OnInit(void)
{
    if (!s_loaded) {                    /* (opened by --menu: the data now) */
        s_loaded = 1;
        load();
    }
    nav(NR_scrollUp, -1, NR_scrollDown);
    nav(NR_scrollDown, NR_scrollUp, NR_exit);
    nav(NR_exit, s_n > kRows ? NR_scrollDown : -1, -1);
    refresh();
}
static void natRankingMenu_OnDraw(void) { refresh(); }
static void natRankingMenu_scrollUp(void) { page(-1); }
static void natRankingMenu_scrollDown(void) { page(1); }
static void natRankingMenu_exit(void) { SetExitMenuFlag(); }

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(natRankingMenu_OnInit), HANDLER(natRankingMenu_OnDraw), HANDLER(natRankingMenu_scrollUp),
    HANDLER(natRankingMenu_scrollDown), HANDLER(natRankingMenu_exit), HANDLER(natRankingMenu_table),
};
#undef HANDLER

int32_t NatRankView_Available(void)
{
    return NatRank_On();
}

void NatRankView_Init(void)
{
    static int32_t registered;
    if (!registered) {
        registered = 1;
        MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    }
}

void NatRankView_Show(void)
{
    if (!NatRankView_Available())
        return;
    NatRankView_Init();
    load();
    s_loaded = 1;
    uint8_t *menu = MenuJson_Load(NAT_RANKING_MENU_NAME);
    if (!menu) {
        fprintf(stderr, "[nat-rank] cannot show %s\n", NAT_RANKING_MENU_NAME);
        return;
    }
    ShowMenu(menu);
    s_loaded = 0;                       /* (the next time: the ranking as it stands then) */
}

#else   /* the Amiga, or no worlds: no screen, no button */

int32_t NatRankView_Available(void) { return 0; }
void NatRankView_Init(void) {}
void NatRankView_Show(void) {}

#endif
