/*
 * career_seasons.c -- SWOS United's two careers (Playa, 2026-11-19): the main menu's CLASSIC CAREER
 * YEARS (96/97's world, in the season SEASON START chose) and WORLD 26/27 CAREER (World 2026-27),
 * and the career screen's SEASON START.
 *
 * The seasons are SWOS 2020's team database DLC as mods (docs/MODS.md §10.4) in seasons/ beside
 * the game (include/mods.h MODS_SEASONS_DIR; scripts/make_seasons_package.py, installed with the
 * game), each mod.json naming its "season_label" (1994/95 v0.9, 2019/20 WINTER ...) and
 * "season_sort". SEASON START's first choice is 96/97's own data, "1996/97".
 *
 * The world and season played are SWOS.ini's [general] world and season (main.c mods_start: a
 * season only in 96/97's world), and a career that needs others changes them while the game runs
 * (src/world_switch.c, WorldSwitch_Borrow: no restart) -- a contest that is on asked about first, as
 * the game asks before any new one (CheckContinueAbortPrompt).
 *
 * SEASON START is entries 14 / 15 of the career screen, under CAREER YEARS: hidden on the Amiga
 * (its world is its drawer's) and in another world than 96/97. Its choice is taken at CHOOSE
 * TEAM: the season changed then, if it is not the one played, and the career starts in it.
 * INFO beside it (entry 16) shows the chosen season's readme.txt -- its authors' notes, from the
 * DLC -- a page at a time (MenuDialog_ShowText); 96/97's own is seasons/ORIGINAL-9697.TXT.
 */
#include "game_types.h"
#include "career_params.h"
#include "menu_data.h"
#include "menu_system.h"
#include "menus.h"          /* CommonMenuExit */

char _aSeasonStart[] = "SEASON START";
char _aSeasonInfo[] = "INFO";
char _seasonStartText[24] = "1996/97";

#ifdef SWOS_SDL_BUILD

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>

#include "mjson.h"
#include "mods.h"
#include "world.h"
#include "world_fetch.h"
#include "platform_sdl.h"
#include "swos_settings.h"
#include "menu_dialog.h"
#include "assets_check.h"
#include "swos_io.h"
#include "project_identity.h"
#include "career_seasons.h"
#include "moon_world.h"             /* MOON_SLUG */

#include <dirent.h>
#include <sys/stat.h>

extern void CareerMenu(void);
extern PlatformInitOptions *g_arcadeOpts;
extern const char *g_arcadeIniPath;

enum { kMaxSeasons = 96, kSeasonEntries = 14 };   /* (SEASON START: entries 14 label, 15 toggle, 16 INFO) */

/* A team database to play 96/97's world with, in three groups (OPTIONS -> WORLD's list,
 * src/world_menu.c): ORIGINAL -- what SWOS itself shipped, 96/97's own (index 0, the game's data) and
 * the seasons/ folders whose mod.json says "season_group": "original" --, SEASON -- the other
 * seasons/ folders, the community's -- and DLC -- a team database the DLC Manager put in the
 * player's mods folder ("slot": "teamdb"), unless the game ships the same one (its uuid). */
typedef struct {
    char slug[MODS_ID_MAX], label[40], longLabel[48], sort[16], title[40], uuid[40];
    char dir[1100];                     /* its folder ("" for 96/97's own) */
    int32_t group;                      /* CAREER_SEASON_ORIGINAL / _SEASON / _DLC */
} Season;
#define ORIGINAL_README MODS_SEASONS_DIR "/ORIGINAL-9697.TXT"     /* (96/97's own: make_seasons_package.py) */
static Season  s_seasons[kMaxSeasons];
static int32_t s_count = -1;            /* (-1: not scanned yet) */
static int32_t s_pick;                  /* SEASON START's choice: an index of s_seasons */

static char *slurp(const char *path, int *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = n > 0 && n < 1 << 20 ? (char *)malloc((size_t)n + 1) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    if (b) {
        b[n] = 0;
        *len = (int)n;
    }
    return b;
}

