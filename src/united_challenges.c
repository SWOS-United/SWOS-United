/*
 * united_challenges.c -- SWOS United's challenge screens (fork mod "challenges2020"): SWOS 2020's
 * challenge mode as it looked there -- SELECT CATEGORY, a category's challenges twelve to a page
 * with their stars and descriptions, a challenge's page (PLAY SCENARIO, VIEW ONLINE STATS) and the
 * category's SCENARIO COMPLETION -- its menus imported (data_json/menus/swos2020/, the importer's
 * "challenge mode" group), their handlers here under SWOS 2020's names (game.cpp ScenarioGame).
 *
 * The challenges themselves are OpenSWOS's challenges mod's, shared: this mod draws them and asks
 * it through its "challenges" service (categories, list, info, play; OpenSWOS docs/MODS.md §18),
 * and it opens these screens in place of its own through "challenges-screens" (open). The online
 * lines and lists come from the online-records mod's service (challenges.wins / winners /
 * ranking): without it, or offline, the screens say so and the rest works. After the log-in the
 * player's wins there are marked done here (the mod's "sync").
 *
 * Not drawn yet: SWOS 2020's red cards and injury icons on a challenge's page.
 */
#include "mod_api.h"

#if defined(SWOS_SDL_BUILD)

#include "display.h"            /* FRONTBUFFER_ROW_STRIDE_BYTES */
#include "input_text.h"
#include "kit_art.h"           /* KitLook: the little players on a challenge's page */
#include "endian_helpers.h"
#include "menu_load_json.h"
#include "menu_system.h"
#include "online_menus.h"       /* OnlineMenus_ServerLogIn: SWOS 2020's log-in in front */
#include "swos2020_menus.h"
#include "text_render.h"
#include "uniform.h"            /* the editor's UNIFORMS: the UNIFORM screen */
#include "united_scn.h"
#include "united_ui.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>             /* (CREATE -> IMPORT: a folder's .SCN files) */
#include <sys/stat.h>
#if defined(_WIN32) && !defined(__CYGWIN__)
#include <direct.h>             /* _mkdir */
#endif
#include "swos_io.h"            /* swos_ini_path, swos_assets_dir, swos_save_dir */

#define SLUG "challenges2020"

extern void SetExitMenuFlag(void);
extern uint16_t _fireResetFlag;
extern uint8_t _currentMenu[];
extern void *_charTables[];
extern volatile uintptr_t _frontbufferBasePtr;
extern int _menu_draw_x_offset;

enum { kDarkBlue = 3, kGray = 7, kLightBrownWithYellowFrame = 6, kRed = 10, kPurple = 11, kLightBlue = 13, kGreen = 14,
       kWhiteText2 = 2, kYellowText = 15, kLeftAligned = 1 << 15, kRightAligned = 1 << 14 };

static MenuEntry *entry_at(int32_t ordinal) { return CalcMenuEntryAddress((uint16_t)ordinal); }
static int32_t selected_ordinal(void)
{
    const MenuEntry *sel = ((Menu *)_currentMenu)->selectedEntry;
    return sel ? (int32_t)sel->ordinal : -1;
}

static void set_text(MenuEntry *e, const char *text)
{
    e->fg = (uintptr_t)text;
}
static void set_color(MenuEntry *e, uint16_t color)
{
    e->stringFlags = (uint16_t)((e->stringFlags & ~0x0F) | color);
}
static void set_back(MenuEntry *e, uint16_t color)
{
    e->background = ENTRY_FRAME_AND_BACK_COLOR;
    e->bgColor = color;
}
static int32_t text_width(const char *s, const MenuEntry *e)
{
    /* (the font the menu draws it in: menu_system.c's string entry) */
    return GetTextWidth((uint8_t *)s, (uint8_t *)_charTables[((e->stringFlags & STR_FLAGS_MASK) >> 2) / 4]);
}

/* SWOS 2020's ISS headers in full (its OnDraws) */
static const char *long_category(const char *c)
{
    return !strcmp(c, "ISS DELUXE") ? "INTERNATIONAL SUPERSTAR SOCCER DELUXE"
         : !strcmp(c, "ISS 64") ? "INTERNATIONAL SUPERSTAR SOCCER 64" : c;
}

/* An entry centred on the screen, its width the text's + pad. The imported menus' coordinates are
 * SWOS 2020's less 8 (its 320 wide screen's middle is their 152: the grids and EXIT stand on it);
 * shift is how far the loaded menu stands from the JSON's coordinates (a reference entry's x then
 * and now). */
static void centre(MenuEntry *e, const char *text, int32_t pad, int32_t shift)
{
    const int32_t w = text_width(text, e) + pad;
    e->dwWidth = (uint16_t)w;
    e->x = (uint16_t)((2 * 152 - w) / 2 + shift);
}

/* ---- SWOS 2020's pictures (PixelmapAndStrings.h, game.cpp), its drawMapEx: '1'-'F' a palette
 * index, '0' left as it is ---- */

static const char *const k_stars[100] = {
#define S36(a) a
    "000000000000000000000000000000000000", "000000000000000000000000000000000000",
    "000C00000000000000000000000000000000", "0CCCCC000000000000000000000000000000",
    "00CCC8800000000000000000000000000000", "00C8C8000000000000000000000000000000",
    "000808000000000000000000000000000000", "000000000000000000000000000000000000",
    "000000000000000000000000000000000000", "000000000000000000000000000000000000",
    "000C00000000000000000000000000000000", "000C80000000000000000000000000000000",
    "CCCCCCC00000000000000000000000000000", "0CCCCC880000000000000000000000000000",
    "00CCC8800000000000000000000000000000", "0CCCCC000000000000000000000000000000",
    "0C888C800000000000000000000000000000", "008000800000000000000000000000000000",
    "000000000000000000000000000000000000", "000000000000000000000000000000000000",
    "000C00000000000000000000000000000000", "000C80000000000000000000000000000000",
    "CCCCCCC00A00000000000000000000000000", "0CCCCC8AAAAA000000000000000000000000",
    "00CCC880AAA8800000000000000000000000", "0CCCCC00A8A8000000000000000000000000",
    "0C888C800808000000000000000000000000", "008000800000000000000000000000000000",
    "000000000000000000000000000000000000", "000000000000000000000000000000000000",
    "000C00000A00000000000000000000000000", "000C80000A80000000000000000000000000",
    "CCCCCCAAAAAAA00000000000000000000000", "0CCCCC8AAAAA880000000000000000000000",
    "00CCC880AAA8800000000000000000000000", "0CCCCC0AAAAA000000000000000000000000",
    "0C888C8A888A800000000000000000000000", "008000808000800000000000000000000000",
    "000000000000000000000000000000000000", "000000000000000000000000000000000000",
    "000C00000A00000000000000000000000000", "000C80000A80000000000000000000000000",
    "CCCCCCAAAAAAA00600000000000000000000", "0CCCCC8AAAAA866666000000000000000000",
    "00CCC880AAA8806668800000000000000000", "0CCCCC0AAAAA006868000000000000000000",
    "0C888C8A888A800808000000000000000000", "008000808000800000000000000000000000",
    "000000000000000000000000000000000000", "000000000000000000000000000000000000",
    "000C00000A00000600000000000000000000", "000C80000A80000680000000000000000000",
    "CCCCCCAAAAAA666666600000000000000000", "0CCCCC8AAAAA866666880000000000000000",
    "00CCC880AAA8806668800000000000000000", "0CCCCC0AAAAA066666000000000000000000",
    "0C888C8A888A868886800000000000000000", "008000808000808000800000000000000000",
    "000000000000000000000000000000000000", "000000000000000000000000000000000000",
    "000C00000A00000600000000000000000000", "000C80000A80000680000000000000000000",
    "CCCCCCAAAAAA666666600F00000000000000", "0CCCCC8AAAAA8666668FFFFF000000000000",
    "00CCC880AAA880666880FFF8800000000000", "0CCCCC0AAAAA06666600F8F8000000000000",
    "0C888C8A888A868886800808000000000000", "008000808000808000800000000000000000",
    "000000000000000000000000000000000000", "000000000000000000000000000000000000",
    "000C00000A00000600000F00000000000000", "000C80000A80000680000F80000000000000",
    "CCCCCCAAAAAA666666FFFFFFF00000000000", "0CCCCC8AAAAA8666668FFFFF880000000000",
    "00CCC880AAA880666880FFF8800000000000", "0CCCCC0AAAAA0666660FFFFF000000000000",
    "0C888C8A888A8688868F888F800000000000", "008000808000808000808000800000000000",
    "000000000000000000000000000000000000", "000000000000000000000000000000000000",
    "000C00000A00000600000F00000000000000", "000C80000A80000680000F80000000000000",
    "CCCCCCAAAAAA666666FFFFFFF00200000000", "0CCCCC8AAAAA8666668FFFFF822222000000",
    "00CCC880AAA880666880FFF8802228800000", "0CCCCC0AAAAA0666660FFFFF002828000000",
    "0C888C8A888A8688868F888F800808000000", "008000808000808000808000800000000000",
    "000000000000000000000000000000000000", "000000000000000000000000000000000000",
    "000C00000A00000600000F00000200000000", "000C80000A80000680000F80000280000000",
    "CCCCCCAAAAAA666666FFFFFF222222200000", "0CCCCC8AAAAA8666668FFFFF822222880000",
    "00CCC880AAA880666880FFF8802228800000", "0CCCCC0AAAAA0666660FFFFF022222000000",
    "0C888C8A888A8688868F888F828882800000", "008000808000808000808000808000800000",
    "000000000000000000000000000000000000", "000000000000000000000000000000000000",
#undef S36
};

/* check_symbols_and_etc_12x13_4x1_map's third picture (drawCheckIcon(.., 0)): the small tick, eight
 * rows high (the first is the big one) */
static const char *const k_check[13] = {
    "000002000000",
    "00002E300000",
    "000023800000",
    "2002E3000000",
    "E20238000000",
    "0E2E30000000",
    "00E380000000",
    "003800000000",
    "000000000000",
    "000000000000",
    "000000000000",
    "000000000000",
    "000000000000",
};
/* showLockSprite's (game.cpp): 0 on a coloured button, 1 on a grey one */
static const char *const k_lock[2][8] = {
    { "00011100", "00100010", "00100010", "0AAAAAA5", "0AAAAAA5", "0AAA4AA5", "0AAA4AA5", "0AAAAAA5" },
    { "00011100", "00100010", "00100010", "06666665", "06666665", "06664665", "06664665", "06666665" },
};

static void draw_map(const char *const *map, int32_t ox, int32_t oy, int32_t offx, int32_t offy, int32_t w,
                     int32_t h)
{
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr + _menu_draw_x_offset;
    for (int32_t y = 0; y < h; y++)
        for (int32_t x = 0; x < w; x++) {
            const char c = map[offy + y][offx + x];
            if (c != '0')
                fb[(uint32_t)(oy + y) * FRONTBUFFER_ROW_STRIDE_BYTES + ox + x] =
                    (uint8_t)(c <= '9' ? c - '0' : c - 'A' + 10);
        }
}

/* SWOS 2020's pictures for the cards and injuries screen (game.cpp drawRedCard, drawInjuries, the arrows) */
static const char *const k_redCard[15] = {
    "6AAAAAAAA000000000000000",
    "AAAAAAAAA800000000000000",
    "AAAAAAAAA800000000000000",
    "AAAAAAAAA800000000000000",
    "AAAAAAAAA800000000000000",
    "AAAAAAAAA800000000000000",
    "AAAAAAAAA800000000000000",
    "AAAAAAAAA800000000000000",
    "AAAAAAAAA800000000000000",
    "AAAAAAACC800000000000000",
    "088888888800000000000000",
    "088888888800000000000000",
    "000000000000000000000000",
    "000000000000000000000000",
    "000000000000000000000000",
};
static const char *const k_arrow[12] = {
    "00A000000000",
    "00A300000000",
    "0AAA00000000",
    "0AAA30000000",
    "AAAAA0000000",
    "A0A3A3000000",
    "00A303000000",
    "00A300000000",
    "00A300000000",
    "00A300000000",
    "00A300000000",
    "000300000000",
};
/* the ten 16x10 injury pictures side by side: 1 the plaster, then 4..9 the levels 2..7 */
static const char *const k_injury[10] = {
    "0006AAAA000000000033300000000000006650000000000000333000000000000006AAAA000000000006AAAA000000000006AAAA000000000006AAAA000000000006AAAA000000000002222200000000",
    "000AAAAA80000000033717000000000006651700000000000339170000000000000AA2AA80000000000A222A80000000000A222A80000000000A2A2A80000000000A222A800000000002333280000000",
    "6AAAAAAAAAA000003922173800000000562217480000000039221738000000006AAAA2CAAAA000006AAAAC2CAAA000006AAAAC2CAAA000006AAA2C2CAAA000006AAAACC2AAA000002222333222200000",
    "AAAAAAAAAAA80000312484380000000051248448000000003124443800000000AAAAA2CAAAA80000AAAA222CAAA80000AAAA222CAAA80000AAAA222CAAA80000AAAAA22CCAA800002333333333280000",
    "AAAAAAAAAAC80000074655880000000007465588000000000745548800000000AAAAA2CAAAC80000AAAA2CCCAAC80000AAAAAC2CAAC80000AAAAAA2CAAC80000AAAAA2CCAAC800002222333222180000",
    "008AAAAA88880000046354880000000004635488000000000453438800000000008AA2CA88880000008A222A88880000008A222C88880000008AAA2C88880000008AAACA888800000082333288880000",
    "000AAAAA80000000004548800000000000454880000000000044388000000000000AAACC80000000000AACCC80000000000AACCC80000000000AAAAC80000000000AA2CC800000000002222180000000",
    "0000888880000000000888000000000000088800000000000008880000000000000088888000000000008888800000000000888880000000000088888000000000008888800000000000888880000000",
    "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
    "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
};

static void draw_half(const char *const *map, int32_t ox, int32_t oy, int32_t w, int32_t h)
{
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr + _menu_draw_x_offset;
    for (int32_t y = 0; y < h; y += 2)
        for (int32_t x = 0; x < w; x += 2) {
            const char c = map[y][x];
            if (c != '0')
                fb[(uint32_t)(oy + y / 2) * FRONTBUFFER_ROW_STRIDE_BYTES + ox + x / 2] =
                    (uint8_t)(c <= '9' ? c - '0' : c - 'A' + 10);
        }
}

static int32_t stars_width(int32_t n) { return n * 8 - 2 * (n - 1); }
static void draw_stars(int32_t n, int32_t ox, int32_t oy)
{
    if (n < 1)
        return;
    if (n > 5)
        n = 5;
    draw_map(k_stars, ox, oy, 0, 10 * (1 + 2 * (n - 1)), 36, 10);
}
void United_DrawStars(int32_t n, int32_t x, int32_t y) { draw_stars(n, x, y); }
void United_DrawRating(int32_t halves, int32_t x, int32_t y)    /* (SWOS 2020's getStarIconIndex) */
{
    if (halves >= 1 && halves <= 10)
        draw_map(k_stars, x, y, 0, 10 * (halves - 1), 36, 10);
}

/* ---- the challenges, from OpenSWOS's challenges mod ---- */

typedef struct { char name[32], needs[160]; int32_t done, all, closed; } Cat;   /* closed: 1 never, 2 waiting for needs */
typedef struct { char id[40], label[64]; int32_t difficulty, state; } Item;    /* state: 0 open, 1 done, 2 locked */

static Cat     s_cats[24];
static int32_t s_numCats, s_catPage;
static char    s_cat[32];               /* the category being shown */
enum { kItems = 1024 };
static Item    s_items[kItems];
static int32_t s_numItems, s_page;
static char    s_sel[40];               /* the challenge on its page */
static char    s_info[4096];

static int32_t call(const char *method, const char *args, char *out, uint32_t cap)
{
    return ModApi_CallService("challenges", method, args, out, cap);
}

/* the next tab-separated field of a line; the line moves on */
static char *field(char **p)
{
    char *start = *p;
    if (!start)
        return (char *)"";
    char *tab = strpbrk(start, "\t\n");
    if (tab) {
        const char was = *tab;
        *tab = 0;
        *p = was == '\t' ? tab + 1 : NULL;
    } else {
        *p = NULL;
    }
    return start;
}

static void fetch_categories(void)
{
    static char buf[4096];
    s_numCats = 0;
    if (call("categories", "{}", buf, sizeof buf) != 0)
        return;
    for (char *line = buf; line && *line && s_numCats < 24;) {
        char *next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        char *p = line;
        Cat *c = &s_cats[s_numCats];
        snprintf(c->name, sizeof c->name, "%s", field(&p));
        c->done = atoi(field(&p));
        c->all = atoi(field(&p));
        c->closed = atoi(field(&p));
        snprintf(c->needs, sizeof c->needs, "%s", p ? field(&p) : "");
        if (strcmp(c->name, "CUSTOM") != 0)     /* (the player's own: CUSTOM CHALLENGES) */
            s_numCats++;
        line = next;
    }
}

static void fetch_list(void)
{
    static char buf[1 << 17];
    char args[96], esc[64];
    s_numItems = 0;
    snprintf(args, sizeof args, "{\"category\":\"%s\"}", ModApi_JsonEscape(s_cat, esc, sizeof esc));
    if (call("list", args, buf, sizeof buf) != 0)
        return;
    for (char *line = buf; line && *line && s_numItems < kItems;) {
        char *next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        char *p = line;
        Item *it = &s_items[s_numItems++];
        snprintf(it->id, sizeof it->id, "%s", field(&p));
        snprintf(it->label, sizeof it->label, "%s", field(&p));
        it->difficulty = atoi(field(&p));
        it->state = atoi(field(&p));
        line = next;
    }
}

static int32_t fetch_info(const char *id, char *out, uint32_t cap)
{
    char args[96], esc[64];
    snprintf(args, sizeof args, "{\"id\":\"%s\"}", ModApi_JsonEscape(id, esc, sizeof esc));
    return call("info", args, out, cap) == 0;
}

/* The player's wins on the server marked done here (SWOS 2020's getScenarioCompleted, after the
 * log-in): the challenges mod's "sync", asked at the log-in and taken when the answer has come --
 * the screens never wait on it. */
static int32_t s_sync;                  /* 1 to be asked afresh, 2 awaited, 0 none */
static void sync_poll(void)
{
    char out[8];
    if (!s_sync)
        return;
    if (call("sync", s_sync == 1 ? "{\"fresh\":true}" : "{}", out, sizeof out) == 1) {
        s_sync = 2;
        return;
    }
    s_sync = 0;
    fetch_categories();
    if (s_cat[0])
        fetch_list();
}

/* a field of an "info" answer ("<key>\t<value>" lines), into out */
static const char *info_get(const char *info, const char *key, char *out, uint32_t cap)
{
    const size_t k = strlen(key);
    out[0] = 0;
    for (const char *p = info; p && *p;) {
        const char *nl = strchr(p, '\n');
        if (!strncmp(p, key, k) && p[k] == '\t') {
            const size_t n = nl ? (size_t)(nl - p - k - 1) : strlen(p + k + 1);
            snprintf(out, cap, "%.*s", (int)(n < cap ? n : cap - 1), p + k + 1);
            break;
        }
        p = nl ? nl + 1 : NULL;
    }
    return out;
}
static int32_t info_num(const char *info, const char *key)
{
    char v[24];
    return atoi(info_get(info, key, v, sizeof v));
}

/* SWOS_CHALLENGES2020_TEST=<category>[/<id>] with --menu=swos2020/<a challenge screen>: the screen
 * opened straight, on that category (and challenge) -- the screens' check, as there is no way to
 * script the menus' keys. */
static void test_state(void)
{
    const char *t = getenv("SWOS_CHALLENGES2020_TEST");
    if (!t || s_cat[0])
        return;
    const char *slash = strchr(t, '/');
    snprintf(s_cat, sizeof s_cat, "%.*s", (int)(slash ? slash - t : (long)strlen(t)), t);
    if (slash)
        snprintf(s_sel, sizeof s_sel, "%s", slash + 1);
    fetch_list();
    if (s_sel[0])
        fetch_info(s_sel, s_info, sizeof s_info);
}

/* ---- a button with an icon and a name (SELECT CATEGORY, a category's challenges) ---- */

/* The icon (a check once completed, a lock while closed) and the name, centred together inside the
 * button. As SWOS 2020 does ("   %s"), the name keeps room for the icon with spaces in front of it;
 * a name too long for what is left is cut and ended with "...". */
enum { kNoIcon, kCheckIcon, kLockIcon };
enum { kButtonMargin = 3 };

static void icon_label(char *out, uint32_t cap, const char *name, int32_t icon, const MenuEntry *e,
                       int32_t challenge)
{
    /* SWOS 2020's "   %s": spaces before the name for the icon -- enough of them here, whose space is
     * narrower, to take it: 15 for a category's, whose tick and lock then stand 12 to 13 left of the
     * name, as measured on SWOS 2020's SELECT CATEGORY; a challenge's three of its 6-wide spaces, 18 */
    char pad[24] = "";
    uint32_t p = 0;
    if (icon != kNoIcon)
        while (p + 1 < sizeof pad && text_width(pad, e) < (challenge ? 18 : 15)) {
            pad[p++] = ' ';
            pad[p] = 0;
        }
    const int32_t limit = (int32_t)e->dwWidth - 2 * kButtonMargin;
    int32_t n = (int32_t)strlen(name);
    snprintf(out, cap, "%s%s", pad, name);
    while (n > 1 && text_width(out, e) > limit) {
        while (--n > 1 && name[n - 1] == ' ') {}        /* ("WORLD..." not "WORLD ...") */
        snprintf(out, cap, "%s%.*s...", pad, (int)n, name);
    }
}

/* The icon left of an entry's icon_label, from its afterDraw, where SWOS 2020 puts it
 * (selectCategoryMenu_OnBackground, scenarioModeMainMenu_OnBackground): in the room the label's
 * spaces leave at its left end, from the label's own left -- a category's button 2 in and 4 down,
 * a challenge's 5 in and 3 down; the tick one more across than the lock. */
