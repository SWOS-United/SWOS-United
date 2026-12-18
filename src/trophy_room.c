/*
 * trophy_room.c -- MANAGEMENT RECORD's TROPHY ROOM (include/trophy_room.h).
 *
 * A competition is its name; a country's own (the league, its cups, its Super Cup) also by the
 * country, so Italy's SERIE A and Brazil's are two rows, each with its country then. Continental
 * cups won with clubs of two countries are one row. Viewing changes nothing a save holds.
 *
 * The menu is JSON only (bin/data_json/menus/openswos/trophyRoomMenu.json), flagged dos_redraw.
 */
#include "trophy_room.h"

#if defined(SWOS_SDL_BUILD)

#include "career_params.h"
#include "game_types.h"
#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "season_extra.h"
#include "text_render.h"
#include "world.h"

#include <stdio.h>
#include <string.h>

extern void SetExitMenuFlag(void);
extern void DrawMultipleItems(uint16_t maxItems, MenuEntry *firstEntry);
extern SeasonInformations _seasonInformationsArray[];
extern uint16_t _currentSeasonShowing;
extern uint16_t _gameType;
extern uint8_t  _managerNameBuffer[], _managerSurnameBuffer[];
extern uint16_t _trophySprites[];
extern void    *_charTables[];
extern void    *_countriesTable[];
extern int32_t  ManagementRecord_Trophies(const SeasonInformations *si, uint8_t out[6]);   /* statistics.c */
extern int32_t  Career_IsFriendlyName(const uint8_t *name);
extern int32_t  Career_IsTourName(const uint8_t *name);
extern int32_t  SuperCup_RecordKind(const char *line);
extern int32_t  WorldPlayoff_IsTitleLine(uint8_t country, const char *line);

/* The menu's entries, in the order trophyRoomMenu.json lists them. */
enum { TR_header, TR_exit, TR_scrollUp, TR_scrollDown, TR_text, TR_cup, TR_list };

/* Where things stand, in the menu's coordinates (320 wide; EXIT at 210). */
enum { Y_CUPS = -3, Y_TIMES = 12, Y_TOTAL = 25, Y_SUB = 38, Y_LIST = 53, Y_END = 204,
       H_LINE = 9, H_GAP = 3, H_GAP_FEW = 7, X_MID = 152, X_LEFT = 14, X_RIGHT = 304, W_NUMBER = 24, W_AFTER = 6 };

#define COMPS  96                       /* more than 40 seasons' clubs and countries bring together */
#define LINES  (COMPS + CAREER_MAX_SEASONS * 6)

typedef struct Won {
    char    name[40];
    uint8_t country;                    /* a country's own competition's; 0xFF: the continents' */
    uint8_t n;
    uint8_t season[CAREER_MAX_SEASONS];
} Won;

typedef struct Line { uint8_t comp, first, count, head; } Line;    /* (a row's line: its seasons first.. ) */

static Won     s_won[COMPS];
static Line    s_line[LINES];
static int32_t s_n, s_lines, s_top, s_perLine, s_nameRight, s_yearsX, s_yearW, s_gap, s_total, s_loaded;
static uint8_t s_cups[10];
static char    s_head[64], s_sub[64];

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

static int32_t width(const char *t)
{
    return GetTextWidth((uint8_t *)t, (uint8_t *)_charTables[0]);
}

static void season_text(char out[6], int32_t season)
{
    const uint32_t y = (uint32_t)(World_FirstYear() + season);
    snprintf(out, 6, "%02u/%02u", (unsigned)(y % 100), (unsigned)((y + 1) % 100));
}

static void won(const char *name, uint8_t country, int32_t season)
{
    int32_t i = 0;
    while (i < s_n && !(s_won[i].country == country && strncmp(s_won[i].name, name, sizeof s_won[i].name - 1) == 0))
        i++;
    if (i == s_n) {
        if (s_n == COMPS)
            return;
        memset(&s_won[i], 0, sizeof s_won[i]);
        snprintf(s_won[i].name, sizeof s_won[i].name, "%s", name);
        s_won[i].country = country;
        s_n++;
    }
    if (s_won[i].n < CAREER_MAX_SEASONS)
        s_won[i].season[s_won[i].n++] = (uint8_t)season;
    s_total++;
}

