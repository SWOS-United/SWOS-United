/*
 * preset_worlds.c -- PRESET COMPETITION's first screen (SWOS United, Playa 2026-12-02): which presets.
 *
 *   CLASSIC               96/97's preset competitions -- the World Cup, the continents, each
 *                         country's leagues and cups, the European cups -- in a season the player
 *                         chooses (openswos/presetYearsMenu: the seasons of CLASSIC CAREER's SEASON
 *                         START, columns of 7, 8, 8, 8, src/career_seasons.c)
 *   WORLD 26/27           World 2026-27's competitions, standalone: its continents, each country's
 *                         leagues and cups (src/teams.c SelectTeamsFinalMenu, PresetWorlds_WorldList)
 *   HISTORIC TOURNAMENTS  the mods' competitions (src/mod_comps.c), the row that was above WORLD CUP
 *
 * The world and season chosen are switched to at once (src/world_switch.c, WorldSwitch_To: no
 * restart; PresetCompetitionMenu asked about a contest that was on first), then the game's own preset
 * list opens in them. ABORT on that list comes back here. openswos/presetWorldsMenu,
 * openswos/presetYearsMenu (JSON-only, docs/MENUS.md section 10). SDL builds with the worlds; the
 * Amiga keeps the original screen (its world is its drawer's).
 */
#include "game_types.h"
#include "world.h"

#if defined(SWOS_SDL_BUILD) && SWOS_WORLDS

#include "menu_load_json.h"
#include "world_cups.h"
#include "league_phase.h"
#include "competition_data.h"
#include "comp_identity.h"
#include "swos_settings.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "teams.h"          /* Name_*: names without spaces at either end */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

extern void SetExitMenuFlag(void);
extern volatile uint16_t _currentKey;
extern uint8_t _currentMenu[];

#include "career_seasons.h"
extern int32_t     CareerSeasons_World2627Installed(void);
extern int32_t     WorldSwitch_To(const char *world, const char *season);
extern const char *ModComps_RowLabel(void);     /* (src/mod_comps.c) */
extern int32_t     ModComps_Choose(void);

static MenuEntry *at(int32_t i) { return CalcMenuEntryAddress((uint16_t)i); }

static void nav4(int32_t i, int32_t left, int32_t right, int32_t up, int32_t down)
{
    MenuEntry *e = at(i);
    e->leftEntry = (int8_t)left;
    e->rightEntry = (int8_t)right;
    e->upEntry = (int8_t)up;
    e->downEntry = (int8_t)down;
    e->directionLeft = e->directionRight = e->directionUp = e->directionDown = -1;
}

static void flush_keys(void)
{
    do
        GetKey();
    while (_currentKey != 0);
}

/* The world or season, now (a few seconds). The key that chose it is released during them: that
 * release, and anything pressed meanwhile, is not the preset list's -- it took the list's first row
 * (EUROPE) at once. */
static void switch_to(const char *world, const char *season)
{
    extern void InputSDL_ClearKeyState(void);
    extern uint16_t _fireResetFlag;
    WorldSwitch_To(world, season);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_KEYDOWN, SDL_TEXTINPUT);
    SDL_FlushEvents(SDL_MOUSEMOTION, SDL_MOUSEWHEEL);
    SDL_FlushEvents(SDL_JOYAXISMOTION, SDL_CONTROLLERDEVICEREMAPPED);
    InputSDL_ClearKeyState();
    _fireResetFlag = 1;
    flush_keys();
}

/* ---- the world and season PRESET COMPETITION was entered in ----
 *
 * A choice switches the world (and season) at once, and WorldSwitch_To saves it in SWOS.ini. Left
 * without a preset started -- ABORT here, or HISTORIC TOURNAMENTS, whose competitions ran in the
 * player's own world before this screen -- the game goes back to the world and season it was entered
 * in, SWOS.ini too (Playa, 2026-12-03: a look at CLASSIC 1990/91 had made FRIENDLY, CLASSIC CAREER
 * and the next start 1990/91's). A preset started keeps its world: its CONTINUE needs it. */
extern PlatformInitOptions *g_arcadeOpts;
extern const char *g_arcadeIniPath;
static char    s_entryWorld[sizeof ((PlatformInitOptions *)0)->world];
static char    s_entrySeason[sizeof ((PlatformInitOptions *)0)->season];  /* (SWOS.ini's) */
static char    s_entryRunning[sizeof ((PlatformInitOptions *)0)->season]; /* (the one played) */
static int32_t s_entryKept;