static void draw_icon(const MenuEntry *e, int32_t icon, int32_t challenge)
{
    if (icon == kNoIcon)
        return;
    const int32_t left = e->x + (int32_t)e->dwWidth / 2 - (text_width((const char *)e->fg, e) + 1) / 2;
    const int32_t x = left + (challenge ? 5 : 2), y = e->y + (challenge ? 3 : 4);
    if (icon == kCheckIcon)
        draw_map(k_check, x + 1, y, 0, 0, 12, 13);
    else
        draw_map(k_lock[1], x, y, 0, 0, 8, 8);
}

/* ---- SELECT CATEGORY ---- */

/* SWOS 2020's screen (selectCategory.mnu, selectCategoryMenu_OnDraw): the wide button at the top
 * (act4, its SWOS MASTERS), two rows of two under it (act11 .. act22), then - USER CREATED
 * CONTENT - and CUSTOM CHALLENGES (actX). Five categories a page, in the pack's order (SWOS 2020's
 * pack puts SWOS MASTERS first). MORE (act31, wide, under the rows; act32 is never shown) is always
 * there, greyed out and passed over while there is one page (the owner, 2026-11-13: SWOS 2020's
 * pack alone), green when packs bring more. */
enum { kPerCatPage = 5 };
static const int32_t k_catSlots[kPerCatPage] = { SelectCategoryMenu_act4, SelectCategoryMenu_act11, SelectCategoryMenu_act12,
                                                 SelectCategoryMenu_act21, SelectCategoryMenu_act22 };
static char s_catText[kPerCatPage][64], s_moreText[24];

static int32_t cat_shift(void) { return (int32_t)entry_at(SelectCategoryMenu_exit)->x - 112; }
static int32_t cat_shift_y(void) { return (int32_t)entry_at(SelectCategoryMenu_exit)->y - 186; }
static int32_t cat_pages(void) { return s_numCats ? (s_numCats + kPerCatPage - 1) / kPerCatPage : 1; }

static int32_t category_complete(const Cat *c) { return c->all && c->done == c->all; }

static int32_t category_icon(const Cat *c)
{
    return category_complete(c) ? kCheckIcon : c->closed ? kLockIcon : kNoIcon;
}

static void category_AfterDraw(MenuEntry *e)
{
    for (int32_t s = 0; s < kPerCatPage; s++)
        if (e == entry_at(k_catSlots[s])) {
            const int32_t k = s_catPage * kPerCatPage + s;
            if (k < s_numCats)
                draw_icon(e, category_icon(&s_cats[k]), 0);
        }
}

static void place(int32_t ordinal, int32_t x, int32_t y, int32_t w)
{
    MenuEntry *e = entry_at(ordinal);
    e->x = (uint16_t)(x + cat_shift());
    e->y = (uint16_t)(y + cat_shift_y());
    if (w)
        e->dwWidth = (uint16_t)w;
}

static void selectCategoryMenu_layout(void)
{
    /* SWOS 2020's coordinates (the loaded menu stands shifted from them, as EXIT shows): act4 at
     * 34, the rows at 64 and 94, MORE at 124 (always there: greyed out with one page), the line at
     * 141 and CUSTOM CHALLENGES at 160 -- moved down from SWOS 2020's 126 / 145 to make room. */
    const int32_t more = cat_pages() > 1;      /* (MORE works: the cursor goes through it) */
    place(SelectCategoryMenu_act4, 72, 34, 160);
    place(SelectCategoryMenu_act11, 2, 64, 0);
    place(SelectCategoryMenu_act12, 162, 64, 0);
    place(SelectCategoryMenu_act21, 2, 94, 0);
    place(SelectCategoryMenu_act22, 162, 94, 0);
    place(SelectCategoryMenu_act31, 72, 124, 160);
    place(SelectCategoryMenu_sepaLine, -8, 141, 0);
    place(SelectCategoryMenu_actX, 72, 160, 0);
    for (int32_t s = 0; s < kPerCatPage; s++)
        entry_at(k_catSlots[s])->afterDrawCb = category_AfterDraw;
    /* up and down: through MORE when it is there */
    const int8_t below = (int8_t)(more ? SelectCategoryMenu_act31 : SelectCategoryMenu_actX);
    entry_at(SelectCategoryMenu_act21)->downEntry = below;
    entry_at(SelectCategoryMenu_act22)->downEntry = below;
    entry_at(SelectCategoryMenu_actX)->upEntry = (int8_t)(more ? SelectCategoryMenu_act31 : SelectCategoryMenu_act21);
    MenuEntry *m = entry_at(SelectCategoryMenu_act31);
    m->upEntry = SelectCategoryMenu_act21;
    m->downEntry = SelectCategoryMenu_actX;
    m->leftEntry = m->rightEntry = -1;
    entry_at(SelectCategoryMenu_act32)->isInvisible = 1;
}

static void selectCategoryMenu_OnInit(void)
{
    fetch_categories();
    if (s_catPage >= cat_pages())
        s_catPage = 0;
    selectCategoryMenu_layout();
}

static void selectCategoryMenu_OnDraw(void)
{
    sync_poll();
    selectCategoryMenu_layout();
    for (int32_t s = 0; s < kPerCatPage; s++) {
        MenuEntry *e = entry_at(k_catSlots[s]);
        const int32_t k = s_catPage * kPerCatPage + s;
        e->isInvisible = k >= s_numCats;
        if (k >= s_numCats)
            continue;
        const Cat *c = &s_cats[k];
        const int32_t done = category_complete(c);
        icon_label(s_catText[s], sizeof s_catText[s], c->name, category_icon(c), e, 0);
        set_text(e, s_catText[s]);
        set_back(e, done ? kLightBlue : c->closed ? kGray : kGreen);
    }
    MenuEntry *more = entry_at(SelectCategoryMenu_act31);
    more->isInvisible = 0;
    more->isDisabled = (uint16_t)(cat_pages() <= 1);
    if (cat_pages() > 1)
        snprintf(s_moreText, sizeof s_moreText, "MORE (%d / %d)", (int)s_catPage + 1, (int)cat_pages());
    else
        snprintf(s_moreText, sizeof s_moreText, "MORE");
    set_text(more, s_moreText);
    set_back(more, cat_pages() > 1 ? kGreen : kGray);
}

static void selectCategoryMenu_OnReturn(void) {}
static void selectCategoryMenu_OnBackground(void) {}

static void show(const char *name)
{
    uint8_t *menu = MenuJson_Load(name);
    if (menu)
        ShowMenu(menu);
    else
        fprintf(stderr, "[challenges2020] cannot show %s\n", name);
}

/* A locked category's notice (SWOS 2020's showCategoryIsNotAvailableMessage): the game's dialog,
 * which wraps its lines -- the error box holds one, and these ran off it and the screen. The fire
 * that picked the category is not its answer. */
static void category_notice(const char *text)
{
    static const char *const ok[] = { "OK" };
    _fireResetFlag = 1;
    ModApi_ShowDialog("CHALLENGE MODE", text, ok, 1, 0);
}

static void open_category(int32_t slot)
{
    const int32_t k = s_catPage * kPerCatPage + slot;
    if (k >= s_numCats)
        return;
    if (s_cats[k].closed == 2) {            /* SWOS 2020's SWOS MASTERS (showCategoryIsNotAvailableMessage 1) */
        char text[256];
        snprintf(text, sizeof text, "FOLLOWING CATEGORIES SHOULD BE COMPLETED TO UNLOCK %s.|- %s -", s_cats[k].name,
                 s_cats[k].needs);
        category_notice(text);
        return;
    }
    if (s_cats[k].closed) {
        category_notice("THIS CATEGORY WILL BE AVAILABLE, AFTER RELEASING LATER.");
        return;
    }
    snprintf(s_cat, sizeof s_cat, "%s", s_cats[k].name);
    s_page = 0;
    show("swos2020/scenarioModeMainMenu");
    fetch_categories();                     /* (what was beaten since) */
}

/* SWOS 2020's handlers by entry: act11 cat2 .. act32 cat7, act4 cat8 */
static void cat8_onSelect(void) { open_category(0); }   /* act4: the top one */
static void cat2_onSelect(void) { open_category(1); }
static void cat3_onSelect(void) { open_category(2); }
static void cat4_onSelect(void) { open_category(3); }
static void cat5_onSelect(void) { open_category(4); }
static void cat6_onSelect(void)             /* act31: MORE */
{
    if (cat_pages() > 1)
        s_catPage = (s_catPage + 1) % cat_pages();
}
static void cat7_onSelect(void) {}          /* act32: never shown */

static void catX_onSelect(void)             /* CUSTOM CHALLENGES: SWOS 2020's CREATE / SHARE / PLAY */
{
    show("swos2020/customChallengesMainMenu");
    fetch_categories();
}

static void selectCategoryMenu_exit_onSelect(void) { SetExitMenuFlag(); }

/* ---- a category's challenges: twelve a page ---- */

static const int32_t k_slots[12] = {
    ScenarioModeMainMenu_s00, ScenarioModeMainMenu_s01, ScenarioModeMainMenu_s02, ScenarioModeMainMenu_s10,
    ScenarioModeMainMenu_s11, ScenarioModeMainMenu_s12, ScenarioModeMainMenu_s20, ScenarioModeMainMenu_s21,
    ScenarioModeMainMenu_s22, ScenarioModeMainMenu_s30, ScenarioModeMainMenu_s31, ScenarioModeMainMenu_s32,
};
static char s_slotText[12][64], s_header[96], s_pageInfo[24], s_desc[5][72];
static char s_descFor[40];

static int32_t pages_of(int32_t n, int32_t per) { return n ? (n + per - 1) / per : 1; }

/* SWOS 2020's shortenNameEx: too wide for `limit`, the end cut to fit */
static void shorten(char *s, const MenuEntry *e, int32_t limit)
{
    size_t n = strlen(s);
    while (n > 1 && text_width(s, e) > limit)
        s[--n] = 0;
}

static int32_t item_icon(const Item *it)
{
    return it->state == 1 ? kCheckIcon : it->state == 2 ? kLockIcon : kNoIcon;
}

static void slot_AfterDraw(MenuEntry *e)
{
    for (int32_t i = 0; i < 12; i++)
        if (e == entry_at(k_slots[i])) {
            const int32_t idx = s_page * 12 + i;
            if (idx >= s_numItems)
                return;
            const Item *it = &s_items[idx];
            draw_icon(e, item_icon(it), 1);
            draw_stars(it->difficulty, e->x + ((int32_t)e->dwWidth - stars_width(it->difficulty)) / 2,
                       e->y + e->dwHeight + 1);
        }
}

static void arrow_AfterDraw(MenuEntry *e)
{
    United_DrawPageArrow(e->ordinal == ScenarioModeMainMenu_scrollDown, e->x + 2, e->y + 1);
}

static void scenarioModeMainMenu_OnInit(void)
{
    test_state();
    fetch_list();
    s_descFor[0] = 0;
    if (s_page >= pages_of(s_numItems, 12))
        s_page = 0;
}

static void show_description(int32_t idx)
{
    static char info[4096];
    char v[72];
    if (idx < 0) {          /* (no challenge under the cursor: SWOS 2020's own lines) */
        static const char *const lines[5] = { "", "BEAT CHALLENGES TO UNLOCK NEW ONES.",
                                              "PROVE YOUR SKILLS AND GO FOR IT.", "", "" };
        for (int32_t k = 0; k < 5; k++)
            snprintf(s_desc[k], sizeof s_desc[k], "%s", lines[k]);
        s_descFor[0] = 0;
        return;
    }
    if (!strcmp(s_descFor, s_items[idx].id))
        return;
    snprintf(s_descFor, sizeof s_descFor, "%s", s_items[idx].id);
    if (!fetch_info(s_items[idx].id, info, sizeof info))
        info[0] = 0;
    for (int32_t k = 0; k < 5; k++) {
        char key[16];
        snprintf(key, sizeof key, "description%d", (int)k + 1);
        snprintf(s_desc[k], sizeof s_desc[k], "%s", info_get(info, key, v, sizeof v));
    }
    if (!s_desc[0][0] && !s_desc[1][0])     /* (a challenge of OpenSWOS's own: its one line) */
        snprintf(s_desc[2], sizeof s_desc[2], "%s", info_get(info, "about", v, sizeof v));
}

static void scenarioModeMainMenu_OnDraw(void)
{
    sync_poll();
    const int32_t shift = (int32_t)entry_at(ScenarioModeMainMenu_exit)->x - 167;
    const int32_t pages = pages_of(s_numItems, 12);
    if (s_page >= pages)
        s_page = pages - 1;

    snprintf(s_header, sizeof s_header, "%s (%d)", long_category(s_cat), (int)s_numItems);
    MenuEntry *h = entry_at(ScenarioModeMainMenu_header);
    set_text(h, s_header);
    centre(h, long_category(s_cat), 36, shift);

    for (int32_t i = 0; i < 12; i++) {
        MenuEntry *e = entry_at(k_slots[i]);
        const int32_t idx = s_page * 12 + i;
        e->afterDrawCb = slot_AfterDraw;
        if (idx < s_numItems) {
            const Item *it = &s_items[idx];
            icon_label(s_slotText[i], sizeof s_slotText[i], it->label, item_icon(it), e, 1);
            set_back(e, it->state == 2 ? kGray : it->state == 1 ? kLightBlue : kGreen);
        } else {
            s_slotText[i][0] = 0;
            set_back(e, kGray);
        }
        set_text(e, s_slotText[i]);
    }

    {
        const int32_t sel = selected_ordinal();
        int32_t idx = -1;
        for (int32_t i = 0; i < 12; i++)
            if (sel == k_slots[i] && s_page * 12 + i < s_numItems)
                idx = s_page * 12 + i;
        show_description(idx);
        for (int32_t k = 0; k < 5; k++) {
            MenuEntry *e = entry_at(ScenarioModeMainMenu_description1 + k);
            set_text(e, s_desc[k]);
            if (k == 4)
                set_color(e, kYellowText);
        }
    }

    snprintf(s_pageInfo, sizeof s_pageInfo, "(%d / %d)", (int)s_page + 1, (int)pages);
    set_text(entry_at(ScenarioModeMainMenu_pageInfo), s_pageInfo);
    entry_at(ScenarioModeMainMenu_pageInfo)->isInvisible = pages <= 1;
    entry_at(ScenarioModeMainMenu_scrollUp)->isInvisible = pages <= 1;
    entry_at(ScenarioModeMainMenu_scrollDown)->isInvisible = pages <= 1;
    entry_at(ScenarioModeMainMenu_scrollUp)->afterDrawCb = arrow_AfterDraw;
    entry_at(ScenarioModeMainMenu_scrollDown)->afterDrawCb = arrow_AfterDraw;
    entry_at(ScenarioModeMainMenu_s02)->upEntry = (int8_t)(pages > 1 ? ScenarioModeMainMenu_scrollUp : -1);
    entry_at(ScenarioModeMainMenu_s32)->downEntry =
        (int8_t)(pages > 1 ? ScenarioModeMainMenu_scrollDown : ScenarioModeMainMenu_exit);
}

static void scenarioModeMainMenu_OnReturn(void) {}
static void scenarioModeMainMenu_OnBackground(void) {}
static void scenarioModeMainMenu_OnExit(void) { SetExitMenuFlag(); }
static void scenarioModeMain_scrollUp_onSelect(void)
{
    const int32_t pages = pages_of(s_numItems, 12);
    s_page = (s_page + pages - 1) % pages;
}
static void scenarioModeMain_scrollDown_onSelect(void)
{
    s_page = (s_page + 1) % pages_of(s_numItems, 12);
}

static void pick(int32_t slot)
{
    const int32_t idx = s_page * 12 + slot;
    if (idx >= s_numItems || s_items[idx].state == 2)
        return;
    snprintf(s_sel, sizeof s_sel, "%s", s_items[idx].id);
    show("swos2020/selectScenarioActionMenu");
    fetch_list();                           /* (its state now) */
    s_descFor[0] = 0;
}

static void s00_OnSelect(void) { pick(0); }
static void s01_OnSelect(void) { pick(1); }
static void s02_OnSelect(void) { pick(2); }
static void s10_OnSelect(void) { pick(3); }
static void s11_OnSelect(void) { pick(4); }
static void s12_OnSelect(void) { pick(5); }
static void s20_OnSelect(void) { pick(6); }
static void s21_OnSelect(void) { pick(7); }
static void s22_OnSelect(void) { pick(8); }
static void s30_OnSelect(void) { pick(9); }
static void s31_OnSelect(void) { pick(10); }
static void s32_OnSelect(void) { pick(11); }

static void scenCompletion_OnSelect(void) { show("swos2020/scenarioCompletionMenu"); }

/* ---- a challenge's page ---- */

static int32_t s_actTest;               /* the page opened from SHARE: SWOS 2020's test mode */
static char s_t1[40], s_t2[40], s_score[24], s_time[32], s_start[64], s_etPen[96], s_win[48], s_beat[72],
            s_actHeader[64];
static int32_t s_actDifficulty;

/* SWOS 2020's getInitialTimeStr */
static void time_text(int32_t m, int32_t shootout, char *out, uint32_t cap)
{
    if (shootout)
        m = 120;
    if (m == 0)
        snprintf(out, cap, "MATCH START");
    else if (m == 45)
        snprintf(out, cap, "2ND HALF");
    else if (m == 90)
        snprintf(out, cap, "EXTRA TIME");
    else if (m == 120)
        snprintf(out, cap, "A.E.T.");
    else {
        const int32_t teen = (m % 100) >= 11 && (m % 100) <= 13;
        const char *suffix = teen ? "TH" : m % 10 == 1 ? "ST" : m % 10 == 2 ? "ND" : m % 10 == 3 ? "RD" : "TH";
        snprintf(out, cap, "%d%s", (int)m, suffix);
    }
}

/* the win message draws the stars under itself, as SWOS 2020's OnDraw drew them there */
static void stars_AfterDraw(MenuEntry *e)
{
    draw_stars(s_actDifficulty, e->x + ((int32_t)e->dwWidth - stars_width(s_actDifficulty)) / 2,
               e->y + e->dwHeight + 3);
}

/* SWOS 2020's drawUniforms: the teams' first kits as little players running on the spot, front and
 * back, under each team's name (the left team's by its right end, the right team's by its left),
 * frames 0 1 2, twenty 50ths of a second each */
static KitLook s_actKit[2];
static int32_t s_actHasKit[2], s_actMinute;
static int32_t s_actOff[2], s_actInj[2], s_actLevel[2][8];   /* the sent off, injured and their levels */

static void team_AfterDraw(MenuEntry *e)
{
    const MenuEntry *r = entry_at(SelectScenarioActionMenu_rightTeam);
    int32_t gap = 0;
    if (s_actMinute == 0)
        gap = 6;
    else if (s_actMinute == 90)
        gap = 3;
    const int32_t frame = (int32_t)((SDL_GetTicks() / 400) % 3), y = e->y + 16 + 2;
    const int32_t x[2] = { e->x + (int32_t)e->dwWidth - 30 - gap, r->x + 2 + gap };
    for (int32_t t = 0; t < 2; t++)
        if (s_actHasKit[t]) {
            OnlineMenus_DrawRunner(&s_actKit[t], 1, frame, x[t], y);
            OnlineMenus_DrawRunner(&s_actKit[t], 0, frame, x[t] + 15, y);
        }
    /* SWOS 2020's selectScenarioActionMenu_OnDraw: a red card for each man sent off and the injured's
     * pictures, outside the little players -- the cards on top, the injuries under them */
    const int32_t ry = e->y + 16 + 5, x1 = e->x + (int32_t)e->dwWidth - 34 - 5, x2 = r->x + 2 + 24;
    for (int32_t t = 0; t < 2; t++) {
        const int32_t off = s_actOff[t] > 11 ? 11 : s_actOff[t], inj = s_actInj[t] > 11 ? 11 : s_actInj[t];
        const int32_t yCard = off && inj ? ry - 2 : ry, yInj = off ? (inj ? ry + 8 - 2 : ry + 8) : ry;
        for (int32_t i = 0; i < off; i++)
            draw_half(k_redCard, t ? x2 + 8 * (i + 1) : x1 - 8 * (i + 1) + 4, yCard, 24, 14);
        const int32_t gapX = !t && inj && s_actLevel[0][0] >= 2 ? 4 : 0;
        for (int32_t i = 0; i < inj; i++) {
            const int32_t v = s_actLevel[t][i], idx = v == 1 ? 1 : v + 2;
            if (v >= 1 && v <= 7)
                draw_map(k_injury, t ? x2 + 8 * (i + 1) - 1 : x1 - 8 * (i + 1) + 1 - gapX, yInj, 16 * idx, 0, 16, 10);
        }
    }
}

static void selectScenarioActionMenu_OnInit(void) { test_state(); }

