/*
 * mod_pitchselect.c -- the pitch selection mod (canonical, bin/mods/pitchselect; docs/MODS.md §35):
 * SWOS 2020's SELECT PITCH (menu.cpp showPitchSelectMenu / selectPitchFunc, its
 * selectPitchNonWidescreen.mnu; the option PITCH SELECTION, options.cpp enableSelectPitch).
 * SDL builds.
 *
 * PLAY MATCH (a friendly's, a cup's, a career's -- the first screen the match shows, not VIEW
 * RESULT, not a training match) shows SELECT PITCH first: PITCH 1-5, TRAINING PITCH or RANDOM (one
 * of 1-5), and the match is played on that pitch's art (ModApi_SetMatchPitch). The setting "ask"
 * says when: "always" (the default) also a player away to the computer (as SWOS 2020: whoever
 * presses PLAY MATCH first is asked), "home only" on the home team's screen only. No "off": the
 * mod itself is turned off for that.
 * Offline only: online and in the rigs the engine refuses it, and the screen is not shown.
 *
 * Beside the list, the pitch the cursor is on (SWOS 2020's selectPitchFuncOnDraw, its
 * preview\pitchN.bmp): here not a picture file but the pitch itself, from the files of the
 * graphics the game is set to (ModApi_PitchPicture), a quarter of its size (four pixels by four to one); RANDOM shows a
 * strip of each of the five it draws from. No picture when the files cannot be read.
 * With the mod off, PLAY MATCH starts the match as ever.
 *
 * "changes": "modes": a normal match plays as ever (the pitch's picture and number only; its random
 * numbers are drawn as ever), never online.
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void SetExitMenuFlag(void);

static uint32_t s_rand;
static int32_t  s_test;                 /* SWOS_PITCHSELECT_TEST=n (below) */

static void pick(int32_t p)             /* selectPitchFunc: 1..6 that pitch, 7 a random one of 1..5 */
{
    if (p < 1 || p > 6) {
        s_rand = s_rand * 1103515245u + 12345u + ModApi_Ticks();
        p = 1 + (int32_t)((s_rand >> 16) % 5u);
    }
    ModApi_SetMatchPitch(p);
    SetExitMenuFlag();
}
static void pick1(void) { pick(1); }
static void pick2(void) { pick(2); }
static void pick3(void) { pick(3); }
static void pick4(void) { pick(4); }
static void pick5(void) { pick(5); }
static void pick6(void) { pick(6); }
static void pick7(void) { pick(7); }

/* selectPitchFuncOnDraw: the preview of the entry the cursor is on -- entries 1..6 the pitches,
 * 7 RANDOM, 8 the preview's box. Each picture is made once, when first shown. */
enum { PREVIEW_ENTRY = 8, PREVIEW_W = 168, PREVIEW_H = 212, PREVIEWS = 7 };    /* (672 x 848 by four: whole pixels) */
static uint8_t *s_preview[PREVIEWS];    /* pitch 1..6, then RANDOM's; NULL not made yet */
static uint8_t  s_previewTried[PREVIEWS];

/* RANDOM's question mark, in the centre circle, twice its size: the game's big menu font. The
 * glyph itself (not its shadow, down and right of it) about the centre spot -- the pitch's
 * (336, 449), a quarter in the preview less the row not shown: (84, 108). */
static void question_mark(uint8_t *px)
{
    enum { CAP = 64 * 12 * 4, SCALE = 2 };
    static uint8_t img[CAP];
    int32_t w = 0, h = 0, x0 = 999, y0 = 999, x1 = -1, y1 = -1;
    memset(img, 0, sizeof img);
    if (!ModApi_TextImage("?", 0, 2, img, CAP, &w, &h))
        return;
    for (int32_t y = 0; y < h; y++)
        for (int32_t x = 0; x < w; x++)
            if (img[((size_t)y * w + x) * 4 + 3]) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
    if (x1 < 0)
        return;
    const int32_t gw = (x1 - x0 + 1) * SCALE, gh = (y1 - y0 + 1) * SCALE;
    const int32_t left = (PREVIEW_W - gw) / 2 + 1, top = (PREVIEW_H - gh) / 2 + 3;
    for (int32_t y = 0; y < gh; y++)
        for (int32_t x = 0; x < gw; x++) {
            const uint8_t *c = img + ((size_t)(y0 + y / SCALE) * w + x0 + x / SCALE) * 4;
            if (c[3] && left + x >= 0 && left + x < PREVIEW_W && top + y >= 0 && top + y < PREVIEW_H)
                memcpy(px + ((size_t)(top + y) * PREVIEW_W + left + x) * 4, c, 3);
        }
}

static const uint8_t *preview(int32_t n)        /* 0..5 pitch n + 1, 6 RANDOM */
{
    if (n < 0 || n >= PREVIEWS || getenv("SWOS_PITCHSELECT_NO_PREVIEW"))    /* (a test's: as without the files) */
        return NULL;
    if (s_previewTried[n])
        return s_preview[n];
    s_previewTried[n] = 1;
    uint8_t *px = (uint8_t *)malloc((size_t)PREVIEW_W * PREVIEW_H * 4);
    if (!px)
        return NULL;
    if (n < 6) {
        if (!ModApi_PitchPicture(n + 1, px, PREVIEW_W, PREVIEW_H, 1)) {
            free(px);
            return NULL;
        }
    } else {                            /* RANDOM: pitches 1..5 side by side, each its own strip */
        for (int32_t x = 0; x < PREVIEW_W; x++) {
            const uint8_t *src = preview(x * 5 / PREVIEW_W);
            if (!src) {
                free(px);
                return NULL;
            }
            for (int32_t y = 0; y < PREVIEW_H; y++)
                memcpy(px + ((size_t)y * PREVIEW_W + x) * 4, src + ((size_t)y * PREVIEW_W + x) * 4, 4);
        }
        question_mark(px);
    }
    return s_preview[n] = px;
}