void PresetWorlds_RememberWorld(void)
{
    s_entryKept = 0;
    if (!g_arcadeOpts)
        return;
    snprintf(s_entryWorld, sizeof s_entryWorld, "%s", World_Tag());
    snprintf(s_entrySeason, sizeof s_entrySeason, "%s", g_arcadeOpts->season);
    snprintf(s_entryRunning, sizeof s_entryRunning, "%s", CareerSeasons_RunningSlug());
    s_entryKept = 1;
}

static void switch_to(const char *world, const char *season);

void PresetWorlds_RestoreWorld(void)
{
    if (!s_entryKept || !g_arcadeOpts)
        return;
    const int32_t classic = World_FromTag(s_entryWorld) == (int32_t)WORLD_9697;
    switch_to(s_entryWorld, classic ? s_entryRunning : NULL);
    if (strcmp(g_arcadeOpts->season, s_entrySeason) != 0) {    /* (the season SEASON START offers) */
        snprintf(g_arcadeOpts->season, sizeof g_arcadeOpts->season, "%s", s_entrySeason);
        if (g_arcadeIniPath)
            Settings_Save(g_arcadeOpts, g_arcadeIniPath);
    }
}

/* ---- the first screen: CLASSIC, WORLD 26/27, HISTORIC TOURNAMENTS ---------------------------- */

enum { W_header, W_classic, W_world, W_historic, W_note, W_abort };
enum { kNone, kClassic, kWorld, kHistoric };

static int32_t s_choice;
static int32_t s_last = W_classic;      /* (the row the cursor comes back to) */
static int32_t s_worldList;             /* the preset list is World 2026-27's */
static int32_t s_inList;                /* the preset list was opened from here */
static int32_t s_noWorldCup;            /* CLASSIC's year has no WORLD CUP preset */
static int8_t  s_libState;              /* the 2026 Libertadores: 0 not looked for (this visit), 1 found, -1 a club missing */

static void worlds_note(void)
{
    static const char *const kNote[] = {
        [W_classic] = "THE ORIGINAL PRESET COMPETITIONS, IN THE SEASON YOU CHOOSE",
        [W_world] = "THE LEAGUES AND CUPS OF WORLD 2026-27",
        [W_historic] = "FAMOUS TOURNAMENTS OF THE PAST",
    };
    const Menu *menu = (const Menu *)_currentMenu;
    const char *text = "BACK TO THE MAIN MENU";
    for (int32_t i = W_classic; i <= W_historic; i++)
        if (menu->selectedEntry == at(i))
            text = kNote[i];
    at(W_note)->fg = (uintptr_t)text;
}

static void presetWorldsMenu_OnInit(void)
{
    const int32_t historic = ModComps_RowLabel() != NULL;
    at(W_historic)->isInvisible = (uint16_t)!historic;
    if (historic)
        at(W_historic)->fg = (uintptr_t)ModComps_RowLabel();
    nav4(W_classic, -1, -1, -1, W_world);
    nav4(W_world, -1, -1, W_classic, historic ? W_historic : W_abort);
    nav4(W_historic, -1, -1, W_world, W_abort);
    nav4(W_abort, -1, -1, historic ? W_historic : W_world, -1);
    SetCurrentEntry((uint16_t)(s_last == W_historic && !historic ? W_classic : s_last));
    worlds_note();
}

static void presetWorldsMenu_OnDraw(void) { worlds_note(); }

static void pick_world(int32_t choice, int32_t row)
{
    s_choice = choice;
    s_last = row;
    SetExitMenuFlag();
}
static void presetWorldsMenu_classic_OnSelect(void)  { pick_world(kClassic, W_classic); }
static void presetWorldsMenu_world_OnSelect(void)    { pick_world(kWorld, W_world); }
static void presetWorldsMenu_historic_OnSelect(void) { pick_world(kHistoric, W_historic); }
static void presetWorldsMenu_abort_OnSelect(void)    { s_choice = kNone; SetExitMenuFlag(); }

/* ---- CLASSIC's seasons: 4 columns of 9 -------------------------------------------------- */