static int by_sort(const void *a, const void *b)
{
    const Season *x = (const Season *)a, *y = (const Season *)b;
    if (x->group != y->group)
        return x->group - y->group;
    const int c = strcmp(x->sort, y->sort);
    return c ? c : strcmp(x->label, y->label);
}

static void upper_copy(char *dst, size_t cap, const char *src)
{
    size_t i;
    for (i = 0; src[i] && i + 1 < cap; i++)
        dst[i] = (char)(src[i] >= 'a' && src[i] <= 'z' ? src[i] - 32 : src[i]);
    dst[i] = 0;
}

/* The folder `dir`'s mod.json as the next season of `group` (DLC: any team database, labelled by
 * its "season_label", else its title). 1 when taken. */
static int32_t add_from(const char *slug, const char *dir, int32_t group)
{
    char path[1200], text[128] = "";
    int len = 0;
    if (s_count >= kMaxSeasons)
        return 0;
    snprintf(path, sizeof path, "%s/mod.json", dir);
    char *json = slurp(path, &len);
    if (!json)
        return 0;
    Season *s = &s_seasons[s_count];
    memset(s, 0, sizeof *s);
    if (group == CAREER_SEASON_DLC) {
        char slot[16] = "";
        mjson_get_string(json, len, "$.slot", slot, (int)sizeof slot);
        if (strcmp(slot, "teamdb") != 0) {
            free(json);
            return 0;
        }
        if (mjson_get_string(json, len, "$.season_label", text, (int)sizeof text) <= 0 &&
            mjson_get_string(json, len, "$.title", text, (int)sizeof text) <= 0 &&
            mjson_get_string(json, len, "$.name", text, (int)sizeof text) <= 0)
            snprintf(text, sizeof text, "%s", slug);
        for (char *c = text; *c; c++)   /* (SWOS 2020's names: 2019_20 for 2019/20) */
            if (*c == '_')
                *c = c > text && c[-1] >= '0' && c[-1] <= '9' && c[1] >= '0' && c[1] <= '9' ? '/' : ' ';
    } else if (mjson_get_string(json, len, "$.season_label", text, (int)sizeof text) <= 0) {
        free(json);
        return 0;                       /* (a folder that is no season) */
    }
    /* (a classic season's label as its mod.json gives it, as SEASON START always showed it; a
     *  DLC's title, free text, upper case like the menus') */
    if (group == CAREER_SEASON_SEASON)
        snprintf(s->label, sizeof s->label, "%s", text);
    else
        upper_copy(s->label, sizeof s->label, text);
    /* (its long name, "season_long", for the lists with room: "SWOS V0.9" for "V0.9") */
    if (mjson_get_string(json, len, "$.season_long", text, (int)sizeof text) > 0)
        upper_copy(s->longLabel, sizeof s->longLabel, text);
    else
        snprintf(s->longLabel, sizeof s->longLabel, "%s", s->label);
    if (mjson_get_string(json, len, "$.season_sort", s->sort, (int)sizeof s->sort) <= 0)
        snprintf(s->sort, sizeof s->sort, "%s", s->label);
    /* (PRESET COMPETITION's CLASSIC shows a season by its years: an original's own title says
     *  them, "1994/95 V0.9" for V0.9) */
    if (mjson_get_string(json, len, "$.season_title", text, (int)sizeof text) > 0)
        upper_copy(s->title, sizeof s->title, text);
    else
        snprintf(s->title, sizeof s->title, "%s", s->label);
    if (mjson_get_string(json, len, "$.uuid", s->uuid, (int)sizeof s->uuid) <= 0)
        s->uuid[0] = 0;
    free(json);
    snprintf(s->slug, sizeof s->slug, "%s", slug);
    snprintf(s->dir, sizeof s->dir, "%s", dir);
    s->group = group;
    s_count++;
    return 1;
}

