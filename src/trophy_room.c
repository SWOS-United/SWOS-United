/*
 * trophy_room.c -- MANAGEMENT RECORD's TROPHY ROOM (include/trophy_room.h).
 *
 * A cell a country: its league, cups and Super Cup together with its flag (the lobby's, SWOS 2020's
 * sheet), the cells in the order first won in; a continent's cups in one with the
 * confederation's sign, the world's with FIFA's (Playa, 2026-12-19). The seasons are in
 * SWOS 2020's micro font. Viewing changes nothing a save holds.
 *
 * The menu is JSON only (bin/data_json/menus/openswos/trophyRoomMenu.json), flagged dos_redraw.
 */
#include "trophy_room.h"

#if defined(SWOS_SDL_BUILD)

#include "ballon_dor.h"           /* Bdo_RecordWon: the Ballon d'Or, a row in the UEFA cell */
#include "career_params.h"
#include "display.h"
#include "game_types.h"
#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "micro_font.h"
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
enum { TR_header, TR_exit, TR_scrollUp, TR_scrollDown, TR_text, TR_cup, TR_list, TR_cell };

/* Where things stand, in the menu's coordinates (320 wide; EXIT at 210). */
enum { Y_CUPS = -3, Y_TIMES = 12, Y_TOTAL = 25, Y_SUB = 38, Y_LIST = 50, Y_END = 206,
       H_LINE = 9, H_PAD = 2, H_GAP = 2, H_GAP_FEW = 5, X_MID = 152, X_FLAG = 12, W_FLAG = 20, X_CELL = X_FLAG + W_FLAG + 1,
       X_LEFT = X_CELL + 4, X_RIGHT = 302, W_NUMBER = 22, W_AFTER = 5 };

/* The cells: a country's number, a continent's or the world's. */
enum { C_EU = 0xF0, C_AF, C_SA, C_NA, C_AS, C_OC, C_WORLD };
/* (96/97's country numbers and World 2026-27's new ones, as bin/mods/flags/flags.json has them) */
static const struct { const char *iso2; uint8_t continent; } k_country[] = {
    [0] = { "AL", C_EU }, [1] = { "AT", C_EU }, [2] = { "BE", C_EU }, [3] = { "BG", C_EU },
    [4] = { "HR", C_EU }, [5] = { "CY", C_EU }, [6] = { "CZ", C_EU }, [7] = { "DK", C_EU },
    [8] = { "GB-ENG", C_EU }, [10] = { "EE", C_EU }, [11] = { "FO", C_EU }, [12] = { "FI", C_EU },
    [13] = { "FR", C_EU }, [14] = { "DE", C_EU }, [15] = { "GR", C_EU }, [16] = { "HU", C_EU },
    [17] = { "IS", C_EU }, [18] = { "IE", C_EU }, [19] = { "IL", C_EU }, [20] = { "IT", C_EU },
    [21] = { "LV", C_EU }, [22] = { "LT", C_EU }, [23] = { "LU", C_EU }, [24] = { "MT", C_EU },
    [25] = { "NL", C_EU }, [26] = { "GB-NIR", C_EU }, [27] = { "NO", C_EU }, [28] = { "PL", C_EU },
    [29] = { "PT", C_EU }, [30] = { "RO", C_EU }, [31] = { "RU", C_EU }, [32] = { "SM", C_EU },
    [33] = { "GB-SCT", C_EU }, [34] = { "SI", C_EU }, [35] = { "ES", C_EU }, [36] = { "SE", C_EU },
    [37] = { "CH", C_EU }, [38] = { "TR", C_EU }, [39] = { "UA", C_EU }, [40] = { "GB-WLS", C_EU },
    [41] = { "RS", C_EU }, [42] = { "DZ", C_AF }, [43] = { "AR", C_SA }, [44] = { "AU", C_AS },
    [45] = { "BO", C_SA }, [46] = { "BR", C_SA }, [47] = { "AD", C_EU }, [48] = { "CL", C_SA },
    [49] = { "CO", C_SA }, [50] = { "EC", C_SA }, [51] = { "SV", C_NA }, [52] = { "AM", C_EU },
    [53] = { "AZ", C_EU }, [54] = { "BA", C_EU }, [55] = { "JP", C_AS }, [56] = { "CA", C_NA },
    [57] = { "CN", C_AS }, [58] = { "CR", C_NA }, [59] = { "EG", C_AF }, [60] = { "MX", C_NA },
    [61] = { "GE", C_EU }, [62] = { "NZ", C_OC }, [63] = { "GI", C_EU }, [64] = { "PY", C_SA },
    [65] = { "PE", C_SA }, [66] = { "SR", C_SA }, [67] = { "TW", C_AS }, [68] = { "GT", C_NA },
    [69] = { "ZA", C_AF }, [70] = { "HN", C_NA }, [71] = { "UY", C_SA }, [73] = { "US", C_NA },
    [74] = { "IR", C_AS }, [75] = { "IN", C_AS }, [76] = { "BY", C_EU }, [77] = { "VE", C_SA },
    [78] = { "SK", C_EU }, [79] = { "GH", C_AF }, [86] = { "KZ", C_EU }, [87] = { "KR", C_AS },
    [88] = { "XK", C_EU }, [89] = { "SA", C_AS }, [90] = { "LI", C_EU }, [91] = { "MA", C_AF },
    [92] = { "MD", C_EU }, [93] = { "MK", C_EU }, [94] = { "ME", C_EU }, [95] = { "PA", C_NA },
    [96] = { "QA", C_AS }, [97] = { "TN", C_AF }, [98] = { "AE", C_AS },
};