/* (four columns of 9, 2026-12-14: 33 seasons once the doubles went -- they did not fit the 31 of
 *  7, 8, 8, 8, and the rest were left out; Playa: all on one screen. The JSON places them the same.) */
enum { kCols = 4, kYears = 36, Y_header = 0, Y_subTitle, Y_row0, Y_abort = Y_row0 + kYears };
static const int32_t kColSize[kCols] = { 9, 9, 9, 9 };

/* Seasons left out of PRESET COMPETITION (they stay in SEASON START), Playa 2026-12-02:
 * 2020/21 WINTER, 1996/97 REVISED, 1997/98 REVISED, 2006/07 SYNC, 2019/20 WINTER,
 * 2020/21 TARAJI, 2021/22 RESERVES; and 1996/97 XBLA (Playa, 2026-12-14). */
static const char *const kLeftOut[] = {
    "td-2020-21-swos-2020-wint-958ed", "td-1996-97-revised-some-l-b4f87",
    "td-1997-98-revised-team-updates", "td-2006-07-synchronated-u-8f133",
    "td-2019-20-swos-2020-wint-ce8c5", "td-2020-21-swos-taraji-s-20-21",
    "td-2021-22-european-reser-561c6", "orig-xbla",
};

static int32_t s_year[kYears];          /* each button's season (an index of CareerSeasons_*) */
static char    s_yearLabel[kYears][24]; /* its label, as short as a column takes */
static int32_t s_years;
static int32_t s_yearPicked;            /* -1: EXIT */

static void years_list(void)
{
    s_years = 0;
    for (int32_t i = 0; i < CareerSeasons_Count(); i++) {
        int32_t out = CareerSeasons_Group(i) == CAREER_SEASON_DLC;   /* (the game's own seasons only) */
        for (uint32_t k = 0; k < sizeof kLeftOut / sizeof kLeftOut[0]; k++)
            out |= strcmp(CareerSeasons_Slug(i), kLeftOut[k]) == 0;
        /* (a season of seasons/ that is one of SWOS's own releases in originals/ -- the same years
         *  and version, its sort key: 1994/95 V0.9, V1.0, V1.1, 1995/96 -- shown once, the original:
         *  both were listed, Playa 2026-12-14) */
        if (!out && CareerSeasons_Group(i) == CAREER_SEASON_SEASON)
            for (int32_t o = 0; o < CareerSeasons_Count() && !out; o++)
                out = CareerSeasons_Group(o) == CAREER_SEASON_ORIGINAL &&
                      strcmp(CareerSeasons_Sort(o), CareerSeasons_Sort(i)) == 0;
        if (out)
            continue;
        if (s_years == kYears) {
            fprintf(stderr, "[presets] more than %d seasons: %s and after left out of CLASSIC\n", kYears,
                    CareerSeasons_Title(i));
            break;
        }
        s_year[s_years++] = i;
    }
    /* in the seasons' order, 96/97's own among them (SEASON START has it first) */
    for (int32_t a = 1; a < s_years; a++)
        for (int32_t b = a; b > 0 && strcmp(CareerSeasons_Sort(s_year[b - 1]), CareerSeasons_Sort(s_year[b])) > 0; b--) {
            const int32_t t = s_year[b];
            s_year[b] = s_year[b - 1];
            s_year[b - 1] = t;
        }
    /* a column is 76 pixels: "1995/96 EURO 96" -> "1995/96 EURO" */
    static const char *const kShort[][2] = { { " EURO 96", " EURO" } };
    for (int32_t r = 0; r < s_years; r++) {
        char *l = s_yearLabel[r];
        snprintf(l, sizeof s_yearLabel[0], "%s", CareerSeasons_Title(s_year[r]));
        for (uint32_t k = 0; k < sizeof kShort / sizeof kShort[0]; k++) {
            char *at = strstr(l, kShort[k][0]);
            if (at && at[strlen(kShort[k][0])] == '\0')
                snprintf(at, sizeof s_yearLabel[0] - (size_t)(at - l), "%s", kShort[k][1]);
        }
    }
}

/* Button i's column and row; -1 when the grid has no button there. */
static void year_cell(int32_t i, int32_t *col, int32_t *row)
{
    int32_t c = 0;
    while (c < kCols - 1 && i >= kColSize[c])
        i -= kColSize[c++];
    *col = c;
    *row = i;
}

