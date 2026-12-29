/*
 * player_records.c -- VIEW COMPETITIONS' PLAYER RECORDS (include/player_records.h).
 *
 * Two lists of a World 2026-27 career (the owner, 2026-12-23), one at a time, chosen by the two
 * buttons at the top: BALLON D'OR WINNERS (ballon_dor.c: every winner named in the career, on the
 * list from the moment he is named, so it has him when the announcement's CONTINUE is pressed) and
 * GOLDEN BOOT WINNERS (empty until the award is made). Each: its title, its trophy centred under it
 * at the size of the game's own trophies in the TROPHY ROOM and MANAGEMENT RECORD (about 13 x 12),
 * then a row a winner, the most recent at the top, drawn as SWOS's league tables (nat_rank_view.c's
 * cells): an orange head row, the name on light blue (the Ballon d'Or holder's on green), the rest on grey.
 *   BALLON D'OR:  YEAR  NAME  NAT  flag  POS  CLUB  PTS (points)
 *   GOLDEN BOOT:  YEAR  NAME  NAT  flag  GOALS (for his country)  CLUB  GOALS (for it)  TOTAL
 * 10 rows a page; the red scroll arrows (sprites 183/184), over and under the table's right end, turn it. Viewing changes nothing a save holds.
 *
 * The menu is JSON only (bin/data_json/menus/openswos/playerRecordsMenu.json), flagged dos_redraw.
 */
#include "player_records.h"
#include "ballon_dor.h"

/* Prevent GCC from converting byte loops to memcpy/memset (no libc on the Amiga) */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

/* ---- the Golden Boot's winners (named in ballon_dor.c) ---- */

#include "game_types.h"

extern void FillRectangle(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);

static GoldenBootWinner s_boots[GOLDEN_BOOT_WINNERS];
static uint16_t         s_nBoots;

void GoldenBoot_Reset(void) { s_nBoots = 0; }
int32_t GoldenBoot_WinnerCount(void) { return s_nBoots; }
const GoldenBootWinner *GoldenBoot_Winner(int32_t newest)
{
    return newest >= 0 && newest < s_nBoots ? &s_boots[s_nBoots - 1 - newest] : 0;
}

void GoldenBoot_Add(const GoldenBootWinner *w)
{
    if (s_nBoots == GOLDEN_BOOT_WINNERS) {
        for (int32_t i = 1; i < GOLDEN_BOOT_WINNERS; i++)
            s_boots[i - 1] = s_boots[i];
        s_nBoots--;
    }
    s_boots[s_nBoots++] = *w;
}

static void put_num(char **p, char *end, uint32_t v, int32_t digits)
{
    char buf[8];
    int32_t n = 0;
    do {
        buf[n++] = (char)('0' + v % 10);
        v /= 10;
    } while ((v || n < digits) && n < 8);
    while (n && *p < end)
        *(*p)++ = buf[--n];
}

void GoldenBoot_SeasonLabel(const GoldenBootWinner *w, int32_t shortForm, char *out, int32_t cap)
{
    char *p = out, *end = out + cap - 1;
    if (cap <= 0)
        return;
    if (w->calendar)
        put_num(&p, end, w->year, 1);
    else {
        put_num(&p, end, shortForm ? (uint32_t)(w->year % 100) : w->year, shortForm ? 2 : 1);
        if (p < end)
            *p++ = '/';
        put_num(&p, end, (uint32_t)((w->year + 1) % 100), 2);
    }
    *p = 0;
}

/* The gold boot, side on, the toe to the right: its collar, laces, toe cap and studs, no base (the
 * owner, 2026-12-29, after a picture of one: it stood on a black base and plate). A character a pixel
 * in the menus' colours (F yellow, 6 orange, 5 brown, 4 dark brown), toned as the game's gold cups
 * are: yellow on its top edges and laces only, the body orange (the owner, 2026-12-29: "slightly
 * toned down", with the Ballon d'Or). The announcement's
 * 30 x 15 drawn 2x; PLAYER RECORDS' 16 x 9 drawn 1x. */
