/*
 * united_rankings.c -- RANKINGS (SWOS United): SWOS 2020's two screens, its rankings and
 * ranking menus (imported, data_json/menus/swos2020/), with their handlers here -- the log-in's
 * RANKINGS and the matchmaking screen's open the first, AMIGA or PC DOS the second, the online
 * ranking from swos.swosunited.com (api/rankings/users: 5 the Amiga's, 13 the PC's, 8 the XBOX's, as
 * SWOS 2020's downloadRankingFile; its active players -- and no SRN change, which it does not keep).
 *
 * SWOS 2020's showRankingsMenu / getRanking / rankingMenu_OnDraw (src/mpgame.cpp): 18 players a
 * page under a header row -- place, name, nation, played, won, drawn, lost, SRN and its last
 * change -- the logged-in player's row picked out.
 *
 * The pages are asked for when one of them is shown, five at a time (limit=90, offset=, and only
 * the table's columns: fields=) -- the site allows an address 60 requests in five minutes, which a
 * page each would use up -- and kept while the screen is open; the answer's "total" says how many
 * pages there are. A site that knows no limit= answers the first request with the whole ranking,
 * which is then all there is to ask.
 */

#if defined(SWOS_SDL_BUILD) && defined(SWOS_HTTPS)

#include "united_api.h"     /* (SWOS-API's client: third_party/swos-api) */
#include "united_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <SDL.h>
#include "display.h"            /* FRONTBUFFER_ROW_STRIDE_BYTES: the buttons' icons */
#include "https_client.h"
#include "menu_load_json.h"
#include "menu_system.h"
#include "online_account.h"
#include "online_menus.h"
#include "swos2020_menus.h"
#include "text_render.h"        /* GetTextWidth: a name too wide for its column */

enum { ROWS = 18, MAX_PLAYERS = 4096, ASK_PAGES = 5 };  /* ASK_PAGES: asked for at a time (the site counts requests) */
enum { kWhiteText2 = 2, kRedText = 10, kYellowText = 15, kLeftAligned = 1 << 15, kRightAligned = 1 << 14 };

typedef struct {
    char pos[6], name[32], shown[32], nation[4], played[6], won[6], drawn[6], lost[6], srn[7], change[7];
} RankRow;                              /* name in full (the logged-in player's row), shown as it fits */

static int32_t  s_rankId;               /* 5 the Amiga's, 13 the PC's, 8 the XBOX's */
static RankRow *s_rows;
static int32_t  s_count, s_page, s_loading;      /* s_count: the players in the ranking (the site's total) */
static int32_t  s_testPage = -1;
static int32_t  s_askPage, s_failed;            /* the page asked for; the last request got no answer */
static uint8_t  s_have[MAX_PLAYERS / ROWS + 1]; /* the pages that are here */
static uint32_t s_ticket;               /* (the page's request, Https_StartAsync) */
static char     s_status[48], s_pageText[32], s_date[24];
static char     s_cell[ROWS + 1][9][20];

static MenuEntry *entry_at(int32_t ordinal) { return CalcMenuEntryAddress((uint16_t)ordinal); }

static void set_cell(int32_t row, int32_t col, int32_t ordinal, const char *text, uint16_t color)
{
    MenuEntry *e = entry_at(ordinal);
    snprintf(s_cell[row][col], sizeof s_cell[row][col], "%s", text);
    e->fg = (uintptr_t)s_cell[row][col];
    e->stringFlags = (uint16_t)((e->stringFlags & (kLeftAligned | kRightAligned)) | color);
}

/* ---- the reply ---- */

/* A name too wide for its column ends in a '.': SWOS 2020's shortenName (src/util/util.cpp) with
 * its limit, the column's width less 4 (68 - 18 - 4 there, its 50) -- the small font's glyphs
 * added up (spaces and dots not counted), and the one that goes past it becomes the dot. */
static void shorten_name(char *s)
{
    extern uint8_t _smallCharsTable[];
    const int32_t spacing = ((CharsTableHeader *)_smallCharsTable)->charSpacing;
    const int32_t limit = entry_at(RankingMenu_username_001)->dwWidth - 4;
    int32_t i, w = 0;
    for (i = 0; s[i]; i++) {
        uint8_t one[2] = { (uint8_t)s[i], 0 };
        if (s[i] == ' ' || s[i] == '.')
            continue;
        w += GetTextWidth(one, _smallCharsTable) - spacing;
        if (w > limit) {
            s[i] = '.';
            s[i + 1] = 0;
            break;
        }
    }
}