static int32_t year_at(int32_t col, int32_t row)
{
    int32_t i = 0;
    if (col < 0 || col >= kCols || row < 0)
        return -1;
    for (int32_t c = 0; c < col; c++)
        i += kColSize[c];
    if (row >= kColSize[col])
        row = kColSize[col] - 1;            /* (into a shorter column: its last button) */
    i += row;
    return i < s_years ? Y_row0 + i : -1;
}

static void presetYearsMenu_OnInit(void)
{
    const int32_t n = s_years;
    const int32_t running = CareerSeasons_Running();
    int32_t current = n ? Y_row0 : Y_abort;
    at(Y_header)->fg = (uintptr_t)"CHOOSE PRESET COMPETITION - CLASSIC";
    at(Y_subTitle)->fg = (uintptr_t)"CHOOSE A SEASON";
    for (int32_t i = 0; i < kYears; i++) {
        int32_t col, row, down;
        at(Y_row0 + i)->isInvisible = (uint16_t)(i >= n);
        if (i >= n)
            continue;
        year_cell(i, &col, &row);
        at(Y_row0 + i)->fg = (uintptr_t)s_yearLabel[i];
        down = row + 1 < kColSize[col] ? year_at(col, row + 1) : -1;
        nav4(Y_row0 + i, year_at(col - 1, row), year_at(col + 1, row),
             row ? year_at(col, row - 1) : -1, down >= 0 ? down : Y_abort);
        if (s_year[i] == running)
            current = Y_row0 + i;
    }
    {
        const int32_t up = year_at(1, kColSize[1] - 1);      /* column B's last */
        nav4(Y_abort, -1, -1, up >= 0 ? up : n ? Y_row0 + n - 1 : -1, -1);
    }
    SetCurrentEntry((uint16_t)current);
}

static void year_pick(int32_t i)
{
    if (i < s_years) {
        s_yearPicked = s_year[i];
        SetExitMenuFlag();
    }
}

#define Y_ROW(n) static void presetYearsMenu_row##n##_OnSelect(void) { year_pick(n); }
Y_ROW(0) Y_ROW(1) Y_ROW(2) Y_ROW(3) Y_ROW(4) Y_ROW(5) Y_ROW(6) Y_ROW(7) Y_ROW(8) Y_ROW(9)
Y_ROW(10) Y_ROW(11) Y_ROW(12) Y_ROW(13) Y_ROW(14) Y_ROW(15) Y_ROW(16) Y_ROW(17) Y_ROW(18) Y_ROW(19)
Y_ROW(20) Y_ROW(21) Y_ROW(22) Y_ROW(23) Y_ROW(24) Y_ROW(25) Y_ROW(26) Y_ROW(27) Y_ROW(28) Y_ROW(29)
Y_ROW(30) Y_ROW(31) Y_ROW(32) Y_ROW(33) Y_ROW(34) Y_ROW(35)
#undef Y_ROW
static void presetYearsMenu_abort_OnSelect(void) { s_yearPicked = -1; SetExitMenuFlag(); }

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
#define Y_H(n) HANDLER(presetYearsMenu_row##n##_OnSelect),
static const MenuSymbol k_handlers[] = {
    HANDLER(presetWorldsMenu_OnInit), HANDLER(presetWorldsMenu_OnDraw),
    HANDLER(presetWorldsMenu_classic_OnSelect), HANDLER(presetWorldsMenu_world_OnSelect),
    HANDLER(presetWorldsMenu_historic_OnSelect), HANDLER(presetWorldsMenu_abort_OnSelect),
    HANDLER(presetYearsMenu_OnInit),
    Y_H(0) Y_H(1) Y_H(2) Y_H(3) Y_H(4) Y_H(5) Y_H(6) Y_H(7) Y_H(8) Y_H(9)
    Y_H(10) Y_H(11) Y_H(12) Y_H(13) Y_H(14) Y_H(15) Y_H(16) Y_H(17) Y_H(18) Y_H(19)
    Y_H(20) Y_H(21) Y_H(22) Y_H(23) Y_H(24) Y_H(25) Y_H(26) Y_H(27) Y_H(28) Y_H(29)
    Y_H(30) Y_H(31) Y_H(32) Y_H(33) Y_H(34) Y_H(35)
    HANDLER(presetYearsMenu_abort_OnSelect),
};
#undef Y_H
#undef HANDLER