static const char *const k_boot[GOLDEN_BOOT_ART_H] = {
    ".555..........................",
    "5fff5555......................",
    "5ff44444f55...................",
    "56f444444ff5f5................",
    "56654444fffffff55.............",
    "56665566f6ffffffff55..........",
    "5666566666f6f6ffffffff555.....",
    "56656665566666666fffffff555...",
    "56656656655566666666fffffff5..",
    "4665656666666555666565666fff5.",
    "45665666655555666555556666654.",
    ".455555555555555555555555554..",
    "..44444444444444444444444444..",
    "..55.55..........55..55..55...",
    "..44.44..........44..44..44...",
};
static const char *const k_bootSmall[GOLDEN_BOOT_SMALL_H] = {
    ".55.............",
    "5f4455..........",
    "5f44445f5.......",
    "5665fffff55.....",
    "566656ffffff555.",
    "5665666555fffff5",
    "456666666665555.",
    ".44444444444444.",
    ".5.5......5.5.5.",
};

static void draw_boot(const char *const *art, int32_t w, int32_t h, int32_t sc, int32_t cx, int32_t bottom);

void GoldenBoot_DrawTrophy(int32_t cx, int32_t bottom, int32_t big)
{
    if (big)
        draw_boot(k_boot, GOLDEN_BOOT_ART_W, GOLDEN_BOOT_ART_H, GOLDEN_BOOT_ART_SCALE, cx, bottom);
    else
        draw_boot(k_bootSmall, GOLDEN_BOOT_SMALL_W, GOLDEN_BOOT_SMALL_H, 1, cx, bottom);
}

/* The small boot at `scale` (the announcement's lift: 2x, as the lifted ball) */
void GoldenBoot_DrawSmall(int32_t cx, int32_t bottom, int32_t scale)
{
    draw_boot(k_bootSmall, GOLDEN_BOOT_SMALL_W, GOLDEN_BOOT_SMALL_H, scale, cx, bottom);
}

static void draw_boot(const char *const *art, int32_t w, int32_t h, int32_t sc, int32_t cx, int32_t bottom)
{
    const int32_t left = cx - w * sc / 2, top = bottom - h * sc;
    for (int32_t y = 0; y < h; y++)
        for (int32_t x = 0; x < w; x++) {
            const char ch = art[y][x];
            const uint16_t c = ch == 'f' ? 15 : (ch >= '1' && ch <= '9') ? (uint16_t)(ch - '0') : 0;
            if (c)
                FillRectangle((uint16_t)(left + x * sc), (uint16_t)(top + y * sc), (uint16_t)sc, (uint16_t)sc, c);
        }
}

#if defined(SWOS_SDL_BUILD) && SWOS_WORLDS

#include "game_types.h"
#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "display.h"            /* _screen_width: the room for the wider table */
#include "text_render.h"        /* GetTextWidth: a name to fit its cell */
extern void *_charTables[];

#include <stdio.h>

extern void SetExitMenuFlag(void);
extern void DrawMultipleItems(uint16_t maxItems, MenuEntry *firstEntry);
extern uint8_t _shortCountryNames[];
extern int32_t CareerScorers_Flag(uint8_t nationality);             /* career_scorers.c */
extern void    OnlineMenus_DrawFlag(int32_t flag, int32_t x, int32_t y);

/* The menu's entries, in the order playerRecordsMenu.json lists them. */
enum { PR_tabBallon, PR_tabBoot, PR_title, PR_exit, PR_scrollUp, PR_scrollDown, PR_tHead, PR_tText, PR_table };

/* The table's geometry (the menu's 320 wide; EXIT at 182): rows 9 high, flags 12 x 8 in them; the red
 * arrows over and under the table's right end (the Golden Boot's table reaches past it). */
enum { Y_TROPHY = 37, T_TOP = 56, T_HEAD = 8, T_ROW = 9, T_STEP = 10, kRows = 10 };
/* The columns' widths (1 between), both tables THE SAME WIDTH and centred on the menu, under its buttons,
 * title and EXIT, so that switching lists moves nothing but the columns (the owner, 2026-12-29: the
 * Golden Boot's was wider and centred on the screen, the Ballon d'Or's on the menu). YEAR and the last
 * column (PTS / TOTAL) the same in both; the Ballon d'Or's CLUB takes what its fewer columns leave.
 * 335 wide at least (out over the menu's sides: the narrowest screen, 336, has 8 a side), up to 345
 * where the screen has the room, the room going to YEAR first (a season's "27/28" needs 34), then NAT
 * and the flag (22 and 16). */
