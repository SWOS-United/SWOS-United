/*
 * league_zones.c -- a career's league tables in their zones' colours: include/league_zones.h.
 */
#include "league_zones.h"

#ifdef SWOS_SDL_BUILD
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "comp_identity.h"
#include "conti_season.h"
#include "competition_data.h"
#include "game_types.h"
#include "mjson.h"
#include "swos_io.h"
#include "uefa_access.h"
#include "uefa_coef.h"
#include "world.h"

extern DIYCompetitionEx _diyCompetitionStart;
extern uint8_t *_currentCompetitionPtr;
extern uint16_t _gameType;

#define ZT_MAX      256
#define ZT_RANGES   8
#define ZT_LEGEND   6
#define EU_PLACES   10

typedef struct {
    uint8_t compId, division, europe, nRanges, nLegend;
    uint8_t range[ZT_RANGES][3];        /* first place, last place, colour */
    uint8_t legCol[ZT_LEGEND];
    char    legLab[ZT_LEGEND][8];
} ZoneTable;

static ZoneTable s_tab[ZT_MAX];
static int32_t   s_n;
static char      s_tag[8];              /* the world whose file is read ("": none yet) */

/* The Mod's colours are the PC menu palette's (zones.py: 0Dh light blue, 0Eh green, 08h dark blue,
 * 0Ch orange, 02h gray); the menus here draw with the Amiga's (swos_globals.c _menuPalette), where
 * 2 is white, 8 dark purple and 12 maroon: each to the Amiga's own of that colour. SWOS United's own
 * (Playa, 2026-12-03): the European places from the access list (`european`) -- the Champions League
 * green, the Europa League light blue, the Conference League blue (PC: purple); P.OUT (0Ch) light brown, DOWN
 * (02h) red; a play-off's places gray (the file's green, 0Eh); a place in no zone the row's own gray
 * (diy_competition.c). */
static uint16_t amiga_colour(uint8_t c, int32_t european)
{
    switch (c) {
    case 0x0D: return european ? 14 : 13;   /* CL: green (0x380) / UP etc.: light blue (0x88F) */
    case 0x0E: {                        /* EL: light blue / a play-off: gray (0xAAB) -- in the PC look its
                                         *  light gray shades as the rows' own grays do, unreadable:
                                         *  maroon there (Playa, 2026-12-09) */
        extern int DosMenus_PcLook(void);
        return european ? 13 : DosMenus_PcLook() ? 12 : 1;
    }
    case 0x08: return 11;               /* CONF: blue (0x00F; the PC look's purple ramp -- 15, yellow,
                                         *  was too bright on the Amiga and the PC drew it CL's green) */
    case 0x0C: return 5;                /* P.OUT: light brown (0xA40) */
    case 0x02: return 10;               /* DOWN: red (0xF00) */
    default:   return c;
    }
}

/* the table being drawn */
static const ZoneTable *s_cur;
static uint8_t          s_eu[EU_PLACES];
static int32_t          s_euOn;
#define AFC_PLACES  20
static uint8_t          s_afc[AFC_PLACES];      /* an AFC league's places in the AFC's cups (Conti_LeaguePlaces) */
static int32_t          s_afcOn;
static ZoneTable        s_none;                 /* (an AFC league the zones file has no table for) */

static void load(void)
{
    const char *tag = World_Tag();
    if (!strcmp(s_tag, tag))
        return;
    snprintf(s_tag, sizeof s_tag, "%s", tag);
    s_n = 0;
    char rel[64], path[512];
    snprintf(rel, sizeof rel, "data_json/zones/%s.json", tag);
    FILE *f = fopen(swos_data_path(rel, path, (uint32_t)sizeof path), "rb");
    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *j = size > 0 ? (char *)malloc((size_t)size) : NULL;
    if (!j || fread(j, 1, (size_t)size, f) != (size_t)size) {
        free(j);
        fclose(f);
        return;
    }
    fclose(f);
    for (int32_t i = 0; s_n < ZT_MAX; i++) {
        char q[48];
        const char *t;
        int tl;
        snprintf(q, sizeof q, "$.tables[%d]", (int)i);
        if (mjson_find(j, (int)size, q, &t, &tl) != MJSON_TOK_OBJECT)
            break;
        ZoneTable *z = &s_tab[s_n];
        double v;
        memset(z, 0, sizeof *z);
        if (mjson_get_number(t, tl, "$.comp_id", &v) <= 0)
            continue;
        z->compId = (uint8_t)v;
        if (mjson_get_number(t, tl, "$.division", &v) > 0) z->division = (uint8_t)v;
        if (mjson_get_number(t, tl, "$.europe", &v) > 0) z->europe = (uint8_t)v;
        for (int32_t r = 0; r < ZT_RANGES; r++) {
            double a, b, c;
            char p[3][32];
            snprintf(p[0], sizeof p[0], "$.ranges[%d][0]", (int)r);
            snprintf(p[1], sizeof p[1], "$.ranges[%d][1]", (int)r);
            snprintf(p[2], sizeof p[2], "$.ranges[%d][2]", (int)r);
            if (mjson_get_number(t, tl, p[0], &a) <= 0 || mjson_get_number(t, tl, p[1], &b) <= 0 ||
                mjson_get_number(t, tl, p[2], &c) <= 0)
                break;
            z->range[r][0] = (uint8_t)a;
            z->range[r][1] = (uint8_t)b;
            z->range[r][2] = (uint8_t)c;
            z->nRanges++;
        }
        for (int32_t k = 0; k < ZT_LEGEND; k++) {
            double c;
            char p[2][32];
            snprintf(p[0], sizeof p[0], "$.legend[%d][0]", (int)k);
            snprintf(p[1], sizeof p[1], "$.legend[%d][1]", (int)k);
            if (mjson_get_number(t, tl, p[0], &c) <= 0 ||
                mjson_get_string(t, tl, p[1], z->legLab[k], (int)sizeof z->legLab[k]) <= 0)
                break;
            z->legCol[k] = (uint8_t)c;
            z->nLegend++;
        }
        s_n++;
    }
    free(j);
    fprintf(stderr, "[zones] %s: %d league tables\n", rel, (int)s_n);
}

