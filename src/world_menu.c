/*
 * world_menu.c -- OPTIONS -> WORLD (and the main menu's WORLD button) as a list, and SEASON START's
 * choice in the same list (SWOS United, Redhair 2026-12-10). SDL builds.
 *
 * What 96/97's world is played with is a team database (src/career_seasons.c, include/career_seasons.h):
 * ORIGINAL -- what SWOS itself shipped, 96/97's own the default --, SEASONS -- the community's,
 * shipped with the game -- and DLC -- a team database the DLC Manager put in the player's mods
 * folder. Until now the seasons were stepped through one at a time at SEASON START (about 40), and
 * a DLC was turned on as a mod: laid over 96/97 at every start, and nothing at all in World 2026-27.
 *
 * The list, kept short: ORIGINAL and its databases, then (from OPTIONS) WORLDS -- EUROPE 1984-85,
 * WORLD 2026-27 --, then a row DLC opening a list of its own (EXIT there: back): the classic
 * seasons the game ships (preinstalled DLC) and the DLC Manager's downloads, by their years. The
 * one chosen now is marked ("> ", green): a DLC on the DLC row too.
 *   - OPTIONS: the choice is played at once (world_switch.c, as CLASSIC CAREER switches; a contest
 *     that is on asked about first) and saved as SWOS.ini's [general] world and season. Until
 *     2026-12-10 it was played from the next start (RESTART NOW / LATER).
 *   - SEASON START (the classic career): only the team databases; the choice is the career's, taken
 *     at CHOOSE TEAM (CareerSeasons_StartOther).
 * The WORLD row shows the choice: "ORIGINAL: 96/97", "DLC: 2008/09", a world's name.
 *
 * The career's NATIONALITY in the same list too (Redhair, 2026-12-11): fire on its field shows
 * every nationality the world offers -- its code and its full name (src/nat_full_names.c), by
 * code, OTHER last --, LEFT / RIGHT still step through them.
 *
 * The menu is JSON only (bin/data_json/menus/openswos/worldMenu.json, docs/MENUS.md section 10).
 */
#include "game_types.h"
#include "world.h"

#if defined(SWOS_SDL_BUILD) && SWOS_WORLDS

#include <stdio.h>
#include <string.h>

#include "career_seasons.h"
#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "platform_sdl.h"
#include "swos_settings.h"
#include "world_fetch.h"
#include <SDL.h>              /* SDL_FlushEvents: the keys pressed during the switch */

extern PlatformInitOptions *g_arcadeOpts;
extern const char *g_arcadeIniPath;
extern uint16_t _worldOption;
extern const char *WorldSwitch_HomeWorld(void), *WorldSwitch_HomeSeason(void);
extern void SetExitMenuFlag(void);

#define WORLD_MENU_NAME "openswos/worldMenu"

enum { kRows = 14, kMaxItems = 256 };  /* (14: the first list in one page; 256: the nationalities) */
enum {
    Wm_header,
    Wm_row0,                            /* row<i> = row0 + i */
    Wm_exit = Wm_row0 + kRows,
    Wm_scrollUp,
    Wm_scrollDown,
};
enum { kHeading, kSeason, kWorld, kGroup, kNat, kGet };  /* an item: a group's name, a team database, a
                                                    * world, a row opening a group's own list, a
                                                    * nationality (index: its place in the career's),
                                                    * the originals' download */

typedef struct {
    int32_t kind;
    int32_t index;                      /* kSeason: CareerSeasons_*'s; kWorld: the WorldId */
    char    text[48];
} Item;

static Item    s_items[kMaxItems];
static int32_t s_n, s_top, s_current;   /* s_current: the item chosen now (-1 none) */
static int32_t s_group = -1;            /* the group whose own list is shown (-1: the first list) */
static int32_t s_seasonMode;            /* SEASON START's list (no worlds; the career's choice) */
static int32_t s_seasonPick;            /* SEASON START: what it showed, and what was chosen */
static const uint8_t *s_nats;           /* NATIONALITY's list (NULL: not it), its length, the choice */
static int32_t s_natCount, s_natPick;
static const char *s_fake;              /* SWOS_WORLD_FAKE's scene, below (NULL: the real list) */
static char    s_rows[kRows][52], s_header[32];

static MenuEntry *entry_at(int32_t ordinal) { return CalcMenuEntryAddress((uint16_t)ordinal); }