/* The new site's flag codes (ISO 3166, England & co. as GB-ENG) as the old site's nation column
 * read: the first three letters of the country's English name. A code not here shows as itself. */
static const char *nation3(const char *code)
{
    static const char *const k[][2] = {
        { "AD", "AND" }, { "AE", "UNI" }, { "AL", "ALB" }, { "AM", "ARM" }, { "AR", "ARG" }, { "AT", "AUS" },
        { "AU", "AUS" }, { "AZ", "AZE" }, { "BA", "BOS" }, { "BD", "BAN" }, { "BE", "BEL" }, { "BG", "BUL" },
        { "BR", "BRA" }, { "BY", "BEL" }, { "CA", "CAN" }, { "CH", "SWI" }, { "CL", "CHI" }, { "CN", "CHI" },
        { "CO", "COL" }, { "CY", "CYP" }, { "CZ", "CZE" }, { "DE", "GER" }, { "DK", "DEN" }, { "DZ", "ALG" },
        { "EE", "EST" }, { "EG", "EGY" }, { "ES", "SPA" }, { "FI", "FIN" }, { "FO", "FAR" }, { "FR", "FRA" },
        { "GB", "UNI" }, { "GB-ENG", "ENG" }, { "GB-NIR", "NIR" }, { "GB-SCT", "SCO" }, { "GB-WLS", "WAL" },
        { "GE", "GEO" }, { "GR", "GRE" }, { "HR", "CRO" }, { "HU", "HUN" }, { "ID", "IND" }, { "IE", "IRE" },
        { "IL", "ISR" }, { "IN", "IND" }, { "IQ", "IRA" }, { "IR", "IRA" }, { "IS", "ICE" }, { "IT", "ITA" },
        { "JO", "JOR" }, { "JP", "JAP" }, { "KR", "KOR" }, { "LB", "LEB" }, { "LT", "LIT" }, { "LU", "LUX" },
        { "LV", "LAT" }, { "MA", "MOR" }, { "MD", "MOL" }, { "ME", "MON" }, { "MK", "MAC" }, { "MT", "MAL" },
        { "MX", "MEX" }, { "NL", "NET" }, { "NO", "NOR" }, { "NZ", "NEW" }, { "PE", "PER" }, { "PL", "POL" },
        { "PT", "POR" }, { "PY", "PAR" }, { "RO", "ROM" }, { "RS", "SER" }, { "RU", "RUS" }, { "SE", "SWE" },
        { "SG", "SIN" }, { "SI", "SLO" }, { "SK", "SLO" }, { "SM", "SAN" }, { "TN", "TUN" }, { "TR", "TUR" },
        { "UA", "UKR" }, { "US", "USA" }, { "UY", "URU" }, { "VA", "VAT" }, { "VE", "VEN" }, { "ZA", "SOU" },
        { "ZM", "ZAM" },
    };
    uint32_t i;
    for (i = 0; i < sizeof k / sizeof k[0]; i++)
        if (SDL_strcasecmp(code, k[i][0]) == 0)
            return k[i][1];
    return code;
}

/* {"status":"ok","ranking":{...},"users":[{"name","flag_code","rating","matches_played","wins",
 * "draws","losses"}],"count","total"}: the players from `first` on. Without "total" it is the
 * whole ranking, from a site that pages nothing. */
static void parse_json(const char *body, uint32_t len, int32_t first)
{
    UnitedJson all = { body, (int32_t)len }, users, u;
    char total[12];
    int32_t pos = 0, at;
    if (!s_rows)
        s_rows = (RankRow *)calloc(MAX_PLAYERS, sizeof *s_rows);
    if (!s_rows || !United_JsonFind(all, "$.users", &users))
        return;
    United_JsonText(all, "$.total", total, sizeof total);
    at = total[0] ? first : 0;
    while (at < MAX_PLAYERS && United_JsonNext(users, &pos, NULL, &u)) {
        RankRow *r = &s_rows[at];
        char v[64];
        uint32_t i;
        memset(r, 0, sizeof *r);
        snprintf(r->pos, sizeof r->pos, "%d", (int)(at + 1));       /* ("rank" counts the inactive too) */
        United_JsonText(u, "$.name", v, sizeof v);
        for (i = 0; v[i] && i < sizeof r->name - 1; i++)    /* (the menu font: capitals) */
            r->name[i] = (char)(v[i] >= 'a' && v[i] <= 'z' ? v[i] - 'a' + 'A' : v[i]);
        r->name[i] = 0;
        memcpy(r->shown, r->name, sizeof r->shown);
        shorten_name(r->shown);
        United_JsonText(u, "$.flag_code", v, sizeof v);
        snprintf(r->nation, sizeof r->nation, "%s", v[0] ? nation3(v) : "");
        United_JsonText(u, "$.matches_played", r->played, sizeof r->played);
        United_JsonText(u, "$.wins", r->won, sizeof r->won);
        United_JsonText(u, "$.draws", r->drawn, sizeof r->drawn);
        United_JsonText(u, "$.losses", r->lost, sizeof r->lost);
        United_JsonText(u, "$.rating", r->srn, sizeof r->srn);
        at++;
    }
    if (total[0]) {                     /* (the pages asked for are here) */
        int32_t p;
        s_count = atoi(total) < MAX_PLAYERS ? atoi(total) : MAX_PLAYERS;
        for (p = 0; p < ASK_PAGES && first / ROWS + p < (int32_t)sizeof s_have; p++)
            s_have[first / ROWS + p] = 1;
    } else {                            /* (everyone) */
        s_count = at;
        memset(s_have, 1, sizeof s_have);
    }
}