/* The division of the career's league whose title the table shows (the title is the division's name
 * after the country's: InitDIYCompetitionFromTableEntry); -1 none. */
static int32_t division_shown(const uint8_t *league)
{
    const Competition *c = (const Competition *)league;
    char **names = comp_name_table((Competition *)c);
    const char *title = (const char *)_diyCompetitionStart.base.competitionName;
    const size_t tl = strlen(title);
    const CompetitionLeague *lg = (const CompetitionLeague *)league;
    int32_t best = -1;
    size_t bestLen = 0;
    for (int32_t d = 0; names && d < lg->header.divisionsCount; d++) {
        const char *n = names[d * 2];
        const size_t nl = n ? strlen(n) : 0;
        if ((const uint8_t *)n == _diyCompetitionStart.base.namePtr)
            return d;
        if (nl && nl <= tl && !strcmp(title + tl - nl, n) && nl > bestLen) {
            best = d;
            bestLen = nl;
        }
    }
    return best;
}

int32_t LeagueZones_Begin(uint16_t mostPlayed, uint16_t perGroup)
{
    s_cur = NULL;
    s_euOn = 0;
    s_afcOn = 0;
    /* (any world league's table, a career's or not: a season, a preset competition, VIEW WORLD --
     *  Playa, 2026-12-09; it was a career's only) */
    if (World_Current() == WORLD_9697)
        return 0;
    load();
    const uint8_t compId = (uint8_t)_diyCompetitionStart.base.field_2E;
    if (!s_n)
        return 0;
    /* The league on screen: the career's own, or -- the season loop runs through every league of
     * the world (Playa, 2026-12-04) -- any other, found by its id. */
    const uint8_t *league = _currentCompetitionPtr && comp_id(_currentCompetitionPtr) == compId ? _currentCompetitionPtr
                                                                                              : NULL;
    if (!league && _gameType == 4) {    /* (the loop's country: Career_ProcessCompetitionForNextSeason) */
        extern void *_competitionsTable[];
        extern uint8_t _currentCompetitionIndex;
        void **entry = (void **)_competitionsTable[_currentCompetitionIndex];
        if (entry && entry[0] && comp_id(entry[0]) == compId)
            league = (const uint8_t *)entry[0];
    }
    if (!league)                        /* (a competition loaded at run time) */
        league = (const uint8_t *)Comp_ById(compId);
    if (!league || ((const Competition *)league)->type != 0)
        return 0;
    /* (the whole season, from its first match day to its last: Playa, 2026-12-04 -- it was from
     *  mid-season) */
    (void)mostPlayed;
    (void)perGroup;
    const int32_t d = division_shown(league);
    for (int32_t i = 0; i < s_n && d >= 0; i++)
        if (s_tab[i].compId == compId && s_tab[i].division == d) {
            s_cur = &s_tab[i];
            break;
        }
    if (d == 0) {                       /* (a top flight in Asia: its places in the AFC's cups, green -- the
                                           ACL Elite, ACL Two and Challenge League, one AFC box: Playa,
                                           2026-12-04) */
        memset(s_afc, 0, sizeof s_afc);
        s_afcOn = Conti_LeaguePlaces((uint8_t)((const Competition *)league)->teamNumber, WORLD_CONF_AFC, s_afc,
                                     AFC_PLACES) > 0;
        if (s_afcOn && !s_cur) {
            memset(&s_none, 0, sizeof s_none);
            s_none.compId = compId;
            s_cur = &s_none;
        }
    }
    if (!s_cur)
        return 0;
    int32_t rank = 0;
    if (s_cur->europe) {                /* (a league-phase top flight: its European places by its rank) */
        rank = UefaCoef_AssociationRank((uint8_t)((const Competition *)league)->teamNumber);
        s_euOn = rank > 0 && UefaAccess_PlaceColours(rank, s_eu, EU_PLACES);
    }
    {   /* (once a table: what it shows; SWOS_TEST_ZONES=1 a screenshot of it) */
        static const ZoneTable *told;
        if (told != s_cur) {
            told = s_cur;
            fprintf(stderr, "[zones] comp %u division %u: %u ranges, %u legend boxes, UEFA rank %d%s%s\n",
                    (unsigned)compId, (unsigned)d, (unsigned)s_cur->nRanges, (unsigned)s_cur->nLegend, (int)rank,
                    s_euOn ? " (its European places)" : "", s_afcOn ? " (its AFC places)" : "");
            if (getenv("SWOS_TEST_ZONES")) {
                extern void Platform_RequestScreenshot(void);
                Platform_RequestScreenshot();
            }
        }
    }
    return 1;
}