void PresetWorlds_Init(void)
{
    static int32_t registered;
    if (!registered) {
        registered = 1;
        MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    }
}

/* CLASSIC: the season picked (its index), -1 when the player left. */
static int32_t choose_year(void)
{
    years_list();
    s_yearPicked = -1;
    flush_keys();
    uint8_t *menu = MenuJson_Load("openswos/presetYearsMenu");
    if (!menu)
        return -1;
    ShowMenu(menu);
    return s_yearPicked;
}

/* PresetCompetitionMenu (menus.c), before the preset list: 0 -- the list next, in the world (and
 * season) now played; 1 -- HISTORIC TOURNAMENTS was chosen (its competition, if one is to start, is
 * ModComps_TakeReady's); -1 -- ABORT. */
int32_t PresetWorlds_Choose(void)
{
    PresetWorlds_Init();
    s_worldList = s_inList = s_noWorldCup = 0;
    s_libState = 0;
    for (;;) {
        s_choice = kNone;
        flush_keys();
        uint8_t *menu = MenuJson_Load("openswos/presetWorldsMenu");
        if (!menu)
            return 0;                   /* (no screen: the list, as before) */
        ShowMenu(menu);
        switch (s_choice) {
        case kClassic: {
            const int32_t year = choose_year();
            if (year < 0)
                continue;
            switch_to("9697", CareerSeasons_Slug(year));
            s_inList = 1;
            /* WORLD CUP only in the years of the original's World Cup (USA 94's squads): 1994/95
             * to 1996/97 -- not 1990/91 to 1992/93, nor 1997/98 on (Playa, 2026-12-02). By the
             * year the label starts with. */
            {
                const int32_t y = atoi(CareerSeasons_Title(year));
                s_noWorldCup = y < 1994 || y > 1996;
            }
            return 0;
        }
        case kWorld:
            if (!CareerSeasons_World2627Installed())
                continue;
            switch_to("2627", NULL);
            if (World_Current() != WORLD_2627)
                continue;
            s_worldList = s_inList = 1;
            return 0;
        case kHistoric:
            PresetWorlds_RestoreWorld();    /* (in the world PRESET was entered in, as before this screen) */
            ModComps_Choose();
            return 1;
        default:
            return -1;
        }
    }
}

/* The preset list (src/teams.c): World 2026-27's -- its continents, each country's leagues and cups,
 * none of 96/97's world and continental competitions (their clubs are 96/97's team numbers). */
int32_t PresetWorlds_WorldList(void) { return s_worldList && World_Current() == WORLD_2627; }

/* The preset list was opened from this screen: HISTORIC TOURNAMENTS is here, not a row of the list. */
int32_t PresetWorlds_InList(void) { return s_inList; }

/* The preset list closed (PresetCompetitionMenu). */
void PresetWorlds_ListDone(void) { s_worldList = s_inList = s_noWorldCup = 0; }

/* The preset list (src/teams.c) leaves WORLD CUP out: CLASSIC's year is not one of its. */
int32_t PresetWorlds_NoWorldCup(void) { return s_noWorldCup; }

int32_t PresetWorlds_On(void) { return 1; }

/* ---- WORLD 26/27's continental club cups (the preset list's world and continents screens) ----
 *
 * The world screen: UEFA's three league-phase cups (World_LeaguePhaseCups: the Champions League,
 * the Europa League, the Conference League, their first season's 36 clubs) as rows over the
 * continents -- Europe's screen is full of countries. A continent: its own cups' rows over its
 * countries (the 2026 Copa Libertadores as drawn: under the Conference League on the world screen,
 * and over South America's countries). The list the walk reads (src/teams.c SelectTeamsFinalMenu) is made here: these rows,
 * then the original list's countries / continents. */
static uint8_t *libertadores_2026(void);   /* (below) */
static void *s_entries[96];
static int32_t s_ownRows;