/* A DLC that is one of the game's own seasons (the same uuid, or the same folder name). */
static int32_t shipped(const char *slug, const char *uuid)
{
    for (int32_t i = 1; i < s_count; i++)
        if (s_seasons[i].group != CAREER_SEASON_DLC &&
            (strcmp(s_seasons[i].slug, slug) == 0 || (uuid[0] && strcmp(s_seasons[i].uuid, uuid) == 0)))
            return 1;
    return 0;
}

/* The seasons: 96/97's own first, then every folder of seasons/ with a "season_label", then the
 * team database DLC -- each group in its own order. */
static void scan(void)
{
    if (s_count >= 0)
        return;
    memset(s_seasons, 0, sizeof s_seasons);
    snprintf(s_seasons[0].label, sizeof s_seasons[0].label, "96/97");
    snprintf(s_seasons[0].longLabel, sizeof s_seasons[0].longLabel, "SWOS 96/97");
    snprintf(s_seasons[0].title, sizeof s_seasons[0].title, "1996/97");
    snprintf(s_seasons[0].sort, sizeof s_seasons[0].sort, "1996-00");
    s_seasons[0].group = CAREER_SEASON_ORIGINAL;
    s_count = 1;
    int32_t dlc = 0, originals = 0;
    DIR *d = opendir(MODS_ORIGINALS_DIR);   /* SWOS's own releases (96/97's own: index 0, the game's data) */
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            char dir[1100];
            if (e->d_name[0] == '.' || strlen(e->d_name) >= MODS_ID_MAX)
                continue;
            snprintf(dir, sizeof dir, "%s/%s", MODS_ORIGINALS_DIR, e->d_name);
            if (strcmp(e->d_name, MODS_BASE_9697) == 0) {
                snprintf(s_seasons[0].dir, sizeof s_seasons[0].dir, "%s", dir);   /* (its readme) */
                continue;
            }
            originals += add_from(e->d_name, dir, CAREER_SEASON_ORIGINAL);
        }
        closedir(d);
    }
    d = Mods_PlayerOriginals()[0] ? opendir(Mods_PlayerOriginals()) : NULL;   /* (downloaded in the game) */
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            char dir[1400];
            if (e->d_name[0] == '.' || strlen(e->d_name) >= MODS_ID_MAX || strcmp(e->d_name, MODS_BASE_9697) == 0 ||
                shipped(e->d_name, ""))
                continue;
            snprintf(dir, sizeof dir, "%s/%s", Mods_PlayerOriginals(), e->d_name);
            originals += add_from(e->d_name, dir, CAREER_SEASON_ORIGINAL);
        }
        closedir(d);
    }
    d = opendir(MODS_SEASONS_DIR);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            char dir[1100];
            if (e->d_name[0] == '.' || strlen(e->d_name) >= MODS_ID_MAX)
                continue;
            snprintf(dir, sizeof dir, "%s/%s", MODS_SEASONS_DIR, e->d_name);
            add_from(e->d_name, dir, CAREER_SEASON_SEASON);
        }
        closedir(d);
    }
    const int32_t shippedCount = s_count;
    if (Mods_Root()[0] && (d = opendir(Mods_Root())) != NULL) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            char dir[1100];
            if (e->d_name[0] == '.' || strlen(e->d_name) >= MODS_ID_MAX)
                continue;
            snprintf(dir, sizeof dir, "%s/%s", Mods_Root(), e->d_name);
            if (!add_from(e->d_name, dir, CAREER_SEASON_DLC))
                continue;
            if (shipped(e->d_name, s_seasons[s_count - 1].uuid)) {
                fprintf(stderr, "[seasons] DLC %s: the game's own season already (left out of the list)\n",
                        e->d_name);
                s_count--;
            } else
                dlc++;
        }
        closedir(d);
    }
    qsort(s_seasons + 1, (size_t)(s_count - 1), sizeof s_seasons[0], by_sort);
    fprintf(stderr, "[seasons] %d originals in %s/ (and 96/97's own), %d in %s/, %d team database DLC in %s\n",
            (int)originals, MODS_ORIGINALS_DIR, (int)(shippedCount - 1 - originals), MODS_SEASONS_DIR,
            (int)dlc, Mods_Root());
}