static void selectScenarioActionMenu_OnDraw(void)
{
    /* (from SHARE: SWOS 2020's test mode -- TEST SCENARIO, and the line that says so) */
    set_text(entry_at(SelectScenarioActionMenu_act1), s_actTest ? "TEST SCENARIO" : "PLAY SCENARIO");
    char v[96], t0[32], t1[32];
    const int32_t shift = (int32_t)entry_at(SelectScenarioActionMenu_exit)->x - 112;
    if (!fetch_info(s_sel, s_info, sizeof s_info))
        return;
    const char *info = s_info;
    const int32_t yours = info_num(info, "yours");
    info_get(info, "team0", t0, sizeof t0);
    info_get(info, "team1", t1, sizeof t1);

    info_get(info, "title", v, sizeof v);
    if (!v[0]) {
        char cat[40];
        info_get(info, "category", cat, sizeof cat);
        snprintf(v, sizeof v, "%s", long_category(cat[0] ? cat : "CHALLENGES"));
    }
    snprintf(s_actHeader, sizeof s_actHeader, "%s", v);
    MenuEntry *h = entry_at(SelectScenarioActionMenu_header);
    set_text(h, s_actHeader);
    centre(h, s_actHeader, 24, shift);

    /* the teams: yours purple, the CPU's red */
    snprintf(s_t1, sizeof s_t1, "%s ", t0);
    snprintf(s_t2, sizeof s_t2, " %s", t1);
    set_text(entry_at(SelectScenarioActionMenu_leftTeam), s_t1);
    set_text(entry_at(SelectScenarioActionMenu_rightTeam), s_t2);
    set_back(entry_at(SelectScenarioActionMenu_leftTeam), yours == 0 ? kPurple : kRed);
    set_back(entry_at(SelectScenarioActionMenu_rightTeam), yours == 1 ? kPurple : kRed);
    snprintf(s_score, sizeof s_score, "%d - %d", info_num(info, "score0"), info_num(info, "score1"));
    set_text(entry_at(SelectScenarioActionMenu_centerScore), s_score);

    for (int32_t k = 0; k < 2; k++) {       /* the kits ("kit0": type,stripes,basic,shorts,socks) */
        char key[8];
        int32_t a[5];
        snprintf(key, sizeof key, "kit%d", (int)k);
        s_actHasKit[k] = sscanf(info_get(info, key, v, sizeof v), "%d,%d,%d,%d,%d", &a[0], &a[1], &a[2], &a[3],
                                &a[4]) == 5;
        if (s_actHasKit[k]) {
            s_actKit[k].type = (uint8_t)(a[0] & 3);
            s_actKit[k].stripes = (uint8_t)a[1];
            s_actKit[k].basic = (uint8_t)a[2];
            s_actKit[k].shorts = (uint8_t)a[3];
            s_actKit[k].socks = (uint8_t)a[4];
        }
    }
    s_actMinute = info_num(info, "minute");
    entry_at(SelectScenarioActionMenu_leftTeam)->afterDrawCb = team_AfterDraw;
    for (int32_t t = 0; t < 2; t++) {       /* (the sent off and injured, for team_AfterDraw) */
        char key[24], lv[64];
        snprintf(key, sizeof key, "sent_off%d", (int)t);
        s_actOff[t] = info_num(info, key);
        snprintf(key, sizeof key, "injury_levels%d", (int)t);
        info_get(info, key, lv, sizeof lv);
        s_actInj[t] = 0;
        for (const char *p = lv; *p && s_actInj[t] < 8;) {
            s_actLevel[t][s_actInj[t]++] = (int32_t)strtol(p, NULL, 10);
            p = strchr(p, ',');
            if (!p)
                break;
            p++;
        }
    }

    const int32_t shootout = info_num(info, "shootout");
    time_text(info_num(info, "minute"), shootout, s_time, sizeof s_time);
    set_text(entry_at(SelectScenarioActionMenu_initialTime), s_time);
    entry_at(SelectScenarioActionMenu_cpuInjurySpeed1)->isInvisible = 1;
    entry_at(SelectScenarioActionMenu_cpuInjurySpeed2)->isInvisible = 1;

    /* SWOS 2020's getStartingEventStr: the event without its side, BY its team */
    {
        static const char *const kinds[6] = { "KICK OFF", "CORNER KICK", "FREE KICK", "PENALTY KICK", "THROW IN",
                                              "GOAL KICK" };
        const int32_t kind = info_num(info, "restart");
        const int32_t team = kind ? info_num(info, "restart_team") : info_num(info, "kick_off");
        snprintf(s_start, sizeof s_start, "%s BY %s", shootout ? "PENALTY SHOOTOUT" : kinds[kind >= 0 && kind < 6 ? kind : 0],
                 team == 0 ? t0 : team == 1 ? t1 : "RANDOM TEAM");
        set_text(entry_at(SelectScenarioActionMenu_startingEvent), s_start);
    }

    /* SWOS 2020's getEtPenStr: the aggregate, extra time and penalties, the subs */
    {
        char agg[32] = "", et[64], subs[24];
        const int32_t extra = info_num(info, "extra_time"), pens = info_num(info, "penalties");
        const int32_t rule = info_num(info, "extra_time_rule");
        const char *goal = rule == 1 ? " (GOLDEN GOAL)" : rule == 2 ? " (SILVER GOAL)" : "";
        if (info_num(info, "second_leg"))
            snprintf(agg, sizeof agg, "AGG. %d-%d, ", info_num(info, "score0") + info_num(info, "first_leg0"),
                     info_num(info, "score1") + info_num(info, "first_leg1"));
        if (shootout)
            snprintf(et, sizeof et, "PENALTY SHOOTOUT, MANUAL GK CONTROL");
        else if (extra)
            snprintf(et, sizeof et, "%s%s, %sPENALTY SHOOTOUT", rule ? "E.T." : "EXTRA TIME", goal, pens ? "" : "NO ");
        else
            snprintf(et, sizeof et, "NO EXTRA TIME, %sPENALTY SHOOTOUT", pens ? "" : "NO ");
        {
            const int32_t lo = info_num(info, "subs_min"), hi = info_num(info, "subs_max");
            if (!info_num(info, "subs_set") || (lo == 0 && (hi == 0 || hi == 5)))
                snprintf(subs, sizeof subs, ", NO SUBS");
            else
                snprintf(subs, sizeof subs, ", %d-%d SUBS", (int)lo, (int)hi);
        }
        snprintf(s_etPen, sizeof s_etPen, "%s%s%s", agg, et, subs);
        set_text(entry_at(SelectScenarioActionMenu_etPen), s_etPen);
    }

    info_get(info, "win_message", v, sizeof v);
    if (!v[0]) {
        const int32_t win = info_num(info, "win");
        snprintf(v, sizeof v, "%s MUST %s", yours == 0 ? t0 : t1, win == 1 ? "NOT LOSE" : "WIN");
    }
    snprintf(s_win, sizeof s_win, "%s", v);
    set_text(entry_at(SelectScenarioActionMenu_winMsg), s_win);
    set_color(entry_at(SelectScenarioActionMenu_winMsg), kYellowText);
    entry_at(SelectScenarioActionMenu_winMsg)->afterDrawCb = stars_AfterDraw;
    s_actDifficulty = info_num(info, "difficulty");

    /* how often you have beaten it: online (SWOS 2020's count), else done here or not */
    if (s_actTest) {
        snprintf(s_beat, sizeof s_beat, "** TEST MODE: GAME RESULT WILL NOT BE UPLOADED TO SERVER. **");
        set_text(entry_at(SelectScenarioActionMenu_beatMsg), s_beat);
    } else {
        char args[256], n1[96], n2[96], out[16];
        snprintf(args, sizeof args, "{\"name\":\"%s\",\"category\":\"%s\"}",
                 ModApi_JsonEscape(info_get(info, "name", v, sizeof v), n1, sizeof n1),
                 ModApi_JsonEscape(info_get(info, "category", t0, sizeof t0), n2, sizeof n2));
        const int32_t rc = ModApi_CallService("online-records", "challenges.wins", args, out, sizeof out);
        const int32_t wins = rc == 0 ? atoi(out) : -1;
        if (wins > 1)
            snprintf(s_beat, sizeof s_beat, "YOU HAVE BEATEN THIS SCENARIO %d TIMES.", (int)wins);
        else if (wins == 1 || (wins < 0 && info_num(info, "state") == 1))
            snprintf(s_beat, sizeof s_beat, "YOU HAVE BEATEN THIS SCENARIO ONCE.");
        else
            snprintf(s_beat, sizeof s_beat, "YOU HAVE NOT BEATEN THIS SCENARIO YET.");
        set_text(entry_at(SelectScenarioActionMenu_beatMsg), s_beat);
    }
}

static void act1_onSelect(void)             /* PLAY SCENARIO */
{
    char args[96], esc[64], out[32];
    snprintf(args, sizeof args, "{\"id\":\"%s\"}", ModApi_JsonEscape(s_sel, esc, sizeof esc));
    if (s_actTest) {                        /* (SHARE's: a test -- no record, nothing online) */
        if (call("test", args, out, sizeof out) != 0)
            ModApi_ShowError("THIS SCENARIO CANNOT BE PLAYED");
        return;
    }
    call("play", args, out, sizeof out);
}

static void act2_onSelect(void) { show("swos2020/scenarioOnlineStatsMenu"); }   /* VIEW ONLINE STATS */
static void selectScenarioActionMenu_onSelect(void) { SetExitMenuFlag(); }      /* EXIT */

/* ---- the two online tables: who has beaten a challenge, and a category's completion ---- */

enum { kRows = 15 };
static char  s_table[32768];
static int32_t s_tableAsk;              /* the table just opened: a failed answer is asked for again */
static int32_t s_tableRows, s_tablePage, s_tableState;  /* state: 1 waiting, 0 here, -1 none */
static char  s_cells[kRows][2][32], s_me[40], s_dataInfo[48], s_tableHeader[72], s_tablePageInfo[24];

static void table_fetch(const char *method, const char *args)
{
    if (s_tableAsk)             /* (the server was out when last asked: not for the rest of the run) */
        ModApi_CallService("online-records", "challenges.retry", "{}", NULL, 0);
    s_tableAsk = 0;
    s_tableState = ModApi_CallService("online-records", method, args, s_table, sizeof s_table);
    s_tableRows = 0;
    if (s_tableState == 0)
        for (const char *p = s_table; *p; p++)
            s_tableRows += *p == '\n';
}

/* row i of the answer: its two fields */
static void table_row(int32_t i, char *a, uint32_t acap, char *b, uint32_t bcap)
{
    const char *p = s_table;
    a[0] = b[0] = 0;
    for (int32_t k = 0; k < i && p; k++) {
        p = strchr(p, '\n');
        if (p)
            p++;
    }
    if (!p || !*p)
        return;
    const char *tab = strchr(p, '\t'), *nl = strchr(p, '\n');
    if (!tab || (nl && tab > nl))
        return;
    snprintf(a, acap, "%.*s", (int)(tab - p), p);
    snprintf(b, bcap, "%.*s", (int)(nl ? nl - tab - 1 : (long)strlen(tab + 1)), tab + 1);
}

static void table_arrow_AfterDraw(MenuEntry *e)
{
    const int32_t down = e->ordinal == ScenarioOnlineStatsMenu_scrollDown || e->ordinal == ScenarioCompletionMenu_scrollDown;
    United_DrawPageArrow(down, e->x + 2, e->y + 1);
}

/* The table's draw, both menus' (the same layout: the name's column, the number's). total: the
 * percentage's base (the completion's), 0 none. */
static void table_draw(int32_t user0, int32_t value0, int32_t up, int32_t down, int32_t page, int32_t info,
                       int32_t username, const char *valueHead, int32_t total)
{
    const char *me = NULL;
    char who[40] = "";
    int32_t sum = 0;
    {
        extern const char *United_UserName(void);
        me = United_UserName();
        snprintf(who, sizeof who, "%s", me ? me : "");
        for (char *c = who; *c; c++)
            if (*c >= 'a' && *c <= 'z')
                *c = (char)(*c - 32);
    }
    snprintf(s_me, sizeof s_me, who[0] ? "- %s -" : "", who);
    set_text(entry_at(username), s_me);
    set_back(entry_at(user0), kLightBrownWithYellowFrame);
    set_back(entry_at(value0), kLightBrownWithYellowFrame);
    set_text(entry_at(user0), "PLAYER NAME");
    set_text(entry_at(value0), valueHead);

    const int32_t pages = pages_of(s_tableRows, kRows);
    if (s_tablePage >= pages)
        s_tablePage = pages - 1;
    for (int32_t i = 0; i < kRows; i++) {
        char a[32], b[16];
        table_row(s_tablePage * kRows + i, a, sizeof a, b, sizeof b);
        snprintf(s_cells[i][0], sizeof s_cells[i][0], "%s", a);
        if (a[0] && total > 0) {
            int32_t pct = (atoi(b) * 100 + total / 2) / total;
            snprintf(s_cells[i][1], sizeof s_cells[i][1], "%d%% (%s)", (int)(pct > 100 ? 100 : pct), b);
        } else {
            snprintf(s_cells[i][1], sizeof s_cells[i][1], "%s", a[0] && total < 0 ? "(N/A)" : b);
        }
        set_text(entry_at(user0 + 1 + i), s_cells[i][0]);
        set_text(entry_at(value0 + 1 + i), s_cells[i][1]);
        const int32_t mine = who[0] && !strcmp(a, who);
        set_back(entry_at(user0 + 1 + i), mine ? kRed : kGray);
        set_back(entry_at(value0 + 1 + i), mine ? kRed : kGray);
    }
    for (int32_t i = 0; i < s_tableRows; i++) {
        char a[32], b[16];
        table_row(i, a, sizeof a, b, sizeof b);
        sum += atoi(b);
    }

    /* the arrows right of the numbers, the page under them, the totals under the names */
    MenuEntry *v1 = entry_at(value0 + 1), *v15 = entry_at(value0 + kRows), *u15 = entry_at(user0 + kRows);
    MenuEntry *eu = entry_at(up), *ed = entry_at(down), *ep = entry_at(page), *ei = entry_at(info);
    eu->x = (uint16_t)(v1->x + v1->dwWidth + 2);
    eu->y = v1->y;
    ed->x = (uint16_t)(v15->x + v15->dwWidth + 2);
    ed->y = (uint16_t)(v15->y - 6);
    eu->afterDrawCb = ed->afterDrawCb = table_arrow_AfterDraw;
    snprintf(s_tablePageInfo, sizeof s_tablePageInfo, "(%d / %d)", (int)s_tablePage + 1, (int)pages);
    ep->x = (uint16_t)(v15->x + v15->dwWidth - 6);
    ep->y = (uint16_t)(v15->y + v15->dwHeight + 2);
    set_text(ep, s_tablePageInfo);
    ei->x = u15->x;
    ei->y = (uint16_t)(u15->y + u15->dwHeight + 2);
    if (s_tableState == 1)
        snprintf(s_dataInfo, sizeof s_dataInfo, "LOADING...");
    else if (s_tableState < 0)
        snprintf(s_dataInfo, sizeof s_dataInfo, "ONLINE STATS UNAVAILABLE");
    else
        snprintf(s_dataInfo, sizeof s_dataInfo, "%d PLAYER%s, %d WIN%s", (int)s_tableRows, s_tableRows == 1 ? "" : "S",
                 (int)sum, sum == 1 ? "" : "S");
    set_text(ei, s_dataInfo);
}

static void online_args(char *args, uint32_t cap, int32_t withName)
{
    char v[64], n1[96], n2[96];
    info_get(s_info, "category", v, sizeof v);
    ModApi_JsonEscape(v, n2, sizeof n2);
    if (withName) {
        ModApi_JsonEscape(info_get(s_info, "name", v, sizeof v), n1, sizeof n1);
        snprintf(args, cap, "{\"name\":\"%s\",\"category\":\"%s\"}", n1, n2);
    } else {
        ModApi_JsonEscape(s_cat, n2, sizeof n2);
        snprintf(args, cap, "{\"category\":\"%s\"}", n2);
    }
}

static void scenarioOnlineStatsMenu_OnInit(void) { test_state(); s_tablePage = 0; s_tableRows = 0; s_tableState = s_tableAsk = 1; }
static void scenarioOnlineStatsMenu_OnDraw(void)
{
    char args[256];
    const int32_t shift = (int32_t)entry_at(ScenarioOnlineStatsMenu_exit)->x - 107;
    if (s_tableState == 1) {
        online_args(args, sizeof args, 1);
        table_fetch("challenges.winners", args);
    }
    if (!s_actHeader[0]) {      /* (opened without the challenge's page: its title or category) */
        char v[64], cat[40];
        info_get(s_info, "title", v, sizeof v);
        if (!v[0])
            snprintf(v, sizeof v, "%s", long_category(info_get(s_info, "category", cat, sizeof cat)));
        snprintf(s_actHeader, sizeof s_actHeader, "%s", v);
    }
    snprintf(s_tableHeader, sizeof s_tableHeader, "%s", s_actHeader);
    set_text(entry_at(ScenarioOnlineStatsMenu_header), s_tableHeader);
    centre(entry_at(ScenarioOnlineStatsMenu_header), s_tableHeader, 24, shift);
    table_draw(ScenarioOnlineStatsMenu_username_000, ScenarioOnlineStatsMenu_win_000, ScenarioOnlineStatsMenu_scrollUp,
               ScenarioOnlineStatsMenu_scrollDown, ScenarioOnlineStatsMenu_pageInfo, ScenarioOnlineStatsMenu_dataInfo,
               ScenarioOnlineStatsMenu_username, "WIN", 0);
}
static void scenarioOnlineStatsMenu_OnReturn(void) {}
static void scenarioOnlineStatsMenu_exit_OnSelect(void) { SetExitMenuFlag(); }
static void scenarioOnlineStatsMenu_scrollUp_onSelect(void) { if (s_tablePage > 0) s_tablePage--; }
static void scenarioOnlineStatsMenu_scrollDown_onSelect(void) { s_tablePage++; }

static int32_t scn_names(char *out, uint32_t cap);   /* (the online list's names: below) */
static void scenarioCompletionMenu_OnInit(void) { test_state(); s_tablePage = 0; s_tableRows = 0; s_tableState = s_tableAsk = 1; }
static void scenarioCompletionMenu_OnDraw(void)
{
    char args[256];
    const int32_t shift = (int32_t)entry_at(ScenarioCompletionMenu_exit)->x - 107;
    if (s_tableState == 1) {
        static char names[1 << 16];
        if (!strcmp(s_cat, "CUSTOM") && scn_names(names, sizeof names) > 0) {
            /* (CUSTOM: only the scenarios listed now count, as SWOS 2020's rankUsersInCategory --
             *  a deleted or renamed one's wins put players above the list's count) */
            static char big[(1 << 16) + 64];
            snprintf(big, sizeof big, "{\"category\":\"CUSTOM\",\"names\":\"%s\"}", names);
            table_fetch("challenges.ranking", big);
        } else {
            online_args(args, sizeof args, 0);
            table_fetch("challenges.ranking", args);
        }
    }
    snprintf(s_tableHeader, sizeof s_tableHeader, "%s (%d)", long_category(s_cat), (int)s_numItems);
    set_text(entry_at(ScenarioCompletionMenu_header), s_tableHeader);
    centre(entry_at(ScenarioCompletionMenu_header), long_category(s_cat), 36, shift);
    table_draw(ScenarioCompletionMenu_username_000, ScenarioCompletionMenu_compcount_000, ScenarioCompletionMenu_scrollUp,
               ScenarioCompletionMenu_scrollDown, ScenarioCompletionMenu_pageInfo, ScenarioCompletionMenu_dataInfo,
               ScenarioCompletionMenu_username, "PROGRESS", s_numItems ? s_numItems : -1);
}
static void scenarioCompletionMenu_OnReturn(void) {}
static void scenarioCompletionMenu_exit_OnSelect(void) { SetExitMenuFlag(); }
static void scenarioCompletionMenu_scrollUp_onSelect(void) { if (s_tablePage > 0) s_tablePage--; }
static void scenarioCompletionMenu_scrollDown_onSelect(void) { s_tablePage++; }

/* ---- CUSTOM CHALLENGES (SWOS 2020's customChallengesMain, SelectSCN, SortBy) ----
 * PLAY: the custom challenges SWOS 2020's players shared on sensiblesoccer.de (.SCN files), from
 * the online-records mod (custom.list / info / download); one picked is downloaded, made one of
 * the player's fetched challenges (src/united_scn.c) and opened on its page. CREATE: SWOS 2020's
 * NEW / LOAD and design screen. SHARE: the player's own, each ON or OFF the site (online-records'
 * custom.share / unshare, as SWOS 2020 uploads and deletes them); a new one is posted on Discord. */

static void customChallengesMainMenu_OnInit(void) { SetCurrentEntry(CustomChallengesMainMenu_play); }
static void customChallengesMainMenu_OnDraw(void)
{
    const int32_t sel = selected_ordinal();
    set_text(entry_at(CustomChallengesMainMenu_desc),
             sel == CustomChallengesMainMenu_create ? "CREATE CUSTOM SCENARIOS"
             : sel == CustomChallengesMainMenu_share ? "SHARE YOUR OWN CREATED SCENARIOS ONLINE"
             : sel == CustomChallengesMainMenu_play ? "PLAY ONLINE SCENARIOS" : "EXIT CUSTOM CHALLENGES");
}
static void customChallengesMainMenu_onBackground(void) {}
static void customChallengesMainMenu_create_onSelect(void) { show("swos2020/customChallengesNewOrLoadMenu"); }
static void customChallengesMainMenu_exit_onSelect(void) { SetExitMenuFlag(); }

enum { kScnRows = 15, kScnMax = 600 };
typedef struct {
    char    file[96], team1[40], score[12], team2[40], creator[32], name[96];
    int32_t level, done;
    uint32_t made;          /* the online list's: when it was made, UINT32_MAX since the table */
    int32_t listed;         /*  and its place in the site's order */
    char    remote[96];     /* SHARE: its file on the site, or the one it would be */
    int32_t share;          /* SHARE: 0 OFF, 1 ON, 2 on the site only (not on this PC) */
} ScnRow;
static ScnRow *s_scn;
static int32_t s_numScn, s_scnState, s_infoState, s_scnPage, s_scnSort;   /* sort: 0 date .. 4 level */
static int32_t s_scnLoad;              /* 1: CREATE -> LOAD, the player's own (OpenSWOS's challenges) */
static int32_t s_scnShare;             /* 1: SHARE, the player's own and what the site has of theirs */
static int32_t s_shareState, s_shareAsk;    /* SHARE's site list: 1 awaited, 0 here, -1 none; ask afresh */
static char  s_scnList[1 << 16], s_scnInfo[1 << 18];
static char  s_scnHeader[48], s_scnPageText[24], s_scnData[3][80], s_scnStatus[64];