/* A row's name: with its country where another country's has the same. */
static const char *row_name(int32_t i, char *buf, size_t size)
{
    for (int32_t k = 0; k < s_n; k++)
        if (k != i && s_won[i].country != 0xFF && strcmp(s_won[k].name, s_won[i].name) == 0) {
            const uint8_t *c = (const uint8_t *)_countriesTable[s_won[i].country];
            snprintf(buf, size, "%s (%s)", s_won[i].name, c ? (const char *)c + 1 : "");
            return buf;
        }
    return s_won[i].name;
}

static int32_t end_y(int32_t from)      /* where the list from this line would end */
{
    int32_t y = Y_LIST;
    for (int32_t l = from; l < s_lines; l++)
        y += H_LINE + (s_line[l].head && l > from ? s_gap : 0);
    return y;
}

static void load(void)
{
    uint16_t clubs[CAREER_MAX_SEASONS];
    int32_t nClubs = 0, nNations = 0, seasons = 0, widest = 0;
    char buf[64];
    s_n = s_total = s_lines = s_top = 0;
    memset(s_cups, 0, sizeof s_cups);
    for (int32_t s = 0; s <= (int32_t)_currentSeasonShowing && s < CAREER_MAX_SEASONS; s++) {
        const SeasonInformations *si = &_seasonInformationsArray[s];
        const uint8_t file = (uint8_t)(si->clubNo >> 8);
        const int32_t national = file >= 80 && file <= 85;
        const uint8_t country = national ? 0xFF : World_FileCountry(file);
        const uint8_t *line[4] = { si->leagueStrPtr, si->strPtr1, si->strPtr2, si->strPtr3 };
        const int8_t code[4] = { si->comp1Result, si->comp2Result, si->comp3Result, si->comp4Result };
        uint8_t cups[6];
        int32_t k = 0;
        if (!si->clubName[0])
            continue;
        seasons++;
        while (k < nClubs + nNations && clubs[k] != si->clubNo)
            k++;
        if (k == nClubs + nNations) {
            clubs[k] = si->clubNo;
            if (national) nNations++; else nClubs++;
        }
        for (int32_t i = 0; i < 4 + SEASON_EXTRA_LINES; i++) {
            const SeasonExtraLine *ex = i >= 4 ? SeasonExtra_Get(s, i - 4) : NULL;
            const char *name = i < 4 ? (const char *)line[i] : ex ? ex->name : NULL;
            if (!name || !name[0] || (i < 4 ? code[i] : ex->code) != 1 ||
                Career_IsFriendlyName((const uint8_t *)name) || Career_IsTourName((const uint8_t *)name))
                continue;
            /* (a country's own: the league and its cups; its Super Cup or title wherever it stands) */
            const int32_t sc = SuperCup_RecordKind(name);
            const int32_t own = sc == 1 || (sc != 2 && (i < 3 || WorldPlayoff_IsTitleLine(country, name)));
            won(name, own ? country : 0xFF, s);
        }
        const int32_t n = ManagementRecord_Trophies(si, cups);
        for (int32_t i = 0; i < n; i++)
            s_cups[cups[i] < 10 ? cups[i] : 9]++;
    }
    /* the columns: the names as wide as the widest, the seasons in what is left */
    for (int32_t i = 0; i < s_n; i++) {
        const int32_t w = width(row_name(i, buf, sizeof buf));
        if (w > widest)
            widest = w;
    }
    s_yearW = 0;
    for (int32_t s = 0; s <= (int32_t)_currentSeasonShowing && s < CAREER_MAX_SEASONS; s++) {
        season_text(buf, s);
        if (width(buf) > s_yearW)
            s_yearW = width(buf);
    }
    s_yearW += W_AFTER;
    s_nameRight = X_LEFT + widest > 126 ? X_LEFT + widest : 126;
    s_yearsX = s_nameRight + W_NUMBER;
    s_perLine = (X_RIGHT - s_yearsX + W_AFTER) / s_yearW;
    if (s_perLine < 1)
        s_perLine = 1;
    for (int32_t i = 0; i < s_n; i++)
        for (int32_t k = 0; k < s_won[i].n && s_lines < LINES; k += s_perLine, s_lines++) {
            const int32_t left = s_won[i].n - k;
            s_line[s_lines] = (Line){ (uint8_t)i, (uint8_t)k, (uint8_t)(left < s_perLine ? left : s_perLine), k == 0 };
        }
    s_gap = H_GAP_FEW;                  /* (a short list is spread) */
    if (end_y(0) > Y_END)
        s_gap = H_GAP;
    int32_t k = snprintf(s_sub, sizeof s_sub, "%d SEASON%s", (int)seasons, seasons == 1 ? "" : "S");
    if (nClubs)
        k += snprintf(s_sub + k, sizeof s_sub - (size_t)k, "   %d CLUB%s", (int)nClubs, nClubs == 1 ? "" : "S");
    if (nNations)
        snprintf(s_sub + k, sizeof s_sub - (size_t)k, "   %d NATIONAL TEAM%s", (int)nNations, nNations == 1 ? "" : "S");
    fprintf(stderr, "[trophy-room] %d trophies, %d competitions, %s\n", (int)s_total, (int)s_n, s_sub);
}