/* The list read again (a DLC installed while the game runs: OPTIONS -> WORLD opened anew). */
void CareerSeasons_Rescan(void)
{
    s_count = -1;
    scan();
}

/* The season this run plays: the season mod that is on, else 96/97's own (index 0). */
static int32_t running(void)
{
    scan();
    for (int32_t i = 1; i < s_count; i++)
        if (Mods_IsOn(s_seasons[i].slug))
            return i;
    return 0;
}

static int32_t index_of(const char *slug)
{
    scan();
    for (int32_t i = 1; i < s_count; i++)
        if (slug && strcmp(s_seasons[i].slug, slug) == 0)
            return i;
    return 0;
}

/* ---- the switch ------------------------------------------------------------------------- */

extern int32_t WorldSwitch_Borrow(const char *world, const char *season);
extern int16_t CheckContinueAbortPrompt(uint8_t *header);
extern uint8_t _aCareer_1[];

/* The world and season a career needs, now (world_switch.c: no restart). 0 when they are played;
 * -1 when the player kept the contest that was on (CheckContinueAbortPrompt: CONTINUE). */
static int32_t switch_to(const char *world, const char *season)
{
    if (CheckContinueAbortPrompt(_aCareer_1) != 0)
        return -1;
    WorldSwitch_Borrow(world, season);
    return 0;
}

/* The career screen's init (menus.c CareerMenuInit, after its defaults): SEASON START at the
 * season running. */
void CareerSeasons_CareerMenuInit(void)
{
    s_pick = running();
}

/* ---- the career screen's SEASON START ----------------------------------------------------- */

/* SEASON START's text: the season, short, and the release in brackets (Redhair, 2026-12-10) --
 * a title "1994/95 V0.9" (mod.json "season_title") is "94/95 (V0.9)", "1995/96 ECE" "95/96 (ECE)",
 * "1996/97" "96/97"; a title of one year, "2001 AD MOON" -- MOON's: Mega-lo-Mania's last epoch,
 * the game Sensible Soccer's little men came from, and 2001: A Space Odyssey's year -- "2001 AD
 * (MOON)". Any other title as it is. */
static void season_start_text(char *out, size_t size, const char *title)
{
    const char *t = title;
    const int years = strlen(t) >= 7 && isdigit((unsigned char)t[0]) && isdigit((unsigned char)t[1]) &&
                      isdigit((unsigned char)t[2]) && isdigit((unsigned char)t[3]) && t[4] == '/' &&
                      isdigit((unsigned char)t[5]) && isdigit((unsigned char)t[6]) &&
                      (t[7] == 0 || t[7] == ' ');
    const int year = strlen(t) > 5 && isdigit((unsigned char)t[0]) && isdigit((unsigned char)t[1]) &&
                     isdigit((unsigned char)t[2]) && isdigit((unsigned char)t[3]) && t[4] == ' ';
    if (year) {
        const int ad = strncmp(t + 5, "AD ", 3) == 0;
        snprintf(out, size, "%.4s%s (%s)", t, ad ? " AD" : "", t + (ad ? 8 : 5));
        return;
    }
    if (!years) {
        snprintf(out, size, "%s", t);
        return;
    }
    const char *rest = t + 7;
    while (*rest == ' ' || *rest == '-')    /* ("2008/09 - TEAM UPDATES": 08/09 (TEAM UPDATES)) */
        rest++;
    if (*rest)
        snprintf(out, size, "%.2s/%.2s (%s)", t + 2, t + 5, rest);
    else
        snprintf(out, size, "%.2s/%.2s", t + 2, t + 5);
}

