/*
 * menu_backgrounds.c -- SWOS United's own menu backgrounds, without a mod (2026-11-25):
 * APPEARANCE OPTIONS' MENU BACKGROUND, [graphics] menu_background = amiga (the default: black and
 * purple) | pc (blue and black). Two 7680 x 2160 pictures, bin/data/backgrounds/amiga.png and
 * pc.png, drawn behind every menu by the presenter as the backgrounds mod's are -- but by their
 * own rule (the backdrop's rule 1, platform_sdl.c / gpu_present.c): at the picture's 3X they are
 * shown pixel for pixel from their centre, more of them as the window is wider or bigger, scaled
 * up only where they no longer fill it, and below 3X scaled down with the picture, so they sit as
 * at 3X. With the backgrounds mod on, its picture is used, as before (MenuBackdrop_Pick).
 *
 * The chosen one is decoded on a thread of its own (a picture this size takes a while), from the
 * start and again when another is chosen; the first backdrop asked for waits for it, the
 * window's events handled meanwhile. SDL builds.
 *
 * MOON played (src/moon_world.c): the amiga one in the demo's blues -- its purples (no green, more
 * blue than red) made blue, (r, 0, b) -> (0, r / 2, b), the rest as it is (Moon_Rgb, the owner's
 * idea, 2026-12-10) -- a third picture, decoded and filtered on the thread as the others.
 */
#ifdef SWOS_SDL_BUILD
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include "swos_io.h"
#include "../third_party/stb_image/stb_image.h"

static const char *const k_files[3] = { "data/backgrounds/amiga.png", "data/backgrounds/pc.png",
                                        "data/backgrounds/amiga.png" };  /* (2: amiga, MOON's) */
enum { kMoon = 2 };

static struct {
    int           which;        /* the one asked for (MENU_BACKGROUND_*), -1 none yet */
    SDL_Thread   *thread;
    SDL_atomic_t  done;
    int           decoding;     /* (which the thread decodes) */
    uint8_t      *rgba, *next;  /* the one in use; the thread's, until taken */
    int           w, h, nw, nh;
    int           have;         /* rgba is `which`'s */
} s_mb = { -1 };

static int SDLCALL decode_thread(void *unused)
{
    char path[1100];
    int n = 0;
    const Uint32 t0 = SDL_GetTicks();
    (void)unused;
    s_mb.next = stbi_load(swos_data_path(k_files[s_mb.decoding], path, (uint32_t)sizeof path),
                          &s_mb.nw, &s_mb.nh, &n, 4);
    if (s_mb.next && s_mb.decoding == kMoon) {
        extern void Moon_Rgb(uint8_t *rgb);
        uint8_t *p = s_mb.next;
        for (size_t i = (size_t)s_mb.nw * (size_t)s_mb.nh; i > 0; i--, p += 4)
            Moon_Rgb(p);
    }
    fprintf(stderr, "[menu-background] %s: %s (%d x %d, %u ms on a thread)\n", k_files[s_mb.decoding],
            s_mb.next ? "decoded" : "could not be read", s_mb.nw, s_mb.nh, (unsigned)(SDL_GetTicks() - t0));
    SDL_AtomicSet(&s_mb.done, 1);
    return 0;
}

/* The thread's picture taken (waiting for it, the window's events handled): 1 when there is one. */
static void take(void)
{
    if (s_mb.thread) {
        while (!SDL_AtomicGet(&s_mb.done)) {
            SDL_PumpEvents();
            SDL_Delay(2);
        }
        SDL_WaitThread(s_mb.thread, NULL);
        s_mb.thread = NULL;
    } else if (!SDL_AtomicGet(&s_mb.done)) {
        return;                         /* nothing decoded waiting */
    }
    /* (decoded without a thread too -- the browser has none: until 2026-12-09 the picture was
     *  decoded there and never taken, so the browser showed the game's own backdrop) */
    SDL_AtomicSet(&s_mb.done, 0);
    if (s_mb.decoding == s_mb.which) {
        stbi_image_free(s_mb.rgba);
        s_mb.rgba = s_mb.next;
        s_mb.w = s_mb.nw;
        s_mb.h = s_mb.nh;
        s_mb.have = s_mb.rgba != NULL;
    } else {
        stbi_image_free(s_mb.next);     /* (another one chosen meanwhile) */
    }
    s_mb.next = NULL;
}