static const char *world_name(int32_t w)
{
    return w == WORLD_2627 ? "WORLD 26/27" : w == WORLD_8485 ? "EUROPE 84/85" : "WORLD 96/97";
}

/* ---- the WORLD row's text ------------------------------------------------------------------- */

static char s_field[56];

/* What SWOS.ini says is played (from the next start), short -- the field has little room:
 * "96/97", "V0.9", "95/96 ECE", "XBLA", "2008/09", "WORLD 26/27" (Redhair, 2026-12-10). */
const char *WorldMenu_FieldText(void)
{
    const char *tag = WorldSwitch_HomeWorld();
    const int32_t w = World_FromTag(tag);
    if (w > 0) {
        snprintf(s_field, sizeof s_field, "%s", world_name(w));
        return s_field;
    }
    const int32_t i = CareerSeasons_IndexOf(WorldSwitch_HomeSeason());
    snprintf(s_field, sizeof s_field, "%s", CareerSeasons_Label(i));
    return s_field;
}

/* ---- the list --------------------------------------------------------------------------------- */

static void row_text(char *out, size_t size, int32_t kind, int32_t index, const char *label);

static void add(int32_t kind, int32_t index, const char *text)
{
    if (s_n >= kMaxItems)
        return;
    s_items[s_n].kind = kind;
    s_items[s_n].index = index;
    row_text(s_items[s_n].text, sizeof s_items[s_n].text, kind, index, text);
    s_n++;
}

static const char *const kGroupNames[CAREER_SEASON_GROUPS] = {
    "ORIGINAL", "DLC AND CLASSIC SEASONS", "DLC AND CLASSIC SEASONS" };

/* A row's text in the list (Redhair, 2026-12-10): a team database by its long name -- "SWOS 96/97",
 * "SWOS (XBLA)", "MOON SOCCER": mod.json "season_long" --, the worlds with their years whole
 * ("WORLD 2026/2027"). The WORLD row in OPTIONS keeps the short ones (WorldMenu_FieldText). */
static void row_text(char *out, size_t size, int32_t kind, int32_t index, const char *label)
{
    if (kind == kWorld)
        snprintf(out, size, "%s", index == WORLD_2627 ? "WORLD 2026/2027" :
                                  index == WORLD_8485 ? "EUROPE 1984/1985" : world_name(index));
    else if (kind == kSeason)
        snprintf(out, size, "%s", CareerSeasons_LongLabel(index));
    else
        snprintf(out, size, "%s", label);
}

/* The lists: ORIGINAL, and DLC -- the classic seasons the game ships (preinstalled DLC) and those
 * the DLC Manager downloaded, in one list by their years. */
static int32_t list_of(int32_t group)
{
    return group == CAREER_SEASON_ORIGINAL ? CAREER_SEASON_ORIGINAL : CAREER_SEASON_SEASON;
}

/* NATIONALITY: "BOL  BOLIVIA" -- the name when the code is still its own (nat_full_names.c), MOON's
 * planets theirs --, by code, OTHER last. The codes are those of the season SEASON START chose,
 * played from CHOOSE TEAM on (career_seasons.c). */
static void build_nats(void)
{
    extern const char *NatNames_Full(uint8_t nat, const uint8_t *codes);
    extern const uint8_t *CareerSeasons_Codes(void);
    extern int32_t CareerSeasons_MoonCareer(void);
    const uint8_t *codes = CareerSeasons_Codes();
    const int32_t moon = CareerSeasons_MoonCareer();
    s_n = 0;
    s_current = -1;
    for (int32_t i = 0; i < s_natCount && s_n < kMaxItems; i++) {
        const uint8_t nat = s_nats[i];
        char text[48];
        if (nat == 0xFF) {
            snprintf(text, sizeof text, "OTHER");
        } else {
            const char *name = moon ? (nat == 8 ? "MOON" : nat == 18 ? "MERCURY" : nat == 31 ? "VENUS" : NULL)
                                    : NatNames_Full(nat, codes);
            snprintf(text, sizeof text, "%.3s%s%s", (const char *)codes + nat * 3, name ? "  " : "", name ? name : "");
        }
        add(kNat, i, text);
    }
    for (int32_t a = 1; a < s_n; a++)   /* (by code; OTHER last) */
        for (int32_t b = a; b > 0; b--) {
            Item *x = &s_items[b - 1], *y = &s_items[b];
            const int32_t ox = s_nats[x->index] == 0xFF, oy = s_nats[y->index] == 0xFF;
            if (ox < oy || (ox == oy && strcmp(x->text, y->text) <= 0))
                break;
            const Item t = *x;
            *x = *y;
            *y = t;
        }
    for (int32_t k = 0; k < s_n; k++)
        if (s_items[k].index == s_natPick)
            s_current = k;
}