/* SWOS_PITCHSELECT_CURSOR=1..7: the cursor on that entry when the menu comes up (the menu editor's
 * scenes: each preview without a hand on the stick). */
static void draw(void)
{
    static int32_t s_cursorSet;
    const char *cursor = getenv("SWOS_PITCHSELECT_CURSOR");
    if (cursor && !s_cursorSet && atoi(cursor) >= 1 && atoi(cursor) <= 7) {
        s_cursorSet = 1;
        ModApi_MenuSelect(atoi(cursor));
    }
    const int32_t entry = ModApi_MenuCurrentEntry();
    const uint8_t *px = preview(entry >= 1 && entry <= 7 ? entry - 1 : -1);
    ModApi_SetMenuImageRgba(PREVIEW_ENTRY, px, PREVIEW_W, PREVIEW_H);
    ModApi_MenuVisible(PREVIEW_ENTRY, px != NULL);
}

static void play_match(void)            /* showPitchSelectMenu */
{
    ModApi_SetMatchPitch(0);
    const char *ask = ModApi_Setting("pitchselect", "ask", "always");
    if (strcmp(ask, "home only") == 0 && ModApi_PlayMatchAway())
        return;                         /* (away with "home only": the pitch the game draws) */
    for (int32_t n = 0; n < PREVIEWS; n++) {    /* (this match's: its teams' fans, the settings as they are now) */
        free(s_preview[n]);
        s_preview[n] = NULL;
        s_previewTried[n] = 0;
    }
    ModApi_ShowMenu("pitchselect/selectPitchMenu");
}

/* SWOS_PITCHSELECT_TEST=n (1..6; SWOS_SKIP_INTRO=1): at the first main menu the pitch is set to n
 * as SELECT PITCH would, then a CPU v CPU match is played; PASS when it was played on pitch n. */
static int32_t s_testPitch;
static void test_menu(void)
{
    /* SWOS_PITCHSELECT_PREVIEW=<folder> (SWOS_SKIP_INTRO=1): at the first main menu the seven
     * previews are written there as preview<1..7>.ppm (7 RANDOM's), and the game ends -- 0 when
     * all seven were made. */
    const char *dump = getenv("SWOS_PITCHSELECT_PREVIEW");
    if (dump && dump[0] && ModApi_IsMainMenu()) {
        int32_t made = 0;
        for (int32_t n = 0; n < PREVIEWS; n++) {
            char name[1200];
            const uint8_t *px = preview(n);
            FILE *f;
            snprintf(name, sizeof name, "%s/preview%d.ppm", dump, (int)n + 1);
            if (px && (f = fopen(name, "wb")) != NULL) {
                fprintf(f, "P6\n%d %d\n255\n", PREVIEW_W, PREVIEW_H);
                for (int32_t i = 0; i < PREVIEW_W * PREVIEW_H; i++)
                    fwrite(px + (size_t)i * 4, 1, 3, f);
                fclose(f);
                made++;
            }
        }
        fprintf(stdout, "PITCHSELECT PREVIEW %s: %d of %d written to %s\n", made == PREVIEWS ? "PASS" : "FAIL",
                (int)made, PREVIEWS, dump);
        exit(made == PREVIEWS ? 0 : 1);
    }
    if (s_test < 1 || !ModApi_IsMainMenu())
        return;
    const int32_t want = s_test;
    s_test = -1;
    ModMatchSetup setup;
    ModMatchResult r;
    ModApi_DefaultSetup(&setup);
    setup.team[0] = 0x5020;
    setup.team[1] = 0x5502;
    setup.stadium = 0;
    setup.replayMenu = 0;
    ModApi_SetMatchPitch(want);
    ModApi_PlayMatch("pitchselect", &setup, &r);
    fprintf(stdout, "PITCHSELECT TEST %s: pitch %d played, %d asked\n", s_testPitch == want ? "PASS" : "FAIL",
            (int)s_testPitch, (int)want);
    exit(s_testPitch == want ? 0 : 1);
}

static void test_frame(void)
{
    if (s_test == -1 && ModApi_ModMatch("pitchselect")) {
        static uint32_t f;
        s_testPitch = ModApi_PitchNumber();
        if (++f >= 100)
            ModApi_EndMatch();
    }
}

static void pitchselect_init(void)
{
    static const ModHandler kHandlers[] = {
        { "pitch1", pick1 }, { "pitch2", pick2 }, { "pitch3", pick3 }, { "pitch4", pick4 },
        { "pitch5", pick5 }, { "pitch6", pick6 }, { "pitch7", pick7 }, { "draw", draw },
    };
    ModApi_RegisterHandlers("pitchselect", kHandlers, (int32_t)(sizeof kHandlers / sizeof kHandlers[0]));
    ModApi_OnPlayMatch("pitchselect", play_match);
    const char *t = getenv("SWOS_PITCHSELECT_TEST");
    s_test = t ? atoi(t) : 0;
    s_rand = ModApi_Ticks();
}

const ModDef ModDef_pitchselect = {
    .slug = "pitchselect",
    .init = pitchselect_init,
    .menuDrawn = test_menu,
    .matchFrame = test_frame,
};
#endif