typedef struct Col { int16_t x, w; } Col;
/* the Ballon d'Or's: YEAR NAME NAT flag POS CLUB PTS */
static const int16_t kBallonW[7] = { 28, 104, 20, 14, 24, 109, 30 };
/* the Golden Boot's: YEAR NAME NAT flag GOALS (for his country) CLUB GOALS (for it) TOTAL */
static const int16_t kBootW[8] = { 28, 90, 20, 14, 30, 86, 30, 30 };
enum { TABLE_W_NARROW = 335, TABLE_W_WIDE = 345 };
#define WIDE_TABLE_EDGE 1               /* (at least this much screen either side of a wider table) */
enum { GREY = 7, LIGHT_BLUE = 13, GREEN = 14, ORANGE_HEAD = 5, LEFT = 0x8000 };

static int32_t s_view;                      /* 0 the Ballon d'Or's, 1 the Golden Boot's */
static int32_t s_top, s_registered;
static char    s_year[kRows][6], s_pts[kRows][12], s_intl[kRows][8], s_goals[kRows][8], s_total[kRows][8], s_nat[kRows][4];
static char    s_name[kRows][32], s_club[kRows][32];

/* A name to fit its cell (the owner, 2026-12-29: a long one ran out of its box): as it is if it fits;
 * else the first name cut to its initial, as the announcement writes it ("M. FERNANDEZ-PARDO"; not a
 * club's); else cut, a full stop after what is left ("M. FERNANDEZ-PA.") -- in the cells' font, inside
 * the cell's own margins. */
#define CELL_TEXT_MARGIN 2
static void fit_text(char *out, int32_t cap, const char *text, int32_t cellW, int32_t initial)
{
    uint8_t *font = (uint8_t *)_charTables[0];
    const int32_t room = cellW - CELL_TEXT_MARGIN;
    snprintf(out, (size_t)cap, "%s", text);
    if (GetTextWidth((uint8_t *)out, font) <= room)
        return;
    const char *sp = text;
    while (*sp && *sp != ' ')
        sp++;
    if (initial && *sp && sp[1]) {
        snprintf(out, (size_t)cap, "%c. %s", text[0], sp + 1);
        if (GetTextWidth((uint8_t *)out, font) <= room)
            return;
    }
    int32_t n = 0;
    while (out[n])
        n++;
    while (n > 1) {
        out[--n] = 0;
        while (n > 1 && (out[n - 1] == ' ' || out[n - 1] == '-' || out[n - 1] == '.'))
            out[--n] = 0;           /* (no "M. FERNANDEZ-." or "M. .": the full stop after a letter) */
        out[n] = '.';
        out[n + 1] = 0;
        if (GetTextWidth((uint8_t *)out, font) <= room)
            return;
        out[n] = 0;
    }
}

static MenuEntry *entry_at(int32_t ordinal)
{
    return CalcMenuEntryAddress((uint16_t)ordinal);
}

static void nav(int32_t ordinal, int32_t left, int32_t right, int32_t up, int32_t down)
{
    MenuEntry *e = entry_at(ordinal);
    e->leftEntry = (int8_t)left;
    e->rightEntry = (int8_t)right;
    e->upEntry = (int8_t)up;
    e->downEntry = (int8_t)down;
    e->directionLeft = e->directionRight = e->directionUp = e->directionDown = -1;
}

static int32_t count(void)
{
    return s_view ? GoldenBoot_WinnerCount() : Bdo_WinnerCount();
}