/* "TEAM1 3-0 TEAM2 BY CREATOR.SCN" (SWOS 2020's names: '/' kept as '_') */
static void scn_parse(const char *file, ScnRow *r)
{
    char stem[96];
    memset(r, 0, sizeof *r);
    snprintf(r->file, sizeof r->file, "%s", file);
    snprintf(stem, sizeof stem, "%s", file);
    char *dot = strstr(stem, ".SCN");
    if (dot)
        *dot = 0;
    for (char *c = stem; *c; c++)
        if (*c == '_')
            *c = '/';
    snprintf(r->name, sizeof r->name, "%s", stem);
    char *by = NULL;
    for (char *p = strstr(stem, " BY "); p; p = strstr(p + 1, " BY "))
        by = p;
    if (by) {
        snprintf(r->creator, sizeof r->creator, "%s", by + 4);
        *by = 0;
    }
    /* the score: the last " a-b " */
    char *score = NULL;
    for (char *p = stem; *p; p++)
        if (p[0] == ' ' && p[1] >= '0' && p[1] <= '9') {
            char *q = p + 1;
            while (*q >= '0' && *q <= '9')
                q++;
            if (*q == '-' && q[1] >= '0' && q[1] <= '9') {
                char *z = q + 1;
                while (*z >= '0' && *z <= '9')
                    z++;
                if (*z == ' ' || !*z)
                    score = p;
            }
        }
    if (score) {
        char *end = strchr(score + 1, ' ');
        snprintf(r->team1, sizeof r->team1, "%.*s", (int)(score - stem), stem);
        snprintf(r->score, sizeof r->score, "%.*s", (int)(end ? end - score - 1 : (long)strlen(score + 1)), score + 1);
        snprintf(r->team2, sizeof r->team2, "%s", end ? end + 1 : "");
    } else {
        snprintf(r->team1, sizeof r->team1, "%s", stem);
    }
}

/* an info line for the row's name: its fields */
static int32_t scn_info(const char *name, char f[7][96])
{
    for (const char *line = s_scnInfo; line && *line;) {
        const char *next = strchr(line, '\n');
        const char *tab = strchr(line, '\t');
        if (tab && (!next || tab < next) && (size_t)(tab - line) == strlen(name) && !strncmp(line, name, strlen(name))) {
            const char *p = line;
            for (int32_t k = 0; k < 7; k++) {
                const char *e = p;
                while (*e && *e != '\t' && *e != '\n')
                    e++;
                snprintf(f[k], 96, "%.*s", (int)(e - p), p);
                p = *e == '\t' ? e + 1 : e;
            }
            return 1;
        }
        line = next ? next + 1 : NULL;
    }
    return 0;
}

/* SORTED BY DATE, newest first. The site's own order is its files' dates, and its move of
 * 2026-12-08 gave every file there the copy's: those have their true dates in the table, read from
 * inside them (scripts/gen_scn_dates.py). One not in the table was shared since: above them, where
 * the site puts it. */
static const struct { uint32_t made; const char *file; } k_scnDates[] = {
#include "united_scn_dates.inc"
};

static uint32_t scn_made(const char *file)
{
    for (size_t i = 0; i < sizeof k_scnDates / sizeof *k_scnDates; i++)
        if (!strcmp(k_scnDates[i].file, file))
            return k_scnDates[i].made;
    return UINT32_MAX;
}

static int by_date(const void *a, const void *b)
{
    const ScnRow *x = (const ScnRow *)a, *y = (const ScnRow *)b;
    return x->made != y->made ? (y->made > x->made ? 1 : -1) : x->listed - y->listed;
}
static int by_team(const void *a, const void *b) { return strcmp(((const ScnRow *)a)->team1, ((const ScnRow *)b)->team1); }
static int by_creator_team(const void *a, const void *b)
{
    const ScnRow *x = (const ScnRow *)a, *y = (const ScnRow *)b;
    const int c = strcmp(x->creator, y->creator);
    return c ? c : strcmp(x->team1, y->team1);
}
static int by_creator_level(const void *a, const void *b)
{
    const ScnRow *x = (const ScnRow *)a, *y = (const ScnRow *)b;
    const int c = strcmp(x->creator, y->creator);
    return c ? c : x->level - y->level;
}
static int by_level(const void *a, const void *b)
{
    const ScnRow *x = (const ScnRow *)a, *y = (const ScnRow *)b;
    return x->level != y->level ? x->level - y->level : strcmp(x->team1, y->team1);
}

extern int32_t ScnName_InLines(const char *lines, const char *category, const char *name);   /* mod_online_records.c */
static int32_t s_ticksPending;          /* the player's wins not here yet when the rows were made */

/* The online list's names, a line each, as the inside of a JSON string; how many. (The line ends are
 * written as JSON's "\n" here: ModApi_JsonEscape drops a control character, and the names, run
 * together, matched nobody's wins -- an empty COMPLETION.) */
static int32_t scn_names(char *out, uint32_t cap)
{
    char esc[200];
    uint32_t n = 0;
    int32_t k = 0;
    out[0] = 0;
    for (int32_t i = 0; s_scn && i < s_numScn && n + sizeof esc + 3 < cap; i++, k++)
        n += (uint32_t)snprintf(out + n, cap - n, "%s\\n", ModApi_JsonEscape(s_scn[i].name, esc, sizeof esc));
    return k;
}

/* The rows' ticks from the player's online wins: a row's name against what the server keeps, the
 * names compared as SWOS 2020 does ('_' for '/', any case: ScnName_InLines). 0 when the wins are
 * not here yet (asked: scn_ticks again from the draw). */
static int32_t scn_ticks(void)
{
    static char mine[1 << 15];
    if (ModApi_CallService("online-records", "challenges.completed", "{}", mine, sizeof mine) != 0)
        return 0;
    for (int32_t i = 0; i < s_numScn; i++)
        s_scn[i].done = ScnName_InLines(mine, "CUSTOM", s_scn[i].name);
    return 1;
}

/* the rows, from the list (and the levels from the info, the ticks from the player's online wins) */
static void scn_build(void)
{
    if (!s_scn && (s_scn = (ScnRow *)malloc(sizeof(ScnRow) * kScnMax)) == NULL)
        return;
    s_numScn = 0;
    for (const char *line = s_scnList; line && *line && s_numScn < kScnMax;) {
        const char *next = strchr(line, '\n');
        char file[96];
        snprintf(file, sizeof file, "%.*s", (int)(next ? next - line : (long)strlen(line)), line);
        if (strstr(file, ".SCN")) {
            ScnRow *r = &s_scn[s_numScn++];
            char f[7][96];
            scn_parse(file, r);
            r->level = scn_info(r->name, f) ? atoi(f[6]) : 0;
            r->done = 0;
            r->made = scn_made(file);
            r->listed = s_numScn;
        }
        line = next ? next + 1 : NULL;
    }
    if (s_scnSort == 0)
        qsort(s_scn, (size_t)s_numScn, sizeof *s_scn, by_date);
    else if (s_scnSort == 1)
        qsort(s_scn, (size_t)s_numScn, sizeof *s_scn, by_team);
    else if (s_scnSort == 2)
        qsort(s_scn, (size_t)s_numScn, sizeof *s_scn, by_creator_team);
    else if (s_scnSort == 3)
        qsort(s_scn, (size_t)s_numScn, sizeof *s_scn, by_creator_level);
    else if (s_scnSort == 4)
        qsort(s_scn, (size_t)s_numScn, sizeof *s_scn, by_level);
    s_ticksPending = !scn_ticks();
}

static void scn_level_AfterDraw(MenuEntry *e)
{
    const int32_t i = (int32_t)e->ordinal - CustomChallengesSelectSCNMenu_level_01, idx = s_scnPage * kScnRows + i;
    if (i >= 0 && i < kScnRows && idx < s_numScn && s_scn[idx].level > 0)
        draw_stars(s_scn[idx].level, e->x, e->y - 1);
}

static void scn_team_AfterDraw(MenuEntry *e)
{
    const int32_t i = (int32_t)e->ordinal - CustomChallengesSelectSCNMenu_team1_01, idx = s_scnPage * kScnRows + i;
    if (i >= 0 && i < kScnRows && idx < s_numScn && s_scn[idx].done)
        draw_map(k_check, e->x - 8 + 1, e->y, 0, 0, 12, 13);      /* (SWOS 2020's drawCheckIcon spot) */
}

static void scn_arrow_AfterDraw(MenuEntry *e)
{
    United_DrawPageArrow(e->ordinal == CustomChallengesSelectSCNMenu_scrollDown, e->x + 2, e->y + 1);
}

static void edit_load(const char *id);

/* LOAD's rows: the player's own challenges (custom 1 in the challenges service's list) */
static void scn_build_own(void)
{
    static char list[16384], info[4096];
    char save[32];
    snprintf(save, sizeof save, "%s", s_cat);
    snprintf(s_cat, sizeof s_cat, "CUSTOM");
    fetch_list();
    snprintf(s_cat, sizeof s_cat, "%s", save);
    if (!s_scn && (s_scn = (ScnRow *)malloc(sizeof(ScnRow) * kScnMax)) == NULL)
        return;
    s_numScn = 0;
    (void)list;
    for (int32_t i = 0; i < s_numItems && s_numScn < kScnMax; i++) {
        char v[64];
        if (!fetch_info(s_items[i].id, info, sizeof info) || info_num(info, "custom") != 1)
            continue;
        ScnRow *r = &s_scn[s_numScn++];
        memset(r, 0, sizeof *r);
        snprintf(r->file, sizeof r->file, "%s", s_items[i].id);
        snprintf(r->team1, sizeof r->team1, "%s", info_get(info, "team0", v, sizeof v));
        snprintf(r->team2, sizeof r->team2, "%s", info_get(info, "team1", v, sizeof v));
        snprintf(r->score, sizeof r->score, "%d-%d", info_num(info, "score0"), info_num(info, "score1"));
        snprintf(r->creator, sizeof r->creator, "%s", info_get(info, "title", v, sizeof v));
        snprintf(r->name, sizeof r->name, "%s", info_get(info, "name", v, sizeof v));
        r->level = info_num(info, "difficulty");
        r->done = s_items[i].state == 1;
    }
}

/* ---- SHARE (SWOS 2020's) ---- */

static void minute_text(int32_t m, char *out, uint32_t cap);

static char s_online[1 << 18];          /* the site's shared scenarios, a file a line */

/* the logged-in player's name as a shared file carries it: in capitals, what a file name cannot
 * hold as '-' (as online-records checks it). 0: nobody is logged in */
static int32_t me_upper(char *out, uint32_t cap)
{
    extern const char *United_UserName(void);
    const char *u = United_UserName();
    uint32_t i = 0;
    for (; u && u[i] && i + 1 < cap; i++) {
        char c = u[i] >= 'a' && u[i] <= 'z' ? (char)(u[i] - 32) : u[i];
        out[i] = strchr("/\\<>:\"|?*", c) ? '-' : c;
    }
    out[i] = 0;
    return i > 0;
}

/* "<name>.SCN" as the site keeps it: '/' as '_' (SWOS 2020), the rest a file cannot hold as '-' */
static void scn_file_of(const char *name, char *out, uint32_t cap)
{
    snprintf(out, cap, "%s.SCN", name);
    for (char *c = out; *c; c++)
        if (*c == '/')
            *c = '_';
        else if (strchr("\\<>:\"|?*", *c))
            *c = '-';
}

/* SWOS 2020's customMakeScenarioNameAndEtc: "<TEAM1> 1-2 <TEAM2> BY <USER>" */
static int32_t share_name(const char *team0, int32_t s0, const char *team1, int32_t s1, char *out, uint32_t cap)
{
    char me[40];
    if (!me_upper(me, sizeof me))
        return 0;
    snprintf(out, cap, "%s %d-%d %s BY %s", team0, (int)s0, (int)s1, team1, me);
    for (char *c = out; *c; c++)
        if (strchr("\\<>:\"|?*", *c))
            *c = '-';
    return 1;
}

/* an online-records call, waited for (SWOS 2020 waited too, its hourglass): `first`, then `again`
 * while it answers 1. Its last answer. */
static int32_t wait_service(const char *method, const char *first, const char *again, char *out, uint32_t cap)
{
    int32_t rc = ModApi_CallService("online-records", method, first, out, cap);
    for (int32_t waited = 0; rc == 1 && waited < 30000; waited += 20) {
        SDL_Delay(20);
        rc = ModApi_CallService("online-records", method, again, out, cap);
    }
    return rc;
}

static int32_t listed(const char *list, const char *file)
{
    const size_t n = strlen(file);
    for (const char *p = list; p && *p;) {
        const char *next = strchr(p, '\n');
        const size_t len = next ? (size_t)(next - p) : strlen(p);
        if (len == n && !SDL_strncasecmp(p, file, n))
            return 1;
        p = next ? next + 1 : NULL;
    }
    return 0;
}

/* one of the player's own, whole (the challenges mod's "export"); `recordName`: its name online,
 * kept in it, so a win of it is recorded under the shared one. 1 got. */
static int32_t load_export(const char *id, const char *recordName, ChallengeDef *def, TeamFileEx teams[2])
{
    char args[320], e0[96], e1[160];
    uint32_t size = 0;
    int32_t ok;
    snprintf(args, sizeof args, "{\"id\":\"%s\",\"record_name\":\"%s\"}", ModApi_JsonEscape(id, e0, sizeof e0),
             ModApi_JsonEscape(recordName ? recordName : "", e1, sizeof e1));
    if (call("export", args, e0, sizeof e0) != 0)
        return 0;
    char *json = (char *)ModApi_LoadFile("challenges", "export.json", &size);
    ok = json && ChallengePack_FromJson(json, (int)size, def, 1) == 1;
    free(json);
    unsigned char *edt = (unsigned char *)ModApi_LoadFile("challenges", "export.EDT", &size);
    ok = ok && edt && size >= 2 + 2 * sizeof(TeamFileEx);
    for (int32_t t = 0; t < 2 && ok; t++) {
        memcpy(&teams[t], edt + 2 + t * sizeof(TeamFileEx), sizeof(TeamFileEx));
        teams[t].team.globalTeamNumber = (int16_t)BE16_TO_HOST((uint16_t)teams[t].team.globalTeamNumber);
    }
    free(edt);
    return ok;
}

/* SWOS 2020's postNewScenario */
static void post_shared(const ChallengeDef *d)
{
    char me[40], t0[64], t1[64], nick[80], args[640];
    if (!me_upper(me, sizeof me))
        return;
    snprintf(args, sizeof args,
             "{\"type\":\"live_stats_scenario\",\"content\":\"```%s SHARED A CHALLENGE: %s %d-%d %s (%s)!\\n"
             "DIFFICULTY RATING: %.*s\\n```\"}", me, ModApi_JsonEscape(d->teamName[0], t0, sizeof t0), (int)d->score[0],
             (int)d->score[1], ModApi_JsonEscape(d->teamName[1], t1, sizeof t1),
             ModApi_JsonEscape(d->title, nick, sizeof nick),
             (int)(d->difficulty < 1 ? 1 : d->difficulty > 5 ? 5 : d->difficulty), "*****");
    ModApi_CallService("discord", "post", args, NULL, 0);
}

static int32_t s_shareSeq;              /* each share or unshare asked, numbered */

/* SWOS 2020's uploadSCNFile and uploadScenarioInfoToServer for one of the player's own; a new one
 * (`isNew`) posted on Discord. 1 shared. */
static int32_t share_challenge(const char *id, int32_t isNew)
{
    static const char *const starts[7] = { "KICK OFF", "CORNER KICK", "FREE KICK", "PENALTY KICK", "THROW IN",
                                           "GOAL KICK", "RANDOM" };
    static ChallengeDef def;
    static TeamFileEx teams[2];
    char name[64], file[80], when[32], start[80], rules[128], leg[32] = "", subs[24], args[1200], e[6][200];
    unsigned char *scn = NULL;
    uint32_t size = 0;
    if (!load_export(id, NULL, &def, teams) ||
        !share_name(def.teamName[0], def.score[0], def.teamName[1], def.score[1], name, sizeof name) ||
        !load_export(id, name, &def, teams) || !UnitedScn_Export(&def, teams, name, &scn, &size))
        return 0;
    const int32_t saved = ModApi_SaveFile("challenges", "share.scn", scn, size) == 0;
    free(scn);
    if (!saved)
        return 0;
    scn_file_of(name, file, sizeof file);
    /* the texts under the list (SWOS 2020's getInitialTimeStr, getStartingEventStr, getEtPenStr) */
    minute_text(def.minute, when, sizeof when);
    {
        char *m = strstr(when, " MINUTE");
        if (m)
            m[4] = 0;                       /* (" MIN") */
        const int32_t kind = def.restartKind < 7 ? def.restartKind : 0;
        const int32_t who = kind != CHALLENGE_RESTART_KICK_OFF && def.restartTeam >= 0 ? def.restartTeam : def.kickOff;
        snprintf(start, sizeof start, "%s BY %s", def.shootoutOnly ? "PENALTY SHOOTOUT" : starts[kind],
                 who == 0 || who == 1 ? def.teamName[who] : "RANDOM TEAM");
    }
    if (def.secondLeg)
        snprintf(leg, sizeof leg, "AGG. %d-%d, ", def.score[0] + def.firstLeg[0], def.score[1] + def.firstLeg[1]);
    {
        const char *gs = def.extraTimeRule == CHALLENGE_ET_GOLDEN_GOAL ? "E.T. (GOLDEN GOAL)"
                       : def.extraTimeRule == CHALLENGE_ET_SILVER_GOAL ? "E.T. (SILVER GOAL)"
                       : def.extraTime ? "EXTRA TIME" : "NO EXTRA TIME";
        const int32_t mn = def.subsSet ? def.subsMin : 3, mx = def.subsSet ? def.subsMax : 5;
        if (mn == 0 && (mx == 0 || mx == 5))
            snprintf(subs, sizeof subs, ", NO SUBS");
        else
            snprintf(subs, sizeof subs, ", %d-%d SUBS", (int)mn, (int)mx);
        if (def.shootoutOnly)
            snprintf(rules, sizeof rules, "%sPENALTY SHOOTOUT, MANUAL GK CONTROL%s", leg, subs);
        else
            snprintf(rules, sizeof rules, "%s%s, %s%s", leg, gs, def.penalties ? "PENALTY SHOOTOUT" : "NO PENALTY SHOOTOUT",
                     subs);
    }
    snprintf(args, sizeof args,
             "{\"file\":\"%s\",\"name\":\"%s\",\"nickname\":\"%s\",\"time\":\"%s\",\"start\":\"%s\","
             "\"etpen\":\"%s\",\"win\":\"%s\",\"level\":\"%d\",\"seq\":%d}",
             ModApi_JsonEscape(file, e[0], sizeof e[0]), ModApi_JsonEscape(name, e[1], sizeof e[1]),
             ModApi_JsonEscape(def.title, e[2], sizeof e[2]), when, ModApi_JsonEscape(start, e[3], sizeof e[3]),
             ModApi_JsonEscape(rules, e[4], sizeof e[4]), ModApi_JsonEscape(def.winMessage, e[5], sizeof e[5]),
             (int)(def.difficulty < 1 ? 1 : def.difficulty), (int)++s_shareSeq);
    if (wait_service("custom.share", args, args, NULL, 0) != 0)
        return 0;
    if (isNew)
        post_shared(&def);
    return 1;
}

/* SWOS 2020's deleteSCNFile and deleteScenarioInfoFromServer. 1 gone. */
static int32_t unshare_file(const char *file)
{
    char name[96], args[320], e0[160], e1[160];
    snprintf(name, sizeof name, "%s", file);
    char *dot = strrchr(name, '.');
    if (dot)
        *dot = 0;
    for (char *c = name; *c; c++)
        if (*c == '_')
            *c = '/';
    snprintf(args, sizeof args, "{\"file\":\"%s\",\"name\":\"%s\",\"seq\":%d}",
             ModApi_JsonEscape(file, e0, sizeof e0), ModApi_JsonEscape(name, e1, sizeof e1), (int)++s_shareSeq);
    return wait_service("custom.unshare", args, args, NULL, 0) == 0;
}

/* YES / NO (1 YES). The fire still held from the button that asked -- through the wait for the
 * server too -- is not its answer */
static int32_t ask(const char *title, const char *text)
{
    static const char *const yesNo[2] = { "YES", "NO" };
    _fireResetFlag = 1;
    return ModApi_ShowDialog(title, text, yesNo, 2, 1) == 0;
}

static void tell_after(const char *text)    /* (the same, for a notice after a wait) */
{
    _fireResetFlag = 1;
    ModApi_ShowError(text);
}

/* the SHARE list's rows marked ON or OFF by the site's list, then the player's own the site has
 * and this PC has not */
static void share_mark(void)
{
    char me[40], by[56], stored[96];
    for (int32_t i = 0; i < s_numScn; i++) {
        ScnRow *r = &s_scn[i];
        int s0 = 0, s1 = 0;
        char name[64];
        sscanf(r->score, "%d-%d", &s0, &s1);
        if (!share_name(r->team1, s0, r->team2, s1, name, sizeof name))
            return;
        scn_file_of(name, r->remote, sizeof r->remote);
        r->share = listed(s_online, r->remote);
        scn_file_of(r->name, stored, sizeof stored);
        if (!r->share && listed(s_online, stored)) {
            snprintf(r->remote, sizeof r->remote, "%s", stored);
            r->share = 1;
        }
    }
    if (!me_upper(me, sizeof me))
        return;
    snprintf(by, sizeof by, " BY %s.SCN", me);
    const int32_t own = s_numScn;
    for (const char *line = s_online; line && *line && s_numScn < kScnMax;) {
        const char *next = strchr(line, '\n');
        char file[96];
        snprintf(file, sizeof file, "%.*s", (int)(next ? next - line : (long)strlen(line)), line);
        const size_t n = strlen(file), k = strlen(by);
        int32_t have = 0;
        for (int32_t i = 0; i < own; i++)
            have |= !SDL_strcasecmp(s_scn[i].remote, file);
        if (!have && n > k && !SDL_strcasecmp(file + n - k, by)) {
            ScnRow *r = &s_scn[s_numScn++];
            scn_parse(file, r);
            snprintf(r->remote, sizeof r->remote, "%s", file);
            r->share = 2;
        }
        line = next ? next + 1 : NULL;
    }
}

static void share_refresh(void)
{
    scn_build_own();
    s_shareState = s_shareAsk = 1;
}

/* A scenario that is on the site, brought to this PC as SWOS 2020 does for PLAY (its hourglass, a second
 * or two): downloaded, imported as one of the challenges and the list read again. 0: its id in `id`;
 * else the notice to show. */