/* The page shown, asked for unless it is here or on its way. */
static void ask_page(void)
{
    char query[160];
    if (s_loading || s_failed || s_have[s_page])
        return;
    s_askPage = s_page - s_page % ASK_PAGES;
    snprintf(query, sizeof query, "ranking_id=%d&status=active&limit=%d&offset=%d"
             "&fields=name,flag_code,rating,matches_played,wins,draws,losses",
             (int)s_rankId, (int)(ASK_PAGES * ROWS), (int)(s_askPage * ROWS));
    s_loading = Https_StartAsync(United_NewApiUrl("rankings/users", query), NULL, &s_ticket) == 0;
    /* (the one request slot taken -- a page of the last visit still on its way: tried each frame) */
    snprintf(s_status, sizeof s_status, s_loading ? "LOADING..." : "BUSY - TRY AGAIN");
}

/* ---- rankingsMenu: AMIGA, PC DOS, XBOX ---- */

static void set_style_icons(void);

static void rankingsMenu_OnInit(void)
{
    set_style_icons();
}

static void rankingsMenu_OnDraw(void)
{
    set_style_icons();
}

static void show_ranking(int32_t id)
{
    s_rankId = id;
    OnlineMenus_Show("swos2020/rankingMenu");
}

static void selectAmigaRankingsMenu(void) { show_ranking(5); }
static void selectPCDOSRankingsMenu(void) { show_ranking(13); }
static void selectXBLARankingsMenu(void)  { show_ranking(8); }

/* The buttons' icons: SWOS 2020's (united_ui.c, shared with the CHOOSE GAMEPLAY prompt), each in
 * an icon well at its button's left as the main menu's (menu_extras.c: the frame's light colour
 * under it, the text centred in the rest) -- shown over the finished picture, so a button drawn
 * again alone (the cursor leaving it) cannot wipe it. */
extern void ModApi_SetMenuIconWell(int32_t entry, int32_t on);
extern void ModApi_SetMenuIconPixels(int32_t entry, const uint8_t *idx, int32_t w, int32_t h);
extern void ModApi_SetMenuImageAt(int32_t entry, int32_t x, int32_t y);

static void set_style_icons(void)
{
    static const int32_t buttons[3] = { RankingsMenu_amiga, RankingsMenu_pcDOS, RankingsMenu_xbla };
    const int32_t on = United_ButtonIcons();       /* (the one switch: [mod.menus2020] icons) */
    for (int32_t i = 0; i < 3; i++) {
        uint8_t px[16 * 16];
        United_StyleIconPixels(i, px);
        ModApi_SetMenuIconPixels(buttons[i], on ? px : NULL, 16, 16);
        ModApi_SetMenuImageAt(buttons[i], 2, 2);
        ModApi_SetMenuIconWell(buttons[i], on);
    }
}

/* ---- rankingMenu ---- */

/* The page arrows: SWOS 2020's arrows_12x12_13x1_Map (PixelmapAndStrings.h), its up and down
 * (12x12 each, the 11th and 12th), '.' left as it is -- drawScrollButtons, 2 in and 1 down on
 * the up entry, the down one where that entry starts. Each entry draws its own (afterDrawCb),
 * so the cursor leaving one cannot wipe it. */
static const char *const k_pageArrows[12] = {
    "..A...........A.........",
    "..A3..........A3........",
    ".AAA..........A3........",
    ".AAA3.........A3........",
    "AAAAA.........A3........",
    "A.A3A3......A.A3A.......",
    "..A3.3......AAAAA3......",
    "..A3.........AAA33......",
    "..A3.........AAA3.......",
    "..A3..........A33.......",
    "..A3..........A3........",
    "...3...........3........",
};