static void refresh(void)
{
    const int32_t n = count();
    MenuEntry *t = entry_at(PR_title);
    t->fg = (uintptr_t)(s_view ? "GOLDEN BOOT WINNERS" : "BALLON D'OR WINNERS");
    /* (both buttons green whichever list is shown: both can be picked, so neither is greyed out --
     * the owner, 2026-12-29; the title under them names the list) */
    MenuEntry *a = entry_at(PR_tabBallon), *b = entry_at(PR_tabBoot);
    a->bgColor = (uint16_t)((a->bgColor & 0xFFF0) | GREEN);
    b->bgColor = (uint16_t)((b->bgColor & 0xFFF0) | GREEN);
    const int32_t paged = n > kRows;
    entry_at(PR_scrollUp)->isInvisible = entry_at(PR_scrollDown)->isInvisible = !paged;
    const int32_t below = paged ? PR_scrollUp : PR_exit;
    nav(PR_tabBallon, -1, PR_tabBoot, -1, below);
    nav(PR_tabBoot, PR_tabBallon, -1, -1, below);
    nav(PR_scrollUp, -1, -1, PR_tabBallon, PR_scrollDown);
    nav(PR_scrollDown, -1, -1, PR_scrollUp, PR_exit);
    nav(PR_exit, -1, -1, paged ? PR_scrollDown : PR_tabBallon, -1);
    entry_at(PR_table)->isInvisible = 0;    /* (its before_draw draws the table: an invisible entry's never runs) */
}