static int mod_backdrop_shown(void)     /* (a mod's picture: ours is not the one shown) */
{
    extern int32_t ModHooks_MenuBackdrop(const uint8_t **rgba, int32_t *w, int32_t *h);
    const uint8_t *rgba = NULL;
    int32_t w = 0, h = 0;
    return ModHooks_MenuBackdrop(&rgba, &w, &h) && rgba;
}

/* MENU BACKGROUND `which` (0 amiga, 1 pc): decoded on its own thread unless it is the one there.
 * The amiga one is MOON's while MOON is played; MenuBackgrounds_Refresh asks again after a switch. */
static int s_asked = -1;

void MenuBackgrounds_Choose(int which)
{
    extern int32_t Moon_Active(void);
    s_asked = which;
    which = which == 1 ? 1 : Moon_Active() ? kMoon : 0;
    if (s_mb.which == which && (s_mb.have || s_mb.thread))
        return;
    take();                             /* (one thread at a time) */
    s_mb.which = which;
    if (s_mb.have && s_mb.decoding == which)
        return;
    s_mb.have = 0;
    s_mb.decoding = which;
    SDL_AtomicSet(&s_mb.done, 0);
    s_mb.thread = SDL_CreateThread(decode_thread, "menubg", NULL);
    if (!s_mb.thread)
        decode_thread(NULL);            /* (no thread: here, now) */
}

/* After a world switch (MOON chosen or left): the backdrop again -- and, a menu being up, shown at
 * once, as F5 does it (mod_dosmenus.c background_follows): the presenter lets the picture it shows
 * go before the new one is taken (take() frees the old one), then gets the new one. */
int MenuBackdrop_Pick(const uint8_t **rgba, int32_t *w, int32_t *h, int *rule);
void MenuBackgrounds_Refresh(void)
{
    extern int32_t Moon_Active(void);
    extern int Platform_MenuBackdropOn(void);
    extern void Platform_SetMenuBackdrop(const uint8_t *rgba, int w, int h);
    extern void Platform_SetMenuBackdropRule(int rule);
    const uint8_t *rgba = NULL;
    int32_t w = 0, h = 0;
    int rule = 0, shown;
    if (s_asked < 0 || s_mb.which == (s_asked == 1 ? 1 : Moon_Active() ? kMoon : 0))
        return;
    shown = Platform_MenuBackdropOn() && !mod_backdrop_shown();
    if (shown)
        Platform_SetMenuBackdrop(NULL, 0, 0);
    MenuBackgrounds_Choose(s_asked);
    if (shown && MenuBackdrop_Pick(&rgba, &w, &h, &rule) && rgba) {
        Platform_SetMenuBackdropRule(rule);
        Platform_SetMenuBackdrop(rgba, w, h);
    }
}

/* The menus' backdrop to show and the rule it is drawn by (0: covering the window, a mod's
 * picture; 1: SWOS United's own, by their 3X rule). 0 when there is none: the game's own. */
int MenuBackdrop_Pick(const uint8_t **rgba, int32_t *w, int32_t *h, int *rule)
{
    extern int32_t ModHooks_MenuBackdrop(const uint8_t **rgba, int32_t *w, int32_t *h);
    if (ModHooks_MenuBackdrop(rgba, w, h) && *rgba) {
        *rule = 0;
        return 1;
    }
    if (s_mb.which < 0)
        return 0;
    take();
    if (!s_mb.have)
        return 0;
    *rgba = s_mb.rgba;
    *w = s_mb.w;
    *h = s_mb.h;
    *rule = 1;
    return 1;
}
#endif /* SWOS_SDL_BUILD */