/* SWOS_WORLD_FAKE=first|download|dlc|season|nations: the list made up as it looks there, for a
 * picture of the menu (the menu editor's scenes) -- the same rows on every machine, whatever is
 * installed. Nothing can be chosen in it. */
static const char *fake_header(void)
{
    return !strcmp(s_fake, "dlc") ? kGroupNames[CAREER_SEASON_DLC] : !strcmp(s_fake, "season") ? "SEASON START" :
           !strcmp(s_fake, "nations") ? "NATIONALITY" : "CHOOSE A UNIVERSE";
}

static void build_fake(void)
{
    static const char *const originals[] = { "SWOS V0.9", "SWOS V1.0", "SWOS V1.1", "SWOS 95/96", "SWOS 95/96 ECE",
                                             "SWOS 96/97", "SWOS (XBLA)", "MOON SOCCER" };
    static const char *const nations[] = { "ALB  ALBANIA", "ARG  ARGENTINA", "AUT  AUSTRIA", "BEL  BELGIUM",
        "BIH  BOSNIA-HERZEGOVINA", "BOL  BOLIVIA", "BRA  BRAZIL", "BUL  BULGARIA", "CRO  CROATIA", "CYP  CYPRUS",
        "CZE  CZECH REPUBLIC", "DEN  DENMARK", "ENG  ENGLAND", "EST  ESTONIA", "FIN  FINLAND", "FRA  FRANCE",
        "GER  GERMANY", "OTHER" };
    const int32_t first = !strcmp(s_fake, "first"), season = !strcmp(s_fake, "season");
    char text[48];
    s_n = 0;
    s_current = -1;
    if (!strcmp(s_fake, "nations")) {
        for (int32_t i = 0; i < (int32_t)(sizeof nations / sizeof nations[0]); i++)
            add(kNat, 0, nations[i]);
        s_current = 12;
        return;
    }
    if (!strcmp(s_fake, "dlc")) {       /* (longer than a page: the arrows) */
        for (int32_t y = 1990; y < 2026; y++) {
            snprintf(text, sizeof text, "%d/%02d", (int)y, (int)((y + 1) % 100));
            add(kNat, 0, text);
        }
        s_current = 3;
        return;
    }
    add(kHeading, 0, kGroupNames[CAREER_SEASON_ORIGINAL]);
    if (first || season) {
        for (int32_t i = 0; i < (int32_t)(sizeof originals / sizeof originals[0]); i++)
            add(kNat, 0, originals[i]);
        s_current = 6;
    } else {                            /* (download: the game without the others) */
        add(kNat, 0, "SWOS 96/97");
        add(kGet, 0, "DOWNLOAD THE OTHERS");
        s_current = 1;
    }
    if (!season) {
        add(kHeading, -1, "WORLD DATA");
        add(kWorld, WORLD_8485, "");
        add(kWorld, WORLD_2627, "");
    }
    if (first || season) {
        add(kHeading, -1, kGroupNames[CAREER_SEASON_SEASON]);
        add(kGroup, CAREER_SEASON_SEASON, "36 TEAM DATABASES");
    }
}