#define COMPS  96                       /* more than 40 seasons' clubs and countries bring together */
#define LINES  (COMPS + CAREER_MAX_SEASONS * 6)

typedef struct Won {
    char    name[40];
    uint8_t cell;                       /* the country's number, or C_EU .. C_WORLD */
    uint8_t n;
    uint8_t season[CAREER_MAX_SEASONS];
} Won;

typedef struct Line { uint8_t comp, first, count, head, cell; } Line;    /* (a row's line: its seasons first..; cell: the first of its cell) */

static Won     s_won[COMPS];
static Line    s_line[LINES];
static int32_t s_n, s_lines, s_top, s_perLine, s_nameRight, s_yearsX, s_yearW, s_gap, s_total, s_loaded;
static uint8_t s_cups[10], s_ballons;   /* (the Ballon d'Or: drawn by hand, no sprite) */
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

enum { CENTRED = 0, LEFT = 0x8000, RIGHT = 0x4000, BIG = 0x10, WHITE = 2, GREY = 1, DARK = 7, YELLOW = 15 };

/* The micro font (micro_font.h), white; no shadow: it would fill the pixel between the figures. */
static int32_t micro_glyph(char c)
{
    for (uint32_t i = 0; i < sizeof k_microFontGlyphs / sizeof k_microFontGlyphs[0]; i++)
        if (k_microFontGlyphs[i].code == (uint8_t)c)
            return (int32_t)i;
    return -1;
}

static int32_t micro_width(const char *t)
{
    int32_t w = 0;
    for (; *t; t++) {
        const int32_t g = micro_glyph(*t);
        if (g >= 0)
            w += k_microFontGlyphs[g].width + MICRO_FONT_GAP;
    }
    return w;
}

static void draw_micro(int32_t x, int32_t y, const char *t)
{
    extern volatile uintptr_t _frontbufferBasePtr;
    extern int _menu_draw_x_offset;
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr + _menu_draw_x_offset;
    for (; *t; t++) {
        const int32_t g = micro_glyph(*t);
        if (g < 0)
            continue;
        for (int32_t j = 0; j < MICRO_FONT_HEIGHT; j++)
            for (int32_t i = 0; i < k_microFontGlyphs[g].width; i++)
                if (k_microFontRows[j][k_microFontGlyphs[g].x + i] == '2')
                    fb[(size_t)(y + j) * FRONTBUFFER_ROW_STRIDE_BYTES + (size_t)(x + i)] = WHITE;
        x += k_microFontGlyphs[g].width + MICRO_FONT_GAP;
    }
}