/* (the table's entry: the trophy and SWOS's league table drawn from the two cell templates) */
static void playerRecordsMenu_table(MenuEntry *self)
{
    static const char *const kPos[8] = { "GK", "RB", "LB", "D", "RW", "LW", "M", "A" };
    const MenuEntry *th = entry_at(PR_tHead), *tt = entry_at(PR_tText);
    const int32_t n = count();
    /* (as wide as the screen has room for, centred on the menu: a cell is on screen at the draw offset
     *  + the template's x + its x) */
    const int32_t centre = _menu_draw_x_offset + th->x + 160;
    const int32_t side = centre < _screen_width - centre ? centre : _screen_width - centre;
    int32_t tableW = 2 * (side - WIDE_TABLE_EDGE);
    tableW = tableW > TABLE_W_WIDE ? TABLE_W_WIDE : tableW < TABLE_W_NARROW ? TABLE_W_NARROW : tableW;
    const int32_t nCols = s_view ? 8 : 7;
    const int16_t *widths = s_view ? kBootW : kBallonW;
    Col c[8];
    {
        static const int8_t kGrow[3][2] = { { 0, 6 }, { 2, 2 }, { 3, 2 } };  /* (column, by most) */
        int32_t extra = tableW - TABLE_W_NARROW, x = 160 - tableW / 2;
        for (int32_t k = 0; k < nCols; k++)
            c[k].w = widths[k];
        for (int32_t g = 0; g < 3 && extra > 0; g++) {
            const int32_t add = extra < kGrow[g][1] ? extra : kGrow[g][1];
            c[kGrow[g][0]].w = (int16_t)(c[kGrow[g][0]].w + add);
            extra -= add;
        }
        for (int32_t k = 0; k < nCols; k++) {
            c[k].x = (int16_t)x;
            x += c[k].w + 1;
        }
    }
    MenuEntry cell[8];
    (void)self;
#define CELL(i, tmpl, cx, cy, cw, ch, text, colour, flags) do { \
        cell[i] = *(tmpl); cell[i].isInvisible = 0; \
        cell[i].x = (int16_t)((tmpl)->x + (cx)); cell[i].y = (int16_t)((tmpl)->y + (cy)); \
        cell[i].dwWidth = (uint16_t)(cw); cell[i].dwHeight = (uint16_t)(ch); cell[i].fg = (uintptr_t)(text); \
        cell[i].stringFlags = (uint16_t)(flags); \
        if ((colour) >= 0) cell[i].bgColor = (uint16_t)((cell[i].bgColor & 0xFFF0) | (colour)); \
    } while (0)
    if (s_view)
        GoldenBoot_DrawTrophy(tt->x + 160, tt->y + Y_TROPHY + BDO_BALL_H, 0);  /* (on the ball's line) */
    else
        Bdo_DrawSmallBall(tt->x + 160, tt->y + Y_TROPHY);
    int16_t y = T_TOP;
    CELL(0, th, c[0].x, y, c[0].w, T_HEAD, "YEAR", ORANGE_HEAD, 0);
    CELL(1, th, c[1].x, y, c[1].w, T_HEAD, "NAME", ORANGE_HEAD, 0);
    CELL(2, th, c[2].x, y, c[2].w, T_HEAD, "NAT", ORANGE_HEAD, 0);
    CELL(3, th, c[3].x, y, c[3].w, T_HEAD, "", ORANGE_HEAD, 0);
    if (s_view) {
        CELL(4, th, c[4].x, y, c[4].w, T_HEAD, "GOALS", ORANGE_HEAD, 0);
        CELL(5, th, c[5].x, y, c[5].w, T_HEAD, "CLUB", ORANGE_HEAD, 0);
        CELL(6, th, c[6].x, y, c[6].w, T_HEAD, "GOALS", ORANGE_HEAD, 0);
    } else {
        CELL(4, th, c[4].x, y, c[4].w, T_HEAD, "POS", ORANGE_HEAD, 0);
        CELL(5, th, c[5].x, y, c[5].w, T_HEAD, "CLUB", ORANGE_HEAD, 0);
        CELL(6, th, c[6].x, y, c[6].w, T_HEAD, "PTS", ORANGE_HEAD, 0);
    }
    if (s_view)
        CELL(7, th, c[7].x, y, c[7].w, T_HEAD, "TOTAL", ORANGE_HEAD, 0);
    DrawMultipleItems(s_view ? 8 : 7, cell);
    y += T_HEAD + 1;
    if (!n) {
        CELL(0, tt, c[0].x, y + 20, tableW, T_ROW, "NO WINNERS YET", -1, 0);
        DrawMultipleItems(1, cell);
        return;
    }
    const BdoHolder *holder = Bdo_Holder();
    for (int32_t i = s_top, r = 0; i < n && r < kRows; i++, r++, y += T_STEP) {
        const char *name, *club;
        uint8_t nat, pos = 0;
        uint16_t year;
        const int32_t nameFlags = LEFT;
        int32_t natBg = GREY, nameBg = LIGHT_BLUE;
        if (s_view) {
            const GoldenBootWinner *g = GoldenBoot_Winner(i);
            name = g->name;
            club = g->club;
            nat = g->nationality;
            year = g->year;
            GoldenBoot_SeasonLabel(g, 1, s_year[r], (int32_t)sizeof s_year[r]);
            snprintf(s_intl[r], sizeof s_intl[r], "%u", (unsigned)g->nationalGoals);
            snprintf(s_goals[r], sizeof s_goals[r], "%u", (unsigned)g->clubGoals);
            snprintf(s_total[r], sizeof s_total[r], "%u", (unsigned)(g->nationalGoals + g->clubGoals));
        } else {
            const BdoHolder *w = Bdo_Winner(i);
            name = w->name;
            club = w->club;
            nat = w->nationality;
            year = w->year;
            pos = (uint8_t)(w->position & 7);
            snprintf(s_pts[r], sizeof s_pts[r], "%ld", (long)w->points);
            if (holder && holder->year == w->year)
                natBg = nameBg = BDO_ROW_COLOUR;    /* (the holder now: his name and NAT green, the rest as any row -- the owner, 2026-12-29) */
        }
        if (!s_view)
            snprintf(s_year[r], sizeof s_year[r], "%u", (unsigned)year);
        s_nat[r][0] = 0;
        if (nat < NATIONALITY_CODES) {
            for (int32_t k = 0; k < 3; k++)
                s_nat[r][k] = (char)_shortCountryNames[nat * 3 + k];
            s_nat[r][3] = 0;
        }
        CELL(0, th, c[0].x, y, c[0].w, T_ROW, s_year[r], GREY, 0);
        /* (the name on the menus' light blue, softer than red -- the owner, 2026-12-29; the PC look
         *  shades colour 13 as its own blue ramp, so it stays blue there) */
        fit_text(s_name[r], (int32_t)sizeof s_name[r], name, c[1].w, 1);
        fit_text(s_club[r], (int32_t)sizeof s_club[r], club, c[5].w, 0);
        CELL(1, th, c[1].x, y, c[1].w, T_ROW, s_name[r], nameBg, nameFlags);
        CELL(2, th, c[2].x, y, c[2].w, T_ROW, s_nat[r], natBg, 0);
        CELL(3, th, c[3].x, y, c[3].w, T_ROW, "", GREY, 0);
        if (s_view) {
            CELL(4, th, c[4].x, y, c[4].w, T_ROW, s_intl[r], GREY, 0);
            CELL(5, th, c[5].x, y, c[5].w, T_ROW, s_club[r], GREY, LEFT);
            CELL(6, th, c[6].x, y, c[6].w, T_ROW, s_goals[r], GREY, 0);
            CELL(7, th, c[7].x, y, c[7].w, T_ROW, s_total[r], GREY, 0);     /* (white, as the other columns -- the owner, 2026-12-29) */
        } else {
            CELL(4, th, c[4].x, y, c[4].w, T_ROW, kPos[pos], GREY, 0);
            CELL(5, th, c[5].x, y, c[5].w, T_ROW, s_club[r], GREY, LEFT);
            CELL(6, th, c[6].x, y, c[6].w, T_ROW, s_pts[r], GREY, 0);       /* (white, as the other columns -- the owner, 2026-12-29) */
        }
        DrawMultipleItems(s_view ? 8 : 7, cell);
        const int32_t flag = CareerScorers_Flag(nat);
        if (flag >= 0)
            OnlineMenus_DrawFlag(flag, th->x + c[3].x + (c[3].w - 12) / 2, th->y + y + (T_ROW - 8) / 2);
    }