static void build(void)
{
    int32_t order[160], n = 0;
    if (s_fake) {
        build_fake();
        return;
    }
    if (s_nats) {
        build_nats();
        return;
    }
    s_n = 0;
    CareerSeasons_Rescan();             /* (a DLC installed since: in the list) */
    for (int32_t i = 0; i < CareerSeasons_Count() && n < 160; i++)
        order[n++] = i;
    for (int32_t a = 1; a < n; a++)     /* (by list, then each one's order: 96/97's own among the originals) */
        for (int32_t b = a; b > 0; b--) {
            const int32_t x = order[b - 1], y = order[b];
            const int32_t gx = list_of(CareerSeasons_Group(x)), gy = list_of(CareerSeasons_Group(y));
            if (gx < gy || (gx == gy && strcmp(CareerSeasons_Sort(x), CareerSeasons_Sort(y)) <= 0))
                break;
            order[b - 1] = y;
            order[b] = x;
        }
    /* the one chosen now */
    const char *tag = WorldSwitch_HomeWorld();
    const int32_t w = s_seasonMode ? WORLD_9697 : World_FromTag(tag);
    const int32_t pick = w > 0 ? -1 : s_seasonMode ? s_seasonPick
                                    : CareerSeasons_IndexOf(WorldSwitch_HomeSeason());
    s_current = -1;

    const int32_t g0 = s_group >= 0 ? s_group : CAREER_SEASON_ORIGINAL;
    if (s_group < 0)                    /* (a group's own list: its name the header's) */
        add(kHeading, g0, kGroupNames[g0]);
    for (int32_t k = 0; k < n; k++)
        if (list_of(CareerSeasons_Group(order[k])) == g0) {
            if (order[k] == pick)
                s_current = s_n;
            add(kSeason, order[k], CareerSeasons_Label(order[k]));
        }
    if (g0 == CAREER_SEASON_ORIGINAL && WorldFetch_CanOriginals()) {
        int32_t there = 0;              /* (96/97's own is always there, the others came with the game or not) */
        for (int32_t k = 0; k < n; k++)
            there += list_of(CareerSeasons_Group(order[k])) == CAREER_SEASON_ORIGINAL;
        if (there <= 1)
            add(kGet, 0, "DOWNLOAD THE OTHERS");
    }
    if (s_group >= 0)
        return;
    if (!s_seasonMode) {
#ifndef SWOS_WASM_BUILD
        add(kHeading, -1, "WORLD DATA");
        if (WorldFetch_State(WORLD_8485) != WORLD_FETCH_MISSING) {
            if (w == WORLD_8485)
                s_current = s_n;
            add(kWorld, WORLD_8485, world_name(WORLD_8485));
        }
        if (w == WORLD_2627)
            s_current = s_n;
        add(kWorld, WORLD_2627, world_name(WORLD_2627));   /* (not there: offered as a download) */
#endif
    }
    /* the DLC: a row, its own list behind it */
    {
        const int32_t g = CAREER_SEASON_SEASON;
        int32_t any = 0;
        for (int32_t k = 0; k < n; k++)
            any += list_of(CareerSeasons_Group(order[k])) == g;
        if (!any)
            return;
        add(kHeading, -1, kGroupNames[CAREER_SEASON_SEASON]);
        char text[48];
        if (pick >= 0 && list_of(CareerSeasons_Group(pick)) == g) {
            s_current = s_n;
            snprintf(text, sizeof text, "%s", CareerSeasons_Label(pick));
        } else {
            snprintf(text, sizeof text, "%d TEAM DATABASES", (int)any);
        }
        add(kGroup, g, text);
    }
}

static void nav(int32_t ordinal, int32_t up, int32_t down)
{
    MenuEntry *e = entry_at(ordinal);
    e->upEntry = (int8_t)up;
    e->downEntry = (int8_t)down;
    e->directionUp = e->directionDown = -1;
}

static void nav_lr(int32_t ordinal, int32_t left, int32_t right)
{
    MenuEntry *e = entry_at(ordinal);
    e->leftEntry = (int8_t)left;
    e->rightEntry = (int8_t)right;
    e->directionLeft = e->directionRight = -1;
}

/* A row that can be chosen: shown and not a group's name. */
static int32_t choosable(int32_t row)
{
    const int32_t k = s_top + row;
    return row >= 0 && row < kRows && k < s_n && s_items[k].kind != kHeading;
}

/* The colour of a row that shows `state`: the JSON's, the first row's "state_colors", else `fallback`. */
static uint16_t colour(const char *state, int32_t fallback)
{
    extern int32_t MenuExtras_StateColor(int32_t ordinal, const char *state, int32_t fallback);
    return (uint16_t)MenuExtras_StateColor(Wm_row0, state, fallback);
}