static void season_text(char out[6], int32_t season)
{
    const uint32_t y = (uint32_t)(World_FirstYear() + season);
    snprintf(out, 6, "%02u/%02u", (unsigned)(y % 100), (unsigned)((y + 1) % 100));
}

static void won(const char *name, uint8_t cell, int32_t season)
{
    int32_t i = 0;
    while (i < s_n && !(s_won[i].cell == cell && strncmp(s_won[i].name, name, sizeof s_won[i].name - 1) == 0))
        i++;
    if (i == s_n) {
        if (s_n == COMPS)
            return;
        memset(&s_won[i], 0, sizeof s_won[i]);
        snprintf(s_won[i].name, sizeof s_won[i].name, "%s", name);
        s_won[i].cell = cell;
        s_n++;
    }
    if (s_won[i].n < CAREER_MAX_SEASONS)
        s_won[i].season[s_won[i].n++] = (uint8_t)season;
    s_total++;
}

/* A cup between countries by its name: whose; 0 for any other. */
static uint8_t named_continent(const char *name)
{
    static const struct { const char *part; uint8_t c; } k[] = {
        { "WORLD", C_WORLD }, { "INTERCONTINENTAL", C_WORLD }, { "UEFA", C_EU }, { "EURO", C_EU },
        { "LIBERTADORES", C_SA }, { "SUDAMERICANA", C_SA }, { "COPA AMERICA", C_SA }, { "CONCACAF", C_NA },
        { "GOLD CUP", C_NA }, { "CAF ", C_AF }, { "AFRICA", C_AF }, { "AFC ", C_AS }, { "ASIA", C_AS },
        { "OFC ", C_OC }, { "OCEANIA", C_OC },
    };
    if (strstr(name, "SOUTH AFRICA"))       /* (a country's cup, not the continent's) */
        return 0;
    for (uint32_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (strstr(name, k[i].part))
            return k[i].c;
    return 0;
}

/* ... else by where the club plays. */
static uint8_t continent_of(const char *name, uint8_t file)
{
    static const uint8_t k_national[6] = { C_EU, C_AF, C_SA, C_NA, C_AS, C_OC };    /* (team files 80-85) */
    const uint8_t named = named_continent(name);
    if (named)
        return named;
    if (file >= 80 && file <= 85)
        return k_national[file - 80];
    const uint8_t c = World_FileCountry(file);
    return c < sizeof k_country / sizeof k_country[0] && k_country[c].iso2 ? k_country[c].continent : C_WORLD;
}

/* A cell's flag on the lobby's sheet; -1 none. */
static int32_t cell_flag(uint8_t cell)
{
    extern int32_t OnlineMenus_CountryFlag(const char *iso2);
    static const char *const k_codes[7] = { "EU", "X-AF", "X-SA", "X-NA", "X-AS", "X-OC", "X-WORLD" };
    const char *code = cell >= C_EU && cell <= C_WORLD ? k_codes[cell - C_EU]
                     : cell < sizeof k_country / sizeof k_country[0] ? k_country[cell].iso2 : NULL;
    return code ? OnlineMenus_CountryFlag(code) : -1;
}

/* The lines from `from` that fit, *end past the last; where they end. */
static int32_t fit(int32_t from, int32_t *end)
{
    int32_t y = Y_LIST, l = from;
    for (; l < s_lines; l++) {
        const int32_t top = l == from || s_line[l].cell;
        const int32_t h = H_LINE + (top ? 2 * H_PAD + (l > from ? s_gap : 0) : 0);
        if (y + h > Y_END)
            break;
        y += h;
    }
    if (end)
        *end = l;
    return y;
}

static int32_t all_fit(int32_t from)
{
    int32_t end;
    fit(from, &end);
    return end == s_lines;
}

static void load(void)
{
    uint16_t clubs[CAREER_MAX_SEASONS];
    int32_t nClubs = 0, nNations = 0, seasons = 0, widest = 0;
    char buf[64];
    uint8_t order[COMPS];
    s_n = s_total = s_lines = s_top = 0;
    memset(s_cups, 0, sizeof s_cups);
    s_ballons = 0;
    for (int32_t s = 0; s <= (int32_t)_currentSeasonShowing && s < CAREER_MAX_SEASONS; s++) {
        const SeasonInformations *si = &_seasonInformationsArray[s];
        const uint8_t file = (uint8_t)(si->clubNo >> 8);
        const int32_t national = file >= 80 && file <= 85;
        const uint8_t country = World_FileCountry(file);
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
            const int32_t own = !national && (sc == 1 || (sc != 2 && !named_continent(name) && (i < 3 || WorldPlayoff_IsTitleLine(country, name))));
            won(name, own ? country : continent_of(name, file), s);
        }
        const int32_t n = ManagementRecord_Trophies(si, cups);
        for (int32_t i = 0; i < n; i++)
            s_cups[cups[i] < 10 ? cups[i] : 9]++;
        /* The Ballon d'Or won with the career's player (the owner, 2026-12-23): a competition of the
         * UEFA's cell, as the record has it (ballon_dor.c) */
        if (Bdo_RecordWon(s)) {
            won("BALLON D'OR", C_EU, s);
            s_ballons++;
        }
    }
    /* the columns: the names as wide as the widest, the seasons in what is left */
    for (int32_t i = 0; i < s_n; i++) {
        const int32_t w = width(s_won[i].name);
        if (w > widest)
            widest = w;
    }
    s_yearW = 0;
    for (int32_t s = 0; s <= (int32_t)_currentSeasonShowing && s < CAREER_MAX_SEASONS; s++) {
        season_text(buf, s);
        const int32_t w = micro_width(buf);
        if (w > s_yearW)
            s_yearW = w;
    }
    s_yearW += W_AFTER;
    s_nameRight = X_LEFT + widest > 138 ? X_LEFT + widest : 138;
    s_yearsX = s_nameRight + W_NUMBER;
    s_perLine = (X_RIGHT - s_yearsX + W_AFTER) / s_yearW;
    if (s_perLine < 1)
        s_perLine = 1;
    for (int32_t i = 0, n = 0; i < s_n; i++) {      /* (a cell's competitions together, where its first is) */
        int32_t first = 1;
        for (int32_t k = 0; k < i; k++)
            first &= s_won[k].cell != s_won[i].cell;
        for (int32_t k = i; first && k < s_n; k++)
            if (s_won[k].cell == s_won[i].cell)
                order[n++] = (uint8_t)k;
    }
    for (int32_t o = 0; o < s_n; o++) {
        const int32_t i = order[o], newCell = !o || s_won[order[o - 1]].cell != s_won[i].cell;
        for (int32_t k = 0; k < s_won[i].n && s_lines < LINES; k += s_perLine, s_lines++) {
            const int32_t left = s_won[i].n - k;
            s_line[s_lines] = (Line){ (uint8_t)i, (uint8_t)k, (uint8_t)(left < s_perLine ? left : s_perLine), k == 0,
                                      (uint8_t)(k == 0 && newCell) };
        }
    }
    s_gap = H_GAP_FEW;                  /* (a short list is spread) */
    if (!all_fit(0))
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


/* The confederations' signs at SWOS's size (Playa's choice, 2026-12-19, for the cells of the cups
 * between countries), drawn by hand in the game's pixels; a letter its colour (k_ink). CONCACAF's
 * has none: the lobby's ring flag. In C_EU's order. */
typedef struct Sign { uint8_t w, h; const char *row[18]; } Sign;
static const Sign k_sign[7] = {
    { 11, 11, { "...sssss...", ".ssrrrrrss.", ".srrwwwrrs.", "srrwbbbwrrs", "srwbwwbbwrs", "srwbbwwwwrs", "srwcwwbcwrs", "srrwcccwrrs", ".srrwwwrrs.", ".ssrrrrrss.", "...sssss..." } },   /* UEFA */
    { 11, 11, { "...ggggg...", ".ggygygygg.", ".gywwwwwyg.", "ggwyyyyywgg", "gywaaaaywyg", "ggwaaaaawgg", "gywyyaaywyg", "ggwoyaaowgg", ".gywoaowyg.", ".ggywwwygg.", "...ggggg..." } },   /* CAF */
    { 11, 11, { "...dlllL...", ".dkkkkkkkL.", ".kdwwdddlk.", "dkdwwwwdlkL", "dkddwwwwdkl", "dkddwwwddkd", "kdkdwwddkdk", ".dkddwddkd.", ".ddkdwdkdd.", "..ddkdkdd..", "....ddd...." } },   /* CONMEBOL */
    { 0, 0, { NULL } },
    { 17, 9, { ".wwwwwwwwwwwwwww.", "wwwwwwwwwwwwwwwww", "wwwnnnwnnnwnnnwww", "wwwnwnwnwwwnwwwww", "wwwnnnwnnwwnwwwww", "wwwtwnwnwwwnwwwww", "wwwtwnwnwwwnnnwww", "wwwwwwwwwwwwwwwww", ".wwwwwwwwwwwwwww." } },   /* AFC */
    { 17, 9, { ".wwwwwwwwwwwwwww.", "wwwnwwwwwwwwwwwww", "wwngwnnnwnnnwnnnw", "wngwwnwnwnwwwnwww", "wngwwnwnwnnwwnwww", "wnywwnwnwnwwwnwww", "wwnywnnnwnwwwnnnw", "wwwnwwwwwwwwwwwww", ".wwwwwwwwwwwwwww." } },   /* OFC */
    { 17, 9, { ".wwwwwwwwwwwwwww.", "wwwwwwwwwwwwwwwww", "wwfffwfwfffwfffww", "wwfwwwfwfwwwfwfww", "wwffwwfwffwwfffww", "wwfwwwfwfwwwfwfww", "wwfwwwfwfwwwfwfww", "wwwwwwwwwwwwwwwww", ".wwwwwwwwwwwwwww." } },   /* FIFA */
};
static const struct { char c; uint8_t r, g, b; } k_ink[] = {
    { 's', 200, 200, 205 }, { 'r', 225, 40, 40 }, { 'w', 255, 255, 255 }, { 'b', 35, 50, 125 }, { 'c', 50, 165, 220 },
    { 'd', 0, 94, 168 }, { 'l', 80, 150, 210 }, { 'L', 140, 185, 230 }, { 'k', 10, 15, 40 }, { 'g', 10, 145, 65 },
    { 'y', 250, 215, 40 }, { 'a', 0, 95, 45 }, { 'o', 240, 150, 30 }, { 'f', 0, 90, 170 }, { 'n', 30, 40, 110 },
    { 't', 180, 155, 115 },
};

static void draw_sign(const Sign *s, int32_t x, int32_t y)
{
    extern volatile uintptr_t _frontbufferBasePtr;
    extern int _menu_draw_x_offset;
    extern uint8_t Platform_NearestColour(uint8_t r, uint8_t g, uint8_t b);
    uint8_t colour[128] = { 0 };
    for (uint32_t i = 0; i < sizeof k_ink / sizeof k_ink[0]; i++)
        colour[(uint8_t)k_ink[i].c] = Platform_NearestColour(k_ink[i].r, k_ink[i].g, k_ink[i].b);
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr + _menu_draw_x_offset + x;
    for (int32_t j = 0; j < s->h; j++)
        for (int32_t i = 0; i < s->w; i++)
            if (s->row[j][i] != '.')
                fb[(size_t)(y + j) * FRONTBUFFER_ROW_STRIDE_BYTES + (size_t)i] = colour[(uint8_t)s->row[j][i]];
}

/* FIFA's sign (the Golden Boot's announcement: ballon_dor.c), its top left at x, y (17 x 9). */
void TrophyRoom_DrawFifaSign(int32_t x, int32_t y)
{
    draw_sign(&k_sign[C_WORLD - C_EU], x, y);
}

/* UEFA's sign (the Ballon d'Or's announcement), its top left at x, y (11 x 11). */
void TrophyRoom_DrawUefaSign(int32_t x, int32_t y)
{
    draw_sign(&k_sign[0], x, y);
}

/* France Football's mark, drawn small for the Ballon d'Or's announcement after the owner's picture
 * (2026-12-29): a red box, a small "FRANCE" in capitals over a big bold "football" in lowercase, white.
 * 'r' the box, 'w' the letters. 46 x 14, its top left at x, y. */
static const Sign k_franceFootball = { 46, 14, {
    "rrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrr",
    "rrrrwwwrwwwrwwrrrwrrwrwrrwwrwwwrrrrrrrrwwrwwrr",
    "rrrwwrrrwrrrwrwrwrwrwwwrwrrrwrrrrrrrrrrwwrwwrr",
    "rrrwwrrrwwrrwwrrwwwrwwwrwrrrwwrrrrrrrrrwwrwwrr",
    "rrrwwrrrwrrrwrwrwrwrwrwrwrrrwrrrrrrrrrrwwrwwrr",
    "rrrwwrrrwrrrwrwrwrwrwrwrrwwrwwwrrrrrrrrwwrwwrr",
    "rrrwwrrrrrrrrrrrrrrrrwwrrwwrrrrrrrrrrrrwwrwwrr",
    "rrwwwwrrrwwwrrrwwwrrwwwwrwwwwwrrrwwwwrrwwrwwrr",
    "rrrwwrrrwwrwwrwwrwwrrwwrrwwrrwwrrrrrwwrwwrwwrr",
    "rrrwwrrrwwrwwrwwrwwrrwwrrwwrrwwrrwwwwwrwwrwwrr",
    "rrrwwrrrwwrwwrwwrwwrrwwrrwwrrwwrwwrrwwrwwrwwrr",
    "rrrwwrrrwwrwwrwwrwwrrwwrrwwrrwwrwwrrwwrwwrwwrr",
    "rrrwwrrrrwwwrrrwwwrrrrwwrwwwwwrrrwwwwwrwwrwwrr",
    "rrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrrr",
} };

void TrophyRoom_DrawFranceFootballSign(int32_t x, int32_t y)
{
    /* (in the menus' own red and white, colours 10 and 2 -- the nearest to the logo's red was a dull
     *  crimson; the menu's coordinates, as FillRectangle takes them) */
    extern void FillRectangle(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
    const Sign *s = &k_franceFootball;
    for (int32_t j = 0; j < s->h; j++)
        for (int32_t i = 0; i < s->w; i++)
            if (s->row[j][i] != '.')
                FillRectangle((uint16_t)(x + i), (uint16_t)(y + j), 1, 1, s->row[j][i] == 'w' ? 2 : 10);
}

static void draw_cell(int32_t x, int32_t y, int32_t w, int32_t h)
{
    MenuEntry e = *entry_at(TR_cell);
    e.x = (int16_t)(e.x + x);
    e.y = (int16_t)(e.y + y);
    e.dwWidth = (uint16_t)w;
    e.dwHeight = (uint16_t)h;
    e.isInvisible = 0;
    DrawMultipleItems(1, &e);
}

/* (the list entry: everything but the header, EXIT and the arrows) */
static void trophyRoomMenu_list(MenuEntry *self)
{
    static const uint8_t k_order[10] = { 0, 2, 3, 1, 4, 5, 6, 7, 8, 9 };    /* (_trophySprites, best first) */
    char buf[64];
    int32_t kinds = 0;
    (void)self;
    for (int32_t i = 0; i < 10; i++)
        kinds += s_cups[i] != 0;
    kinds += s_ballons != 0;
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
        snprintf(buf, sizeof buf, "%d", (int)s_cups[c]);
        draw_text(x - 15, Y_TIMES, 30, buf, CENTRED | YELLOW);
        x += step;
    }
    if (s_ballons) {                    /* (the last: a player's award, after the clubs' cups) */
        const MenuEntry *cup = entry_at(TR_cup);
        Bdo_DrawSmallBall(cup->x + x, cup->y + Y_CUPS);
        snprintf(buf, sizeof buf, "%d", (int)s_ballons);
        draw_text(x - 15, Y_TIMES, 30, buf, CENTRED | YELLOW);
    }
    if (s_total)
        snprintf(buf, sizeof buf, "%d TROPH%s", (int)s_total, s_total == 1 ? "Y" : "IES");
    else
        snprintf(buf, sizeof buf, "NO TROPHIES YET");
    draw_text(0, Y_TOTAL, 304, buf, CENTRED | BIG | WHITE);
    draw_text(0, Y_SUB, 304, s_sub, CENTRED | DARK);
    extern void OnlineMenus_DrawFlag(int32_t flag, int32_t x, int32_t y);
    const MenuEntry *origin = entry_at(TR_text);
    int32_t y = Y_LIST, end;
    fit(s_top, &end);
    for (int32_t l = s_top; l < end; ) {
        int32_t last = l + 1;           /* (what of the cell is on the screen) */
        while (last < end && !s_line[last].cell)
            last++;
        const int32_t h = (last - l) * H_LINE + 2 * H_PAD;
        const uint8_t whose = s_won[s_line[l].comp].cell;
        const Sign *sign = whose >= C_EU && whose <= C_WORLD && k_sign[whose - C_EU].w ? &k_sign[whose - C_EU] : NULL;
        const int32_t flag = sign ? -1 : cell_flag(whose);
        draw_cell(X_FLAG, y, W_FLAG, h);
        draw_cell(X_CELL, y, X_RIGHT - X_CELL, h);
        if (sign)
            draw_sign(sign, origin->x + X_FLAG + (W_FLAG - sign->w + 1) / 2, origin->y + y + (h - sign->h) / 2);
        if (flag >= 0)
            OnlineMenus_DrawFlag(flag, origin->x + X_FLAG + (W_FLAG - 12) / 2, origin->y + y + (h - 8) / 2);
        for (int32_t ty = y + H_PAD + 1; l < last; l++, ty += H_LINE) {
            const Line *ln = &s_line[l];
            const Won *w = &s_won[ln->comp];
            if (ln->head || l == s_top) {   /* (scrolled into a row: its name again) */
                draw_text(X_LEFT, ty, s_nameRight - X_LEFT, w->name, RIGHT | WHITE);
                snprintf(buf, sizeof buf, "%d", (int)w->n);
                draw_text(s_nameRight, ty, W_NUMBER, buf, CENTRED | WHITE);
            }
            for (int32_t k = 0; k < ln->count; k++) {
                season_text(buf, w->season[ln->first + k]);
                draw_micro(origin->x + s_yearsX + k * s_yearW, origin->y + ty, buf);
            }
        }
        y += h + s_gap;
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
    entry_at(TR_scrollUp)->isInvisible = entry_at(TR_scrollDown)->isInvisible = all_fit(0);
    entry_at(TR_list)->isInvisible = 0; /* (its before_draw draws: an invisible entry's never runs) */
}

static void scroll(int32_t lines)
{
    for (; lines > 0 && !all_fit(s_top); lines--)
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