/* Its text, and the rows shown only in 96/97's world (else CAREER YEARS goes to CHOOSE TEAM). */
void SeasonStart_SetField(void)
{
    scan();
    if (s_pick < 0 || s_pick >= s_count)
        s_pick = 0;
    season_start_text(_seasonStartText, sizeof _seasonStartText, s_seasons[s_pick].title);
    const int32_t shown = World_Current() == WORLD_9697;
    MenuEntry *label = CalcMenuEntryAddress(kSeasonEntries), *toggle = CalcMenuEntryAddress(kSeasonEntries + 1),
              *info = CalcMenuEntryAddress(kSeasonEntries + 2);
    label->isInvisible = toggle->isInvisible = info->isInvisible = (uint16_t)!shown;
    /* CURRENCY (17 label, 18 toggle: string_utils.c) under CAREER YEARS, SEASON START under it. With
     * SEASON START shown there is no row left above CHOOSE TEAM: NAME to CURRENCY a row higher. */
    {
        static const int32_t kRows[] = { 2, 3, 4, 5, 6, 7, 8, 9, 12, 13, 17, 18 };
        static uint16_t s_y[sizeof kRows / sizeof kRows[0]];
        static int32_t s_known;
        for (int32_t i = 0; i < (int32_t)(sizeof kRows / sizeof kRows[0]); i++) {
            MenuEntry *e = CalcMenuEntryAddress((uint16_t)kRows[i]);
            if (!s_known)
                s_y[i] = e->y;
            e->y = (uint16_t)(s_y[i] - (shown ? 20 : 0));
        }
        s_known = 1;
    }
    CalcMenuEntryAddress(13)->downEntry = 18;
    CalcMenuEntryAddress(18)->upEntry = 13;
    CalcMenuEntryAddress(18)->downEntry = (int8_t)(shown ? kSeasonEntries + 1 : 10);
    CalcMenuEntryAddress(kSeasonEntries + 1)->upEntry = 18;
    CalcMenuEntryAddress(kSeasonEntries + 2)->upEntry = 18;
    CalcMenuEntryAddress(10)->upEntry = (int8_t)(shown ? kSeasonEntries + 1 : 18);
}

/* Fire: the list of team databases -- ORIGINAL, SEASONS, DLC (src/world_menu.c) --, this one
 * marked; the one chosen is the career's (CHOOSE TEAM). Until 0.9B a press was the next season,
 * one at a time through about 40. */
void SeasonStartToggle(MenuEntry *entry)
{
    extern int32_t WorldMenu_ChooseSeason(int32_t pick);
    (void)entry;
    scan();
    s_pick = WorldMenu_ChooseSeason(s_pick);
    scan();                             /* (the list read the folders again) */
    SeasonStart_SetField();
    {   /* NATIONALITY: the chosen season's (MOON's planets, its codes) */
        extern void Career_NationalityRefresh(void);
        Career_NationalityRefresh();
    }
}

/* INFO: the chosen season's readme.txt (its authors' notes), else what its mod.json says. */
void SeasonInfo(void)
{
    char path[1200], title[48];
    int len = 0;
    scan();
    if (s_pick < 0 || s_pick >= s_count)
        s_pick = 0;
    const Season *s = &s_seasons[s_pick];
    snprintf(title, sizeof title, "%s", s->label);
    if (s_pick == 0)
        snprintf(path, sizeof path, "%s", ORIGINAL_README);
    else
        snprintf(path, sizeof path, "%s/readme.txt", s->dir);
    char *text = slurp(path, &len);
    if (!text && s_pick > 0) {          /* (no readme: the database's name, authors and version) */
        char manifest[1200], name[128] = "", author[128] = "", version[32] = "", about[512] = "";
        int mlen = 0;
        snprintf(manifest, sizeof manifest, "%s/mod.json", s->dir);
        char *json = slurp(manifest, &mlen);
        if (json) {
            mjson_get_string(json, mlen, "$.title", name, (int)sizeof name);
            mjson_get_string(json, mlen, "$.author", author, (int)sizeof author);
            mjson_get_string(json, mlen, "$.version", version, (int)sizeof version);
            mjson_get_string(json, mlen, "$.about", about, (int)sizeof about);
            free(json);
        }
        for (char *c = name; *c; c++)   /* (the DLC's folder names: 2019_20 for 2019/20) */
            if (*c == '_')
                *c = c > name && c[-1] >= '0' && c[-1] <= '9' && c[1] >= '0' && c[1] <= '9' ? '/' : ' ';
        text = (char *)malloc(1024);
        if (text)
            snprintf(text, 1024, "%s\n\nBy %s\nVersion %s\n\n%s\n\nThis database came without notes.",
                     name[0] ? name : s->label, author[0] ? author : "unknown", version[0] ? version : "1.0", about);
    }
    if (!text) {
        static const char *const ok[] = { "OK" };
        MenuDialog_Show(title, "This season has no notes.", ok, 1, 0);
        return;
    }
    MenuDialog_ShowText(title, text);
    free(text);
}