/* The page's rows, their colours and the cursor's steps (over the groups' names). */
static void layout(void)
{
    const int32_t scroll = s_n > kRows;
    int32_t first = -1, last = -1;
    entry_at(Wm_header)->fg = (uintptr_t)s_header;
    for (int32_t r = 0; r < kRows; r++) {
        MenuEntry *row = entry_at(Wm_row0 + r);
        const int32_t k = s_top + r;
        row->isInvisible = k >= s_n;
        if (k >= s_n)
            continue;
        const Item *it = &s_items[k];
        snprintf(s_rows[r], sizeof s_rows[r], "%s", it->text);
        row->fg = (uintptr_t)s_rows[r];
        /* (frame 0; the groups' names grey, the one chosen red, the DLC's row -- its own list behind
         * it -- 13, the rest dark: Redhair, 2026-12-10; the menu's JSON may say others, colour()) */
        row->bgColor = it->kind == kHeading ? colour("heading", 7) : k == s_current ? colour("selected", 10) :
                       it->kind == kGroup ? colour("group", 13) : it->kind == kGet ? colour("download", 3) :
                       colour("normal", 3);
        /* (a group's name greyed out for real: the cursor and the mouse pass over it, it does not
         *  blink -- Redhair, 2026-12-11) */
        row->isDisabled = (uint16_t)(it->kind == kHeading);
        if (it->kind != kHeading) {
            if (first < 0)
                first = r;
            last = r;
        }
    }
    for (int32_t r = 0; r < kRows; r++) {
        if (!choosable(r)) {
            nav(Wm_row0 + r, -1, -1);
            continue;
        }
        int32_t up = r - 1, down = r + 1;
        while (up >= 0 && !choosable(up))
            up--;
        while (down < kRows && !choosable(down))
            down++;
        nav(Wm_row0 + r, up >= 0 ? Wm_row0 + up : (scroll ? Wm_scrollUp : -1),
            down < kRows ? Wm_row0 + down : Wm_exit);
        nav_lr(Wm_row0 + r, -1, scroll ? (r < kRows / 2 ? Wm_scrollUp : Wm_scrollDown) : -1);
    }
    entry_at(Wm_scrollUp)->isInvisible = entry_at(Wm_scrollDown)->isInvisible = !scroll;
    if (scroll) {
        nav(Wm_scrollUp, -1, Wm_scrollDown);
        nav_lr(Wm_scrollUp, first >= 0 ? Wm_row0 + first : -1, -1);
        nav(Wm_scrollDown, Wm_scrollUp, Wm_exit);
        nav_lr(Wm_scrollDown, last >= 0 ? Wm_row0 + last : -1, -1);
    }
    nav(Wm_exit, last >= 0 ? Wm_row0 + last : (scroll ? Wm_scrollDown : -1), -1);
}

/* The list shown now (the first, or a group's own), the cursor on `cursor` (an item; -1: the one
 * chosen now). */
static void enter(int32_t cursor)
{
    build();
    snprintf(s_header, sizeof s_header, "%s", s_fake ? fake_header() :
                                              s_group >= 0 ? kGroupNames[s_group] :
                                              s_nats ? "NATIONALITY" :
                                              s_seasonMode ? "SEASON START" : "CHOOSE A UNIVERSE");
    if (cursor < 0)
        cursor = s_current;
    /* the one chosen now in view, its group's name above it when it fits */
    s_top = cursor > 0 ? cursor - 1 : 0;
    if (s_top > s_n - kRows)
        s_top = s_n - kRows;
    if (s_top < 0)
        s_top = 0;
    layout();
    if (cursor < 0 || cursor >= s_n || s_items[cursor].kind == kHeading)
        for (cursor = 0; cursor < s_n && s_items[cursor].kind == kHeading; cursor++)
            ;
    if (cursor >= s_top && cursor < s_top + kRows)
        SetCurrentEntry((uint16_t)(Wm_row0 + cursor - s_top));
}

static void worldMenu_OnInit(void)
{
    s_group = -1;
    enter(-1);
}

static void worldMenu_OnDraw(void) { layout(); }

/* The world or season, now (world_switch.c: no restart, as CLASSIC CAREER and PRESET COMPETITION
 * switch) -- a contest that is on asked about first (CONTINUE keeps it, and the world). The key
 * that chose is released during the switch's few seconds: that, and anything pressed meanwhile, is
 * not the next menu's. WorldSwitch_To saves SWOS.ini's world and season. */