uint16_t LeagueZones_RowColour(int32_t place)
{
    if (!s_cur || place < 1)
        return 0;
    if (s_euOn && place <= EU_PLACES && s_eu[place - 1])
        return amiga_colour(s_eu[place - 1], 1);
    if (s_afcOn && place <= AFC_PLACES && s_afc[place - 1])
        return 14;                      /* (green, as the Champions League's) */
    for (int32_t r = 0; r < s_cur->nRanges; r++)
        if (place >= s_cur->range[r][0] && place <= s_cur->range[r][1])
            return amiga_colour(s_cur->range[r][2], 0);
    return 0;
}

int32_t LeagueZones_Legend(uint16_t *colour, const char **label, int32_t max)
{
    int32_t n = 0;
    if (!s_cur)
        return 0;
    if (s_euOn) {                       /* (its European colours first, in place order, one box each) */
        static const char *const kEu[3] = { "CL", "EL", "CONF" };
        uint8_t seen = 0;
        for (int32_t p = 0; p < EU_PLACES && n < max; p++) {
            const int32_t k = s_eu[p] == 0x0D ? 0 : s_eu[p] == 0x0E ? 1 : s_eu[p] == 0x08 ? 2 : -1;
            if (k < 0 || (seen & (1 << k)))
                continue;
            seen |= (uint8_t)(1 << k);
            colour[n] = amiga_colour(s_eu[p], 1);
            label[n++] = kEu[k];
        }
    }
    if (s_afcOn && n < max) {
        colour[n] = 14;
        label[n++] = "AFC";
    }
    for (int32_t k = 0; k < s_cur->nLegend && n < max; k++) {
        if (s_afcOn && (!strcmp(s_cur->legLab[k], "ACLE") || !strcmp(s_cur->legLab[k], "ACL2")))
            continue;                   /* (the AFC's box instead) */
        colour[n] = amiga_colour(s_cur->legCol[k], 0);
        label[n++] = s_cur->legLab[k];
    }
    return n;
}

int32_t LeagueZones_MarkOwn(void)
{
    extern uint16_t _isNationalSelector;
    return _gameType == 4 && World_Current() != WORLD_9697 && !_isNationalSelector;
}

void LeagueZones_OwnArrow(int32_t numberEntry)
{
    extern int32_t ModApi_DrawMapAtEntry(const char *slug, const char *name, int32_t entry, int32_t dx,
                                         int32_t dy, int32_t ox, int32_t oy, int32_t w, int32_t h, int32_t half);
    extern void ModApi_MenuEntryRect(int32_t entry, int32_t *x, int32_t *y, int32_t *w, int32_t *h);
    extern volatile uint16_t _seasonUpdateInProgress;
    if (_seasonUpdateInProgress)        /* (no arrow in the season loop: Playa, 2026-12-04) */
        return;
    int32_t x = 0, y = 0, w = 0, h = 0;
    ModApi_MenuEntryRect(numberEntry, &x, &y, &w, &h);
    /* (10x7, centred on the row, its point a pixel off the number cell's left edge) */
    ModApi_DrawMapAtEntry("menus2020", "rightArrow", numberEntry, -11, h > 7 ? (h - 7) / 2 : 0, 0, 0, 10, 7, 0);
}

#else
int32_t  LeagueZones_MarkOwn(void) { return 0; }
void     LeagueZones_OwnArrow(int32_t numberEntry) { (void)numberEntry; }
int32_t  LeagueZones_Begin(uint16_t mostPlayed, uint16_t perGroup) { (void)mostPlayed; (void)perGroup; return 0; }
uint16_t LeagueZones_RowColour(int32_t place) { (void)place; return 0; }
int32_t  LeagueZones_Legend(uint16_t *colour, const char **label, int32_t max)
{
    (void)colour; (void)label; (void)max;
    return 0;
}
#endif