/* CHOOSE TEAM (career_init.c ChooseTeamAndStartCareer, first): the season SEASON START chose, now
 * when it is not the one played (world_switch.c: no restart). 0: the career goes on. */
int32_t CareerSeasons_StartOther(void)
{
    if (World_Current() != WORLD_9697 || s_pick == running() || s_pick < 0 || s_pick >= s_count)
        return 0;
    WorldSwitch_Borrow("9697", s_seasons[s_pick].slug);
    return 0;
}

/* ---- the nationalities the career will have ----------------------------------------------- */

/* The nationality codes of the season SEASON START chose (Redhair, 2026-12-11): it is played only
 * from CHOOSE TEAM on, but NATIONALITY shows its codes already -- the game's own ones
 * (_shortCountryNames as it was before any season changed it) with its teamdb.json's
 * "nationality_codes" over them. The season played: _shortCountryNames itself. */
const uint8_t *CareerSeasons_Codes(void)
{
    extern uint8_t _shortCountryNames[NATIONALITY_CODES * 3];
    extern const void *Pristine_Of(const void *p);
    static uint8_t codes[NATIONALITY_CODES * 3];
    static char made[sizeof s_seasons[0].slug + 1] = "\1";    /* (the season they are of) */
    scan();
    if (World_Current() != WORLD_9697 || s_pick < 0 || s_pick >= s_count || s_pick == running())
        return _shortCountryNames;
    if (strcmp(made, s_seasons[s_pick].slug) != 0) {
        char path[1300];
        int len = 0;
        memcpy(codes, Pristine_Of(_shortCountryNames), sizeof codes);
        snprintf(path, sizeof path, "%s/data_json/teamdb.json", s_seasons[s_pick].dir);
        char *json = slurp(path, &len);
        const char *o;
        int ol, pos = 0, ko, kl, vo, vl, vt;
        if (json && mjson_find(json, len, "$.nationality_codes", &o, &ol) == MJSON_TOK_OBJECT)
            while ((pos = mjson_next(o, ol, pos, &ko, &kl, &vo, &vl, &vt)) != 0) {
                const int nat = atoi(o + ko + 1);   /* (as teamdb.c reads them) */
                if (vt == MJSON_TOK_STRING && vl == 5 && nat >= 0 && nat < NATIONALITY_CODES)
                    memcpy(codes + nat * 3, o + vo + 1, 3);
            }
        free(json);
        snprintf(made, sizeof made, "%s", s_seasons[s_pick].slug);
    }
    return codes;
}

/* MOON's career: MOON played, or chosen at SEASON START. */
int32_t CareerSeasons_MoonCareer(void)
{
    extern int32_t Moon_Active(void);
    scan();
    if (World_Current() != WORLD_9697)
        return 0;
    if (s_pick >= 0 && s_pick < s_count && s_pick != running())
        return strcmp(s_seasons[s_pick].slug, MOON_SLUG) == 0;
    return Moon_Active();
}

/* ---- the main menu's two careers ---------------------------------------------------------- */