static void draw_text(int32_t x, int32_t y, int32_t w, const char *text, uint16_t flags)
{
    MenuEntry e = *entry_at(TR_text);
    e.x = (int16_t)(e.x + x);
    e.y = (int16_t)(e.y + y);
    e.dwWidth = (uint16_t)w;
    e.fg = (uintptr_t)text;
    e.stringFlags = flags;
    e.isInvisible = 0;
    DrawMultipleItems(1, &e);
}

enum { CENTRED = 0, LEFT = 0x8000, RIGHT = 0x4000, BIG = 0x10, WHITE = 2, GREY = 1, DARK = 7, YELLOW = 15 };

/* (the list entry: everything but the header, EXIT and the arrows) */
static void trophyRoomMenu_list(MenuEntry *self)
{
    static const uint8_t k_order[10] = { 0, 2, 3, 1, 4, 5, 6, 7, 8, 9 };    /* (_trophySprites, best first) */
    char buf[64];
    int32_t kinds = 0;
    (void)self;
    for (int32_t i = 0; i < 10; i++)
        kinds += s_cups[i] != 0;
    const int32_t step = kinds > 7 ? 30 : 38;
    int32_t x = X_MID - (kinds - 1) * step / 2;
    for (int32_t i = 0; i < 10; i++) {
        const int32_t c = k_order[i];
        if (!s_cups[c])
            continue;
        MenuEntry e = *entry_at(TR_cup);
        e.x = (int16_t)(e.x + x - 10);
        e.y = (int16_t)(e.y + Y_CUPS);
        e.fgWord = _trophySprites[c];
        e.isInvisible = 0;
        DrawMultipleItems(1, &e);
        snprintf(buf, sizeof buf, "X%d", (int)s_cups[c]);
        draw_text(x - 15, Y_TIMES, 30, buf, CENTRED | YELLOW);
        x += step;
    }
    if (s_total)
        snprintf(buf, sizeof buf, "%d TROPH%s", (int)s_total, s_total == 1 ? "Y" : "IES");
    else
        snprintf(buf, sizeof buf, "NO TROPHIES YET");
    draw_text(0, Y_TOTAL, 304, buf, CENTRED | BIG | WHITE);
    draw_text(0, Y_SUB, 304, s_sub, CENTRED | DARK);
    int32_t y = Y_LIST;
    for (int32_t l = s_top; l < s_lines; l++) {
        const Line *ln = &s_line[l];
        const Won *w = &s_won[ln->comp];
        if (ln->head && l > s_top)
            y += s_gap;
        if (y + 6 > Y_END)
            break;
        if (ln->head || l == s_top) {   /* (scrolled into a row: its name again) */
            const char *name = row_name(ln->comp, buf, sizeof buf);
            draw_text(X_LEFT, y, s_nameRight - X_LEFT, name, RIGHT | GREY);
            snprintf(buf, sizeof buf, "%d", (int)w->n);
            draw_text(s_nameRight, y, W_NUMBER, buf, CENTRED | WHITE);
        }
        for (int32_t k = 0; k < ln->count; k++) {
            season_text(buf, w->season[ln->first + k]);
            draw_text(s_yearsX + k * s_yearW, y, s_yearW, buf, LEFT | YELLOW);
        }
        y += H_LINE;
    }
}