static const char *scn_fetch(const char *file, char *id, size_t cap)
{
    char args[160], e[140], out[32];
    snprintf(args, sizeof args, "{\"file\":\"%s\"}", ModApi_JsonEscape(file, e, sizeof e));
    int32_t rc = 1;
    for (int32_t waited = 0; rc == 1 && waited < 15000; waited += 20) {
        rc = ModApi_CallService("online-records", "custom.download", args, out, sizeof out);
        if (rc == 1)
            SDL_Delay(20);
    }
    if (rc != 0)
        return "THE SCENARIO COULD NOT BE DOWNLOADED";
    uint32_t size = 0;
    unsigned char *data = (unsigned char *)ModApi_LoadFile("challenges", "download.scn", &size);
    id[0] = 0;
    const int32_t ok = data && UnitedScn_Import(data, size, id, cap);
    free(data);
    if (!ok)
        return "THE SCENARIO COULD NOT BE READ";
    call("reload", "{}", out, sizeof out);
    return NULL;
}

/* the SHARE list's row picked: its SHARED column turns it on or off; the rest of it plays it as a
 * test (no record), as SWOS 2020 does */
static void share_select(int32_t idx, int32_t onShared)
{
    if (s_shareState != 0)
        return;
    ScnRow *r = &s_scn[idx];
    if (!onShared) {
        char args[160], e[96], out[32], fetched[48];
        (void)args; (void)e; (void)out;
        if (r->share == 2) {                /* (on the site only: fetched first) */
            const char *bad = scn_fetch(r->remote, fetched, sizeof fetched);
            if (bad) {
                snprintf(s_scnStatus, sizeof s_scnStatus, "%s", bad);
                return;
            }
        }
        /* SWOS 2020's mainLoop(true): the scenario's page first, in test mode -- TEST SCENARIO,
         * nothing sent to the server (act1_onSelect) */
        snprintf(s_sel, sizeof s_sel, "%s", r->share == 2 ? fetched : r->file);
        snprintf(s_cat, sizeof s_cat, "CUSTOM");
        s_actHeader[0] = 0;
        _fireResetFlag = 1;
        s_actTest = 1;
        show("swos2020/selectScenarioActionMenu");
        s_actTest = 0;
        s_scnStatus[0] = 0;
        share_refresh();
        return;
    }
    if (r->share == 2 &&
        !ask("SHARE", "THIS SCENARIO IS NOT ON THIS PC: TAKEN OFF THE SERVER IT IS GONE. TAKE IT OFF?"))
        return;
    const int32_t was = r->share;
    const int32_t ok = was ? unshare_file(r->remote) : share_challenge(r->file, 1);
    snprintf(s_scnStatus, sizeof s_scnStatus, "%s",
             was ? ok ? "THE SCENARIO IS NO LONGER SHARED" : "IT COULD NOT BE TAKEN OFF THE SERVER"
                 : ok ? "THE SCENARIO IS SHARED ONLINE" : "THE SCENARIO COULD NOT BE SHARED");
    share_refresh();
}

static void customChallengesSelectSCNMenu_OnInit(void)
{
    if (s_scnShare) {
        share_refresh();
        s_scnState = 0;
        s_infoState = 0;
        s_scnPage = 0;
        s_scnStatus[0] = 0;
        return;
    }
    if (s_scnLoad) {
        scn_build_own();
        s_scnState = 0;
        s_infoState = 0;
        s_scnPage = 0;
        s_scnStatus[0] = 0;
        return;
    }
    s_scnState = s_infoState = 1;
    s_scnPage = 0;
    s_scnStatus[0] = 0;
}
static void customChallengesSelectSCNMenu_OnReturn(void) {}

static void customChallengesSelectSCNMenu_OnDraw(void)
{
    static char cells[kScnRows][4][48];
    const int32_t shift = (int32_t)entry_at(CustomChallengesSelectSCNMenu_exit)->x - 226;
    if (s_scnShare && s_shareState == 1) {
        s_shareState = ModApi_CallService("online-records", "custom.list",
                                          s_shareAsk ? "{\"fresh\":true}" : "{}", s_online, sizeof s_online);
        s_shareAsk = 0;
        if (s_shareState == 0)
            share_mark();
    }
    if (s_scnState == 1 || s_infoState == 1) {
        if (s_infoState == 1)
            s_infoState = ModApi_CallService("online-records", "custom.info", "{}", s_scnInfo, sizeof s_scnInfo);
        if (s_scnState == 1)
            s_scnState = ModApi_CallService("online-records", "custom.list", "{}", s_scnList, sizeof s_scnList);
        if (s_scnState == 0 && s_infoState != 1)
            scn_build();
    }
    if (s_scnState == 0 && s_ticksPending)  /* (the wins come after the list: then the ticks) */
        s_ticksPending = !scn_ticks();
    snprintf(s_scnHeader, sizeof s_scnHeader, "%s (%d)", s_scnShare ? "SHARE YOUR SCENARIOS ONLINE"
             : s_scnLoad ? "CREATE YOUR OWN SCENARIOS" : "PLAY ONLINE SCENARIOS",
             (int)(s_scnState == 0 ? s_numScn : 0));
    set_text(entry_at(CustomChallengesSelectSCNMenu_header), s_scnHeader);
    centre(entry_at(CustomChallengesSelectSCNMenu_header), s_scnLoad ? "CREATE YOUR OWN SCENARIOS (000)"
                                                                     : "PLAY ONLINE SCENARIOS (000)", 40, shift);
    entry_at(CustomChallengesSelectSCNMenu_completion)->isInvisible = s_scnLoad || s_scnShare;
    entry_at(CustomChallengesSelectSCNMenu_sortedBy)->isInvisible = s_scnLoad || s_scnShare;

    static const char *const heads[4] = { "HOME TEAM", "", "AWAY TEAM", "CREATOR" };
    static const int32_t col0[4] = { CustomChallengesSelectSCNMenu_team1_00, CustomChallengesSelectSCNMenu_teamScore_00,
                                     CustomChallengesSelectSCNMenu_team2_00, CustomChallengesSelectSCNMenu_share_00 };
    for (int32_t c = 0; c < 4; c++) {
        set_text(entry_at(col0[c]), c == 3 && s_scnShare ? "SHARED" : c == 3 && s_scnLoad ? "NICKNAME" : heads[c]);
        set_back(entry_at(col0[c]), kLightBrownWithYellowFrame);
    }
    entry_at(CustomChallengesSelectSCNMenu_level_00)->isInvisible = 1;

    const int32_t sel = selected_ordinal();
    int32_t selRow = -1;
    for (int32_t c = 0; c < 4; c++)
        if (sel >= col0[c] + 1 && sel <= col0[c] + kScnRows)
            selRow = sel - col0[c] - 1;
    for (int32_t i = 0; i < kScnRows; i++) {
        const int32_t idx = s_scnPage * kScnRows + i;
        const ScnRow *r = s_scnState == 0 && idx < s_numScn ? &s_scn[idx] : NULL;
        snprintf(cells[i][0], 48, "%s", r ? r->team1 : "");
        snprintf(cells[i][1], 48, "%s", r ? r->score : "");
        snprintf(cells[i][2], 48, "%s", r ? r->team2 : "");
        snprintf(cells[i][3], 48, "%s", !r ? "" : !s_scnShare ? r->creator
                 : s_shareState != 0 ? "..." : r->share ? "ON" : "OFF");
        for (int32_t c = 0; c < 4; c++) {
            MenuEntry *e = entry_at(col0[c] + 1 + i);
            shorten(cells[i][c], e, (int32_t)e->dwWidth - 4);
            set_text(e, cells[i][c]);
            set_back(e, c == 3 && s_scnShare && r && s_shareState == 0 ? (r->share ? kGreen : kDarkBlue)
                        : i == selRow ? kRed : kGray);
        }
        entry_at(CustomChallengesSelectSCNMenu_level_01 + i)->afterDrawCb = scn_level_AfterDraw;
        entry_at(CustomChallengesSelectSCNMenu_team1_01 + i)->afterDrawCb = scn_team_AfterDraw;
    }

    /* the page and its arrows right of the table, the picked one's texts under it */
    const int32_t pages = s_numScn && s_scnState == 0 ? (s_numScn + kScnRows - 1) / kScnRows : 1;
    if (s_scnPage >= pages)
        s_scnPage = pages - 1;
    {
        MenuEntry *l1 = entry_at(CustomChallengesSelectSCNMenu_level_01), *l15 = entry_at(CustomChallengesSelectSCNMenu_level_15);
        MenuEntry *u = entry_at(CustomChallengesSelectSCNMenu_scrollUp), *d = entry_at(CustomChallengesSelectSCNMenu_scrollDown);
        MenuEntry *pg = entry_at(CustomChallengesSelectSCNMenu_pageInfo);
        u->x = d->x = (uint16_t)(l15->x + l15->dwWidth + 1);
        u->y = l1->y;
        d->y = (uint16_t)(l15->y - 6);
        u->afterDrawCb = d->afterDrawCb = scn_arrow_AfterDraw;
        snprintf(s_scnPageText, sizeof s_scnPageText, "(%d / %d)", (int)s_scnPage + 1, (int)pages);
        pg->x = (uint16_t)(l15->x + l15->dwWidth - 6);          /* (SWOS 2020's: the last row's right end, */
        pg->y = (uint16_t)(l15->y + l15->dwHeight);             /*  under it -- clear of a long first line) */
        set_text(pg, s_scnPageText);
        for (int32_t k = 0; k < 3; k++) {
            MenuEntry *e = entry_at(CustomChallengesSelectSCNMenu_dataInfo1 + k);
            e->y = (uint16_t)(l15->y + l15->dwHeight * (k + 1) + 3 + 2 * k);     /* (SWOS 2020's) */
            e->content = ENTRY_STRING;
            set_text(e, s_scnData[k]);
        }
    }
    {   /* the cursor's ways (SWOS 2020 sets them each frame too: the menu has none of its own):
         * about the rows there are, the page arrows right of them, the bottom buttons under */
        int32_t rows = s_scnState == 0 ? s_numScn - s_scnPage * kScnRows : 0;
        rows = rows < 0 ? 0 : rows > kScnRows ? kScnRows : rows;
        for (int32_t c = 0; c < 4; c++)
            for (int32_t i = 0; i < rows; i++) {
                MenuEntry *e = entry_at(col0[c] + 1 + i);
                e->upEntry = (int8_t)(i ? col0[c] + i : -1);
                e->downEntry = (int8_t)(i < rows - 1 ? col0[c] + 2 + i : CustomChallengesSelectSCNMenu_exit);
                e->leftEntry = (int8_t)(c ? col0[c - 1] + 1 + i : -1);
                e->rightEntry = (int8_t)(c < 3 ? col0[c + 1] + 1 + i
                                         : i < kScnRows / 2 ? CustomChallengesSelectSCNMenu_scrollUp
                                         : CustomChallengesSelectSCNMenu_scrollDown);
            }
        const int32_t bottom0 = rows ? col0[0] + rows : -1, bottom3 = rows ? col0[3] + rows : -1;
        entry_at(CustomChallengesSelectSCNMenu_scrollUp)->leftEntry = (int8_t)(rows ? col0[3] + 1 : -1);
        entry_at(CustomChallengesSelectSCNMenu_scrollDown)->leftEntry = (int8_t)bottom3;
        entry_at(CustomChallengesSelectSCNMenu_exit)->upEntry = (int8_t)bottom3;
        entry_at(CustomChallengesSelectSCNMenu_exit)->leftEntry =
            (int8_t)(s_scnLoad || s_scnShare ? -1 : CustomChallengesSelectSCNMenu_sortedBy);
        entry_at(CustomChallengesSelectSCNMenu_completion)->upEntry = (int8_t)bottom0;
        entry_at(CustomChallengesSelectSCNMenu_sortedBy)->upEntry = (int8_t)bottom0;
    }
    {
        char f[7][96];
        const int32_t idx = s_scnPage * kScnRows + selRow;
        s_scnData[0][0] = s_scnData[1][0] = s_scnData[2][0] = 0;
        if (s_scnStatus[0])
            snprintf(s_scnData[1], sizeof s_scnData[1], "%s", s_scnStatus);
        else if (s_scnShare)
            snprintf(s_scnData[1], sizeof s_scnData[1], "%s",
                     s_shareState == 1 ? "CHECKING SHARED ONLINE SCENARIOS..."
                     : s_shareState < 0 ? "SENSIBLESOCCER.DE CANNOT BE REACHED"
                     : !s_numScn ? "NO SCENARIOS OF YOURS YET: CREATE MAKES ONE"
                     : "SELECT SCENARIO TO SHARE ONLINE");
        else if (s_scnState == 1)
            snprintf(s_scnData[1], sizeof s_scnData[1], "CHECKING ONLINE SCENARIO INFORMATION...");
        else if (s_scnState < 0)
            snprintf(s_scnData[1], sizeof s_scnData[1], "SENSIBLESOCCER.DE CANNOT BE REACHED");
        else if (s_scnLoad && !s_numScn)
            snprintf(s_scnData[1], sizeof s_scnData[1], "NO SCENARIOS OF YOURS YET: NEW MAKES ONE");
        else if (!s_scnLoad && selRow >= 0 && idx < s_numScn && scn_info(s_scn[idx].name, f)) {
            snprintf(s_scnData[0], sizeof s_scnData[0], "%s", f[1]);
            snprintf(s_scnData[1], sizeof s_scnData[1], "%s, %s", f[2], f[3]);
            snprintf(s_scnData[2], sizeof s_scnData[2], "%s", f[5]);
        }
        set_color(entry_at(CustomChallengesSelectSCNMenu_dataInfo1), kYellowText);
    }
    {
        static const char *const sorts[5] = { "SORTED BY DATE", "SORTED BY TEAM", "SORTED BY CREATOR / TEAM",
                                              "SORTED BY CREATOR / LEVEL", "SORTED BY LEVEL" };
        set_text(entry_at(CustomChallengesSelectSCNMenu_sortedBy), sorts[s_scnSort]);
    }
}

static void customChallengesSelectSCNMenu_select_onSelect(void)
{
    const int32_t sel = selected_ordinal();
    int32_t row = -1;
    static const int32_t col0[4] = { CustomChallengesSelectSCNMenu_team1_00, CustomChallengesSelectSCNMenu_teamScore_00,
                                     CustomChallengesSelectSCNMenu_team2_00, CustomChallengesSelectSCNMenu_share_00 };
    for (int32_t c = 0; c < 4; c++)
        if (sel >= col0[c] + 1 && sel <= col0[c] + kScnRows)
            row = sel - col0[c] - 1;
    const int32_t idx = s_scnPage * kScnRows + row;
    if (row < 0 || s_scnState != 0 || idx >= s_numScn)
        return;
    if (s_scnShare) {
        share_select(idx, sel >= col0[3] + 1 && sel <= col0[3] + kScnRows);
        return;
    }
    if (s_scnLoad) {                        /* (LOAD: into the design screen) */
        edit_load(s_scn[idx].file);
        scn_build_own();
        return;
    }
    /* the download: SWOS 2020 waited for it too (its hourglass) -- a second or two */
    char id[48] = "";
    const char *bad = scn_fetch(s_scn[idx].file, id, sizeof id);
    if (bad) {
        snprintf(s_scnStatus, sizeof s_scnStatus, "%s", bad);
        return;
    }
    s_scnStatus[0] = 0;
    snprintf(s_sel, sizeof s_sel, "%s", id);
    snprintf(s_cat, sizeof s_cat, "CUSTOM");
    s_actHeader[0] = 0;
    _fireResetFlag = 1;     /* (the fire that picked it, held through the download, is not the page's) */
    show("swos2020/selectScenarioActionMenu");
}

static void customChallengesSelectSCNMenu_scrollUp_onSelect(void) { if (s_scnPage > 0) s_scnPage--; }
static void customChallengesSelectSCNMenu_scrollDown_onSelect(void) { s_scnPage++; }
static void customChallengesSelectSCNMenu_completion_OnSelect(void)
{
    snprintf(s_cat, sizeof s_cat, "CUSTOM");
    s_numItems = s_numScn;
    show("swos2020/scenarioCompletionMenu");
}
static void customChallengesSelectSCNMenu_sortedBy_OnSelect(void)
{
    show("swos2020/customChallengesSortByMenu");
    if (s_scnState == 0)
        scn_build();
    s_scnPage = 0;
}
static void customChallengesSelectSCNMenu_exit_OnSelect(void) { SetExitMenuFlag(); }
static void customChallengesMainMenu_play_onSelect(void)
{
    s_scnLoad = 0;
    show("swos2020/customChallengesSelectSCNMenu");
}

static void customChallengesMainMenu_share_onSelect(void)
{
    char me[40];
    if (!me_upper(me, sizeof me)) {
        ModApi_ShowError("LOG IN TO SHARE YOUR SCENARIOS");
        return;
    }
    s_scnShare = 1;
    show("swos2020/customChallengesSelectSCNMenu");
    s_scnShare = 0;
}

static void customChallengesSortByMenu_onDraw(void) {}
static void sort_by(int32_t k) { s_scnSort = k; SetExitMenuFlag(); }
static void customChallengesSortByMenu_sortByDate_onSelect(void) { sort_by(0); }
static void customChallengesSortByMenu_sortByTeam_onSelect(void) { sort_by(1); }
static void customChallengesSortByMenu_sortByCreatorAndTeam_onSelect(void) { sort_by(2); }
static void customChallengesSortByMenu_sortByCreatorAndLevel_onSelect(void) { sort_by(3); }
static void customChallengesSortByMenu_sortByLevel_onSelect(void) { sort_by(4); }
static void customChallengesSortByMenu_exit_onSelect(void) { SetExitMenuFlag(); }

/* ---- CREATE: SWOS 2020's NEW / LOAD and its design screen (customChallengesNewOrLoad, Edit) ----
 * A challenge of the player's own, made on SWOS 2020's screen and kept by OpenSWOS's challenges
 * mod (its service's save / try / delete: custom.json, the format's every field). Its teams are
 * the database's, chosen on the friendly's team screen (ModApi_ChooseTeams: yours is the one you
 * play). Not on it: the uniforms, cards and injuries, the pitch set (SWOS 2020's own screens). */

enum { kScoreLimit = 9 };
enum { EV_KICK_OFF, EV_FREE_KICK, EV_FREE_KICK_HOME, EV_CORNER, EV_THROW_IN, EV_GOAL_KICK, EV_RANDOM, EV_COUNT };
enum { WN_WIN, WN_DRAW, WN_GOLDEN, WN_SILVER };

typedef struct {
    char     id[40], nickname[41], uuid[2][40], name[2][24];
    char     prevName[96];      /* its name online as loaded or last saved ("" a new one) */
    uint16_t number[2];
    int32_t  yours, score[2], minute, secondLeg, leg[2], et, pen, shootout, subsMin, subsMax;
    int32_t  attack;            /* team 1 attacks: 0 DOWN, 1 UP, 2 RANDOM */
    int32_t  pitch;             /* -1 RANDOM, 0..6 */
    int32_t  starter;           /* 0 team 1, 1 team 2, -1 RANDOM */
    int32_t  event, win, difficulty;
    uint8_t  off[2][16], inj[2][16];    /* by line-up slot: sent off (0/1), injury level (0..7) */
    uint8_t  kitSet, kit[2][5];         /* UNIFORMS: bit t: team t wears kit[t] */
} Edit;

static Edit s_ed;
static int32_t s_editNoShow;            /* (SWOS_SCN_IMPORT_TEST=import:: edit_load without the screen) */
static ChallengeDef s_loaded;           /* the one LOAD brought, whole ("" id: none) */
static char s_edText[24][48];

static void customChallengesNewOrLoadMenu_OnInit(void) { SetCurrentEntry(CustomChallengesNewOrLoadMenu_new_); }
static void customChallengesNewOrLoadMenu_OnDraw(void)
{
    const int32_t sel = selected_ordinal();
    set_text(entry_at(CustomChallengesNewOrLoadMenu_desc),
             sel == CustomChallengesNewOrLoadMenu_new_ ? "CREATE A NEW SCENARIO"
             : sel == CustomChallengesNewOrLoadMenu_load ? "LOAD ONE OF YOURS TO CHANGE IT"
             : sel == CustomChallengesNewOrLoadMenu_importScn ? "IMPORT YOUR SWOS 2020 SCENARIOS (.SCN)" : "");
}

/* ---- CREATE -> IMPORT: SWOS 2020's own scenario files (.SCN) made the player's own ----
 * SWOS 2020 keeps the scenarios its player made in <its game folder>/challenges/custom/<name>.SCN
 * (ScenarioGame::customSave: the game runs in <install>/swos). The game folder is found:
 *   1. SWOS.ini [challenges] swos2020_dir -- the player's say (the install or its swos folder);
 *   2. ASSETS.ini [sources] swos2020 -- where SWOS United Setup took SWOS 2020's pitches from;
 * each only when it IS SWOS 2020's game folder (its program and a pitch: the setup's test). And
 *   3. <save>/mods/challenges/import/ -- any .SCN the player copies there (another PC's, a friend's).
 * Each file is imported into custom.json (UnitedScn_ImportOwn): the file itself is never touched,
 * one imported before is left as it is. */
static int32_t ini_value(const char *path, const char *section, const char *key, char *out, uint32_t cap)
{
    char line[1200], sec[64] = "";
    FILE *f = fopen(path, "r");
    out[0] = 0;
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *t = line, *e;
        while (*t == ' ' || *t == '\t')
            t++;
        for (e = t + strlen(t); e > t && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' ' || e[-1] == '\t');)
            *--e = 0;
        if (*t == '[') {
            if ((e = strchr(t, ']')) != NULL)
                *e = 0;
            snprintf(sec, sizeof sec, "%s", t + 1);
            continue;
        }
        char *eq = strchr(t, '=');
        if (!eq || *t == ';' || *t == '#' || SDL_strcasecmp(sec, section) != 0)
            continue;
        for (e = eq; e > t && (e[-1] == ' ' || e[-1] == '\t');)
            e--;
        if ((size_t)(e - t) != strlen(key) || SDL_strncasecmp(t, key, strlen(key)) != 0)
            continue;
        for (eq++; *eq == ' ' || *eq == '\t';)
            eq++;
        snprintf(out, cap, "%s", eq);
    }
    fclose(f);
    return out[0] != 0;
}