extern volatile uintptr_t _frontbufferBasePtr;
extern int      _menu_draw_x_offset;

static void page_arrow_AfterDraw(MenuEntry *e)
{
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr + _menu_draw_x_offset;
    const int32_t down = e == entry_at(RankingMenu_ranking_ScrollDown);
    const int32_t ox = e->x + 2, oy = e->y + (down ? 0 : 1);
    int32_t x, y;
    for (y = 0; y < 12; y++)
        for (x = 0; x < 12; x++) {
            const char c = k_pageArrows[y][down * 12 + x];
            if (c != '.')
                fb[(uint32_t)(oy + y) * FRONTBUFFER_ROW_STRIDE_BYTES + ox + x] =
                    (uint8_t)(c <= '9' ? c - '0' : c - 'A' + 10);
        }
}

/* The table's columns, wider than SWOS 2020's for the name (50 -> 62) and the nation (18 -> 22),
 * the rest as wide as there and 1 apart: name to +/- is 16..288, centred on 152 as the header
 * and EXIT are (SWOS 2020's ran 14..270, 10 to the left, with room to spare before the arrows).
 * The place stands right of the name, the page and the status move with the table. These are the
 * JSON's coordinates; the loaded menu's are shifted, so each is set relative to EXIT's (107). */
static const struct { int16_t ordinal, x, width; } k_columns[9] = {
    { RankingMenu_pos_000, -6, 21 },      { RankingMenu_username_000, 16, 62 },
    { RankingMenu_nation_000, 79, 22 },   { RankingMenu_played_000, 102, 34 },
    { RankingMenu_wins_000, 137, 32 },    { RankingMenu_draws_000, 170, 32 },
    { RankingMenu_losts_000, 203, 32 },   { RankingMenu_srn_000, 236, 29 },
    { RankingMenu_srnc_000, 266, 22 },
};

static void ranking_layout(void)
{
    const int32_t shift = (int32_t)entry_at(RankingMenu_mexit)->x - 107;
    int32_t c, row;
    for (c = 0; c < 9; c++)
        for (row = 0; row <= ROWS; row++) {
            MenuEntry *e = entry_at(k_columns[c].ordinal + row);
            e->x = (uint16_t)(k_columns[c].x + shift);
            e->dwWidth = (uint16_t)k_columns[c].width;
        }
    entry_at(RankingMenu_ranking_Page)->x = (uint16_t)(266 + shift);
    entry_at(RankingMenu_desc)->x = (uint16_t)(16 + shift);
}