#undef CELL
}

static void page(int32_t dir)
{
    const int32_t to = s_top + dir * kRows;
    if (to >= 0 && to < count())
        s_top = to;
    refresh();
}

static void show_list(int32_t view)
{
    s_view = view;
    s_top = 0;
    refresh();
}

static void playerRecordsMenu_OnInit(void) { refresh(); }
static void playerRecordsMenu_OnDraw(void) { refresh(); }
static void playerRecordsMenu_ballon(void) { show_list(0); }
static void playerRecordsMenu_boot(void) { show_list(1); }
static void playerRecordsMenu_scrollUp(void) { page(-1); }
static void playerRecordsMenu_scrollDown(void) { page(1); }
static void playerRecordsMenu_exit(void) { SetExitMenuFlag(); }

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(playerRecordsMenu_OnInit), HANDLER(playerRecordsMenu_OnDraw), HANDLER(playerRecordsMenu_ballon),
    HANDLER(playerRecordsMenu_boot), HANDLER(playerRecordsMenu_scrollUp), HANDLER(playerRecordsMenu_scrollDown),
    HANDLER(playerRecordsMenu_exit), HANDLER(playerRecordsMenu_table),
};
#undef HANDLER

int32_t PlayerRecords_Available(void)
{
    return Bdo_On();
}

void PlayerRecords_Init(void)
{
    if (!s_registered) {
        s_registered = 1;
        MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    }
}

void PlayerRecords_Show(void)
{
    if (!PlayerRecords_Available())
        return;
    PlayerRecords_Init();
    s_view = 0;
    s_top = 0;
    {
        extern uint8_t _seasonPlaying;
        fprintf(stderr, "[records] PLAYER RECORDS: %d Ballon d'Or winner(s), %d Golden Boot winner(s); season %u, "
                "holder season %u (%s)\n", (int)Bdo_WinnerCount(), (int)GoldenBoot_WinnerCount(),
                (unsigned)_seasonPlaying, (unsigned)g_bdo.holder.season, Bdo_Holder() ? "holds" : "no holder");
    }
    uint8_t *menu = MenuJson_Load(PLAYER_RECORDS_MENU_NAME);
    if (menu)
        ShowMenu(menu);
    else
        fprintf(stderr, "[records] cannot show %s\n", PLAYER_RECORDS_MENU_NAME);
}

#else   /* the Amiga (or no worlds): no screen, no button */

int32_t PlayerRecords_Available(void) { return 0; }
void PlayerRecords_Init(void) {}
void PlayerRecords_Show(void) {}

#endif