static int32_t file_there(const char *dir, const char *name)
{
    char p[1200];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "rb");
    if (f)
        fclose(f);
    return f != NULL;
}

/* `dir` (the install, or its swos folder) as SWOS 2020's game folder, into out. 1 it is. */
static int32_t s2020_game_dir(const char *dir, char *out, uint32_t cap)
{
    char d[1024];
    snprintf(d, sizeof d, "%s", dir);
    for (size_t n = strlen(d); n > 1 && (d[n - 1] == '/' || d[n - 1] == '\\');)
        d[--n] = 0;
    for (int32_t k = 0; k < 2; k++) {
        char g[1100];
        snprintf(g, sizeof g, k ? "%s/swos" : "%s", d);
        if (file_there(g, "swos-port-Release.exe") && file_there(g, "pitch1.dat")) {
            snprintf(out, cap, "%s", g);
            return 1;
        }
    }
    return 0;
}

typedef struct { int32_t found, added, had, bad; } ImportCount;

static void import_dir(const char *dir, ImportCount *n)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        const size_t len = strlen(e->d_name);
        if (len < 5 || SDL_strcasecmp(e->d_name + len - 4, ".SCN") != 0)
            continue;
        char path[1400];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        FILE *f = fopen(path, "rb");
        unsigned char *data = NULL;
        long size = 0;
        if (f && fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) > 0 && size < (8L << 20) &&
            fseek(f, 0, SEEK_SET) == 0 && (data = (unsigned char *)malloc((size_t)size)) != NULL &&
            fread(data, 1, (size_t)size, f) != (size_t)size) {
            free(data);
            data = NULL;
        }
        if (f)
            fclose(f);
        char id[48];
        int32_t already = 0;
        const int32_t ok = data && UnitedScn_ImportOwn(data, (uint32_t)size, id, sizeof id, &already);
        n->found++;
        if (ok)
            already ? n->had++ : n->added++;
        else
            n->bad++;
        fprintf(stderr, "[challenges] import %s: %s\n", path,
                !data ? "not read" : !ok ? "not a scenario" : already ? "already imported" : id);
        free(data);
    }
    closedir(d);
}

/* the import, its report into text ('|' between paragraphs); the number imported */
static int32_t import_all(char *text, uint32_t textCap)
{
    char dirs[3][1100], v[1024], g[1100];
    int32_t numDirs = 0;
    ImportCount n = { 0, 0, 0, 0 };
    if (ini_value(swos_ini_path(), "challenges", "swos2020_dir", v, sizeof v) && s2020_game_dir(v, g, sizeof g))
        snprintf(dirs[numDirs++], sizeof dirs[0], "%s/challenges/custom", g);
    if (swos_assets_dir()[0]) {
        char ini[1100];
        snprintf(ini, sizeof ini, "%s/ASSETS.ini", swos_assets_dir());
        if (ini_value(ini, "sources", "swos2020", v, sizeof v) && s2020_game_dir(v, g, sizeof g) &&
            (numDirs == 0 || SDL_strcasecmp(dirs[0], g) != 0)) {
            snprintf(dirs[numDirs], sizeof dirs[0], "%s/challenges/custom", g);
            numDirs += numDirs == 0 || SDL_strcasecmp(dirs[0], dirs[numDirs]) != 0;
        }
    }
    snprintf(dirs[numDirs], sizeof dirs[0], "%s/mods/challenges/import", swos_save_dir());
#if defined(_WIN32) && !defined(__CYGWIN__)
    _mkdir(dirs[numDirs]);
#else
    mkdir(dirs[numDirs], 0755);
#endif
    numDirs++;
    for (int32_t i = 0; i < numDirs; i++)
        import_dir(dirs[i], &n);
    if (n.added) {
        char out[64];
        call("reload", "{}", out, sizeof out);
    }
    int32_t k = snprintf(text, textCap, "%d SCENARIO FILE%s FOUND: %d IMPORTED, %d ALREADY YOURS",
                         (int)n.found, n.found == 1 ? "" : "S", (int)n.added, (int)n.had);
    if (n.bad)
        k += snprintf(text + k, textCap - (size_t)k, ", %d NOT READ", (int)n.bad);
    for (int32_t i = 0; i < numDirs && k < (int32_t)textCap - 8; i++) {
        char shown[1100];
        snprintf(shown, sizeof shown, "%s", dirs[i]);
        if (shown[0] && shown[1] == ':')        /* (a Windows path: its own separators) */
            for (char *c = shown; *c; c++)
                if (*c == '/')
                    *c = '\\';
        k += snprintf(text + k, textCap - (size_t)k, "|%s:|%s", i == numDirs - 1 ? "AND ANY YOU PUT IN" : "FROM SWOS 2020", shown);
    }
    if (numDirs == 1 && k < (int32_t)textCap - 8)
        snprintf(text + k, textCap - (size_t)k, "|NO SWOS 2020 FOUND: SET [CHALLENGES] SWOS2020_DIR IN SWOS.INI");
    return n.added;
}

static void customChallengesNewOrLoadMenu_import_onSelect(void)
{
    char text[1600];
    import_all(text, sizeof text);
    static const char *const kOk[] = { "OK" };
    ModApi_ShowDialog("IMPORT", text, kOk, 1, 0);
}
static void customChallengesNewOrLoadMenu_onBackground(void) {}
static void customChallengesNewOrLoadMenu_exit_onSelect(void) { SetExitMenuFlag(); }

static int32_t edit_teams(void)        /* the friendly's team screen: both teams, yours the one you play */
{
    if (!ModApi_ChooseTeams())
        return 0;
    for (int32_t t = 0; t < 2; t++) {
        if (!ModApi_ChosenTeamUuid(t, s_ed.uuid[t], (int32_t)sizeof s_ed.uuid[t])) {
            ModApi_ShowError("THAT TEAM HAS NO ID: CHOOSE ANOTHER");
            return 0;
        }
        if (s_ed.number[t] != ModApi_ChosenTeamNumber(t)) {     /* (cards, injuries and kit are a team's) */
            memset(s_ed.off[t], 0, sizeof s_ed.off[t]);
            memset(s_ed.inj[t], 0, sizeof s_ed.inj[t]);
            memset(s_ed.kit[t], 0, sizeof s_ed.kit[t]);
            s_ed.kitSet &= (uint8_t)~(1u << t);
        }
        s_ed.number[t] = ModApi_ChosenTeamNumber(t);
        snprintf(s_ed.name[t], sizeof s_ed.name[t], "%s", ModApi_ChosenName(t));
        for (size_t n = strlen(s_ed.name[t]); n && s_ed.name[t][n - 1] == ' ';)
            s_ed.name[t][--n] = 0;
    }
    s_ed.yours = ModApi_ChosenIsPlayer(1) && !ModApi_ChosenIsPlayer(0) ? 1 : 0;
    return 1;
}

static void customChallengesNewOrLoadMenu_new_onSelect(void)
{
    memset(&s_ed, 0, sizeof s_ed);
    if (!edit_teams())
        return;
    s_loaded.id[0] = 0;
    s_ed.subsMin = 3;                       /* (SWOS 2020's new scenario) */
    s_ed.subsMax = 5;
    s_ed.pitch = -1;
    s_ed.difficulty = 1;
    show("swos2020/customChallengesEditMenu");
}

static void customChallengesNewOrLoadMenu_load_onSelect(void)
{
    s_scnLoad = 1;
    show("swos2020/customChallengesSelectSCNMenu");
    s_scnLoad = 0;
}

static void edit_load(const char *id)
{
    char v[64];
    memset(&s_ed, 0, sizeof s_ed);
    s_loaded.id[0] = 0;
    if (!fetch_info(id, s_info, sizeof s_info))
        return;
    {
        static TeamFileEx teams[2];
        if (!load_export(id, NULL, &s_loaded, teams))
            s_loaded.id[0] = 0;
    }
    const char *in = s_info;
    snprintf(s_ed.id, sizeof s_ed.id, "%s", id);
    snprintf(s_ed.nickname, sizeof s_ed.nickname, "%s", info_get(in, "title", v, sizeof v));
    {
        char full[96];
        snprintf(s_ed.prevName, sizeof s_ed.prevName, "%s", info_get(in, "name", full, sizeof full));
    }
    for (int32_t t = 0; t < 2; t++) {
        char key[16];
        snprintf(key, sizeof key, "uuid%d", (int)t);
        snprintf(s_ed.uuid[t], sizeof s_ed.uuid[t], "%s", info_get(in, key, v, sizeof v));
        snprintf(key, sizeof key, "number%d", (int)t);
        s_ed.number[t] = (uint16_t)info_num(in, key);
        snprintf(key, sizeof key, "team%d", (int)t);
        snprintf(s_ed.name[t], sizeof s_ed.name[t], "%s", info_get(in, key, v, sizeof v));
        snprintf(key, sizeof key, "score%d", (int)t);
        s_ed.score[t] = info_num(in, key);
        snprintf(key, sizeof key, "first_leg%d", (int)t);
        s_ed.leg[t] = info_num(in, key);
    }
    s_ed.yours = info_num(in, "yours");
    s_ed.minute = info_num(in, "minute");
    s_ed.secondLeg = info_num(in, "second_leg");
    s_ed.et = info_num(in, "extra_time");
    s_ed.pen = info_num(in, "penalties");
    s_ed.shootout = info_num(in, "shootout");
    s_ed.subsMin = info_num(in, "subs_set") ? info_num(in, "subs_min") : 3;
    s_ed.subsMax = info_num(in, "subs_set") ? info_num(in, "subs_max") : 5;
    {
        const int32_t up = info_num(in, "playing_up");     /* (the team attacking the top goal) */
        s_ed.attack = up == 1 ? 0 : up == 0 ? 1 : 2;
    }
    s_ed.pitch = info_num(in, "pitch_type");
    s_ed.starter = info_num(in, "kick_off");
    {
        const int32_t kind = info_num(in, "restart");
        s_ed.event = kind == 1 ? EV_CORNER : kind == 2 ? (info_num(in, "restart_deep") ? EV_FREE_KICK_HOME : EV_FREE_KICK)
                   : kind == 4 ? EV_THROW_IN : kind == 5 ? EV_GOAL_KICK : kind == 6 ? EV_RANDOM : EV_KICK_OFF;
        if (kind)
            s_ed.starter = info_num(in, "restart_team");
    }
    {
        const int32_t rule = info_num(in, "extra_time_rule"), win = info_num(in, "win");
        s_ed.win = rule == 1 ? WN_GOLDEN : rule == 2 ? WN_SILVER : win == 1 ? WN_DRAW : WN_WIN;
    }
    s_ed.difficulty = info_num(in, "difficulty");
    if (s_ed.difficulty < 1)
        s_ed.difficulty = 1;
    if (s_loaded.id[0]) {                   /* the sent off, injured and kits, by line-up slot */
        for (int32_t t = 0; t < 2; t++) {
            for (int32_t slot = 0; slot < 16; slot++) {
                ModTeamPlayer pl;
                if (!ModApi_TeamPlayer(s_ed.number[t], slot, &pl) || !pl.shirt)
                    continue;
                if (pl.shirt < 32 && (s_loaded.sentOff[t] >> pl.shirt & 1))
                    s_ed.off[t][slot] = 1;
                for (int32_t k = 0; k < 8; k++)
                    if (s_loaded.injured[t][k].shirt == pl.shirt)
                        s_ed.inj[t][slot] = s_loaded.injured[t][k].level;
            }
            if (s_loaded.kitSet >> t & 1)
                memcpy(s_ed.kit[t], s_loaded.kit[t], sizeof s_ed.kit[t]);
        }
        s_ed.kitSet = s_loaded.kitSet;
    }
    if (!s_editNoShow)
        show("swos2020/customChallengesEditMenu");
}

/* SWOS 2020's rules between the fields (its setTotalScoresToSame, isKickOffInitialTime) */
static int32_t kick_off_minute(int32_t m) { return m == 0 || m == 45 || m == 90 || m == 105; }
static void edit_rules(int32_t changedTeam)
{
    if (s_ed.minute == 0)
        s_ed.score[0] = s_ed.score[1] = 0;
    if (kick_off_minute(s_ed.minute) && !s_ed.shootout)
        s_ed.event = EV_KICK_OFF;
    if (s_ed.minute >= 90 && s_ed.minute != 120)
        s_ed.et = 1;
    /* a golden or silver goal, a shoot-out alone, and any start at minute 90 (extra time): the tie
     * must be level at the start (SWOS 2020's setTotalScoresToSame) */
    if (s_ed.win == WN_GOLDEN || s_ed.win == WN_SILVER || s_ed.shootout || s_ed.minute == 90) {
        if (s_ed.secondLeg) {
            const int32_t a = s_ed.score[0] + s_ed.leg[0], b = s_ed.score[1] + s_ed.leg[1];
            if (a > b)
                s_ed.leg[1] += a - b;
            else if (b > a)
                s_ed.leg[0] += b - a;
            if (s_ed.leg[0] > kScoreLimit || s_ed.leg[1] > kScoreLimit)
                s_ed.score[0] = s_ed.score[1] = s_ed.leg[0] = s_ed.leg[1] = 0;
        } else {
            s_ed.score[1 - changedTeam] = s_ed.score[changedTeam];
        }
    }
}

static void minute_text(int32_t m, char *out, uint32_t cap)
{
    if (m == 0)
        snprintf(out, cap, "MATCH START");
    else if (m == 45)
        snprintf(out, cap, "2ND HALF");
    else if (m == 90)
        snprintf(out, cap, "EXTRA TIME");
    else if (m == 120)
        snprintf(out, cap, "A.E.T.");
    else {
        const int32_t teen = m % 100 >= 11 && m % 100 <= 13;
        snprintf(out, cap, "%d%s MINUTE", (int)m, teen ? "TH" : m % 10 == 1 ? "ST" : m % 10 == 2 ? "ND" : m % 10 == 3 ? "RD" : "TH");
    }
}

/* SWOS_EDIT_TEST=show|save: the design screen filled with a challenge (England v Germany, 1-1
 * at 80, golden goal, a corner) -- shown (--menu=swos2020/customChallengesEditMenu), or saved
 * through the challenges service and printed (EDIT TEST ...), then exit. */
static void edit_test_fill(void)
{
    memset(&s_ed, 0, sizeof s_ed);
    snprintf(s_ed.uuid[0], sizeof s_ed.uuid[0], "fad1a2cf-b275-5972-a3fa-35bda74afa6f");
    snprintf(s_ed.uuid[1], sizeof s_ed.uuid[1], "2bb28358-8981-5501-bee3-0916d4b736cc");
    s_ed.number[0] = 0x500b;
    s_ed.number[1] = 0x5011;
    snprintf(s_ed.name[0], sizeof s_ed.name[0], "ENGLAND");
    snprintf(s_ed.name[1], sizeof s_ed.name[1], "GERMANY");
    snprintf(s_ed.nickname, sizeof s_ed.nickname, "EDITOR TEST");
    s_ed.score[0] = s_ed.score[1] = 1;
    s_ed.minute = 80;
    s_ed.subsMin = 3;
    s_ed.subsMax = 5;
    s_ed.pitch = -1;
    s_ed.win = WN_GOLDEN;
    s_ed.et = 1;
    s_ed.event = EV_CORNER;
    s_ed.difficulty = 3;
    s_ed.off[0][4] = 1;                     /* (cards and injuries, for the screen's check) */
    s_ed.inj[0][7] = 1;
    s_ed.inj[0][9] = 5;
    s_ed.off[1][2] = 1;
    s_ed.inj[1][12] = 7;
}

static void customChallengesEditMenu_onInit(void)
{
    const char *t = getenv("SWOS_EDIT_TEST");
    if (t && !strcmp(t, "show") && !s_ed.name[0][0])
        edit_test_fill();
}
static void customChallengesEditMenu_onBackground(void) {}

static void ed_set(int32_t ordinal, int32_t slot, const char *fmt, const char *a)
{
    snprintf(s_edText[slot], sizeof s_edText[slot], fmt, a);
    set_text(entry_at(ordinal), s_edText[slot]);
}

static void edit_stars_AfterDraw(MenuEntry *e)
{
    draw_stars(s_ed.difficulty, e->x + ((int32_t)e->dwWidth - stars_width(s_ed.difficulty)) / 2, e->y);
}

static void customChallengesEditMenu_onDraw(void)
{
    static const char *const events[EV_COUNT] = { "KICK OFF", "FREE KICK (OPPO. SIDE)", "FREE KICK (HOME SIDE)", "CORNER KICK",
                                                  "THROW IN", "GOAL KICK", "RANDOM" };
    static const char *const wins[4] = { "WIN BY ANY SCORE", "AT LEAST DRAW", "GOLDEN GOAL", "SILVER GOAL" };
    static const char *const pitches[8] = { "RANDOM", "FROZEN", "MUDDY", "WET", "SOFT", "NORMAL", "DRY", "HARD" };
    char v[48];
    ed_set(CustomChallengesEditMenu_header, 0, "%s", s_ed.id[0] ? "DESIGN SCENARIO" : "NEW SCENARIO");
    ed_set(CustomChallengesEditMenu_team1, 1, "%s ", s_ed.name[0]);
    ed_set(CustomChallengesEditMenu_team2, 2, " %s", s_ed.name[1]);
    set_back(entry_at(CustomChallengesEditMenu_team1), s_ed.yours == 0 ? kPurple : kRed);
    set_back(entry_at(CustomChallengesEditMenu_team2), s_ed.yours == 1 ? kPurple : kRed);
    snprintf(v, sizeof v, "%d-%d", (int)s_ed.score[0], (int)s_ed.score[1]);
    ed_set(CustomChallengesEditMenu_teamScore, 3, "%s", v);
    {   /* the nickname: typed in place (InputText edits the entry's own text) */
        MenuEntry *e = entry_at(CustomChallengesEditMenu_scenarioNickname);
        if (!s_ed.nickname[0])
            snprintf(s_edText[4], sizeof s_edText[4], "%s", "(NICKNAME: FIRE TO TYPE ONE)");
        else
            snprintf(s_edText[4], sizeof s_edText[4], "%s", s_ed.nickname);
        set_text(e, s_edText[4]);
    }
    snprintf(v, sizeof v, "%d", (int)s_ed.score[0]);
    ed_set(CustomChallengesEditMenu_team1Score, 5, "%s", v);
    snprintf(v, sizeof v, "%d", (int)s_ed.score[1]);
    ed_set(CustomChallengesEditMenu_team2Score, 6, "%s", v);
    minute_text(s_ed.shootout ? 120 : s_ed.minute, v, sizeof v);
    ed_set(CustomChallengesEditMenu_initialTime, 7, "%s", v);
    ed_set(CustomChallengesEditMenu_secondLeg, 8, "%s", s_ed.secondLeg ? "YES" : "NO");
    snprintf(v, sizeof v, "%d", (int)s_ed.leg[0]);
    ed_set(CustomChallengesEditMenu_legTeam1Score, 9, "%s", v);
    snprintf(v, sizeof v, "%d", (int)s_ed.leg[1]);
    ed_set(CustomChallengesEditMenu_legTeam2Score, 10, "%s", v);
    ed_set(CustomChallengesEditMenu_et, 11, "%s", s_ed.et ? "ET" : "NO ET");
    ed_set(CustomChallengesEditMenu_pen, 12, "%s", s_ed.pen ? "PEN" : "NO PEN");
    ed_set(CustomChallengesEditMenu_directPen, 13, "%s", s_ed.shootout ? "DIRECT PENALTY SHOOTOUT" : "NO DIRECT PENALTY SHOOTOUT");
    snprintf(v, sizeof v, "%d", (int)s_ed.subsMin);
    ed_set(CustomChallengesEditMenu_subsMin, 14, "%s", v);
    snprintf(v, sizeof v, "%d", (int)s_ed.subsMax);
    ed_set(CustomChallengesEditMenu_subsMax, 15, "%s", v);
    ed_set(CustomChallengesEditMenu_attackGoal, 16, "%s", s_ed.attack == 0 ? "DOWN" : s_ed.attack == 1 ? "UP" : "RANDOM");
    ed_set(CustomChallengesEditMenu_changePitchType, 17, "%s", pitches[s_ed.pitch + 1 >= 0 && s_ed.pitch + 1 < 8 ? s_ed.pitch + 1 : 0]);
    ed_set(CustomChallengesEditMenu_startingTeam, 18, "%s", s_ed.starter == 0 ? s_ed.name[0] : s_ed.starter == 1 ? s_ed.name[1] : "RANDOM");
    ed_set(CustomChallengesEditMenu_startingEvent, 19, "%s", s_ed.shootout ? "PENALTY SHOOTOUT" : events[s_ed.event]);
    ed_set(CustomChallengesEditMenu_winTeam, 20, "%s", s_ed.name[s_ed.yours]);
    ed_set(CustomChallengesEditMenu_winCondition, 21, "%s", wins[s_ed.win]);
    set_text(entry_at(CustomChallengesEditMenu_difficulty), "");
    entry_at(CustomChallengesEditMenu_difficulty)->afterDrawCb = edit_stars_AfterDraw;
    entry_at(CustomChallengesEditMenu_changePitchSet)->isInvisible = 1;
    entry_at(CustomChallengesEditMenu_changePitchSetLabel)->isInvisible = 1;
    entry_at(CustomChallengesEditMenu_delete_)->isInvisible = !s_ed.id[0];
}