void **PresetWorlds_Entries(uint8_t list, void **compList)
{
    int32_t n = 0;
    s_ownRows = 0;
    if (!PresetWorlds_WorldList() || !(list == 254 || (list >= CN_EUROPE && list <= CN_EUROPE + 5)))
        return compList;
    if (list == 254) {
        const uint8_t (*places)[4];
        int32_t count = 0;
        CompetitionLeaguePhase *lp = World_LeaguePhaseCups(&places, &count);
        for (int32_t k = 0; lp && k < 3; k++)
            s_entries[n++] = &lp[k];
    }
    if (list == 254 || list == CN_SOUTH_AMERICA) {     /* (under the Conference League too: Playa) */
        uint8_t *lib = libertadores_2026();
        if (lib)
            s_entries[n++] = lib;
    }
    s_ownRows = n;
    for (void **e = compList; e && (intptr_t)*e != -1 && n < (int32_t)(sizeof s_entries / sizeof s_entries[0]) - 1; e++)
        if ((uintptr_t)*e < 256)
            s_entries[n++] = *e;
    s_entries[n] = (void *)(intptr_t)-1;
    return s_entries;
}

/* A competition is one of the rows PresetWorlds_Entries put in the list. */
int32_t PresetWorlds_Own(const void *comp)
{
    for (int32_t i = 0; i < s_ownRows; i++)
        if (s_entries[i] == comp)
            return 1;
    return 0;
}

/* ---- the 2026 Copa Libertadores (South America's screen) ----
 *
 * Its group stage as it was drawn (CONMEBOL, 2026): eight groups of four, each club in its pot's
 * order (1 to 4), then the round of 16, quarter-finals and semi-finals over two legs and a single
 * final -- the top two of each group go through. The clubs are named as World 2026-27's team files
 * name them and found there by name the first time the screen opens in a visit to WORLD 26/27 (a
 * package's numbering can change; ten files read once, not at each draw): a club not found, no row. A tournament like a state championship's (states.c): a fixed list
 * (seedReorderFlag), no away goals, three points a win. */
typedef struct { uint8_t country; const char *name; } PresetClub;

static const PresetClub kLibertadores2026[32] = {
    /* A */ { CN_BRAZIL, "FLAMENGO" },         { CN_ARGENTINA, "ESTUDIANTES LP" },  { CN_PERU, "CUSCO" },              { CN_COLOMBIA, "IND. MEDELLIN" },
    /* B */ { CN_URUGUAY, "NACIONAL" },        { CN_PERU, "UNIVERSITARIO" },        { CN_CHILE, "COQUIMBO UNIDO" },     { CN_COLOMBIA, "DEP. TOLIMA" },
    /* C */ { CN_BRAZIL, "FLUMINENSE" },       { CN_BOLIVIA, "BOLIVAR" },           { CN_VENEZUELA, "DEPORTIVO GUAIRA" }, { CN_ARGENTINA, "IND. RIVADAVIA" },
    /* D */ { CN_ARGENTINA, "BOCA JUNIORS" },  { CN_BRAZIL, "CRUZEIRO ESPORTE" },   { CN_CHILE, "UNIV. CATOLICA" },     { CN_ECUADOR, "BARCELONA" },
    /* E */ { CN_URUGUAY, "PENAROL" },         { CN_BRAZIL, "CORINTHIANS" },        { CN_COLOMBIA, "IND. SANTA FE" },   { CN_ARGENTINA, "PLATENSE" },
    /* F */ { CN_BRAZIL, "PALMEIRAS" },        { CN_PARAGUAY, "CERRO PORTENO" },    { CN_COLOMBIA, "ATLETICO JUNIOR" }, { CN_PERU, "SPORTING CRISTAL" },
    /* G */ { CN_ECUADOR, "LDU QUITO" },       { CN_ARGENTINA, "LANUS" },           { CN_BOLIVIA, "ALWAYS READY" },     { CN_BRAZIL, "MIRASSOL (SP)" },
    /* H */ { CN_ECUADOR, "INDEPENDIENTE" },   { CN_PARAGUAY, "LIBERTAD" },         { CN_ARGENTINA, "ROSARIO CENTRAL" }, { CN_VENEZUELA, "UCV FC" },
};
static char s_libName[] = "COPA LIBERTADORES 2026", s_libShort[] = "LIBERTADORES";
static CompetitionTournament s_libertadores;

extern int DataJson_LoadTeamFileForCountry(int countryNum, unsigned char *teamFileBuf, int maxTeams);