static void rankingMenu_OnInit(void)
{
    time_t now = time(NULL);
    ranking_layout();
    struct tm *t = localtime(&now);
    s_count = s_page = s_loading = s_failed = 0;
    memset(s_have, 0, sizeof s_have);
    {   /* SWOS_UNITED_TEST_RANKING=<id>:<page>: that ranking, turned to that page once the first is here (a test) */
        const char *test = getenv("SWOS_UNITED_TEST_RANKING");
        int id = 0, pg = 0;
        s_testPage = -1;
        if (test && sscanf(test, "%d:%d", &id, &pg) >= 1) {
            s_rankId = id;
            s_testPage = pg;
        }
    }
    if (t)
        snprintf(s_date, sizeof s_date, "%04d-%02d-%02d", t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
    ask_page();
}

static void rankingMenu_OnDraw(void)
{
    /* The header row as SWOS 2020's: nothing over the place, name and nation; brown over the rest. */
    static const char *const head[9] = { "", "", "", "PL  ", "W   ", "D   ", "L   ", " SRN ", "+/-" };
    static const int32_t col0[9] = {
        RankingMenu_pos_000, RankingMenu_username_000, RankingMenu_nation_000, RankingMenu_played_000,
        RankingMenu_wins_000, RankingMenu_draws_000, RankingMenu_losts_000, RankingMenu_srn_000,
        RankingMenu_srnc_000,
    };
    const char *me = United_UserName();
    int32_t row, c, pages;

    ranking_layout();                   /* (coming back restores the template) */
    if (s_loading) {
        HttpsReply reply;
        if (Https_TakeAsync(s_ticket, &reply)) {
            s_loading = 0;
            if (reply.status == 200 && reply.body) {
                parse_json(reply.body, reply.length, s_askPage * ROWS);
                s_status[0] = 0;
                if (!s_count)
                    snprintf(s_status, sizeof s_status, "NO PLAYERS IN THIS RANKING");
            }
            if (!s_have[s_askPage]) {   /* (no answer, or none to read) */
                snprintf(s_status, sizeof s_status, "CANNOT REACH SWOS.SWOSUNITED.COM");
                s_failed = 1;
            }
            Https_Free(&reply);
        }
    }

    entry_at(RankingMenu_header)->fg = (uintptr_t)(s_rankId == 13 ? "PC DOS RANKING" : s_rankId == 8 ? "XBLA RANKING" : "AMIGA RANKING");
    entry_at(RankingMenu_timeStamp)->fg = (uintptr_t)s_date;
    pages = s_count ? (s_count + ROWS - 1) / ROWS : 1;
    if (s_page >= pages)
        s_page = pages - 1;
    if (s_testPage >= 0 && s_have[0]) {
        s_page = s_testPage < pages ? s_testPage : pages - 1;
        s_testPage = -1;
    }
    ask_page();                         /* (turned to a page that is not here yet) */
    snprintf(s_pageText, sizeof s_pageText, "(%d / %d)", (int)s_page + 1, (int)pages);
    entry_at(RankingMenu_ranking_Page)->fg = (uintptr_t)s_pageText;
    entry_at(RankingMenu_desc)->fg = (uintptr_t)s_status;
    entry_at(RankingMenu_ranking_ScrollUp)->afterDrawCb = page_arrow_AfterDraw;
    entry_at(RankingMenu_ranking_ScrollDown)->afterDrawCb = page_arrow_AfterDraw;

    for (c = 0; c < 9; c++) {
        set_cell(0, c, col0[c], head[c], kWhiteText2);
        if (c >= 3) {
            entry_at(col0[c])->background = ENTRY_FRAME_AND_BACK_COLOR;
            entry_at(col0[c])->bgColor = 6;     /* (kLightBrownWithYellowFrame) */
        }
    }
    entry_at(RankingMenu_username_000)->isInvisible = 1;
    entry_at(RankingMenu_nation_000)->isInvisible = 1;
    for (row = 1; row <= ROWS; row++) {
        const int32_t i = s_page * ROWS + row - 1;
        const RankRow *r = s_rows && i < s_count && s_have[s_page] ? &s_rows[i] : NULL;
        const uint16_t color = r && me[0] && SDL_strcasecmp(r->name, me) == 0 ? kYellowText : kWhiteText2;
        const char *v[9];
        if (r) {
            v[0] = r->pos; v[1] = r->shown; v[2] = r->nation; v[3] = r->played; v[4] = r->won;
            v[5] = r->drawn; v[6] = r->lost; v[7] = r->srn; v[8] = r->change;
        } else {
            for (c = 0; c < 9; c++)
                v[c] = "";
        }
        for (c = 0; c < 9; c++)
            set_cell(row, c, col0[c] + row, v[c], color);
    }
}

static void rankingMenu_OnReturn(void) {}

static void ranking_ScrollUp_onSelect(void)
{
    if (s_page > 0)
        s_page--;
    s_failed = 0;
}

static void ranking_ScrollDown_onSelect(void)
{
    s_page++;                           /* (OnDraw keeps it in range) */
    s_failed = 0;
}

/* A name: their MATCH INFO (SWOS 2020's ranking_username_onSelect). */
static void ranking_username_onSelect(void)
{
    extern uint8_t _currentMenu[];
    const MenuEntry *sel = ((Menu *)_currentMenu)->selectedEntry;
    int32_t r;
    for (r = 0; r < ROWS; r++)
        if (sel == entry_at(RankingMenu_username_001 + r)) {
            const int32_t idx = r + s_page * ROWS;
            if (s_rows && idx < s_count && s_have[s_page] && s_rows[idx].name[0])
                Account_ShowPlayer(s_rows[idx].name);
            return;
        }
}

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(rankingsMenu_OnInit),
    HANDLER(rankingsMenu_OnDraw),
    HANDLER(selectAmigaRankingsMenu),
    HANDLER(selectPCDOSRankingsMenu),
    HANDLER(selectXBLARankingsMenu),
    HANDLER(rankingMenu_OnInit),
    HANDLER(rankingMenu_OnDraw),
    HANDLER(rankingMenu_OnReturn),
    HANDLER(ranking_ScrollUp_onSelect),
    HANDLER(ranking_ScrollDown_onSelect),
    HANDLER(ranking_username_onSelect),
};
#undef HANDLER

void UnitedRankings_Register(void)
{
    MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
}

#else

void UnitedRankings_Register(void) {}

#endif