static void ed_teams(void)
{
    Edit keep = s_ed;
    if (!edit_teams())
        s_ed = keep;
}
static void customChallengesEditMenu_team1_onSelect(void) { ed_teams(); }
static void customChallengesEditMenu_team2_onSelect(void) { ed_teams(); }
static void customChallengesEditMenu_scenarioNickname_onSelect(void)
{
    MenuEntry *e = entry_at(CustomChallengesEditMenu_scenarioNickname);
    if (!s_ed.nickname[0])
        s_edText[4][0] = 0;
    InputText(sizeof s_ed.nickname, (uint8_t *)e);
    snprintf(s_ed.nickname, sizeof s_ed.nickname, "%s", (const char *)e->fg);
}
static void bump_score(int32_t *v, int32_t team)
{
    if (s_ed.minute == 0 || s_ed.shootout || ++*v > kScoreLimit)
        *v = 0;
    edit_rules(team);
}
static void customChallengesEditMenu_team1Score_onSelect(void) { bump_score(&s_ed.score[0], 0); }
static void customChallengesEditMenu_team2Score_onSelect(void) { bump_score(&s_ed.score[1], 1); }
static void customChallengesEditMenu_teamScoreReset_onSelect(void) { s_ed.score[0] = s_ed.score[1] = 0; edit_rules(0); }
static void minute_by(int32_t d)
{
    if (s_ed.shootout)
        return;
    s_ed.minute = d == 0 ? 0 : s_ed.minute + d;
    if (s_ed.minute < 0)
        s_ed.minute = 0;
    if (s_ed.minute > 119)
        s_ed.minute = 119;
    if (s_ed.win == WN_SILVER && s_ed.minute >= 105)
        s_ed.minute = 104;
    edit_rules(0);
}
static void customChallengesEditMenu_minus10_onSelect(void) { minute_by(-10); }
static void customChallengesEditMenu_minus1_onSelect(void) { minute_by(-1); }
static void customChallengesEditMenu_reset0_onSelect(void) { minute_by(0); }
static void customChallengesEditMenu_plus1_onSelect(void) { minute_by(1); }
static void customChallengesEditMenu_plus10_onSelect(void) { minute_by(10); }
static void customChallengesEditMenu_secondLeg_onSelect(void)
{
    s_ed.secondLeg = !s_ed.secondLeg;
    if (!s_ed.secondLeg)
        s_ed.leg[0] = s_ed.leg[1] = 0;
    edit_rules(0);
}
static void bump_leg(int32_t t)
{
    if (!s_ed.secondLeg)
        return;
    if (++s_ed.leg[t] > kScoreLimit)
        s_ed.leg[t] = 0;
    edit_rules(t);
}
static void customChallengesEditMenu_legTeam1Score_onSelect(void) { bump_leg(0); }
static void customChallengesEditMenu_legTeam2Score_onSelect(void) { bump_leg(1); }
static void customChallengesEditMenu_legTeamScoreReset_onSelect(void) { s_ed.leg[0] = s_ed.leg[1] = 0; edit_rules(0); }
static void customChallengesEditMenu_et_onSelect(void)
{
    if (s_ed.shootout || s_ed.minute >= 90 || s_ed.win == WN_GOLDEN || s_ed.win == WN_SILVER)
        return;
    s_ed.et = !s_ed.et;
    if (!s_ed.et)
        s_ed.pen = 0;
}
static void customChallengesEditMenu_pen_onSelect(void)
{
    if (s_ed.pen)
        s_ed.pen = 0;
    else if (s_ed.et)
        s_ed.pen = 1;
}
static void customChallengesEditMenu_directPen_onSelect(void)
{
    s_ed.shootout = !s_ed.shootout;
    if (s_ed.shootout) {        /* (SWOS 2020's: at 120, won by the shoot-out, nothing else) */
        s_ed.minute = 120;
        s_ed.win = WN_WIN;
        s_ed.et = s_ed.pen = 0;
        s_ed.event = EV_KICK_OFF;
        s_ed.subsMin = 0;
        s_ed.subsMax = 5;
    } else {
        s_ed.minute = 0;
        s_ed.subsMin = 2;
        s_ed.subsMax = 5;
    }
    edit_rules(0);
}
static void customChallengesEditMenu_subsMin_onSelect(void)
{
    if (s_ed.shootout)
        return;
    if (++s_ed.subsMin > s_ed.subsMax)
        s_ed.subsMin = 0;
}
static void customChallengesEditMenu_subsMax_onSelect(void)
{
    if (s_ed.shootout)
        return;
    if (++s_ed.subsMax > 5)
        s_ed.subsMin = s_ed.subsMax = 0;
}
static void customChallengesEditMenu_sentOffInjurySetting_onSelect(void)
{
    show("swos2020/customChallengesSentOffInjuryNewMenu");
}

/* SWOS 2020's customChallengesEditMenu_customUniforms_onSelect: the UNIFORM screen for the scenario's
 * two teams; what is chosen there is the scenario's kit for that team. */
static void customChallengesEditMenu_customUniforms_onSelect(void)
{
    static TeamFileEx team[2];
    for (int32_t t = 0; t < 2; t++)
        if (!ModApi_TeamRecord(s_ed.number[t], &team[t])) {
            ModApi_ShowError("THIS TEAM'S KITS CANNOT BE CHANGED");
            return;
        }
    Uniform_Clear();
    for (int32_t t = 0; t < 2; t++)
        if (s_ed.kitSet >> t & 1) {
            KitLook look = { s_ed.kit[t][0], s_ed.kit[t][1], s_ed.kit[t][2], s_ed.kit[t][3], s_ed.kit[t][4] };
            Uniform_Choose(&team[t].team, &look);
        }
    UniformMenu_Open(&team[0], &team[1], s_ed.yours == 1);
    for (int32_t t = 0; t < 2; t++) {
        KitLook look;
        if (Uniform_Take(&team[t].team, &look)) {
            const TeamFile *f = &team[t].team;
            if (look.type == f->prShirtType && look.stripes == f->prStripesColor && look.basic == f->prBasicColor &&
                look.shorts == f->prShortsColor && look.socks == f->prSocksColor) {
                s_ed.kitSet &= (uint8_t)~(1u << t);     /* (its own: nothing to keep) */
                continue;
            }
            s_ed.kit[t][0] = look.type;
            s_ed.kit[t][1] = look.stripes;
            s_ed.kit[t][2] = look.basic;
            s_ed.kit[t][3] = look.shorts;
            s_ed.kit[t][4] = look.socks;
            s_ed.kitSet |= (uint8_t)(1u << t);
        }
    }
    Uniform_Clear();
}

/* ---- SWOS 2020's CARDS AND INJURIES screen (customChallengesSentOffInjuryNewMenu) ---- */
static uint8_t s_cardOff[2][16], s_cardInj[2][16];     /* the screen's working copy, kept at OK */
static char s_cardName[2][16][24], s_cardPos[2][16][4], s_cardNo[2][16][4], s_cardTeam[2][28];

enum {
    kCiSentOff = CustomChallengesSentOffInjuryNewMenu_team1_sentoff_00,
    kCiInjury = CustomChallengesSentOffInjuryNewMenu_team1_injury_00,
    kCiNo = CustomChallengesSentOffInjuryNewMenu_team1_no_00,
    kCiName = CustomChallengesSentOffInjuryNewMenu_team1_playername_00,
    kCiPos = CustomChallengesSentOffInjuryNewMenu_team1_fieldpos_00,
    kCiTeamStep = CustomChallengesSentOffInjuryNewMenu_team2_sentoff_00 - CustomChallengesSentOffInjuryNewMenu_team1_sentoff_00,
};

static void card_cell_AfterDraw(MenuEntry *e)
{
    const int32_t o = (int32_t)e->ordinal;
    for (int32_t t = 0; t < 2; t++) {
        const int32_t i = o - (kCiSentOff + t * kCiTeamStep) - 2, j = o - (kCiInjury + t * kCiTeamStep) - 2;
        if (i >= 0 && i < 16 && s_cardOff[t][i])
            draw_half(k_redCard, e->x + 2, e->y, 24, 14);
        if (j >= 0 && j < 16 && s_cardInj[t][j]) {
            const int32_t v = s_cardInj[t][j], idx = v == 1 ? 1 : v + 2;
            draw_map(k_injury, e->x + (v == 1 ? 1 : 0), e->y, 16 * idx, 0, 16, 10);
        }
    }
}

static void card_arrow_AfterDraw(MenuEntry *e)
{
    static const int32_t frame[6] = { 0, 1, 2, 3, 2, 1 };
    const int32_t f = frame[(SDL_GetTicks() / 330) % 6];
    draw_map(k_arrow, e->x + 8, e->y + (int32_t)e->dwHeight + 1 + f, 0, 0, 12, 12);
}

static void customChallengesSentOffInjuryNewMenu_onInit(void)
{
    {
        const char *t = getenv("SWOS_EDIT_TEST");
        if (t && !strcmp(t, "show") && !s_ed.name[0][0])
            edit_test_fill();
    }
    memcpy(s_cardOff, s_ed.off, sizeof s_cardOff);
    memcpy(s_cardInj, s_ed.inj, sizeof s_cardInj);
    for (int32_t t = 0; t < 2; t++)
        for (int32_t k = 0; k < 16; k++) {
            ModTeamPlayer pl;
            static const char *const pos[8] = { "GK", "RB", "LB", "CD", "RW", "LW", "MF", "ST" };
            const int32_t ok = ModApi_TeamPlayer(s_ed.number[t], k, &pl);
            const char *sp = ok ? strrchr(pl.name, ' ') : NULL;
            snprintf(s_cardName[t][k], sizeof s_cardName[t][k], "%s", ok ? (sp ? sp + 1 : pl.name) : "");
            snprintf(s_cardPos[t][k], sizeof s_cardPos[t][k], "%s", ok ? pos[pl.position & 7] : "");
            snprintf(s_cardNo[t][k], sizeof s_cardNo[t][k], "%d", (int)k + 1);
            if (ok) {
                for (char *c = s_cardName[t][k]; *c; c++)
                    if (*c >= 'a' && *c <= 'z')
                        *c = (char)(*c - 32);
            }
        }
    SetCurrentEntry(CustomChallengesSentOffInjuryNewMenu_exit);
}

static void customChallengesSentOffInjuryNewMenu_onDraw(void)
{
    const int32_t sel = selected_ordinal();
    for (int32_t t = 0; t < 2; t++) {
        const int32_t mine = s_ed.yours == t;
        MenuEntry *e = entry_at(kCiSentOff + t * kCiTeamStep);
        snprintf(s_cardTeam[t], sizeof s_cardTeam[t], "%s", s_ed.name[t]);
        set_text(e, s_cardTeam[t]);
        e->dwWidth = 132;
        e->dwHeight = 10;
        set_back(e, mine ? kPurple : kRed);
        set_color(e, kWhiteText2);
        for (int32_t k = 0; k < 16; k++) {
            const int32_t row = k + 2, first = k < 11;
            e = entry_at(kCiNo + t * kCiTeamStep + row);
            set_text(e, s_cardNo[t][k]);
            e = entry_at(kCiName + t * kCiTeamStep + row);
            set_text(e, s_cardName[t][k]);
            set_color(e, kWhiteText2 | kLeftAligned);
            set_back(e, mine ? (first ? kLightBlue : kPurple) : (first ? kRed : 6));
            e = entry_at(kCiPos + t * kCiTeamStep + row);
            set_text(e, s_cardPos[t][k]);
            entry_at(kCiSentOff + t * kCiTeamStep + row)->afterDrawCb = card_cell_AfterDraw;
            entry_at(kCiInjury + t * kCiTeamStep + row)->afterDrawCb = card_cell_AfterDraw;
        }
    }
    entry_at(CustomChallengesSentOffInjuryNewMenu_team1_sentoff_17)->afterDrawCb = card_arrow_AfterDraw;
    entry_at(CustomChallengesSentOffInjuryNewMenu_team2_sentoff_17)->afterDrawCb = card_arrow_AfterDraw;
    MenuEntry *d = entry_at(CustomChallengesSentOffInjuryNewMenu_desc);
    d->dwWidth = 320;
    const char *text = "";
    for (int32_t t = 0; t < 2; t++) {
        const int32_t a = sel - (kCiSentOff + t * kCiTeamStep) - 2, b = sel - (kCiInjury + t * kCiTeamStep) - 2;
        if ((a >= 0 && a < 16) || (b >= 0 && b < 16)) {
            const MenuEntry *ex = entry_at(kCiNo + t * kCiTeamStep + 17);
            d->x = ex->x;
            d->y = (uint16_t)(ex->y + ex->dwHeight + 5);
            text = a >= 0 && a < 16 ? "SET CARDS" : "SET INJURY LEVELS";
        }
    }
    set_text(d, text);
    set_color(d, kWhiteText2 | kLeftAligned);
}

static void customChallengesSentOffInjuryNewMenu_col_OnSelect(void)
{
    const int32_t m = selected_ordinal();
    for (int32_t t = 0; t < 2; t++)
        for (int32_t i = 1; i < 16; i++) {
            if (m == kCiSentOff + t * kCiTeamStep + 2 + i && !s_cardInj[t][i])
                s_cardOff[t][i] ^= 1;
            if (m == kCiInjury + t * kCiTeamStep + 2 + i && !s_cardOff[t][i])
                s_cardInj[t][i] = (uint8_t)((s_cardInj[t][i] + 1) % 8);
        }
}

static void customChallengesSentOffInjuryNewMenu_reset_OnSelect(void)
{
    memset(s_cardOff, 0, sizeof s_cardOff);
    memset(s_cardInj, 0, sizeof s_cardInj);
}

static void customChallengesSentOffInjuryNewMenu_ok_OnSelect(void)
{
    for (int32_t t = 0; t < 2; t++) {
        int32_t n = 0;
        for (int32_t k = 0; k < 16; k++)
            n += s_cardOff[t][k];
        if (n > 4) {
            ModApi_ShowError("SENT OFF PLAYERS SHOULD NOT EXCEED 4.");
            return;
        }
    }
    memcpy(s_ed.off, s_cardOff, sizeof s_ed.off);
    memcpy(s_ed.inj, s_cardInj, sizeof s_ed.inj);
    int32_t mine = 0;                       /* (SWOS 2020: no subs to make is 0, else the usual 2) */
    for (int32_t k = 0; k < 16; k++)
        mine |= s_ed.off[s_ed.yours][k] || s_ed.inj[s_ed.yours][k];
    s_ed.subsMin = mine ? 0 : 2;
    s_ed.subsMax = 5;
    SetExitMenuFlag();
}

static void customChallengesSentOffInjuryNewMenu_exit_OnSelect(void) { SetExitMenuFlag(); }
static void customChallengesEditMenu_changePitchSet_onSelect(void) {}
static void customChallengesEditMenu_attackGoal_onSelect(void)
{
    if (!s_ed.shootout)
        s_ed.attack = (s_ed.attack + 1) % 3;
}
static void customChallengesEditMenu_changePitchType_onSelect(void) { s_ed.pitch = s_ed.pitch >= 6 ? -1 : s_ed.pitch + 1; }
static void customChallengesEditMenu_startingTeam_onSelect(void) { s_ed.starter = s_ed.starter == 0 ? 1 : s_ed.starter == 1 ? -1 : 0; }
static void customChallengesEditMenu_startingEvent_onSelect(void)
{
    if (s_ed.shootout || kick_off_minute(s_ed.minute))
        return;
    s_ed.event = (s_ed.event + 1) % EV_COUNT;
}
static void customChallengesEditMenu_winCondition_onSelect(void)
{
    if (s_ed.shootout)
        return;
    s_ed.win = (s_ed.win + 1) % 4;
    if (s_ed.win == WN_GOLDEN || s_ed.win == WN_SILVER)
        s_ed.et = 1;
    if (s_ed.win == WN_SILVER && s_ed.minute >= 105)
        s_ed.minute = 104;
    edit_rules(0);
}
static void customChallengesEditMenu_difficulty_onSelect(void)
{
    if (++s_ed.difficulty > 5)
        s_ed.difficulty = 1;
}

/* the challenge as the pack format's object */
/* The sent off, injured and kits as the challenge's JSON keys (shirts, not slots: a team's own). */
static int cards_json(char *out, uint32_t cap)
{
    int n = 0;
    int32_t any = s_ed.kitSet != 0;
    for (int32_t t = 0; t < 2; t++)
        for (int32_t k = 0; k < 16; k++)
            any |= s_ed.off[t][k] || s_ed.inj[t][k];
    if (!any)
        return 0;
    n += snprintf(out + n, cap - (size_t)n, ",\"sent_off\":[");
    for (int32_t t = 0; t < 2; t++) {
        n += snprintf(out + n, cap - (size_t)n, "%s[", t ? "," : "");
        for (int32_t k = 0, first = 1; k < 16; k++) {
            ModTeamPlayer pl;
            if (s_ed.off[t][k] && ModApi_TeamPlayer(s_ed.number[t], k, &pl) && pl.shirt) {
                n += snprintf(out + n, cap - (size_t)n, "%s%d", first ? "" : ",", (int)pl.shirt);
                first = 0;
            }
        }
        n += snprintf(out + n, cap - (size_t)n, "]");
    }
    n += snprintf(out + n, cap - (size_t)n, "],\"injured\":[");
    for (int32_t t = 0; t < 2; t++) {
        n += snprintf(out + n, cap - (size_t)n, "%s[", t ? "," : "");
        for (int32_t k = 0, first = 1, count = 0; k < 16 && count < 8; k++) {
            ModTeamPlayer pl;
            if (s_ed.inj[t][k] && ModApi_TeamPlayer(s_ed.number[t], k, &pl) && pl.shirt) {
                n += snprintf(out + n, cap - (size_t)n, "%s[%d,%d]", first ? "" : ",", (int)pl.shirt, (int)s_ed.inj[t][k]);
                first = 0;
                count++;
            }
        }
        n += snprintf(out + n, cap - (size_t)n, "]");
    }
    n += snprintf(out + n, cap - (size_t)n, "]");
    if (s_ed.kitSet) {
        n += snprintf(out + n, cap - (size_t)n, ",\"kits\":[");
        for (int32_t t = 0; t < 2; t++) {
            n += snprintf(out + n, cap - (size_t)n, "%s[", t ? "," : "");
            if (s_ed.kitSet >> t & 1)
                for (int32_t k = 0; k < 5; k++)
                    n += snprintf(out + n, cap - (size_t)n, "%s%d", k ? "," : "", (int)s_ed.kit[t][k]);
            n += snprintf(out + n, cap - (size_t)n, "]");
        }
        n += snprintf(out + n, cap - (size_t)n, "]");
    }
    return n;
}

static void edit_json(char *out, uint32_t cap)
{
    char user[40], full[96], shortName[32], winMsg[48], e[6][160];
    extern const char *United_UserName(void);
    const char *u = United_UserName() ? United_UserName() : "";
    snprintf(user, sizeof user, "%s", u[0] ? u : "PLAYER");
    for (char *c = user; *c; c++)
        if (*c >= 'a' && *c <= 'z')
            *c = (char)(*c - 32);
    snprintf(full, sizeof full, "%s %d-%d %s BY %s", s_ed.name[0], (int)s_ed.score[0], (int)s_ed.score[1], s_ed.name[1], user);
    snprintf(shortName, sizeof shortName, "%.31s", full);
    snprintf(winMsg, sizeof winMsg, "%s MUST %s", s_ed.name[s_ed.yours], s_ed.win == WN_DRAW ? "AT LEAST DRAW" : "WIN");
    const int32_t playingUp = s_ed.attack == 0 ? 1 : s_ed.attack == 1 ? 0 : -1;
    int n = snprintf(out, cap,
        "{\"id\":\"%s\",\"name\":\"%s\",\"record_name\":\"%s\",\"category\":\"CUSTOM\",\"title\":\"%s\","
        "\"about\":\"YOUR OWN CHALLENGE\",\"difficulty\":%d,\"win_message\":\"%s\","
        "\"teams\":[{\"uuid\":\"%s\",\"team\":\"%04x\",\"name\":\"%s\"},{\"uuid\":\"%s\",\"team\":\"%04x\",\"name\":\"%s\"}],"
        "\"yours\":%d,\"score\":[%d,%d],\"minute\":%d,\"extra_time\":%s,\"penalties\":%s,\"shootout\":%s,"
        "\"subs\":[%d,%d],\"playing_up\":%d,\"kick_off\":%d,\"win\":\"%s\"",
        s_ed.id, ModApi_JsonEscape(shortName, e[0], sizeof e[0]), ModApi_JsonEscape(full, e[1], sizeof e[1]),
        ModApi_JsonEscape(s_ed.nickname, e[2], sizeof e[2]), (int)s_ed.difficulty, ModApi_JsonEscape(winMsg, e[3], sizeof e[3]),
        s_ed.uuid[0], (unsigned)s_ed.number[0], ModApi_JsonEscape(s_ed.name[0], e[4], sizeof e[4]),
        s_ed.uuid[1], (unsigned)s_ed.number[1], ModApi_JsonEscape(s_ed.name[1], e[5], sizeof e[5]),
        (int)s_ed.yours, (int)s_ed.score[0], (int)s_ed.score[1], (int)(s_ed.shootout ? 120 : s_ed.minute),
        s_ed.et ? "true" : "false", s_ed.pen ? "true" : "false", s_ed.shootout ? "true" : "false",
        (int)s_ed.subsMin, (int)s_ed.subsMax, (int)playingUp, (int)s_ed.starter, s_ed.win == WN_DRAW ? "draw" : "win");
    if (s_ed.win == WN_GOLDEN || s_ed.win == WN_SILVER)
        n += snprintf(out + n, cap - (size_t)n, ",\"extra_time_rule\":\"%s\"", s_ed.win == WN_GOLDEN ? "golden_goal" : "silver_goal");
    if (s_ed.secondLeg)
        n += snprintf(out + n, cap - (size_t)n, ",\"first_leg\":[%d,%d]", (int)s_ed.leg[0], (int)s_ed.leg[1]);
    if (s_ed.pitch >= 0)
        n += snprintf(out + n, cap - (size_t)n, ",\"pitch_type\":%d", (int)s_ed.pitch);
    if (!s_ed.shootout && s_ed.event != EV_KICK_OFF) {
        static const char *const kinds[EV_COUNT] = { "kick_off", "free_kick", "free_kick", "corner", "throw_in", "goal_kick",
                                                     "random" };
        n += snprintf(out + n, cap - (size_t)n, ",\"restart\":{\"kind\":\"%s\",\"team\":%d,\"wing\":-1%s%s}", kinds[s_ed.event],
                      (int)s_ed.starter, s_ed.event == EV_FREE_KICK || s_ed.event == EV_FREE_KICK_HOME ? ",\"spot\":-1" : "",
                      s_ed.event == EV_FREE_KICK_HOME ? ",\"deep\":true" : "");
    }
    n += cards_json(out + n, cap - (size_t)n);
    snprintf(out + n, cap - (size_t)n, "}");
}