static void refresh(void)
{
    MenuEntry *h = entry_at(TR_header);
    snprintf(s_head, sizeof s_head, "TROPHY ROOM OF %s %s", (const char *)_managerNameBuffer,
             (const char *)_managerSurnameBuffer);
    h->content = ENTRY_STRING;
    h->fg = (uintptr_t)s_head;
    /* (the arrows only where there is more than the screen holds) */
    entry_at(TR_scrollUp)->isInvisible = entry_at(TR_scrollDown)->isInvisible = end_y(0) <= Y_END + H_LINE - 6;
    entry_at(TR_list)->isInvisible = 0; /* (its before_draw draws: an invisible entry's never runs) */
}

static void scroll(int32_t lines)
{
    for (; lines > 0 && end_y(s_top) > Y_END + H_LINE - 6; lines--)
        s_top++;
    for (; lines < 0 && s_top > 0; lines++)
        s_top--;
    refresh();
}

static void trophyRoomMenu_OnInit(void)
{
    if (!s_loaded) {                    /* (opened by --menu: the data now) */
        s_loaded = 1;
        load();
    }
    refresh();
    const int32_t arrows = !entry_at(TR_scrollUp)->isInvisible;
    nav(TR_scrollUp, -1, TR_scrollDown);
    nav(TR_scrollDown, TR_scrollUp, TR_exit);
    nav(TR_exit, arrows ? TR_scrollDown : -1, -1);
    entry_at(TR_exit)->leftEntry = arrows ? TR_scrollDown : -1;
    entry_at(TR_scrollUp)->rightEntry = entry_at(TR_scrollDown)->rightEntry = TR_exit;
}
static void trophyRoomMenu_OnDraw(void) { refresh(); }
static void trophyRoomMenu_scrollUp(void) { scroll(-3); }
static void trophyRoomMenu_scrollDown(void) { scroll(3); }
static void trophyRoomMenu_exit(void) { SetExitMenuFlag(); }

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(trophyRoomMenu_OnInit), HANDLER(trophyRoomMenu_OnDraw), HANDLER(trophyRoomMenu_scrollUp),
    HANDLER(trophyRoomMenu_scrollDown), HANDLER(trophyRoomMenu_exit), HANDLER(trophyRoomMenu_list),
};
#undef HANDLER

int32_t TrophyRoom_Available(void)
{
    return _gameType == 4;              /* (a career) */
}

void TrophyRoom_Init(void)
{
    static int32_t registered;
    if (!registered) {
        registered = 1;
        MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    }
}

void TrophyRoom_Show(void)
{
    if (!TrophyRoom_Available())
        return;
    TrophyRoom_Init();
    load();
    s_loaded = 1;
    uint8_t *menu = MenuJson_Load(TROPHY_ROOM_MENU_NAME);
    if (!menu) {
        fprintf(stderr, "[trophy-room] cannot show %s\n", TROPHY_ROOM_MENU_NAME);
        return;
    }
    ShowMenu(menu);
    s_loaded = 0;
}

#else   /* the Amiga: no screen, no button */

int32_t TrophyRoom_Available(void) { return 0; }
void TrophyRoom_Init(void) {}
void TrophyRoom_Show(void) {}

#endif