/* The club's ordinal in its country's file, -1 not there. */
static int32_t club_ordinal(uint8_t country, const char *name)
{
    static uint8_t buf[2 + TEAM_FILE_MAX_TEAMS * sizeof(TeamFileEx)];
    static uint8_t loaded = 0xFF;
    static int32_t count;
    if (loaded != country) {
        count = DataJson_LoadTeamFileForCountry(country, buf, TEAM_FILE_MAX_TEAMS);
        loaded = country;
    }
    const TeamFileEx *t = (const TeamFileEx *)(buf + 2);
    for (int32_t i = 0; i < count; i++)
        if (Name_Is(t[i].team.teamName, sizeof t[i].team.teamName, name))
            return t[i].team.teamOrdinal;
    return -1;
}

/* The tournament, 0 if a club is missing (said once in the log). */
static uint8_t *libertadores_2026(void)
{
    static int32_t said;
    if (World_Current() != WORLD_2627 || s_libState < 0)
        return 0;
    CompetitionTournament *t = &s_libertadores;
    if (s_libState > 0)
        return (uint8_t *)t;
    *t = _euroCup;
    for (int32_t i = 0; i < 32; i++) {
        const int32_t o = club_ordinal(kLibertadores2026[i].country, kLibertadores2026[i].name);
        if (o < 0) {
            if (!said++)
                SWOS_DBG("[presets] COPA LIBERTADORES 2026: %s (file %d) not in the world's teams -- no row\n",
                         kLibertadores2026[i].name, (int)kLibertadores2026[i].country);
            s_libState = -1;
            return 0;
        }
        t->teamSeedList[i].countryNumber = kLibertadores2026[i].country;
        t->teamSeedList[i].teamOrdinal = (uint8_t)o;
    }
    t->header.comp.compId = (int8_t)COMPID_copaLibertadores;
    t->header.comp.seedReorderFlag = 1;         /* (the groups as drawn) */
    t->header.seedingType = 0;
    t->header.menuState = 0;                    /* (no away goals) */
    t->header.awayGoalsMode = 3;                /* (three points a win) */
    t->header.roundStringBase = 5;              /* (the stages: groups, last 16, QF, SF, final) */
    uint8_t *z = (uint8_t *)t->header.rounds;
    for (uint32_t i = 0; i < sizeof t->header.rounds; i++)
        z[i] = 0;
    t->header.rounds[0].teamCount = 32;
    t->header.rounds[0].groupCount = 8;
    t->header.rounds[0].teamGroupCount = 4;
    for (int32_t s = 0; s < 4; s++)
        t->header.rounds[1 + s].teamCount = t->header.rounds[1 + s].teamGroupCount = (int8_t)(16 >> s);
    t->header.rounds[5].teamCount = t->header.rounds[5].groupCount = t->header.rounds[5].teamGroupCount = 1;
    t->header.reserved = 0;
    static const int8_t rules[6] = { 0, (int8_t)0x84, (int8_t)0x84, (int8_t)0x84, 0x14, 0 };
    memcpy(t->roundRuleFlags, rules, sizeof rules);
    t->name[0] = s_libName;
    t->name[1] = s_libShort;
    s_libState = 1;
    return (uint8_t *)t;
}

/* SWOS_TEST_PRESETS=1 (frontend.c, with the world 2026-27 on): every country's preset as the list
 * would start it -- each league's divisions, its cups, its tournaments -- set up as SelectTeamsFinalMenu
 * does (InitCompetitionTeamSelectionFrom*), with the clubs it got and the clubs it needs. A preset
 * whose two differ would stop on "SELECT N MORE/LESS TEAMS": lines marked BAD, and the count. */