/* The challenge to save: the screen's, and -- one LOADed -- what the screen has no row for, as it
 * was: the sent off and injured, scorers, length, description, pitch number; where the starting
 * event is unchanged its spot and side (and a penalty, which the screen shows as a kick-off); an
 * exact-score win while the screen's condition is unchanged. */
static void edit_object(char *out, uint32_t cap)
{
    static ChallengeDef d;
    static char doc[8192];
    edit_json(out, cap);
    if (!s_loaded.id[0] || strcmp(s_loaded.id, s_ed.id) != 0)
        return;
    snprintf(doc, sizeof doc, "{\"format\":\"openswos-challenges\",\"version\":2,\"challenges\":[%s]}", out);
    if (ChallengePack_FromJson(doc, (int)strlen(doc), &d, 1) != 1)
        return;
    const ChallengeDef *o = &s_loaded;
    for (int32_t t = 0; t < 2; t++)         /* (a team from a file, still that team) */
        if (!d.teamUuid[t][0] && o->teamFile[t][0] && !strcmp(d.teamName[t], o->teamName[t])) {
            memcpy(d.teamFile[t], o->teamFile[t], sizeof d.teamFile[t]);
            /* (its sent off and injured: the editor finds a team's players in the database, and
             *  this one -- a SWOS 2020 team, imported -- is not there; kept as they were) */
            d.sentOff[t] = o->sentOff[t];
            memcpy(d.injured[t], o->injured[t], sizeof d.injured[t]);
        }
    for (int32_t k = 0; k < 8; k++)
        d.scorers[k].team = -1;
    for (int32_t t = 0; t < 2; t++) {       /* (shirts are a team's: another team chosen, none) */
        if (strcmp(d.teamName[t], o->teamName[t]) != 0)
            continue;
        for (int32_t k = 0; k < 8; k++)
            if (o->scorers[k].team == t)
                d.scorers[k] = o->scorers[k];
    }
    memcpy(d.lines, o->lines, sizeof d.lines);
    d.length = o->length;
    d.pitchNumber = o->pitchNumber;
    if (d.restartKind == o->restartKind && d.restartDeep == o->restartDeep) {
        d.restartSpot = o->restartSpot;
        d.restartWing = o->restartWing;
        d.restartX = o->restartX;
        d.restartY = o->restartY;
    } else if (o->restartKind == CHALLENGE_RESTART_PENALTY && d.restartKind == CHALLENGE_RESTART_KICK_OFF) {
        d.restartKind = o->restartKind;
        d.restartTeam = o->restartTeam;
        d.restartWing = o->restartWing;
    }
    if (o->win == CHALLENGE_EXACT && d.win == CHALLENGE_WIN) {
        d.win = o->win;
        memcpy(d.winScore, o->winScore, sizeof d.winScore);
    }
    if (ChallengePack_ToJson(&d, doc, sizeof doc) > 0 && strlen(doc) < cap)
        snprintf(out, cap, "%s", doc);
}

static void customChallengesEditMenu_test_onSelect(void)
{
    static char args[8300], obj[8192], out[32];
    edit_object(obj, sizeof obj);
    snprintf(args, sizeof args, "{\"challenge\":%s}", obj);
    if (call("try", args, out, sizeof out) != 0)
        ModApi_ShowError("THIS SCENARIO CANNOT BE PLAYED");
}
/* SWOS 2020's after SAVE: NEW SHARE? or ALREADY SHARED, UPDATE? -- and, the score changed, the one
 * shared under the old score taken off (its deleteSCNFile of prevScen) */
static void share_after_save(void)
{
    char name[64], file[96], old[96] = "", text[320];
    if (!share_name(s_ed.name[0], s_ed.score[0], s_ed.name[1], s_ed.score[1], name, sizeof name) ||
        wait_service("custom.list", "{\"fresh\":true}", "{}", s_online, sizeof s_online) != 0) {
        tell_after("SAVED");
        return;
    }
    scn_file_of(name, file, sizeof file);
    if (s_ed.prevName[0]) {
        ScnRow was, now;
        char prev[96];
        scn_file_of(s_ed.prevName, prev, sizeof prev);
        scn_parse(prev, &was);
        scn_parse(file, &now);
        if (SDL_strcasecmp(prev, file) != 0 && !strcmp(was.team1, now.team1) && !strcmp(was.team2, now.team2) &&
            strcmp(was.score, now.score) != 0 && listed(s_online, prev))
            snprintf(old, sizeof old, "%s", prev);
    }
    const int32_t shared = listed(s_online, file);
    snprintf(text, sizeof text, "SAVED: %s.|%s", name,
             shared ? "ALREADY SHARED. UPDATE IT NOW?"
             : old[0] ? "SHARE IT ONLINE? THE ONE SHARED WITH THE OLD SCORE IS REPLACED."
                      : "DO YOU WANT TO SHARE YOUR SCENARIO ONLINE AND MAKE IT AVAILABLE TO PLAY FOR EVERYONE?");
    if (ask("SHARE", text)) {
        const int32_t ok = share_challenge(s_ed.id, !shared);
        if (ok && old[0])
            unshare_file(old);
        tell_after(ok ? "THE SCENARIO IS SHARED ONLINE" : "THE SCENARIO COULD NOT BE SHARED");
    }
    snprintf(s_ed.prevName, sizeof s_ed.prevName, "%s", name);
}

static void customChallengesEditMenu_save_onSelect(void)
{
    static char args[8300], obj[8192], out[64];
    edit_object(obj, sizeof obj);
    snprintf(args, sizeof args, "{\"challenge\":%s}", obj);
    if (call("save", args, out, sizeof out) != 0) {
        ModApi_ShowError("THE SCENARIO COULD NOT BE SAVED");
        return;
    }
    char *nl = strchr(out, '\n');
    if (nl)
        *nl = 0;
    snprintf(s_ed.id, sizeof s_ed.id, "%s", out);
    if (!getenv("SWOS_EDIT_TEST"))
        share_after_save();
}
static void customChallengesEditMenu_delete_onSelect(void)
{
    char args[96], e[64], out[16];
    if (!s_ed.id[0] || !ask("DELETE", "DELETE THIS SCENARIO?"))
        return;
    snprintf(args, sizeof args, "{\"id\":\"%s\"}", ModApi_JsonEscape(s_ed.id, e, sizeof e));
    if (call("delete", args, out, sizeof out) == 0) {
        char me[40], file[96];
        scn_file_of(s_ed.prevName, file, sizeof file);
        if (s_ed.prevName[0] && me_upper(me, sizeof me) &&
            wait_service("custom.list", "{\"fresh\":true}", "{}", s_online, sizeof s_online) == 0 &&
            listed(s_online, file) &&
            ask("DELETE", "IT IS SHARED ONLINE TOO. TAKE IT OFF THE SERVER AS WELL?") && !unshare_file(file))
            tell_after("IT COULD NOT BE TAKEN OFF THE SERVER");
        tell_after("DELETED");
        SetExitMenuFlag();
    }
}
static void customChallengesEditMenu_exit_onSelect(void) { SetExitMenuFlag(); }

/* ---- the mod ---- */

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(selectCategoryMenu_OnInit), HANDLER(selectCategoryMenu_OnDraw), HANDLER(selectCategoryMenu_OnReturn),
    HANDLER(selectCategoryMenu_OnBackground), HANDLER(selectCategoryMenu_exit_onSelect),
    HANDLER(cat2_onSelect), HANDLER(cat3_onSelect), HANDLER(cat4_onSelect), HANDLER(cat5_onSelect),
    HANDLER(cat6_onSelect), HANDLER(cat7_onSelect), HANDLER(cat8_onSelect), HANDLER(catX_onSelect),
    HANDLER(scenarioModeMainMenu_OnInit), HANDLER(scenarioModeMainMenu_OnDraw), HANDLER(scenarioModeMainMenu_OnReturn),
    HANDLER(scenarioModeMainMenu_OnBackground), HANDLER(scenarioModeMainMenu_OnExit),
    HANDLER(scenarioModeMain_scrollUp_onSelect), HANDLER(scenarioModeMain_scrollDown_onSelect),
    HANDLER(s00_OnSelect), HANDLER(s01_OnSelect), HANDLER(s02_OnSelect), HANDLER(s10_OnSelect),
    HANDLER(s11_OnSelect), HANDLER(s12_OnSelect), HANDLER(s20_OnSelect), HANDLER(s21_OnSelect),
    HANDLER(s22_OnSelect), HANDLER(s30_OnSelect), HANDLER(s31_OnSelect), HANDLER(s32_OnSelect),
    HANDLER(scenCompletion_OnSelect),
    HANDLER(selectScenarioActionMenu_OnInit), HANDLER(selectScenarioActionMenu_OnDraw),
    HANDLER(selectScenarioActionMenu_onSelect), HANDLER(act1_onSelect), HANDLER(act2_onSelect),
    HANDLER(scenarioOnlineStatsMenu_OnInit), HANDLER(scenarioOnlineStatsMenu_OnDraw),
    HANDLER(scenarioOnlineStatsMenu_OnReturn), HANDLER(scenarioOnlineStatsMenu_exit_OnSelect),
    HANDLER(scenarioOnlineStatsMenu_scrollUp_onSelect), HANDLER(scenarioOnlineStatsMenu_scrollDown_onSelect),
    HANDLER(scenarioCompletionMenu_OnInit), HANDLER(scenarioCompletionMenu_OnDraw),
    HANDLER(scenarioCompletionMenu_OnReturn), HANDLER(scenarioCompletionMenu_exit_OnSelect),
    HANDLER(scenarioCompletionMenu_scrollUp_onSelect), HANDLER(scenarioCompletionMenu_scrollDown_onSelect),
    HANDLER(customChallengesMainMenu_OnInit), HANDLER(customChallengesMainMenu_OnDraw),
    HANDLER(customChallengesMainMenu_onBackground), HANDLER(customChallengesMainMenu_create_onSelect),
    HANDLER(customChallengesMainMenu_share_onSelect), HANDLER(customChallengesMainMenu_play_onSelect),
    HANDLER(customChallengesMainMenu_exit_onSelect),
    HANDLER(customChallengesSelectSCNMenu_OnInit), HANDLER(customChallengesSelectSCNMenu_OnDraw),
    HANDLER(customChallengesSelectSCNMenu_OnReturn), HANDLER(customChallengesSelectSCNMenu_select_onSelect),
    HANDLER(customChallengesSelectSCNMenu_scrollUp_onSelect), HANDLER(customChallengesSelectSCNMenu_scrollDown_onSelect),
    HANDLER(customChallengesSelectSCNMenu_completion_OnSelect), HANDLER(customChallengesSelectSCNMenu_sortedBy_OnSelect),
    HANDLER(customChallengesSelectSCNMenu_exit_OnSelect),
    HANDLER(customChallengesSortByMenu_onDraw), HANDLER(customChallengesSortByMenu_sortByDate_onSelect),
    HANDLER(customChallengesSortByMenu_sortByTeam_onSelect), HANDLER(customChallengesSortByMenu_sortByCreatorAndTeam_onSelect),
    HANDLER(customChallengesSortByMenu_sortByCreatorAndLevel_onSelect), HANDLER(customChallengesSortByMenu_sortByLevel_onSelect),
    HANDLER(customChallengesSortByMenu_exit_onSelect),
    HANDLER(customChallengesNewOrLoadMenu_OnInit), HANDLER(customChallengesNewOrLoadMenu_OnDraw), HANDLER(customChallengesNewOrLoadMenu_onBackground), HANDLER(customChallengesNewOrLoadMenu_exit_onSelect), HANDLER(customChallengesNewOrLoadMenu_new_onSelect), HANDLER(customChallengesNewOrLoadMenu_load_onSelect), HANDLER(customChallengesNewOrLoadMenu_import_onSelect), HANDLER(customChallengesEditMenu_onInit), HANDLER(customChallengesEditMenu_onDraw), HANDLER(customChallengesEditMenu_onBackground), HANDLER(customChallengesEditMenu_team1_onSelect), HANDLER(customChallengesEditMenu_team2_onSelect), HANDLER(customChallengesEditMenu_scenarioNickname_onSelect), HANDLER(customChallengesEditMenu_team1Score_onSelect), HANDLER(customChallengesEditMenu_team2Score_onSelect), HANDLER(customChallengesEditMenu_teamScoreReset_onSelect), HANDLER(customChallengesEditMenu_minus10_onSelect), HANDLER(customChallengesEditMenu_minus1_onSelect), HANDLER(customChallengesEditMenu_reset0_onSelect), HANDLER(customChallengesEditMenu_plus1_onSelect), HANDLER(customChallengesEditMenu_plus10_onSelect), HANDLER(customChallengesEditMenu_secondLeg_onSelect), HANDLER(customChallengesEditMenu_legTeam1Score_onSelect), HANDLER(customChallengesEditMenu_legTeam2Score_onSelect), HANDLER(customChallengesEditMenu_legTeamScoreReset_onSelect), HANDLER(customChallengesEditMenu_et_onSelect), HANDLER(customChallengesEditMenu_pen_onSelect), HANDLER(customChallengesEditMenu_directPen_onSelect), HANDLER(customChallengesEditMenu_subsMin_onSelect), HANDLER(customChallengesEditMenu_subsMax_onSelect), HANDLER(customChallengesEditMenu_sentOffInjurySetting_onSelect), HANDLER(customChallengesEditMenu_customUniforms_onSelect), HANDLER(customChallengesEditMenu_changePitchSet_onSelect), HANDLER(customChallengesEditMenu_attackGoal_onSelect), HANDLER(customChallengesEditMenu_changePitchType_onSelect), HANDLER(customChallengesEditMenu_startingTeam_onSelect), HANDLER(customChallengesEditMenu_startingEvent_onSelect), HANDLER(customChallengesEditMenu_winCondition_onSelect), HANDLER(customChallengesEditMenu_difficulty_onSelect), HANDLER(customChallengesEditMenu_test_onSelect), HANDLER(customChallengesEditMenu_save_onSelect), HANDLER(customChallengesEditMenu_delete_onSelect), HANDLER(customChallengesEditMenu_exit_onSelect), HANDLER(customChallengesSentOffInjuryNewMenu_onInit), HANDLER(customChallengesSentOffInjuryNewMenu_onDraw), HANDLER(customChallengesSentOffInjuryNewMenu_col_OnSelect), HANDLER(customChallengesSentOffInjuryNewMenu_reset_OnSelect), HANDLER(customChallengesSentOffInjuryNewMenu_ok_OnSelect), HANDLER(customChallengesSentOffInjuryNewMenu_exit_OnSelect),
};
#undef HANDLER

/* "challenges-screens": the challenges mod opens these in place of its own -- after SWOS 2020's
 * log-in (ScenarioGame::process, scenarioModeLogIn): LOGIN, on to SELECT CATEGORY; EXIT or LOG
 * OUT, back. A build that cannot go online has nothing to log in to: straight on. */
static int32_t screens(const char *method, const char *args, char *out, uint32_t cap)
{
    (void)args; (void)out; (void)cap;
    if (strcmp(method, "open") != 0)
        return -1;
    s_catPage = 0;
    fetch_categories();
    if (!s_numCats)
        return -1;                          /* (nothing to show: the mod's own screen says so) */
#if defined(SWOS_HTTPS)
    {
        extern const char *United_UserName(void);
        if (OnlineMenus_ServerLogIn(LOGIN_FOR_CHALLENGES, United_UserName(), NULL) < 0)
            return 0;                       /* (back to the menu it came from) */
        s_sync = 1;                         /* (their wins on the server: done here too) */
        sync_poll();
    }
#endif
    show("swos2020/selectCategoryMenu");
    return 0;
}

/* SWOS_SCN_IMPORT_TEST=<file.SCN>: at the first menu frame, the file imported (src/united_scn.c),
 * the challenges read again and the challenge's fields printed (SCN TEST ...), then exit. */
static void customChallengesEditMenu_save_onSelect(void);
static void edit_save_test(void)
{
    static int32_t done;
    const char *t = getenv("SWOS_EDIT_TEST");
    char out[4096], args[96];
    if (done || !t || strcmp(t, "save"))
        return;
    done = 1;
    edit_test_fill();
    customChallengesEditMenu_save_onSelect();
    snprintf(args, sizeof args, "{\"id\":\"%s\"}", s_ed.id);
    const int32_t got = s_ed.id[0] && call("info", args, out, sizeof out) == 0;
    printf("EDIT TEST saved %s\n%s", s_ed.id, got ? out : "(no info)\n");
    printf("EDIT TEST %s\n", got ? "PASS" : "FAIL");
    fflush(stdout);
    exit(got ? 0 : 1);
}

static void scn_import_test(void)
{
    static int32_t done;
    edit_save_test();
    const char *path = getenv("SWOS_SCN_IMPORT_TEST");
    if (done || !path)
        return;
    done = 1;
    if (!strcmp(path, "select:") || !strcmp(path, "dialog:")) {   /* (CREATE's screen: IMPORT chosen, or pressed) */
        static int32_t frames;
        SetCurrentEntry(CustomChallengesNewOrLoadMenu_importScn);
        if (++frames < 30) {                /* (past the screen's own init) */
            done = 0;
            return;
        }
        if (path[0] == 'd')
            customChallengesNewOrLoadMenu_import_onSelect();
        return;
    }
    if (!strcmp(path, "import:")) {         /* (CREATE -> IMPORT, as the button: its report, then the list) */
        static char text[1600], out[8192];
        const char *make = getenv("SWOS_SCN_IMPORT_MAKE");   /* (a built-in one, database teams, as an .SCN in the drop folder) */
        if (make) {
            static ChallengeDef d;
            static TeamFileEx teams[2];
            unsigned char *scn = NULL;
            uint32_t size = 0;
            char path[1200];
            snprintf(path, sizeof path, "%s/mods/challenges/import/TEST %s.SCN", swos_save_dir(), make);
            FILE *f = NULL;
            call("list", "{\"category\":\"CUSTOM\"}", out, sizeof out);    /* (the challenges read first) */
            const int32_t got = load_export(make, NULL, &d, teams);
            printf("SCN IMPORT MAKE %s: export %s\n", make, got ? "ok" : "FAILED");
            if (got &&
                UnitedScn_Export(&d, teams, "ENGLAND 1-1 GERMANY BY TESTER", &scn, &size) && (f = fopen(path, "wb")))
                fwrite(scn, 1, size, f);
            if (f)
                fclose(f);
            printf("SCN IMPORT MAKE %s: %s\n", make, f ? path : "FAILED");
            free(scn);
        }
        const int32_t added = import_all(text, sizeof text);
        call("list", "{\"category\":\"CUSTOM\"}", out, sizeof out);
        printf("SCN IMPORT %d: %s\nSCN IMPORT LIST\n%s", (int)added, text, out);
        for (char *l = out; *l;) {          /* each imported one, through the editor (LOAD) and saved unchanged */
            char *nl = strchr(l, '\n'), *tab = strchr(l, '\t');
            if (nl)
                *nl = 0;
            if (tab && !strncmp(l, "imp-", 4)) {
                static char args[8300], obj[8192], r[64];
                *tab = 0;
                s_editNoShow = 1;
                edit_load(l);
                s_editNoShow = 0;
                edit_object(obj, sizeof obj);
                snprintf(args, sizeof args, "{\"challenge\":%s}", obj);
                printf("SCN IMPORT EDIT %s: save %s\n", l, call("save", args, r, sizeof r) == 0 ? "ok" : "FAILED");
            }
            l = nl ? nl + 1 : l + strlen(l);
        }
        fflush(stdout);
        exit(0);
    }
    FILE *f = strncmp(path, "online:", 7) ? fopen(path, "rb") : NULL;
    unsigned char *data = NULL;
    long n = 0;
    if (!strncmp(path, "online:", 7)) {     /* (a shared one, downloaded as PLAY does) */
        char args[200], e[160], out[32];
        int32_t rc = 1;
        snprintf(args, sizeof args, "{\"file\":\"%s\"}", ModApi_JsonEscape(path + 7, e, sizeof e));
        for (int32_t waited = 0; rc == 1 && waited < 20000; waited += 20) {
            rc = ModApi_CallService("online-records", "custom.download", args, out, sizeof out);
            if (rc == 1)
                SDL_Delay(20);
        }
        uint32_t size = 0;
        data = rc == 0 ? (unsigned char *)ModApi_LoadFile("challenges", "download.scn", &size) : NULL;
        n = (long)size;
    }
    if (f) {
        fseek(f, 0, SEEK_END);
        n = ftell(f);
        fseek(f, 0, SEEK_SET);
        data = n > 0 ? (unsigned char *)malloc((size_t)n) : NULL;
        if (data && fread(data, 1, (size_t)n, f) != (size_t)n)
            n = 0;
        fclose(f);
    }
    char id[48] = "", args[96], out[4096] = "";
    const int32_t ok = data && n > 0 && UnitedScn_Import(data, (uint32_t)n, id, sizeof id);
    free(data);
    call("reload", "{}", out, sizeof out);
    snprintf(args, sizeof args, "{\"id\":\"%s\"}", id);
    const int32_t got = ok && call("info", args, out, sizeof out) == 0;
    printf("SCN TEST %s: %s %s\n%s", path, ok ? "imported" : "NOT imported", id, got ? out : "(no info)\n");
    printf("SCN TEST %s\n", ok && got ? "PASS" : "FAIL");
    fflush(stdout);
    exit(ok && got ? 0 : 1);
}

static void challenges2020_init(void)
{
    MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    ModApi_RegisterService(SLUG, "challenges-screens", screens);
}

const ModDef ModDef_challenges2020 = {
    .slug = SLUG,
    .init = challenges2020_init,
    .menuDrawn = scn_import_test,
};

#else
const ModDef ModDef_challenges2020 = { .slug = "challenges2020" };
#endif