static void switch_now(const char *world, const char *season, const char *what)
{
    extern int32_t WorldSwitch_To(const char *world, const char *season);
    extern int32_t WorldSwitch_Borrowed(void);
    extern int16_t CheckContinueAbortPrompt(uint8_t *header);
    extern void InputSDL_ClearKeyState(void);
    extern uint16_t _fireResetFlag;
    const char *running = CareerSeasons_RunningSlug();
    if (strcmp(World_Tag(), world) == 0 && strcmp(running ? running : "", season) == 0) {
        WorldSwitch_To(world, season);  /* (no switch: a career's own world is the player's now) */
        SetExitMenuFlag();              /* (played already) */
        return;
    }
    if (WorldSwitch_Borrowed() && strcmp(WorldSwitch_HomeWorld(), world) == 0 &&
        (strcmp(world, "9697") != 0 || strcmp(WorldSwitch_HomeSeason(), season) == 0)) {
        SetExitMenuFlag();              /* (the player's already; the career on keeps its own) */
        return;
    }
    if (CheckContinueAbortPrompt((uint8_t *)"WORLD") != 0) {
        DrawMenu();                     /* (the contest kept: the list stays) */
        return;
    }
    WorldSwitch_To(world, season);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_KEYDOWN, SDL_TEXTINPUT);
    SDL_FlushEvents(SDL_MOUSEMOTION, SDL_MOUSEWHEEL);
    SDL_FlushEvents(SDL_JOYAXISMOTION, SDL_CONTROLLERDEVICEREMAPPED);
    InputSDL_ClearKeyState();
    _fireResetFlag = 1;
    fprintf(stderr, "[world] %s chosen: world %s, season %s, now\n", what, world, season[0] ? season : "-");
    SetExitMenuFlag();
}

static void choose(int32_t r)
{
    const int32_t k = s_top + r;
    if (!choosable(r) || !g_arcadeOpts || s_fake)
        return;
    const Item *it = &s_items[k];
    if (it->kind == kGroup) {           /* (its own list) */
        s_group = it->index;
        enter(-1);
        return;
    }
    if (s_nats) {                       /* (NATIONALITY: the career menu's) */
        s_natPick = it->index;
        SetExitMenuFlag();
        return;
    }
    if (it->kind == kGet) {
        char slug[MODS_ID_MAX];         /* (the list is read again: SEASON START's choice by its name) */
        snprintf(slug, sizeof slug, "%s", CareerSeasons_Slug(s_seasonPick));
        if (WorldFetch_Originals()) {
            CareerSeasons_Rescan();
            s_seasonPick = CareerSeasons_IndexOf(slug);
            enter(-1);
        }
        DrawMenu();
        return;
    }
    if (s_seasonMode) {                 /* (SEASON START: the career's, taken at CHOOSE TEAM) */
        s_seasonPick = it->index;
        SetExitMenuFlag();
        return;
    }
    if (it->kind == kWorld) {
        if (!WorldFetch_Ready(it->index)) {     /* (said, or declined: the list stays) */
            DrawMenu();
            return;
        }
        switch_now(World_TagOf((WorldId)it->index), "", it->text);
    } else {
        switch_now("9697", CareerSeasons_Slug(it->index), it->text);
    }
}

static void scroll(int32_t by)
{
    extern uint8_t _currentMenu[];
    const MenuEntry *cur = ((Menu *)_currentMenu)->selectedEntry;
    const int32_t r = cur ? (int32_t)cur->ordinal - Wm_row0 : -1;
    const int32_t was = s_top, last = s_n - kRows, top = s_top + by * (kRows - 1);  /* (a page, one row kept) */
    s_top = top < 0 ? 0 : top > last ? (last > 0 ? last : 0) : top;
    layout();
    /* the cursor on a row (up or down at the list's edge, menu_system.c MenuSystem_ScrollAtEdge; on
     * an arrow it stays there): on the next item that can be chosen, not a page further on */
    if (s_top == was || r < 0 || r >= kRows)
        return;
    int32_t to = was + r + by - s_top;
    while (to >= 0 && to < kRows && !choosable(to))
        to += by;
    if (!choosable(to))                 /* (none that way on this page: the item it was on) */
        to = was + r - s_top;
    if (choosable(to))
        SetCurrentEntry((uint16_t)(Wm_row0 + to));
}