/* CLASSIC CAREER: 96/97's world, in the season SWOS.ini names (SEASON START's), then the career
 * screen. */
void CareerSeasons_Classic(void)
{
    if (switch_to("9697", g_arcadeOpts ? g_arcadeOpts->season : "") == 0)
        CareerMenu();
    else
        CommonMenuExit();   /* (as CareerMenu ends: CareerSeasons_World) */
}

/* World 2026-27 ready to play: 1; else said -- with the download, or a way to the setup -- and 0. (WORLD 26/27 CAREER, PRESET COMPETITION's WORLD 26/27: src/preset_worlds.c.) */
int32_t CareerSeasons_World2627Installed(void)
{
    /* (its mod only off: turned on; not there: DOWNLOAD NOW -- src/world_fetch.c) */
    return World_Current() == WORLD_2627 || WorldFetch_Ready(WORLD_2627);
}

/* WORLD 26/27 CAREER: World 2026-27 -- installed, else said. */
void CareerSeasons_World(void)
{
    if (CareerSeasons_World2627Installed() && switch_to("2627", NULL) == 0)
        CareerMenu();
    else
        /* (a dialog was shown -- not installed, or the competition on kept -- and the main menu came
         *  back unpacked from its bytes, entries 11..16 as there: CONTINUE shown, empty, leading into
         *  no career. Set as every main-menu handler ends: src/menus.c) */
        CommonMenuExit();
}

/* The seasons, for PRESET COMPETITION's CLASSIC (src/preset_worlds.c): how many (96/97's own the
 * first), each one's label and folder ("" for 96/97's own), and the one played (its index; 0 in
 * another world than 96/97). */
int32_t     CareerSeasons_Count(void)        { scan(); return s_count; }
const char *CareerSeasons_Label(int32_t i)   { scan(); return i >= 0 && i < s_count ? s_seasons[i].label : ""; }
const char *CareerSeasons_LongLabel(int32_t i) { scan(); return i >= 0 && i < s_count ? s_seasons[i].longLabel : ""; }
const char *CareerSeasons_Slug(int32_t i)    { scan(); return i > 0 && i < s_count ? s_seasons[i].slug : ""; }
const char *CareerSeasons_Sort(int32_t i)    { scan(); return i >= 0 && i < s_count ? s_seasons[i].sort : ""; }
const char *CareerSeasons_Title(int32_t i)   { scan(); return i >= 0 && i < s_count ? s_seasons[i].title : ""; }
const char *CareerSeasons_Dir(int32_t i)     { scan(); return i > 0 && i < s_count ? s_seasons[i].dir : ""; }
int32_t     CareerSeasons_Group(int32_t i)   { scan(); return i >= 0 && i < s_count ? s_seasons[i].group : -1; }
int32_t     CareerSeasons_IndexOf(const char *slug) { return slug && slug[0] ? index_of(slug) : 0; }
int32_t     CareerSeasons_Running(void)      { return World_Current() == WORLD_9697 ? running() : 0; }

/* The season a career save is made in (save_format_json.c "season"): its label, "" for 96/97's own
 * (or another world). */
const char *CareerSeasons_RunningSlug(void)
{
    const int32_t i = World_Current() == WORLD_9697 ? running() : 0;
    return i ? s_seasons[i].slug : "";
}
const char *CareerSeasons_LabelOf(const char *slug)
{
    const int32_t i = index_of(slug);
    return slug && slug[0] && !i ? slug : s_seasons[i].label;
}

#else   /* the Amiga: 96/97 alone, SEASON START hidden (career_init.c) */

void SeasonStart_SetField(void) {}
void SeasonStartToggle(MenuEntry *entry) { (void)entry; }
void SeasonInfo(void) {}
const uint8_t *CareerSeasons_Codes(void)
{
    extern uint8_t _shortCountryNames[];
    return _shortCountryNames;
}
int32_t CareerSeasons_MoonCareer(void) { return 0; }

#endif