void PresetWorlds_SelfTest(void)
{
    extern void *_competitionsTable[];
    extern void *_countriesTable[];
    extern uint16_t _numSelectedTeams, _numNeededTeams;
    extern uint16_t InitCompetitionTeamSelectionFromTableEntry(uint16_t idx, uint8_t *base);
    extern uint16_t InitCompetitionTeamSelectionFromTableHeader(uint8_t *base);
    extern uint16_t InitCompetitionTeamSelectionFromAltTableHeader(uint8_t *base);
    extern uint16_t _selTeamNumber, _currentTeamNumber;
    int32_t tested = 0, bad = 0;
    _selTeamNumber = _currentTeamNumber = 0xFFFF;   /* (as PresetCompetitionMenu: no club yet) */
    const char *mode = getenv("SWOS_TEST_PRESETS");
    const int32_t play = mode && strcmp(mode, "play") == 0;
    printf("[presets] world %s\n", World_Current() == WORLD_2627 ? "2026-27" : "not 2026-27");
    /* the countries the list shows: each continent's (World_ContinentCountries, 0xFF-ended) */
    uint8_t seen[256] = { 0 };
    for (int32_t region = CN_EUROPE; region <= CN_EUROPE + 5; region++)
    for (const uint8_t *list = World_ContinentCountries((uint8_t)region); list && *list != 0xFF; list++) {
        const int32_t file = *list;
        Competition **tbl = (Competition **)_competitionsTable[file];
        const uint8_t *ce = (const uint8_t *)_countriesTable[file];
        if (seen[file]++ || !tbl || (intptr_t)tbl == -1)
            continue;
        for (int32_t k = 0; k < 16 && (intptr_t)tbl[k] != -1; k++) {
            Competition *c = tbl[k];
            if ((intptr_t)c == -2 || !c || c->type > 2)
                continue;
            char **names = comp_name_table(c);
            const int32_t divs = c->type == 0 ? ((CompetitionLeague *)c)->header.divisionsCount : 1;
            for (int32_t d = 0; d < divs && d < LEAGUE_MAX_DIVISIONS; d++) {
                const char *name = names ? names[c->type == 0 ? 2 * d : 0] : 0;
                if (c->type == 0)
                    InitCompetitionTeamSelectionFromTableEntry((uint16_t)d, (uint8_t *)c);
                else if (c->type == 1)
                    InitCompetitionTeamSelectionFromTableHeader((uint8_t *)c);
                else
                    InitCompetitionTeamSelectionFromAltTableHeader((uint8_t *)c);
                const uint16_t sel = _numSelectedTeams, need = _numNeededTeams;
                const int32_t ok = sel == need;
                printf("[presets] %s %-14s %-36s %s %3u of %3u\n", ok ? "ok " : "BAD", ce ? (const char *)ce + 1 : "?",
                       name ? name : "?", c->type == 0 ? "league" : c->type == 1 ? "cup   " : "tourn.",
                       (unsigned)sel, (unsigned)need);
                /* =play: a cup started as PLAY starts it (PresetCompetitionMenu); a panic stops the run */
                if (ok && c->type == 1 && play) {
                    extern void InitCareerVariables(uint16_t), CopySelectedTeamNumbers(uint16_t, uint8_t *);
                    extern void InitDIYCupFromRecord(uint8_t *), InitTeams(void);
                    extern DIYCompetitionEx _diyCompetitionStart;
                    InitCareerVariables(2);
                    CopySelectedTeamNumbers(sel, (uint8_t *)_diyCompetitionStart.cupTeamIds);
                    WorldCups_Padded((uint8_t *)c);
                    InitDIYCupFromRecord((uint8_t *)c);
                    InitTeams();
                    if (sel < ((CompetitionCup *)c)->header.teams)
                        printf("[presets]     byes: %u clubs in a bracket of %u, round 1 %u ties\n",
                               (unsigned)sel, (unsigned)((CompetitionCup *)c)->header.teams,
                               (unsigned)_diyCompetitionStart.base.totalMatchesInRound);
                    _numSelectedTeams = 0;
                    _selTeamNumber = _currentTeamNumber = 0xFFFF;
                }
                tested++;
                bad += !ok;
            }
        }
    }
    printf("[presets] %d presets, %d BAD\n", (int)tested, (int)bad);
    fflush(stdout);
}

#else   /* the Amiga, a build without the worlds: the original PRESET COMPETITION */

int32_t PresetWorlds_Choose(void)    { return 0; }
int32_t PresetWorlds_WorldList(void) { return 0; }
int32_t PresetWorlds_InList(void)    { return 0; }
void    PresetWorlds_ListDone(void)  {}
int32_t PresetWorlds_On(void)        { return 0; }
void    PresetWorlds_SelfTest(void)  {}
int32_t PresetWorlds_NoWorldCup(void) { return 0; }
void  **PresetWorlds_Entries(uint8_t list, void **compList) { (void)list; return compList; }
int32_t PresetWorlds_Own(const void *comp) { (void)comp; return 0; }
void    PresetWorlds_RememberWorld(void) {}
void    PresetWorlds_RestoreWorld(void)  {}

#endif