static void worldMenu_row0_OnSelect(void) { choose(0); }
static void worldMenu_row1_OnSelect(void) { choose(1); }
static void worldMenu_row2_OnSelect(void) { choose(2); }
static void worldMenu_row3_OnSelect(void) { choose(3); }
static void worldMenu_row4_OnSelect(void) { choose(4); }
static void worldMenu_row5_OnSelect(void) { choose(5); }
static void worldMenu_row6_OnSelect(void) { choose(6); }
static void worldMenu_row7_OnSelect(void) { choose(7); }
static void worldMenu_row8_OnSelect(void) { choose(8); }
static void worldMenu_row9_OnSelect(void) { choose(9); }
static void worldMenu_row10_OnSelect(void) { choose(10); }
static void worldMenu_row11_OnSelect(void) { choose(11); }
static void worldMenu_row12_OnSelect(void) { choose(12); }
static void worldMenu_row13_OnSelect(void) { choose(13); }
static void worldMenu_scrollUp_OnSelect(void) { scroll(-1); }
static void worldMenu_scrollDown_OnSelect(void) { scroll(1); }
static void worldMenu_exit_OnSelect(void)
{
    if (s_group < 0) {
        SetExitMenuFlag();
        return;
    }
    const int32_t g = s_group;          /* (back: the cursor on the group's row) */
    s_group = -1;
    build();
    int32_t row = -1;
    for (int32_t k = 0; k < s_n; k++)
        if (s_items[k].kind == kGroup && s_items[k].index == g)
            row = k;
    enter(row);
}

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(worldMenu_OnInit),
    HANDLER(worldMenu_OnDraw),
    HANDLER(worldMenu_row0_OnSelect),
    HANDLER(worldMenu_row1_OnSelect),
    HANDLER(worldMenu_row2_OnSelect),
    HANDLER(worldMenu_row3_OnSelect),
    HANDLER(worldMenu_row4_OnSelect),
    HANDLER(worldMenu_row5_OnSelect),
    HANDLER(worldMenu_row6_OnSelect),
    HANDLER(worldMenu_row7_OnSelect),
    HANDLER(worldMenu_row8_OnSelect),
    HANDLER(worldMenu_row9_OnSelect),
    HANDLER(worldMenu_row10_OnSelect),
    HANDLER(worldMenu_row11_OnSelect),
    HANDLER(worldMenu_row12_OnSelect),
    HANDLER(worldMenu_row13_OnSelect),
    HANDLER(worldMenu_scrollUp_OnSelect),
    HANDLER(worldMenu_scrollDown_OnSelect),
    HANDLER(worldMenu_exit_OnSelect),
};
#undef HANDLER

static void show(void)
{
    static int32_t registered;
    if (!registered++)
        MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    uint8_t *menu = MenuJson_Load(WORLD_MENU_NAME);
    if (!menu) {
        fprintf(stderr, "[world-menu] cannot show %s\n", WORLD_MENU_NAME);
        return;
    }
    ShowMenu(menu);
}

/* OPTIONS -> WORLD, the main menu's WORLD: the list; SWOS.ini's world and season chosen in it. */
void WorldMenu_Show(void)
{
    s_seasonMode = 0;
    show();
}

/* --menu=openswos/worldMenu: the list, or SWOS_WORLD_FAKE's (above). */
void WorldMenu_ShowFor(const char *scene)
{
    s_fake = scene && scene[0] ? scene : NULL;
    WorldMenu_Show();
    s_fake = NULL;
}

/* SEASON START: the list of team databases, `pick` (an index of CareerSeasons_*) marked; the one
 * chosen, or `pick` when none was. */
int32_t WorldMenu_ChooseSeason(int32_t pick)
{
    s_seasonMode = 1;
    s_seasonPick = pick;
    show();
    s_seasonMode = 0;
    return s_seasonPick;
}

/* NATIONALITY: the career's nationalities (`table`, `count`: menus.c's career_nationalities), the
 * one at `pick` marked; the place of the one chosen, or `pick` when none was. */
int32_t WorldMenu_ChooseNationality(const uint8_t *table, int32_t count, int32_t pick)
{
    s_nats = table;
    s_natCount = count;
    s_natPick = pick;
    s_seasonMode = 0;
    show();
    s_nats = NULL;
    return s_natPick;
}

#elif defined(SWOS_SDL_BUILD)
#include <stdint.h>
int32_t WorldMenu_ChooseSeason(int32_t pick) { return pick; }  /* (SWOS_WORLDS=0: 96/97 alone) */
#endif /* SWOS_SDL_BUILD && SWOS_WORLDS */
