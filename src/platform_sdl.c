/*
 * platform_sdl.c -- SDL2 host implementation.
 *
 * Owns the SDL window, renderer, framebuffer texture, and the per-frame
 * 8bpp-chunky → ARGB8888 palette lookup.
 *
 * Bitplane-to-chunky conversion happens at load time (see
 * `LoadOverlayToFrontbuffer` in frontend.c and `blitDispatch` in
 * image_cmd.c) so the per-frame work here is just one palette lookup
 * per pixel into the streaming SDL texture.
 */

#include <stdint.h>
#include "swos_io.h"
#include "picture_fit.h"
#include "chat_font.h"
#include "project_identity.h"
#include "platform_sdl.h"
#include "perf_stats.h"
#include "mod_hooks.h"
#include "swos_settings.h"  /* Settings_Save: the volume keys' */
#include "text_render.h"    /* DrawMenuText: their readout */      /* ModHooks_FrameDrawn: the built-in mods' drawing */
#include "gfx.h"            /* the overlays' drawing, on either presenter */
#include "gpu_present.h"    /* the GPU presenter ([video] renderer = gpu: docs/RENDERING.md) */
#include "match_chat.h"     /* chatting in an online match: its keys first, its box over the picture */
#include "crt_effects.h"   /* CRT mask / vignette / curved corners */
#include "display.h"
#include "dos_mode.h"        /* gDosGraphics */
#include "dos_gameplay.h"    /* DosGameplay_TargetFps — 70 (DOS) vs 50 (Amiga) */
#include "dos_graphics.h"    /* DosGfx_BuildPalette */
#include "build_info.h"      /* the commit, in the window title */
#include "pixel_filter.h"    /* [video] pixel_filter (launcher options, agent B) */
#include "match_setup.h"     /* [video] improved_pitch_palette */
#include "gpu_slang.h"       /* (a shader preset is a filter of its own) */
#include "gpu_native.h"      /* (Direct3D 11: SWOS_PRESENT_STATS' latency, GpuNative_InputRead) */

#include <SDL.h>
#include <stdio.h>
#ifdef SWOS_WASM_BUILD
#include <emscripten.h>      /* emscripten_sleep — the ASYNCIFY yield point */
#include <emscripten/html5.h>   /* emscripten_date_now */
#include <errno.h>
#include <time.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <time.h>            /* (a screenshot's name: its date) */
#include <sys/stat.h>        /* (mkdir: the screenshots folder) */
#ifdef _WIN32
#include <direct.h>
#endif

#ifdef SWOS_WASM_BUILD
/* SDL_GetTicks has to be monotonic in the browser too. SDL asks clock_gettime for
 * CLOCK_MONOTONIC_RAW (4); Emscripten's accepts only the WASI clocks 0-3 and answers
 * EINVAL, so SDL silently fell back to gettimeofday -- the WALL clock, which steps (NTP,
 * sleep and wake; under WSL2, all the time). One step back made the unsigned "since the
 * last progress" of a live match wrap, and its "nothing confirmed for 10 s" watchdog
 * ended a match that had just finished (a browser host against a browser on the Mac, at
 * frame 600 of 600). So the browser's clock_gettime serves the raw monotonic clock from
 * the same source as the monotonic one -- as WASI does every clock but realtime. A strong
 * definition, over musl's weak alias, so SDL's prebuilt port gets it too. */
int clock_gettime(clockid_t clk, struct timespec *ts)
{
    double ms;
    if (!ts) {
        errno = EFAULT;
        return -1;
    }
    if (clk == CLOCK_REALTIME)
        ms = emscripten_date_now();
    else if (clk >= 0)
        ms = emscripten_get_now();
    else {
        errno = EINVAL;
        return -1;
    }
    ts->tv_sec  = (time_t)(ms / 1000.0);
    ts->tv_nsec = (long)((ms - (double)ts->tv_sec * 1000.0) * 1000000.0);
    return 0;
}
#endif

/* Desktops that take a window's icon from the program: Linux (X11, Wayland) and the like.
 * The Windows builds get SWOS.ico from their resource (SWOS.rc) and the macOS app its
 * SWOS.icns, both at every size; the web and Switch builds have no window icon. */
#if !defined(_WIN32) && !defined(__CYGWIN__) && !defined(__APPLE__) && \
    !defined(SWOS_WASM_BUILD) && !defined(SWOS_SWITCH_BUILD)
#define SWOS_SET_WINDOW_ICON 1
#include "swos_window_icon.h"   /* generated from SWOS.svg by scripts/generate_icons.py */
#endif

/* The window title names the build and the platform it was built for; both come
 * from build_info.c, which is the only place either is decided. This file used
 * to detect the architecture itself for the title -- two detectors that could
 * drift apart, for one string. */

/* ---- Forward decls from audio_sdl.c / input_sdl.c ----------------- */
int  AudioSDL_Init(int mono);
void AudioSDL_Shutdown(void);
void AudioSDL_Tick(void);
void AudioSDL_PauseAndClear(void);

int  InputSDL_Init(void);
void InputSDL_Shutdown(void);
void InputSDL_HandleEvent(const SDL_Event *e);
void InputSDL_PostFrame(void);
void InputSDL_ClearKeyState(void);

/* ---- Game-side globals we read each frame --------------------------
 * The displayed image lives in `frontbufferBase` (or `Alt` after a
 * swap) as 8bpp chunky pixels — 1 byte per pixel = palette index, row
 * stride = SCREEN_WIDTH. `frontbufferBasePtr` is the live pointer to
 * the buffer the game last drew into. */
extern volatile uintptr_t _frontbufferBasePtr;
extern int Render_ScrollMotion(int32_t *curX, int32_t *curY, int32_t *prevX, int32_t *prevY);
extern void Platform_PinRect(int x, int y, int w, int h);
extern int Ogx_RingIndex(const void *fb);
extern void Ogx_PresentHudRect(const void *fb, int x0, int y0, int x1, int y1);
extern volatile uintptr_t _frontbufferBaseAltPtr;
extern volatile uint16_t _gTextInputActive;   /* input_text.c: a name is being typed */
extern uint8_t  _frontbufferBase[];
extern uint8_t  _frontbufferBaseAlt[];
extern uint8_t  _frontbufferMaskBuffer[];
extern uint16_t _cameraXMod320;
extern uint16_t _cameraYMod320;
extern uint16_t _useAltBaseFlag;
extern uint16_t _usePlaneOffsetFlag;

/* The copperlist holds the live palette in Amiga 0xRGB nibbles. We
 * snapshot it into a 256-entry RGBA palette each frame. */
extern uint8_t _copperListBuffer[];

/* _quitToDos lives in platform_amiga_stubs.c */
extern uint16_t _quitToDos;

/* ---- SDL state ----------------------------------------------------- */
static SDL_Window   *s_window;
static SDL_Renderer *s_renderer;
#ifdef SWOS_OGXBOX_BUILD
/* Original Xbox: the frame goes to the TV through the NV2A (src/ogxbox_present.c) --
 * SDL draws it at the picture's own size, the GPU scales it. Every present below
 * goes through here; without the presenter, SDL's own. */
extern int  Ogx_PresentInit(void);
extern int  Ogx_PresentOn(void);
extern void Ogx_PresentSmooth(int on);
extern void Ogx_Present(const void *pixels, int w, int h, int pitch, int aspect_w, int aspect_h);
/* The frame render_frame_ogx drew in place this time: its texture and size, which is what is
 * shown -- not whatever the window's surface says by the present (it said the menus' 484x272
 * in a 426x240 match: the menus' crop was shown, the match shifted and old menu pixels along
 * its right and bottom edges; a tester's photo, 2026-12-02). */
static struct { void *pixels; int w, h, pitch; } s_ogxFrame;

/* The part of a frame of fw x fh the TV shows (as ogx_render_present below crops it): an
 * overlay put in a corner of it stays in sight (fps_overlay.c). */
void Ogx_VisibleRect(int fw, int fh, int *x, int *y, int *w, int *h)
{
    extern int _gMatchView240, _gOgxWholePicture;
    extern int Ogx_View240Width(void), Ogx_View240Height(void);
    const int vw = Ogx_View240Width(), vh = Ogx_View240Height();
    *x = *y = 0;
    *w = fw;
    *h = fh;
    if (Ogx_PresentOn() && !(fw == vw && fh == vh) && _gMatchView240 && fh >= vh && !_gOgxWholePicture) {
        *w = fw < vw ? fw : vw;
        *h = vh;
        *x = (fw - *w) / 2;
        *y = (fh - vh) / 2;
    }
}

static void ogx_render_present(SDL_Renderer *r)
{
    SDL_Surface *s;
    if (!Ogx_PresentOn() || !(s = SDL_GetWindowSurface(s_window))) {
        (SDL_RenderPresent)(r);
        return;
    }
    SDL_Surface drawn;
    if (s_ogxFrame.pixels) {
        static int told;
        if ((s->w != s_ogxFrame.w || s->h != s_ogxFrame.h || s->pixels != s_ogxFrame.pixels) && told++ < 20)
            fprintf(stderr, "[ogxbox] present: the window's surface is %dx%d (%s), the frame drawn %dx%d\n",
                    s->w, s->h, s->pixels == s_ogxFrame.pixels ? "the frame's texture" : "other pixels",
                    s_ogxFrame.w, s_ogxFrame.h);
        SDL_memset(&drawn, 0, sizeof drawn);
        drawn.pixels = s_ogxFrame.pixels;
        drawn.w      = s_ogxFrame.w;
        drawn.h      = s_ogxFrame.h;
        drawn.pitch  = s_ogxFrame.pitch;
        s = &drawn;
        s_ogxFrame.pixels = NULL;
    }
    {   /* (SDL batches its drawing until the present: this IS the software rendering) */
        extern void Ogx_PresentNoteFlush(long us);
        const Uint64 t0 = SDL_GetPerformanceCounter();
        SDL_RenderFlush(r);
        Ogx_PresentNoteFlush((long)((SDL_GetPerformanceCounter() - t0) * 1000000 / SDL_GetPerformanceFrequency()));
    }
    /* The Amiga's 336x272 is a 4:3 TV picture; a wider view is wider by as much. The
     * 320x240 match picture (game_loop.c) has square pixels: 4:3 as it is, 2x in 640x480. */
    extern int _gMatchView240;
    extern int Ogx_View240Width(void), Ogx_View240Height(void);
    const int vw = Ogx_View240Width();  /* (320 on 4:3, 426 on 16:9, 480 in 1080i) */
    const int vh = Ogx_View240Height(); /* (240; 270 in 1080i) */
    if (s->w == vw && s->h == vh)       /* (by its size: the flag is down for the last frame) */
        Ogx_Present(s->pixels, s->w, s->h, s->pitch, s->w, s->h);
    else if (_gMatchView240 && s->h >= vh && !({ extern int _gOgxWholePicture; _gOgxWholePicture; })) {
        /* (a recording viewed: the whole picture, below)
         * Everything in the same mode: the menus (336x272 artwork, centred in the picture)
         * as their middle 240 lines (and no wider than the match's picture), whole times
         * as well. The Amiga's menus keep inside it; a few of United's own pages reach
         * their edges. Square pixels. */
        const int cw = s->w < vw ? s->w : vw;
        Ogx_Present((uint8_t *)s->pixels + (size_t)((s->h - vh) / 2) * s->pitch + (size_t)((s->w - cw) / 2) * 4,
                    cw, vh, s->pitch, cw, vh);
    } else
        Ogx_Present(s->pixels, s->w, s->h, s->pitch, 4 * s->w, 3 * PLATFORM_SCREEN_W);
}
#define SDL_RenderPresent(r) ogx_render_present(r)
#endif
/* A small RING of streaming textures. We upload into a DIFFERENT one each frame so
 * we never lock/refill the texture the GPU is still sampling from a recent frame.
 * That per-frame resource contention is what stalls SDL's D3D11 texture-upload
 * path (~45 ms/frame) when the frames are too cheap to hide it (arcade replays);
 * separating the CPU's upload target from the GPU's read target keeps the pipeline
 * flowing. Ring depth 4 stays a frame clear of D3D11's default 3-frame latency
 * queue. Harmless on OpenGL (which never stalled). */
#ifdef SWOS_OGXBOX_BUILD
#define PLATFORM_TEX_RING 1     /* (SDL's software renderer: no GPU to contend with, and 1.5 MB each) */
#else
#define PLATFORM_TEX_RING 4
#endif
/* The streaming texture is TALLER than the screen. Rows [0, _screen_height)
 * are the frame; the rows below are a scratch strip carrying the HUD overlay,
 * so the HUD ships to the GPU inside the SAME upload as the world and is then
 * drawn from the SAME texture. See present_frame_copy: one upload, two draws.
 * Worst case the HUD covers the whole screen (the result/scoreboard overlay),
 * hence a full second screen's worth. */
#define PLATFORM_TEX_H  (PLATFORM_SCREEN_H * 2)
static SDL_Texture  *s_textures[PLATFORM_TEX_RING];  /* RGBA8888 streaming, the widest picture x PLATFORM_TEX_H; used at _screen_width */
static int           s_tex_idx;
/* Cached-RAM staging buffer: ALL per-pixel work (8bpp→RGBA, overlay blend) happens
 * here, then one SDL_UpdateTexture uploads it. Writing/reading SDL_LockTexture's
 * mapped memory directly is ~100× slower on D3D11 (write-combined/uncached), which
 * made the render 43 ms/frame; normal RAM makes it ~sub-ms. Sized _screen_width×272. */
static uint32_t     *s_frame_rgba;

/* ---- HUD layer ------------------------------------------------------------
 * Screen-pinned sprites (the clock, the controlled-player name, team names,
 * score digits, the scoreboard grid) are positioned as `Render_CameraX() + K`
 * so DrawSprites subtracts the camera and they land at a fixed spot. They must
 * NOT ride the sub-pixel scroll shift, or they wobble by up to a source pixel
 * every frame — a tester saw the clock and player name flickering as soon as
 * subpixel_scroll went in.
 *
 * They cannot be compensated at their draw site: sprite coordinates are
 * integers and the shift is a fraction. So they are diverted into their own
 * 8bpp layer (sprites.c routes any sprite with z >= HUD_LAYER_Z_MIN here by
 * pointing _frontbufferBasePtr at it) and presented UNSHIFTED on top of the
 * shifted world.
 *
 * Only the dirty rect is converted and uploaded. The HUD is a small corner
 * block; a full second 336x272 upload every frame is exactly the kind of cost
 * that made the D3D path crawl before the single-bulk-upload rework. */
static int           s_subpixel_scroll = 1;   /* [video] subpixel_scroll — see present_frame_copy */
/* SDL's software renderer draws the pixels on the CPU: no SMOOTH SCROLLING there. The picture
 * shifted by part of a pixel is a clipped, scaled copy, and the HUD -- kept out of the frame so
 * that it stays put -- a second one with alpha, which SDL does a pixel at a time: 2.6 ms of
 * drawing a frame against 1.1 ms without, at 2x in a match (measured 2026-12-07; 9 ms of a
 * 20 ms frame in a larger window on a PC without a graphics card). Without it the HUD is in the
 * frame and the picture one plain copy. The option keeps its value for the other renderers. */
static int           s_sw_draw;               /* the renderer is SDL's software one */
static int           s_subpixel_wanted = 1;   /* the option, whatever the renderer */
static int           s_cut_on;                /* a cutscene is up (Platform_CutsceneShow) */
/* (smooth motion, an experiment: below, before Platform_Present) */
static int           s_smooth_motion;         /* 0 off, 1 the camera alone, 2 the camera and the figures (the atlas) */
static Uint64        s_smooth_frame_perf;     /* when the frame on screen was made (Platform_Present) */
static int           s_smooth_deferred;       /* this frame is shown by the refreshes' loop, not at once */
static double        s_smooth_stood;          /* how long the picture before this one stood (s): this one's way takes as long */
static uint32_t      s_frame_serial;          /* the frames of the game shown (Platform_FrameSerial) */
uint32_t Platform_FrameSerial(void) { return s_frame_serial; }
static int  smooth_motion_on(void);
static int  smooth_motion_shift(float *sx, float *sy);
static int  smooth_motion_sprites(float camX, float camY);
static int  smooth_motion_alpha(double *alpha);
static void sprite_atlas_pair(void);

Uint64 Platform_NowMs(void);           /* defined below; used by the freshness stamp */
static uint8_t      *s_hud_layer;      /* 8bpp, same geometry as the frontbuffer */
static int           s_hud_x0, s_hud_y0, s_hud_x1, s_hud_y1;  /* x1/y1 exclusive */
/* Where this frame's HUD ended up in the texture's scratch strip, and where it
 * belongs on screen. w == 0 means "nothing to draw". Set by compose_hud_strip. */
static int           s_hud_strip_w, s_hud_strip_h, s_hud_dst_x, s_hud_dst_y;
static Uint64        s_hud_stamp;      /* freshness — menus never draw the HUD */

/* NULL when the layer is inactive: with subpixel_scroll off there is no shift
 * to escape, so the HUD stays in the main framebuffer exactly as before. */
uint8_t *Platform_HudLayerBuffer(void)
{
    return s_subpixel_scroll ? s_hud_layer : NULL;
}

/* Called once per frame before the sprites are drawn. Clears only what was
 * dirtied last frame. */
static void sprite_atlas_keep(void);

void Platform_HudLayerReset(void)
{
    static int width;                  /* the picture's width the layer was last drawn at */
    if (!s_hud_layer) return;
    if (width != _screen_width) {
        /* A picture of another width: the rows of the last one lie elsewhere in the buffer, so
         * clearing its dirty rect by this width left pieces of its HUD behind -- text at the left
         * edge of the next match ([video] game_resolution: a 320-wide match, then a 336-wide
         * one). The whole layer, once. */
        SDL_memset(s_hud_layer, 0, (size_t)PITCH_VIEW_MAX_WIDTH * PLATFORM_SCREEN_H);
        width = _screen_width;
    } else if (s_hud_x1 > s_hud_x0 && s_hud_y1 > s_hud_y0) {
        for (int y = s_hud_y0; y < s_hud_y1; y++)
            SDL_memset(s_hud_layer + (size_t)y * _screen_width + s_hud_x0, 0,
                       (size_t)(s_hud_x1 - s_hud_x0));
    }
    s_hud_x0 = s_hud_y0 = 0x7FFF;
    s_hud_x1 = s_hud_y1 = 0;
}

/* Union a drawn sprite into the dirty rect — its EXACT box.
 *
 * DrawSpriteClipped and DrawSprite_entry2 both hand (d1,d2) straight to
 * blitChunkySprite, which uses them as the top-left corner, so no padding is
 * needed. This used to pad by the sprite's size on every side "in case" the
 * coordinates were a hotspot: nine times the area, which for the wide
 * scoreboard-grid sprites (168 px) ballooned the rect to nearly the whole
 * screen and turned the overlay's small sub-rect upload into a near-full-frame
 * one every frame. That is exactly the per-frame GPU cost this layer was
 * designed to avoid. One pixel of slack absorbs any off-by-one in the blit's
 * own clipping. */
void Platform_HudLayerMark(int x, int y, int w, int h)
{
    if (!s_hud_layer || w <= 0 || h <= 0) return;
    int x0 = x - 1, y0 = y - 1, x1 = x + w + 1, y1 = y + h + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > _screen_width) x1 = _screen_width;
    if (y1 > _screen_height) y1 = _screen_height;
    if (x0 < s_hud_x0) s_hud_x0 = x0;
    if (y0 < s_hud_y0) s_hud_y0 = y0;
    if (x1 > s_hud_x1) s_hud_x1 = x1;
    if (y1 > s_hud_y1) s_hud_y1 = y1;
    s_hud_stamp = Platform_NowMs();
}

/* The match is paused: the frame on screen is shown again and again and nothing draws, so
 * both 100 ms freshness rules below would take its HUD (the clock, the team names, the
 * score) and its sub-pixel scroll away a moment after P (report 0043). The pause loop
 * (pauseSpinWaitOneTick) calls this before each present to keep them, as drawn. Menus
 * never pause, so they still decay out there. */
#ifdef SWOS_OGXBOX_BUILD
static void sprite_atlas_keep(void);
static int s_ogx_frame_kept;            /* the next present shows the frame before again (Platform_Present) */
#endif
void Platform_KeepFrameFresh(void)
{
    extern void Render_KeepScrollSubpixel(void);
    if (s_hud_stamp)
        s_hud_stamp = Platform_NowMs();
    sprite_atlas_keep();                /* (smooth motion's figures: the frame's, kept with it) */
    Render_KeepScrollSubpixel();
#ifdef SWOS_OGXBOX_BUILD
    sprite_atlas_keep();                /* (smooth motion: its figures and what is over them, the
                                         *  statistics -- without, gone 100 ms into a pause or BACK) */
    s_ogx_frame_kept = 1;
#endif
    ModHooks_FrameKept();               /* (a mod's drawing that keeps the frame's age) */
}

/* Is there a HUD layer worth presenting this frame? Same 100 ms freshness rule
 * as the scroll residual: menus never draw these sprites, so they decay out
 * instead of leaving a stale clock floating over the frontend. */
/* The match's last frame, held while an online session closes and while it fades out, is not
 * drawn again either, and it stands for seconds: its HUD stays on it. The statistics' text is
 * in this layer when a mod draws their band (statistics.c), and the band is drawn for as long as
 * that frame is shown (mod_display2020.c) -- with the text gone after 100 ms the band was left
 * with the letters cut out of it, the pitch showing through them (issue #40). */
static int hud_layer_pending(void)
{
    extern int32_t GameLoop_LastFrameHeld(void);
    return s_hud_layer && s_subpixel_scroll && s_hud_stamp && !s_cut_on &&
           ((Platform_NowMs() - s_hud_stamp) <= 100 || GameLoop_LastFrameHeld()) &&
           s_hud_x1 > s_hud_x0 && s_hud_y1 > s_hud_y0;
}

#ifdef SWOS_OGXBOX_BUILD
/* (smooth motion's figures, ported from branch vsync-experiment: the atlas the figures of a match
 *  frame are drawn into, on the original Xbox. The rows of the atlas's texture, ogxbox_present.c.) */
enum { OGX_ATLAS_H = 256 };
static int smooth_figures_on(void);
/* Smooth motion: off, the camera alone (1, to compare: SWOS.ini only) or the camera and the
 * figures (2). VIDEO OPTIONS' row switches it; the pad's and the keyboard's switch of the
 * experiment are gone. */
static int s_smooth_motion = 2;   /* ([video] xbox_smooth_motion, VIDEO OPTIONS' SMOOTH MOTION) */
void Platform_SetSmoothMotion(int mode) { s_smooth_motion = mode < 0 ? 0 : mode > 2 ? 2 : mode; }
int Platform_SmoothMotion(void) { return s_smooth_motion; }

/* ---- The sprite atlas: smooth motion's (an experiment; the notes before Platform_Present) ----
 * While smooth motion is on, every figure of the match -- players, the ball and its shadow, the
 * referee, the goals -- is drawn into a cell of this atlas in place of the frame
 * (sprites.c DrawQueuedSprites, as the HUD is into its layer), in the game's order, with its
 * place in the world this frame; where it was the frame before is kept by the sprite. The
 * presenter draws the cells over the frame's picture one by one, each where the figure is at the
 * refresh the picture is for. A row of the atlas is a row of the frame buffer (_screen_width):
 * the blit writes to it as it does to the frame. */
enum { kAtlasSprites = 128 };
static struct {
    uint8_t  *buf;
    int       shelfX, shelfY, shelfH;   /* the next cell: shelves of cells, a pixel apart */
    int       count, prevCount;
    uint32_t  serial;
    Uint64    stamp, prevStamp;         /* when (ms) this frame's figures were drawn, and the last frame's */
    struct {
        const void *id;
        int      cx, cy, w, h;          /* the cell */
        int      x, y;                  /* where its top left was drawn, on the screen */
        int32_t  worldX, worldY;        /* its place in the world, 16.16 */
        int      drawnX, drawnY;        /* ... and that place's whole pixels, which it was drawn at */
        int32_t  prevX, prevY;          /* its place the frame before */
        int      moved;                 /* it was there the frame before */
        int      kind;                  /* a replay's: its image + 1 (Platform_SpriteCellKind), 0 none */
        int      pk;                    /* the last frame's it is paired with (prev[]), -1 none */
        float    fx, fy, vx, vy;        /* a replay's: its place and way smoothed (ogx_figures_prepare) */
    } s[kAtlasSprites];
    struct { const void *id; int32_t x, y; int w, h, kind; float fx, fy, vx, vy; } prev[kAtlasSprites];
    int       paired;                   /* a replay's figures (no id) have been paired with the last frame's */
    int       undoX, undoY, undoH, undoCount;   /* the atlas before the last cell (Platform_SpriteCellUndo) */
} s_atlas;

/* A figure about to be drawn: its cell, as the frame buffer's base to draw it with (the figure's
 * place on the screen, x, y, taken off: the blit then lands in the cell). NULL: no cell -- smooth
 * motion is not showing figures, the figure is off the screen, or there is no room. */
uint8_t *Platform_SpriteCell(const void *id, int x, int y, int w, int h, int32_t worldX, int32_t worldY,
                             int drawnX, int drawnY)
{
    if (!smooth_figures_on() || w <= 0 || h <= 0 || w > _screen_width ||
        s_atlas.count >= kAtlasSprites)
        return NULL;        /* (2: with the figures; 1: the camera alone, to compare) */
    if (x >= _screen_width || y >= _screen_height || x + w <= 0 || y + h <= 0)
        return NULL;
    if (!s_atlas.buf) {
        /* (64 rows to spare past the last: a mod's drawing bigger than its cell lands there, not outside) */
        s_atlas.buf = (uint8_t *)SDL_calloc(1, (size_t)PITCH_VIEW_MAX_WIDTH * (OGX_ATLAS_H + 64));
        if (!s_atlas.buf)
            return NULL;
    }
    s_atlas.undoX = s_atlas.shelfX;
    s_atlas.undoY = s_atlas.shelfY;
    s_atlas.undoH = s_atlas.shelfH;
    s_atlas.undoCount = s_atlas.count;
    if (s_atlas.shelfX + w > _screen_width) {
        s_atlas.shelfY += s_atlas.shelfH + 1;
        s_atlas.shelfX = 0;
        s_atlas.shelfH = 0;
    }
    if (s_atlas.shelfY + h > OGX_ATLAS_H)
        return NULL;
    {
        const int i = s_atlas.count++;
        s_atlas.s[i].id = id;
        s_atlas.s[i].cx = s_atlas.shelfX;
        s_atlas.s[i].cy = s_atlas.shelfY;
        s_atlas.s[i].w = w;
        s_atlas.s[i].h = h;
        s_atlas.s[i].x = x;
        s_atlas.s[i].y = y;
        s_atlas.s[i].worldX = worldX;
        s_atlas.s[i].worldY = worldY;
        s_atlas.s[i].drawnX = drawnX;
        s_atlas.s[i].drawnY = drawnY;
        s_atlas.s[i].moved = 0;
        s_atlas.s[i].kind = 0;
        s_atlas.s[i].pk = -1;
        for (int k = 0; id && k < s_atlas.prevCount; k++)
            if (s_atlas.prev[k].id == id) {
                s_atlas.s[i].pk = k;
                s_atlas.s[i].prevX = s_atlas.prev[k].x;
                s_atlas.s[i].prevY = s_atlas.prev[k].y;
                s_atlas.s[i].moved = 1;
                break;
            }
        s_atlas.shelfX += w + 1;
        if (h > s_atlas.shelfH)
            s_atlas.shelfH = h;
        s_atlas.stamp = Platform_NowMs();
        return s_atlas.buf + ((intptr_t)s_atlas.s[i].cy - y) * (intptr_t)_screen_width + (s_atlas.s[i].cx - x);
    }
}

/* The match's (or a replay's) figures are drawn into cells, not the frame. */
int32_t Platform_SmoothFigures(void)
{
    return smooth_figures_on();
}

/* The cell just given is a replay's figure with this image: the same image is paired first. */
void Platform_SpriteCellKind(int kind)
{
    if (s_atlas.count > 0)
        s_atlas.s[s_atlas.count - 1].kind = kind;
}

/* The cell just given was not drawn into: the atlas as it was before it. */
void Platform_SpriteCellUndo(void)
{
    if (s_atlas.count != s_atlas.undoCount + 1)
        return;
    s_atlas.count = s_atlas.undoCount;
    s_atlas.shelfX = s_atlas.undoX;
    s_atlas.shelfY = s_atlas.undoY;
    s_atlas.shelfH = s_atlas.undoH;
}

/* Once a frame, before its figures are drawn (a match's: DrawSprites; a replay's: DrawReplayFrame):
 * the cells cleared, this frame's figures become the last frame's. */
void Platform_SpriteAtlasReset(void)
{
    if (!s_atlas.buf)
        return;
    if (s_atlas.count) {
        const int rows = s_atlas.shelfY + s_atlas.shelfH;
        SDL_memset(s_atlas.buf, 0, (size_t)(rows < OGX_ATLAS_H ? rows : OGX_ATLAS_H) * (size_t)_screen_width);
        for (int i = 0; i < s_atlas.count; i++) {
            s_atlas.prev[i].id = s_atlas.s[i].id;
            s_atlas.prev[i].x = s_atlas.s[i].worldX;
            s_atlas.prev[i].y = s_atlas.s[i].worldY;
            s_atlas.prev[i].w = s_atlas.s[i].w;
            s_atlas.prev[i].h = s_atlas.s[i].h;
            s_atlas.prev[i].kind = s_atlas.s[i].kind;
            s_atlas.prev[i].fx = s_atlas.s[i].fx; s_atlas.prev[i].fy = s_atlas.s[i].fy;
            s_atlas.prev[i].vx = s_atlas.s[i].vx; s_atlas.prev[i].vy = s_atlas.s[i].vy;
        }
        s_atlas.prevCount = s_atlas.count;
        s_atlas.prevStamp = s_atlas.stamp;
    } else {
        s_atlas.prevCount = 0;
    }
    s_atlas.count = 0;
    s_atlas.paired = 0;
    s_atlas.shelfX = s_atlas.shelfY = s_atlas.shelfH = 0;
    s_atlas.serial++;
}

/* The layer over the figures: what the game draws after them in a frame (the bench, the
 * statistics, a mod's drawing over the match) -- into the frame it would be under the figures, which
 * are drawn over the frame's picture. From Platform_OverLayerBegin to Platform_OverLayerEnd the
 * frame buffer's base is this layer, cleared to kOverKey (an index the game's drawing is not
 * expected to use: the presenter leaves it clear). Only in a frame whose figures went to the atlas. */
enum { kOverKey = 255 };
static uint8_t *s_over;
static uint32_t s_over_serial;          /* the atlas's serial of the frame it was drawn in */
extern volatile uintptr_t _frontbufferBasePtr;

uintptr_t Platform_OverLayerBegin(void)
{
    uintptr_t frame;
    if (!smooth_figures_on() || !s_atlas.count)
        return 0;
    if (!s_over) {
        s_over = (uint8_t *)SDL_malloc((size_t)PITCH_VIEW_MAX_WIDTH * PLATFORM_SCREEN_H);
        if (!s_over)
            return 0;
    }
    SDL_memset(s_over, kOverKey, (size_t)_screen_width * (size_t)_screen_height);
    s_over_serial = s_atlas.serial;
    frame = _frontbufferBasePtr;
    _frontbufferBasePtr = (uintptr_t)s_over;
    return frame;
}

/* The game is drawing into that layer now (sprites.c: a picture standing in the world, the bench's,
 * goes to a cell of the figures' atlas, not into it). */
int32_t Platform_OverLayerActive(void)
{
    return s_over && _frontbufferBasePtr == (uintptr_t)s_over;
}

void Platform_OverLayerEnd(uintptr_t frame)
{
    if (frame)
        _frontbufferBasePtr = frame;
}

/* The layer over the figures, 8 bits, _screen_width a row, kOverKey where nothing is: its address
 * (what the game drew into while it was the frame buffer's base), and whether this present shows it. */
static int sprite_atlas_pending(void);
uintptr_t Platform_OverLayerBuffer(void)
{
    return (uintptr_t)s_over;
}

const uint8_t *Platform_OverLayerShown(void)
{
    return s_over && sprite_atlas_pending() && s_over_serial == s_atlas.serial ? s_over : NULL;
}

/* A replay's figures come without a name: a recording says what was drawn where, not which figure
 * it is. Each is paired with the nearest of the last frame's figures of about its size -- those
 * with its own image before any other -- the closest pairs first, none further than 24 pixels -- as the swos.eu replayer pairs them. Once a
 * frame, before its figures are first shown. */
static void sprite_atlas_pair(void)
{
    static struct { int32_t d; int16_t i, k; } pairs[kAtlasSprites * 8];
    static uint8_t usedPrev[kAtlasSprites];
    int n = 0;
    if (s_atlas.paired)
        return;
    s_atlas.paired = 1;
    for (int i = 0; i < s_atlas.count; i++) {
        if (s_atlas.s[i].id)
            continue;
        for (int k = 0; k < s_atlas.prevCount && n < (int)(sizeof pairs / sizeof pairs[0]); k++) {
            const int32_t dx = (s_atlas.s[i].worldX - s_atlas.prev[k].x) >> 8, dy = (s_atlas.s[i].worldY - s_atlas.prev[k].y) >> 8;
            const int dw = s_atlas.s[i].w - s_atlas.prev[k].w, dh = s_atlas.s[i].h - s_atlas.prev[k].h;
            if (s_atlas.prev[k].id || dw > 8 || dw < -8 || dh > 8 || dh < -8 ||
                dx > 24 * 256 || dx < -24 * 256 || dy > 24 * 256 || dy < -24 * 256)
                continue;
            /* (the same image first: the ball's shadow is a pixel from the ball, and nearer to
             *  where the ball was than the ball is once it has moved -- paired by nearness alone the two
             *  took each other's way, and the shadow slid about under the ball) */
            pairs[n].d = (dx >> 4) * (dx >> 4) + (dy >> 4) * (dy >> 4) +
                         (s_atlas.s[i].kind && s_atlas.s[i].kind == s_atlas.prev[k].kind ? 0 : 1 << 28);
            pairs[n].i = (int16_t)i;
            pairs[n].k = (int16_t)k;
            n++;
        }
    }
    for (int a = 1; a < n; a++) {       /* (the closest first: an insertion sort, a few hundred pairs) */
        const int32_t d = pairs[a].d;
        const int16_t i = pairs[a].i, k = pairs[a].k;
        int b = a - 1;
        for (; b >= 0 && pairs[b].d > d; b--)
            pairs[b + 1] = pairs[b];
        pairs[b + 1].d = d;
        pairs[b + 1].i = i;
        pairs[b + 1].k = k;
    }
    SDL_memset(usedPrev, 0, sizeof usedPrev);
    for (int a = 0; a < n; a++) {
        const int i = pairs[a].i, k = pairs[a].k;
        if (s_atlas.s[i].moved || usedPrev[k])
            continue;
        usedPrev[k] = 1;
        s_atlas.s[i].pk = k;
        s_atlas.s[i].prevX = s_atlas.prev[k].x;
        s_atlas.s[i].prevY = s_atlas.prev[k].y;
        s_atlas.s[i].moved = 1;
    }
}

static void sprite_atlas_keep(void)
{
    if (s_atlas.count && s_atlas.stamp)
        s_atlas.stamp = Platform_NowMs();
}

/* Figures to show: drawn in this frame (100 ms, as the HUD's). */
static int sprite_atlas_pending(void)
{
    /* (the match's last frame, held: its figures stay on it as its HUD does, hud_layer_pending --
     *  they were gone from the pitch after 100 ms. Only from the frame on that was held.) */
    extern int32_t GameLoop_LastFrameHeld(void);
    static int held;
    if (!s_atlas.buf || !s_atlas.count || !s_atlas.stamp || s_cut_on)
        return held = 0;
    if (Platform_NowMs() - s_atlas.stamp <= 100)
        return held = 1;
    return held = held && GameLoop_LastFrameHeld();
}

#else
/* ---- The sprite atlas: smooth motion's (an experiment; the notes before Platform_Present) ----
 * While smooth motion is on, every figure of the match -- players, the ball and its shadow, the
 * referee, the goals -- is drawn into a cell of this atlas in place of the frame
 * (sprites.c DrawQueuedSprites, as the HUD is into its layer), in the game's order, with its
 * place in the world this frame; where it was the frame before is kept by the sprite. The
 * presenter draws the cells over the frame's picture one by one, each where the figure is at the
 * refresh the picture is for. A row of the atlas is a row of the frame buffer (_screen_width):
 * the blit writes to it as it does to the frame. */
enum { kAtlasSprites = 128 };
static struct {
    uint8_t  *buf;
    int       shelfX, shelfY, shelfH;   /* the next cell: shelves of cells, a pixel apart */
    int       count, prevCount;
    uint32_t  serial;
    Uint64    stamp, prevStamp;         /* when (ms) this frame's figures were drawn, and the last frame's */
    struct {
        const void *id;
        int      cx, cy, w, h;          /* the cell */
        int      x, y;                  /* where its top left was drawn, on the screen */
        int32_t  worldX, worldY;        /* its place in the world, 16.16 */
        int      drawnX, drawnY;        /* ... and that place's whole pixels, which it was drawn at */
        int32_t  prevX, prevY;          /* its place the frame before */
        int      moved;                 /* it was there the frame before */
        int      kind;                  /* a replay's: its image + 1 (Platform_SpriteCellKind), 0 none */
    } s[kAtlasSprites];
    struct { const void *id; int32_t x, y; int w, h, kind; } prev[kAtlasSprites];
    int       paired;                   /* a replay's figures (no id) have been paired with the last frame's */
    GpuSprite list[kAtlasSprites];
    int       undoX, undoY, undoH, undoCount;   /* the atlas before the last cell (Platform_SpriteCellUndo) */
} s_atlas;

/* A figure about to be drawn: its cell, as the frame buffer's base to draw it with (the figure's
 * place on the screen, x, y, taken off: the blit then lands in the cell). NULL: no cell -- smooth
 * motion is not showing figures, the figure is off the screen, or there is no room. */
uint8_t *Platform_SpriteCell(const void *id, int x, int y, int w, int h, int32_t worldX, int32_t worldY,
                             int drawnX, int drawnY)
{
    if (!smooth_motion_on() || s_smooth_motion != 2 || w <= 0 || h <= 0 || w > _screen_width ||
        s_atlas.count >= kAtlasSprites)
        return NULL;        /* (2: with the figures; 1: the camera alone, to compare) */
    if (x >= _screen_width || y >= _screen_height || x + w <= 0 || y + h <= 0)
        return NULL;
    if (!s_atlas.buf) {
        /* (64 rows to spare past the last: a mod's drawing bigger than its cell lands there, not outside) */
        s_atlas.buf = (uint8_t *)SDL_calloc(1, (size_t)PITCH_VIEW_MAX_WIDTH * (GPU_SPRITE_ATLAS_H + 64));
        if (!s_atlas.buf)
            return NULL;
    }
    s_atlas.undoX = s_atlas.shelfX;
    s_atlas.undoY = s_atlas.shelfY;
    s_atlas.undoH = s_atlas.shelfH;
    s_atlas.undoCount = s_atlas.count;
    if (s_atlas.shelfX + w > _screen_width) {
        s_atlas.shelfY += s_atlas.shelfH + 1;
        s_atlas.shelfX = 0;
        s_atlas.shelfH = 0;
    }
    if (s_atlas.shelfY + h > GPU_SPRITE_ATLAS_H)
        return NULL;
    {
        const int i = s_atlas.count++;
        s_atlas.s[i].id = id;
        s_atlas.s[i].cx = s_atlas.shelfX;
        s_atlas.s[i].cy = s_atlas.shelfY;
        s_atlas.s[i].w = w;
        s_atlas.s[i].h = h;
        s_atlas.s[i].x = x;
        s_atlas.s[i].y = y;
        s_atlas.s[i].worldX = worldX;
        s_atlas.s[i].worldY = worldY;
        s_atlas.s[i].drawnX = drawnX;
        s_atlas.s[i].drawnY = drawnY;
        s_atlas.s[i].moved = 0;
        s_atlas.s[i].kind = 0;
        for (int k = 0; id && k < s_atlas.prevCount; k++)
            if (s_atlas.prev[k].id == id) {
                s_atlas.s[i].prevX = s_atlas.prev[k].x;
                s_atlas.s[i].prevY = s_atlas.prev[k].y;
                s_atlas.s[i].moved = 1;
                break;
            }
        s_atlas.shelfX += w + 1;
        if (h > s_atlas.shelfH)
            s_atlas.shelfH = h;
        s_atlas.stamp = Platform_NowMs();
        return s_atlas.buf + ((intptr_t)s_atlas.s[i].cy - y) * (intptr_t)_screen_width + (s_atlas.s[i].cx - x);
    }
}

/* The match's (or a replay's) figures are drawn into cells, not the frame. */
int32_t Platform_SmoothFigures(void)
{
    return smooth_motion_on() && s_smooth_motion == 2;
}

/* The cell just given is a replay's figure with this image: the same image is paired first. */
void Platform_SpriteCellKind(int kind)
{
    if (s_atlas.count > 0)
        s_atlas.s[s_atlas.count - 1].kind = kind;
}

/* The cell just given was not drawn into: the atlas as it was before it. */
void Platform_SpriteCellUndo(void)
{
    if (s_atlas.count != s_atlas.undoCount + 1)
        return;
    s_atlas.count = s_atlas.undoCount;
    s_atlas.shelfX = s_atlas.undoX;
    s_atlas.shelfY = s_atlas.undoY;
    s_atlas.shelfH = s_atlas.undoH;
}

/* Once a frame, before its figures are drawn (a match's: DrawSprites; a replay's: DrawReplayFrame):
 * the cells cleared, this frame's figures become the last frame's. */
void Platform_SpriteAtlasReset(void)
{
    if (!s_atlas.buf)
        return;
    if (s_atlas.count) {
        const int rows = s_atlas.shelfY + s_atlas.shelfH;
        SDL_memset(s_atlas.buf, 0, (size_t)(rows < GPU_SPRITE_ATLAS_H ? rows : GPU_SPRITE_ATLAS_H) * (size_t)_screen_width);
        for (int i = 0; i < s_atlas.count; i++) {
            s_atlas.prev[i].id = s_atlas.s[i].id;
            s_atlas.prev[i].x = s_atlas.s[i].worldX;
            s_atlas.prev[i].y = s_atlas.s[i].worldY;
            s_atlas.prev[i].w = s_atlas.s[i].w;
            s_atlas.prev[i].h = s_atlas.s[i].h;
            s_atlas.prev[i].kind = s_atlas.s[i].kind;
        }
        s_atlas.prevCount = s_atlas.count;
        s_atlas.prevStamp = s_atlas.stamp;
    } else {
        s_atlas.prevCount = 0;
    }
    s_atlas.count = 0;
    s_atlas.paired = 0;
    s_atlas.shelfX = s_atlas.shelfY = s_atlas.shelfH = 0;
    s_atlas.serial++;
}

/* The layer over the figures: what the game draws after them in a frame (the bench, the
 * statistics, a mod's drawing over the match) -- into the frame it would be under the figures, which
 * are drawn over the frame's picture. From Platform_OverLayerBegin to Platform_OverLayerEnd the
 * frame buffer's base is this layer, cleared to kOverKey (an index the game's drawing is not
 * expected to use: the presenter leaves it clear). Only in a frame whose figures went to the atlas. */
enum { kOverKey = 255 };
static uint8_t *s_over;
static uint32_t s_over_serial;          /* the atlas's serial of the frame it was drawn in */
extern volatile uintptr_t _frontbufferBasePtr;

uintptr_t Platform_OverLayerBegin(void)
{
    uintptr_t frame;
    if (!smooth_motion_on() || s_smooth_motion != 2 || !s_atlas.count)
        return 0;
    if (!s_over) {
        s_over = (uint8_t *)SDL_malloc((size_t)PITCH_VIEW_MAX_WIDTH * PLATFORM_SCREEN_H);
        if (!s_over)
            return 0;
    }
    SDL_memset(s_over, kOverKey, (size_t)_screen_width * (size_t)_screen_height);
    s_over_serial = s_atlas.serial;
    frame = _frontbufferBasePtr;
    _frontbufferBasePtr = (uintptr_t)s_over;
    return frame;
}

/* The game is drawing into that layer now (sprites.c: a picture standing in the world goes to a
 * cell of the figures' atlas, not into it). */
int32_t Platform_OverLayerActive(void)
{
    return s_over && _frontbufferBasePtr == (uintptr_t)s_over;
}

void Platform_OverLayerEnd(uintptr_t frame)
{
    if (frame)
        _frontbufferBasePtr = frame;
}

/* The layer over the figures, 8 bits, _screen_width a row, kOverKey where nothing is: its address
 * (what the game drew into while it was the frame buffer's base), and whether this present shows
 * it -- as on the Xbox (branch ogxbox), for what looks for its own drawing there: the statistics'
 * text, display2020's band behind it. */
static int sprite_atlas_pending(void);
uintptr_t Platform_OverLayerBuffer(void)
{
    return (uintptr_t)s_over;
}

const uint8_t *Platform_OverLayerShown(void)
{
    return s_over && smooth_motion_on() && sprite_atlas_pending() && s_over_serial == s_atlas.serial ? s_over : NULL;
}

/* (The Xbox's HUD layer for overlays with alpha, and its pinned rectangles: not here -- an overlay
 *  goes over the presented picture, which is where it stays.) */
uint32_t *Platform_OverlayLayer(int *pitch_px) { (void)pitch_px; return NULL; }
void Platform_LayerRect(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }

/* A replay's figures come without a name: a recording says what was drawn where, not which figure
 * it is. Each is paired with the nearest of the last frame's figures of about its size -- those
 * with its own image before any other -- the closest pairs first, none further than 24 pixels -- as the swos.eu replayer pairs them. Once a
 * frame, before its figures are first shown. */
static void sprite_atlas_pair(void)
{
    static struct { int32_t d; int16_t i, k; } pairs[kAtlasSprites * 8];
    static uint8_t usedPrev[kAtlasSprites];
    int n = 0;
    if (s_atlas.paired)
        return;
    s_atlas.paired = 1;
    for (int i = 0; i < s_atlas.count; i++) {
        if (s_atlas.s[i].id)
            continue;
        for (int k = 0; k < s_atlas.prevCount && n < (int)(sizeof pairs / sizeof pairs[0]); k++) {
            const int32_t dx = (s_atlas.s[i].worldX - s_atlas.prev[k].x) >> 8, dy = (s_atlas.s[i].worldY - s_atlas.prev[k].y) >> 8;
            const int dw = s_atlas.s[i].w - s_atlas.prev[k].w, dh = s_atlas.s[i].h - s_atlas.prev[k].h;
            if (s_atlas.prev[k].id || dw > 8 || dw < -8 || dh > 8 || dh < -8 ||
                dx > 24 * 256 || dx < -24 * 256 || dy > 24 * 256 || dy < -24 * 256)
                continue;
            /* (the same image first: the ball's shadow is a pixel from the ball, and nearer to
             *  where the ball was than the ball is once it has moved -- paired by nearness alone the two
             *  took each other's way, and the shadow slid about under the ball) */
            pairs[n].d = (dx >> 4) * (dx >> 4) + (dy >> 4) * (dy >> 4) +
                         (s_atlas.s[i].kind && s_atlas.s[i].kind == s_atlas.prev[k].kind ? 0 : 1 << 28);
            pairs[n].i = (int16_t)i;
            pairs[n].k = (int16_t)k;
            n++;
        }
    }
    for (int a = 1; a < n; a++) {       /* (the closest first: an insertion sort, a few hundred pairs) */
        const int32_t d = pairs[a].d;
        const int16_t i = pairs[a].i, k = pairs[a].k;
        int b = a - 1;
        for (; b >= 0 && pairs[b].d > d; b--)
            pairs[b + 1] = pairs[b];
        pairs[b + 1].d = d;
        pairs[b + 1].i = i;
        pairs[b + 1].k = k;
    }
    SDL_memset(usedPrev, 0, sizeof usedPrev);
    for (int a = 0; a < n; a++) {
        const int i = pairs[a].i, k = pairs[a].k;
        if (s_atlas.s[i].moved || usedPrev[k])
            continue;
        usedPrev[k] = 1;
        s_atlas.s[i].prevX = s_atlas.prev[k].x;
        s_atlas.s[i].prevY = s_atlas.prev[k].y;
        s_atlas.s[i].moved = 1;
    }
}

static void sprite_atlas_keep(void)
{
    if (s_atlas.count && s_atlas.stamp)
        s_atlas.stamp = Platform_NowMs();
}

/* Figures to show: drawn in this frame (100 ms, as the HUD's). */
static int sprite_atlas_pending(void)
{
    return s_atlas.buf && s_atlas.count && s_atlas.stamp && !s_cut_on && Platform_NowMs() - s_atlas.stamp <= 100;
}

#endif
/* ---- Two-pass scaling -----------------------------------------------------
 * A fullscreen scale is almost never a whole number: 1080/272 = 3.97, so a
 * plain nearest copy gives some source pixels 4 output pixels and their
 * neighbours 3. That unevenness is what a tester sees as wobbly text, shirt
 * numbers and clock digits, and it has been there since the first commit --
 * SDL_RenderSetLogicalSize's scaling policy has never changed.
 *
 * The error is one SOURCE pixel wide, so the fix is to make the source denser
 * before the fractional part of the scale happens:
 *
 *   pass 1  frame -> s_scale_target at a WHOLE number N, NEAREST.  Every source
 *           pixel becomes an exact NxN block, so this pass adds no error.
 *   pass 2  s_scale_target -> the screen, LINEAR.  The leftover fraction
 *           (e.g. 3.97/4 = 0.99) is resampled from an already N-times-dense
 *           image, so the residual is a fraction of a source pixel instead of
 *           a whole one.
 *
 * swos-2020 does the same thing (src/video/render.cpp: the streaming texture is
 * created at kVgaWidth * getFilterScalerSize(), and getScreenEnhancment() flips
 * SDL_HINT_RENDER_SCALE_QUALITY to "best") -- but it runs the pre-scale on the
 * CPU into a streaming texture, which multiplies the per-frame UPLOAD by N².
 * That is the regression 3b1c76f just removed, so ours is a render target: the
 * upload is untouched and pass 1 is one GPU blit.
 *
 * No bars, no cropped rows, and it costs nothing at a whole-number scale --
 * scale_pass_factor() returns 0 there and the old single copy runs unchanged,
 * which is every windowed scale. */
static int           s_scaling_smooth = 1;  /* [video] scaling = smooth | sharp */
static int           s_gpu;                 /* the GPU presenter is up: no SDL renderer (gpu_present.c) */
static SDL_Texture  *s_scale_target;        /* NULL until a fractional scale needs it */
static int           s_scale_n;             /* the N s_scale_target was built at */
static int           s_scale_targets_ok = 1;/* cleared if the backend can't render to a texture */
static int           s_scale_logged;        /* log the chosen factor once, for triage */
static SDL_Color     s_palette[256];
static SDL_mutex    *s_render_mtx;       /* serializes Platform_RenderFrame calls */

static Uint64        s_perf_freq;
static Uint64        s_next_frame_perf;  /* high-res counter for 50 Hz pacing */
/* How many frames late the limiter will still catch up on, by running frames back to
 * back, before it drops the rest: one -- a burst of frames after a hitch only looks
 * worse. (A live match caught up on its whole prediction window, the host's CATCH UP
 * switch, fd911618; removed 2026-10-30: it caused netplay problems.) */
static const int     s_catchup_frames = 1;
static int           s_display_index = -1;    /* the display the window is on (check_display) */
static int           s_display_hz;       /* monitor refresh, 0 = unknown. See the pacing note in Platform_VBlank. */
int Platform_DisplayHz(void) { return s_display_hz; }   /* (the monitor's refresh, 0 unknown) */
static double        k_frame_secs = 1.0 / 50.0;  /* refreshed per frame from the
                                                  * active game style (DOS 70 / Amiga 50) */
/* `s_last_main_render_ms` is the SDL_GetTicks() value of the last
 * render driven by Platform_VBlank (main/game thread). The SDL timer
 * callback uses this to skip its own render when the main thread is
 * already presenting complete frames — if the timer renders while the
 * main thread is mid-draw (between DrawChunkyPitch and DrawSprites),
 * the partial frontbuffer gets presented and sprites flicker in/out
 * underneath the freshly-redrawn pitch. The timer is only the primary
 * renderer during loader/intro code that spins on currentGameTick
 * without calling WaitForVSync. */
static volatile Uint32 s_last_main_render_ms;

/* Screenshot triggers:
 *   - F12 or Shift+F12 — set s_screenshot_key from
 *     pump_events_any_thread on KEYDOWN: the window's finished picture
 *     (capture_presented_frame). Where that cannot be read — s_screenshot_request 2: the
 *     game's own pixels, the menu's pictures put in. Both written to the
 *     player's folder, screenshots/,
 *     named by date and time (2026-12-07: it was the frame alone, into the
 *     working directory as swos_shotNNN.png, and F9 / F11 took one too).
 *   - Env var SWOS_SCREENSHOT_INTERVAL=N — write every Nth rendered frame
 *     to swos_shotNNN.png, capped at 200 files. Useful when no hotkey
 *     reaches the app (in-match focus, screen recorder grabbing all
 *     function keys, headless test runs).
 * In all cases the request is processed inside Platform_RenderFrame while
 * the render mutex is held, so the captured ARGB buffer is consistent. */
static volatile int s_screenshot_request;
/* The player's screenshot keys (F12, Shift+F12; F9 is the match's spinning big S):
 * the window's finished picture (capture_presented_frame), menu pictures drawn over the frame
 * included -- the frame alone had no main-menu logo (Playa, 2026-12-07). s_screenshot_request
 * stays the frame's: the career autopilot's test shots (1), and the player's (2) where the
 * window's picture could not be read. */
static volatile int s_screenshot_key;

/* A screenshot at the next full render, as F12 takes one (the career autopilot's test
 * switch SWOS_GOLDEN_SHOT_COMP, career_autopilot.c). */
void Platform_RequestScreenshot(void)
{
    s_screenshot_request = 1;
}
static int          s_screenshot_index;
static int          s_screenshot_interval;   /* 0 = disabled, N>0 = every N frames */
static int          s_present_capture;       /* 0 = disabled, N>0 = every N frames (see capture_presented_frame) */
static int          s_present_capture_from;  /* ... starting at this presented frame */
static int          s_present_stats;         /* SWOS_PRESENT_STATS=1 — report the present path's own cost */
static Uint64       s_present_ticks;
static int          s_present_frames;
static int          s_screenshot_auto_count; /* number written by interval mode */

/* Arcade coin/service input (MAME keys 5/6/F2). Edge-counted in the event pump,
 * drained by Platform_ArcadeInput. Only consumed when _gArcadeMode is set. */
static volatile int s_arcade_coin1;
static volatile int s_arcade_coin2;
static volatile int s_arcade_service;
static volatile int s_arcade_start1;   /* P1 start button */
static volatile int s_arcade_start2;   /* P2 start button */

/* Resolved cabinet key bindings — set from opts at Platform_Init via
 * SDL_GetKeyFromName; defaults are the MAME layout (5/6 coin, 1/2 start, F2 svc). */
static SDL_Keycode s_arcade_key_p1_credit = SDLK_5;
static SDL_Keycode s_arcade_key_p2_credit = SDLK_6;
static SDL_Keycode s_arcade_key_p1_start  = SDLK_1;
static SDL_Keycode s_arcade_key_p2_start  = SDLK_2;
static SDL_Keycode s_arcade_key_service   = SDLK_F2;

static void arcade_resolve_key(SDL_Keycode *dst, const char *name)
{
    if (name && name[0]) {
        SDL_Keycode k = SDL_GetKeyFromName(name);
        if (k != SDLK_UNKNOWN) *dst = k;
    }
}

void Platform_ArcadeInput(int *coin1, int *coin2, int *service,
                          int *start1, int *start2)
{
    if (coin1)   { *coin1   = s_arcade_coin1;   s_arcade_coin1   = 0; }
    if (coin2)   { *coin2   = s_arcade_coin2;   s_arcade_coin2   = 0; }
    if (service) { *service = s_arcade_service; s_arcade_service = 0; }
    if (start1)  { *start1  = s_arcade_start1;  s_arcade_start1  = 0; }
    if (start2)  { *start2  = s_arcade_start2;  s_arcade_start2  = 0; }
}

/* DEBUG: F10 key for the arcade — returns 1 once per press (edge-triggered). Polled
 * from Arcade_MatchTick (in-match: jump to the name-entry flow) and from
 * Arcade_DrawAttractOverlay (attract: step the screen cycler). The keyboard state is
 * refreshed by the event pump in Platform_VBlank. SDL-only. */
int Platform_ArcadeDebugWin(void)
{
    static int prev = 0;
    const Uint8 *ks = SDL_GetKeyboardState(NULL);
    int now  = ks ? ks[SDL_SCANCODE_F10] : 0;
    int edge = now && !prev;
    prev = now;
    return edge;
}

/* Load an indexed (8bpp paletted) BMP — the arcade FLAGS, WINNERS and SVCFONT sheets.
 * Copies up to out_cap index bytes into out8 (row-packed at width *outW) and the
 * 256-entry palette as ARGB8888 into outPal. Returns 0 on success. SDL-only. */
int Platform_LoadIndexedBMP(const char *path, uint8_t *out8, int out_cap,
                            uint32_t *outPal, int *outW, int *outH)
{
    SDL_Surface *s = SDL_LoadBMP(path);
    if (!s) { fprintf(stderr, "[arcade] SDL_LoadBMP(%s): %s\n", path, SDL_GetError()); return 1; }

    int rc = 1;
    if (s->format->BytesPerPixel == 1 && s->format->palette &&
        s->w * s->h <= out_cap) {
        for (int y = 0; y < s->h; y++)
            memcpy(out8 + (size_t)y * s->w,
                   (const uint8_t *)s->pixels + (size_t)y * s->pitch, s->w);
        int n = s->format->palette->ncolors;
        for (int i = 0; i < 256; i++) {
            if (i < n) {
                SDL_Color c = s->format->palette->colors[i];
                outPal[i] = ((uint32_t)0xFFu << 24) | ((uint32_t)c.r << 16) |
                            ((uint32_t)c.g << 8) | (uint32_t)c.b;
            } else {
                outPal[i] = 0xFF000000u;
            }
        }
        if (outW) *outW = s->w;
        if (outH) *outH = s->h;
        rc = 0;
    } else {
        fprintf(stderr, "[arcade] %s not an indexed BMP that fits (bpp=%d %dx%d)\n",
                path, s->format->BytesPerPixel, s->w, s->h);
    }
    SDL_FreeSurface(s);
    return rc;
}

/* Headless smoke-test: dump every Nth converted frame to /tmp as a PPM. */
static int           s_dump_frames;
static int           s_frame_count;

/* Renderer mode chosen at Platform_Init. The SDL_AddTimer worker only
 * issues a fallback Platform_RenderFrame when the renderer is software —
 * hardware (D3D / GL / Metal) contexts are thread-bound. */
static int           s_renderer_is_hw;
static int           s_vsync_enabled;
static int           s_vsync_asked;           /* the GPU presenter was asked for vsync at its start */
/* SWOS_FRAME_SKIP=1: for a screen that holds every present to its own refresh, whatever
 * vsync says (the PortMaster handhelds' 60 Hz panels). DOS gameplay paces at 70 Hz, so
 * there the presents held the whole game to 60 and it played 14% slow. A frame that
 * starts past its deadline runs in full and only isn't shown, so the match keeps its
 * rate, never two in a row. Nothing here touches the simulation.
 * On by itself where vsync is on and the game paces faster than the monitor refreshes (DOS
 * gameplay's 70 on a 60 Hz screen: frame_skip_on) with a presenter whose present waits for a
 * refresh (OpenGL, Metal, SDL's renderer): the same 14% there. Direct3D 11's does not wait. */
static int           s_frame_skip;       /* SWOS_FRAME_SKIP */
static int           s_frame_skip_now;   /* this frame is not shown */
static int           s_frames_skipped;   /* for SWOS_PRESENT_STATS */

/* Harness TURBO (env SWOS_HARNESS_TURBO, read once in Platform_Init): when
 * set, the inferior runs frames CPU-bound instead of paced to a 50 Hz wall
 * clock. The gdb test harness drives the game frame-by-frame via `continue`,
 * so per-frame real-time waits are pure overhead — and under WSL2/gdb the
 * timer thread starves, ballooning those waits from tens-of-ms to 10–120 s
 * per cont (driver then over-runs its timeout and false-reports "stuck").
 * Turbo removes every wall-clock wait (Platform_VBlank pacing, the
 * RunInt3HandlerThrottled throttle, the 20 ms timer interval) so a cont is
 * bound by CPU work, not by a clock the scheduler stretches. No effect on
 * normal play (default off). SDL-only file; nothing to back-port to Amiga. */
static int           s_harness_turbo;

/* Set once the rollback rig's match starts (Platform_QuiesceTimerThread): the timer
 * worker stops running the ISR, the audio tick and the fallback render, so every write
 * to game memory comes from the game loop, once per frame (docs/ROLLBACK.md). */
static volatile int  s_timer_quiesced;

/* ---- VBlank tick driver ------------------------------------------- *
 * The Amiga VBlank ISR (Int3TimerHandler) was responsible for bumping
 * `currentGameTick` once per frame. The game polls that counter in
 * busy-wait loops (delay_ticks, asset-retry loops, ...). Since we do
 * not run the ISR on SDL, those busy-waits would spin forever.
 *
 * We register an SDL_AddTimer callback that ticks the counter at 50 Hz,
 * matching the PAL VBlank rate SWOS was designed for. The timer runs
 * on SDL's own thread, so the busy-wait loops in the game code see
 * the value change. */
extern volatile uint16_t _currentGameTick;
extern void _Int3TimerHandler(void);   /* the real Amiga VBlank ISR body */

static void pump_quit_only(void);      /* defined below; used by tick_timer_cb */
static void render_frame_impl(int pump_full);   /* below; pump_full=0 on the SDL timer thread */
static void render_frame_body(int pump_full);
#ifndef SWOS_OGXBOX_BUILD
/* The frame's own pixels (ARGB, opaque) before SDL's software renderer takes them, while the
 * mods' frameInPlace and the menu's pictures run (ModHooks_FrameInPlace): what they would have
 * SDL draw over the picture -- a screen-wide layer with alpha, pictures as triangles, each a
 * pixel at a time there: 5.1 and 2.5 ms of the main menu's frame, 2026-12-07 -- written straight
 * into it. NULL at any other time and with any other renderer. (The original Xbox has its own.) */
static uint32_t *s_directFrame;
static int       s_directPitch;
uint32_t *Platform_DirectFrame(int *pitch_px)
{
    if (pitch_px)
        *pitch_px = s_directPitch;
    return s_directFrame;
}
#endif
#if SDL_VERSION_ATLEAST(2, 0, 10)
static void perf_flush_drawing(void) { if (s_renderer) SDL_RenderFlush(s_renderer); }
#endif

static SDL_TimerID s_tick_timer;
static SDL_mutex  *s_isr_mtx;          /* serialises _Int3TimerHandler */
static Uint32      s_last_isr_ms;      /* last ISR fire time, for throttle */

/* Active host pacing rate (Hz). Normally the gameplay-mode target
 * (DosGameplay_TargetFps: 70 DOS / 50 Amiga). BUT while a LOADED replay is
 * playing (_playHighlightFlag), pace at the replay's OWN recorded framerate
 * (_replayPlaybackFps) so a DOS RPL always plays at 70 Hz and a native Amiga
 * .HIL at 50 Hz, independent of the current gameplay setting. The in-match
 * instant replay (PlayInstantReplayLoop) does NOT set _playHighlightFlag, so it
 * correctly stays on the gameplay rate — it was recorded at that rate. Every
 * per-frame pacing site below reads this so the main frame clock, the worker
 * tick, and the ISR throttle all agree during replay playback. */
static int Platform_ActivePacingFps(void)
{
    extern volatile uint16_t _playHighlightFlag;
    extern int _replayPlaybackFps;
    if (_playHighlightFlag != 0 && _replayPlaybackFps > 0)
        return _replayPlaybackFps;
    /* The menus at 60 whatever the style: their cursor's blinking, fades and holds count
     * frames, so one rate for all of them (with the style's they went 1.4x as fast in DOS's
     * 70); 60 the screens' own rate, every refresh a menu frame (the Amiga's 50 until
     * 2026-12-05). The style's rate from kick-off (the match loop) to the final whistle. */
    {
        extern int32_t GameLoop_MatchRunning(void);
        if (!GameLoop_MatchRunning())
            return 60;
    }
    return DosGameplay_TargetFps();
}

/* Frames that start late are not shown (s_frame_skip's note): asked for, or vsync holding a
 * game that paces faster than the monitor. Read live -- the gameplay style and a replay's own
 * rate change the pace. */
static int frame_skip_on(void)
{
    int waits = s_vsync_enabled;        /* (the present waits for a refresh) */
#if defined(GPU_NATIVE) && defined(SOKOL_D3D11)
    if (s_gpu)
        waits = 0;                      /* (Direct3D 11's never does: src/sokol_impl_d3d11.c's head) */
#endif
    return s_frame_skip ||
           (waits && s_display_hz > 0 && Platform_ActivePacingFps() > s_display_hz);
}

/* Run the Amiga Level-3 VBlank ISR body, throttled to ~50 Hz max and
 * guarded by a mutex so callers from different threads serialise. The
 * Amiga IRQ was hardware-preemptive at 50 Hz; on SDL we approximate that
 * by calling this from BOTH the SDL_Timer worker thread (every 20 ms by
 * default) AND from Platform_VBlank on the main thread (so any
 * WaitForVSync also drives the ISR). Whichever thread fires first wins
 * for that 20 ms window; the other call returns immediately via the
 * throttle. This guarantees fade ticks, currentGameTick, and audio
 * housekeeping make progress even when one thread is starved (most
 * commonly the SDL_Timer thread on WSL2, where main-thread spin loops
 * can monopolise CPU). */
void RunInt3HandlerThrottled(void)
{
    /* Turbo collapses the 18 ms throttle to 0 so currentGameTick advances on
     * every call — tick-counting waits (fades, holds, the loader-intro
     * timeout) drain at CPU speed and stop depending on the starved timer
     * thread. The loop that calls this exits as soon as the tick advances, so
     * it runs once or twice, not unbounded. */
    /* Throttle just under one frame interval: 18 ms @ 50 Hz, ~12 ms @ 70 Hz (DOS
     * or a 70 Hz replay). */
    const Uint32 thr = s_harness_turbo ? 0u : (Uint32)(1000 / Platform_ActivePacingFps() - 2);
    Uint32 now = SDL_GetTicks();
    /* Cheap pre-check before the lock — most calls will be too soon. */
    if (now - s_last_isr_ms < thr) return;
    if (!s_isr_mtx) return;            /* not initialised yet */
    if (SDL_TryLockMutex(s_isr_mtx) != 0) return;  /* other thread already in */
    /* Re-check after lock acquired (the other thread may have just run it). */
    now = SDL_GetTicks();
    if (now - s_last_isr_ms >= thr) {
        s_last_isr_ms = now;
        _Int3TimerHandler();
    }
    SDL_UnlockMutex(s_isr_mtx);
}

void Platform_QuiesceTimerThread(void)
{
    s_timer_quiesced = 1;
    /* Wait out a callback that was already running: the ISR holds s_isr_mtx, the
     * rest of the callback is bounded well inside the delay. */
    if (s_isr_mtx) {
        SDL_LockMutex(s_isr_mtx);
        SDL_UnlockMutex(s_isr_mtx);
    }
    SDL_Delay(100);
}

#ifdef __amigaos4__
/* atexit: the timer callback first (it calls AudioSDL_Tick), then the audio pump thread and device.
 * Both are safe to run again from Platform_Shutdown. */
static void os4_stop_threads(void)
{
    Platform_QuiesceTimerThread();
    AudioSDL_Shutdown();
}
#endif

/* A live netplay match hands the machine back to the menus when it ends
 * (src/netplay_match.c, liveEnd): the ISR, the audio tick and the fallback render go
 * back to the timer worker. The rollback rig and the corpus runs never call it. */
void Platform_ResumeTimerThread(void)
{
    s_timer_quiesced = 0;
}

#ifdef SWOS_OGXBOX_BUILD
extern volatile const char *g_ogxGameStage, *g_ogxTimerStage;   /* (the watchdog's report: platform_ogxbox.c) */
#define OGX_TSTAGE(s) (g_ogxTimerStage = (s))
#define OGX_GSTAGE(s) (g_ogxGameStage = (s), Perf_Mark(s))
#else
#define OGX_TSTAGE(s) ((void)0)
#define OGX_GSTAGE(s) ((void)0)
#endif
static Uint32 SDLCALL tick_timer_cb(Uint32 interval, void *param)
{
    (void)param;
    if (s_timer_quiesced)
        return interval;
    /* The original Amiga Int3 (Level-3 VBlank) ISR did all per-frame
     * housekeeping: bump currentGameTick / currentTick, run fade ticks,
     * pump audio, do buffer swap if waitingInterrupt was set, etc.
     * On the SDL host we run it from the SDL_Timer thread at 50 Hz, with
     * Platform_VBlank on the main thread also driving it as a fallback
     * for when the timer thread gets starved (common on WSL2). */
    OGX_TSTAGE("timer: the Int3 handler");
    RunInt3HandlerThrottled();
    OGX_TSTAGE("timer: the sound");

    /* Pump audio production from the worker thread regardless of
     * renderer mode. With --vsync=on the main thread can occasionally
     * spend longer than one game frame inside SDL_RenderPresent (the
     * irreducible 50→60 pulldown jitter on a 60 Hz monitor); without an
     * independent producer the audio queue would drain during those
     * long presents and you'd hear short pauses in the music. The
     * queue-fill check inside AudioSDL_Tick is mutex-guarded so
     * main + worker calling it concurrently doesn't double-advance the
     * RJP1 song state. */
    AudioSDL_Tick();

    /* The loader-intro path waits on `currentGameTick` rather than
     * `WaitForVSync`, so the main thread never reaches our render
     * hook. Drive a render directly from the timer thread only when
     * the main thread hasn't rendered recently — otherwise we race
     * the main thread's pitch/sprite draw and present a torn frame
     * (you see pitch tiles mid-update stomping over sprites).
     *
     * Regardless of whether we render, *always* pump SDL events here:
     * otherwise SDL_QUIT from the window's X button sits in the queue
     * until main happens to call Platform_RenderFrame again, which can
     * take many frames if main is mid-draw or blocked. Decoupling the
     * pump from the render means the X button responds within 20 ms. */
    Uint32 now_ms = SDL_GetTicks();
    Uint32 since  = now_ms - s_last_main_render_ms;
    /* Only software renderers tolerate render calls from this worker
     * thread. Hardware (D3D / OpenGL / Metal) contexts are bound to the
     * creating thread and silently drop or corrupt cross-thread calls;
     * for hardware mode the loader-intro path is the cost — the screen
     * may briefly look frozen during big asset decompresses, but that
     * is purely cosmetic. */
#ifdef SWOS_OGXBOX_BUILD
    /* Original Xbox: one 733 MHz core, where a menu frame takes the main thread 40-90 ms
     * (a tester's log: 10-40 stand-in frames a second in the menus) -- each one a frame
     * half drawn, which flickered, and each one CPU the main thread then lacked. Stand in
     * only when the main thread is really away: the loader's waits are 400 ms and more. */
    const Uint32 stand_in_ms = 300;
#else
    const Uint32 stand_in_ms = 60;
#endif
    if (!s_renderer_is_hw &&
        (s_last_main_render_ms == 0 || since > stand_in_ms)) {
        /* Worker-thread render: pump_full=0 — do NOT call SDL_PollEvent/SDL_PumpEvents here.
         * Those pull from the OS window message queue and are main-thread-only on Windows;
         * doing them from this worker deadlocks the main thread. QUIT/WINDOW are drained via
         * pump_quit_only (SDL_PeepEvents, thread-safe) inside render_frame_impl. */
        OGX_TSTAGE("timer: a stand-in frame");
        render_frame_impl(0);
    } else {
        OGX_TSTAGE("timer: the quit events");
        pump_quit_only();
    }
    OGX_TSTAGE("timer: done");

    /* Turbo: fire as fast as SDL allows (1 ms) so the loader-intro path — a
     * pure spin on currentGameTick that never calls Platform_VBlank, advanced
     * ONLY from this thread — drains in a fraction of a second instead of
     * ~1–2 min. With the RunInt3HandlerThrottled throttle also at 0, every
     * fire advances the tick. */
    /* Re-arm at the active rate so a DOS-gameplay toggle — or a loaded replay's
     * own framerate — re-paces the worker tick: 1000/70 ≈ 14 ms (DOS / 70 Hz
     * replay) or 1000/50 = 20 ms (Amiga). */
    (void)interval;
    return s_harness_turbo ? (Uint32)1 : (Uint32)(1000 / Platform_ActivePacingFps());
}

extern void Platform_RewireCustom(void);
extern void Platform_PreArmIsrGlobals(void);

/* ---- Lifecycle ----------------------------------------------------- */
/* Persisted across the run so Alt+Enter / +/- keys can read them. */
static int                    s_win_scale_current = 1;   /* 1..kWinScaleMax: what the window is */
static int                    s_win_scale_auto;          /* WINDOW SCALE AUTO: s_win_scale_current follows the monitor */
enum { kWinScaleMax = 8 };
/* The client area [video] resolution=WxH asked for, 0 when it said 'auto'.
 * Kept so leaving fullscreen restores the size the file named: the restore used
 * to always recompute it from the scale, so an Alt-Tab round trip silently threw
 * the setting away and the window came back a different size than it started
 * (reported 2026-09-22). Pressing +/- is a deliberate override and clears it. */
static int s_pinned_w, s_pinned_h;

static PlatformFullscreenMode s_fullscreen_mode   = PLATFORM_FULLSCREEN_NONE;

/* [video] widescreen = stretch: the original picture -- 336 wide the Amiga way, 320 the
 * DOS way -- pulled out to fill the display, instead of letterboxed (false) or widened to
 * show more pitch (true). SDL's logical size keeps the picture's shape, so for stretch it
 * is replaced by a per-axis scale from the picture to the window, worked out every frame:
 * SDL re-applies a logical size across window changes by itself, but not a scale. */
static int s_stretch;
/* ... and in a window, the window takes the shape it is stretched to -- VIDEO OPTIONS' PICTURE
 * SHAPE ([video] resolution), AUTO the monitor's -- its height the picture's times the scale as
 * ever, its width that shape's. It was the picture's own (336x272, nearly 4:3) whatever the
 * shape: stretched over a window of its own shape, nothing was stretched (Playa, 2026-11-26). */
static int s_stretch_w, s_stretch_h;    /* the shape, 0 x 0: the monitor's */
static int s_open_screen;               /* (the monitor before there is a window) */

/* The window's width, its client area, at `scale` times the picture. */
static int window_w(int scale)
{
    int aw = s_stretch_w, ah = s_stretch_h;
    if (!s_stretch)
        return _screen_width * scale;
    if (aw <= 0 || ah <= 0) {
        SDL_DisplayMode dm;
        const int d = s_window ? SDL_GetWindowDisplayIndex(s_window) : s_open_screen;
        if (SDL_GetDesktopDisplayMode(d >= 0 ? d : 0, &dm) == 0 && dm.w > 0 && dm.h > 0) {
            aw = dm.w;
            ah = dm.h;
        }
    }
    if (aw <= 0 || ah <= 0)
        return _screen_width * scale;
    return (int)(((long long)_screen_height * scale * aw + ah / 2) / ah);
}

/* ---- SCALING SHARP and PIXEL PERFECT on a full screen ----
 * SHARP shows the picture a whole number of times its size, the most that fits. 484x272 on
 * 1920x1080 is 3x with a wide border, and 4x misses by 16 x 8 screen pixels. So, on a full screen
 * with the widened picture: when no more than 4 columns and 2 rows of it stand past the edges of
 * the next whole number, that one is taken, the rest cut off evenly all round -- 480x270 of it,
 * 4x in 1080p, 8x in 2160p. Shown only: the frame, screenshots of it and the match are whole.
 *
 * PIXEL PERFECT ([video] scaling = pixel_perfect, as the original Xbox port has it) is for the
 * screens that leaves a border on: the match is drawn in the lines that fill them (240 at least:
 * 426x240 is 3x in 720p, 6x in 1440p; game_loop.c match_picture) and of the menus their middle is
 * shown as large. Anywhere it gains nothing it is SHARP. */
enum { kPerfectLines = 240 };           /* (kCropColumns, kCropRows: picture_fit.h) */
static int s_pixel_perfect;             /* [video] scaling = pixel_perfect */
static int s_cropN;                     /* SDL's renderer: the multiple set by hand, 0 its own letterbox */
static int s_hiddenRows;                /* rows of the picture above the screen's top edge */
static int window_is_fullscreen(void);

/* SWOS_TEST_FULLSCREEN=WxH: a window of that size, taken for a full screen (a test without such a
 * monitor; with [video] resolution, its shape). */
static int test_fullscreen(int *w, int *h)
{
    const char *t = getenv("SWOS_TEST_FULLSCREEN");
    return t && sscanf(t, "%dx%d", w, h) == 2;
}

/* EXCLUSIVE FULLSCREEN in the desktop's own mode, asked for before every switch to it. Without one
 * SDL takes the smallest mode the window's windowed size fits in: a 1920x1080 laptop went to
 * 1600x900 or stayed, by the size the window had had (2026-12-30). */
static void exclusive_in_desktop_mode(void)
{
#if !defined(SWOS_WASM_BUILD) && !defined(SWOS_OGXBOX_BUILD)    /* (the Xbox: the TV mode is set already) */
    SDL_DisplayMode dm;
    const int d = SDL_GetWindowDisplayIndex(s_window);
    if (SDL_GetDesktopDisplayMode(d >= 0 ? d : 0, &dm) != 0 || SDL_SetWindowDisplayMode(s_window, &dm) != 0)
        fprintf(stderr, "[video] exclusive fullscreen: the desktop's mode not set (%s)\n", SDL_GetError());
#endif
}

static int full_screen_now(void)
{
    int w, h;
    return s_window && (test_fullscreen(&w, &h) || window_is_fullscreen());
}

static void output_size(int *w, int *h)
{
    *w = *h = 0;
    if (s_gpu)
        GpuPresent_OutputSize(w, h);
    else if (s_renderer && SDL_GetRendererOutputSize(s_renderer, w, h) != 0)
        *w = *h = 0;
}

/* PIXEL PERFECT's multiple and lines on a screen oh high, 0 where SHARP does as well or nothing fits. */
static int perfect_multiple(int oh, int *lines)
{
    const int n = (oh + PLATFORM_SCREEN_H - 1) / PLATFORM_SCREEN_H;
    const int l = n > 0 ? (oh / n) & ~1 : 0;
    if (n < 2 || l < kPerfectLines || l >= PLATFORM_SCREEN_H - kCropRows)
        return 0;
    if (lines)
        *lines = l;
    return n;
}

/* The multiple a picture lw x lh is shown at past the edges of ow x oh; 0: the most that fits. */
static int crop_multiple(int lw, int lh, int ow, int oh)
{
    extern int Video_Widened(void);
    int fit, n;
    if (s_stretch || s_scaling_smooth || lw <= 0 || lh <= 0 || ow < lw || oh < lh ||
        !Video_Widened() || !full_screen_now())
        return 0;
    fit = ow / lw < oh / lh ? ow / lw : oh / lh;
    n = PictureFit_Multiple(lw, lh, ow, oh, 1);
    if (s_pixel_perfect) {
        const int p = perfect_multiple(oh, NULL);
        if (p > n)
            n = p;
    }
    return n > fit ? n : 0;
}

/* Where it stands then: in the middle, on a whole pixel of the picture. */
void Platform_PictureAt(int lw, int lh, int ow, int oh, int n, int *x, int *y)
{
    *x = (int)SDL_floorf((float)(ow - lw * n) / (float)(2 * n)) * n;
    *y = (int)SDL_floorf((float)(oh - lh * n) / (float)(2 * n)) * n;
}

/* The frame's multiple (crop_multiple), told once when it changes. */
static int crop_now(void)
{
    static int said_n = -1, said_w, said_h, said_ow, said_oh;
    int ow, oh, x = 0, y = 0;
    output_size(&ow, &oh);
    const int n = crop_multiple(_screen_width, _screen_height, ow, oh);
    if (n)
        Platform_PictureAt(_screen_width, _screen_height, ow, oh, n, &x, &y);
    s_hiddenRows = y < 0 ? -y / n : 0;
    if (n != said_n || (n && (said_w != _screen_width || said_h != _screen_height || said_ow != ow || said_oh != oh))) {
        if (n)
            fprintf(stderr, "[video] scaling=%s: %dx%d shown %dx on %dx%d, %d columns and %d rows past its edges\n",
                    s_pixel_perfect ? "pixel_perfect" : "sharp", _screen_width, _screen_height, n, ow, oh,
                    x < 0 ? _screen_width - ow / n : 0, y < 0 ? _screen_height - oh / n : 0);
        said_n = n;
        said_w = _screen_width;
        said_h = _screen_height;
        said_ow = ow;
        said_oh = oh;
    }
    return n;
}

/* Rows of the picture hidden above the screen (Hud_PictureShiftY: a name on the very first). */
int Platform_HiddenRows(void) { return s_hiddenRows; }

/* SDL's renderer: where the picture is while it is placed by hand (gfx.c Gfx_PictureRect). */
int Platform_CropRect(float *x, float *y, float *w, float *h)
{
    int ow, oh, px, py;
    if (!s_cropN)
        return 0;
    output_size(&ow, &oh);
    Platform_PictureAt(_screen_width, _screen_height, ow, oh, s_cropN, &px, &py);
    *x = (float)px;
    *y = (float)py;
    *w = (float)(_screen_width * s_cropN);
    *h = (float)(_screen_height * s_cropN);
    return 1;
}

/* The picture a match is drawn in with PIXEL PERFECT on this screen, from the menus' one (its
 * shape); 0: the usual one. */
static int perfect_view(int *w, int *h, int *n)
{
    extern int Video_Widened(void);
    int ow, oh, lines, k, width;
#ifdef SWOS_OGXBOX_BUILD        /* (the Xbox has its own, by the TV's mode: Ogx_View240*) */
    if (ow = oh = 0, 1)
        return 0;
#endif
    if (s_stretch || !Video_Widened() || _screen_width <= PLATFORM_SCREEN_W ||
        _screen_height != PLATFORM_SCREEN_H || !full_screen_now())
        return 0;
    output_size(&ow, &oh);
    k = perfect_multiple(oh, &lines);
    if (!k)
        return 0;
    width = _screen_width * lines / PLATFORM_SCREEN_H;
    if (width > ow / k)
        width = ow / k;
    *w = width & ~1;
    *h = lines;
    *n = k;
    return 1;
}
int Platform_PixelPerfectView(int *w, int *h)
{
    int n;
    return s_pixel_perfect && !s_scaling_smooth && perfect_view(w, h, &n);
}

/* The menus are shown as their middle lines now (PIXEL PERFECT): a menu that reaches further has a
 * layout for it (menu_load_json.c MenuJson_ForPicture). */
int Platform_MenusCropped(void)
{
#ifdef SWOS_OGXBOX_BUILD        /* (240 in 480 and 720p, fewer with SCREEN POSITION; 1080i has 270, near all of them) */
    extern int _gMatchView240, Ogx_View240Height(void);
    return Ogx_PresentOn() && _gMatchView240 && Ogx_View240Height() < 270;
#else
    int w, h;
    return Platform_PixelPerfectView(&w, &h);
#endif
}

/* VIDEO OPTIONS' SCALING, what its values come to on this screen: PIXEL PERFECT's picture (0: not
 * offered) and SHARP's (1: a border is left). */
int Platform_PixelPerfectOffer(int *w, int *h, int *n) { return perfect_view(w, h, n); }
int Platform_SharpPicture(int *w, int *h, int *n)
{
    const int pp = s_pixel_perfect, smooth = s_scaling_smooth;
    int ow, oh;
    output_size(&ow, &oh);
    if (!full_screen_now() || ow < _screen_width || oh < _screen_height)
        return -1;
    s_pixel_perfect = s_scaling_smooth = 0;
    *n = crop_multiple(_screen_width, _screen_height, ow, oh);
    s_pixel_perfect = pp;
    s_scaling_smooth = smooth;
    if (!*n)
        *n = ow / _screen_width < oh / _screen_height ? ow / _screen_width : oh / _screen_height;
    *w = ow / *n < _screen_width ? ow / *n : _screen_width;
    *h = oh / *n < _screen_height ? oh / *n : _screen_height;
    return ow - *w * *n >= 2 * *n || oh - *h * *n >= 2 * *n;
}

static void apply_picture_scaling(void)
{
    int ow = 0, oh = 0;
    if (!s_renderer)
        return;
    s_cropN = crop_now();
    if (s_cropN) {              /* (SDL's own letterbox never goes past the edges) */
        SDL_Rect vp = { 0, 0, _screen_width, _screen_height };
        output_size(&ow, &oh);
        Platform_PictureAt(_screen_width, _screen_height, ow, oh, s_cropN, &vp.x, &vp.y);
        vp.x /= s_cropN;        /* (whole: Platform_PictureAt) */
        vp.y /= s_cropN;
        SDL_RenderSetIntegerScale(s_renderer, SDL_FALSE);
        SDL_RenderSetLogicalSize(s_renderer, 0, 0);
        SDL_RenderSetScale(s_renderer, (float)s_cropN, (float)s_cropN);
        SDL_RenderSetViewport(s_renderer, &vp);
        return;
    }
    if (!s_stretch) {
        SDL_RenderSetLogicalSize(s_renderer, _screen_width, _screen_height);
        /* SCALING SHARP: whole multiples only, so every pixel stays square (the GPU presenter's
         * picture_rect does the same) */
#ifdef SWOS_OGXBOX_BUILD
        /* Original Xbox: 640x480 holds 320x256 only once whole (2x is 512 rows),
         * which left a small picture in the corner: fill the height instead. With
         * the NV2A presenter the window is the picture's size, and SHARP / SMOOTH
         * is the GPU's filter. */
        SDL_RenderSetIntegerScale(s_renderer, SDL_FALSE);
        Ogx_PresentSmooth(s_scaling_smooth);
#else
        SDL_RenderSetIntegerScale(s_renderer, s_scaling_smooth ? SDL_FALSE : SDL_TRUE);
#endif
        return;
    }
    SDL_RenderSetIntegerScale(s_renderer, SDL_FALSE);
    SDL_RenderSetLogicalSize(s_renderer, 0, 0);
    if (SDL_GetRendererOutputSize(s_renderer, &ow, &oh) == 0 && ow > 0 && oh > 0)
        SDL_RenderSetScale(s_renderer, (float)ow / (float)_screen_width,
                                       (float)oh / (float)_screen_height);
}

/* The window's icon (the Linux one: the others carry theirs in the executable or the bundle). */
static void set_window_icon(SDL_Window *w)
{
#ifdef SWOS_SET_WINDOW_ICON
    SDL_Surface *icon = SDL_CreateRGBSurfaceWithFormatFrom(
        (void *)k_swosWindowIcon, SWOS_WINDOW_ICON_SIZE, SWOS_WINDOW_ICON_SIZE, 32,
        SWOS_WINDOW_ICON_SIZE * 4, SDL_PIXELFORMAT_RGBA32);
    if (icon) {
        SDL_SetWindowIcon(w, icon);
        SDL_FreeSurface(icon);
    }
#else
    (void)w;
#endif
}

int Platform_Init(const PlatformInitOptions *opts)
{
    int win_scale = opts ? opts->win_scale : 1;
    PlatformFullscreenMode fs_mode =
        opts ? opts->fullscreen : PLATFORM_FULLSCREEN_NONE;
    PlatformRendererMode renderer_mode =
        opts ? opts->renderer : PLATFORM_RENDERER_ACCEL;
#ifdef SWOS_OGXBOX_BUILD
    renderer_mode = PLATFORM_RENDERER_ACCEL;    /* (no RENDERER on the Xbox: it always has its GPU) */
#endif
    int vsync = opts ? opts->vsync : 0;
#ifdef SWOS_OGXBOX_BUILD
    vsync = 0;                          /* (no VSYNC on the Xbox: the presenter flips at the blank itself) */
#endif

    s_win_scale_auto = win_scale <= 0;
    if (win_scale < 1) win_scale = kWinScaleMax;       /* (AUTO: the most that fits, below) */
    if (win_scale > kWinScaleMax) win_scale = kWinScaleMax;

    /* Which monitor to open on ([video] screen=N, 0 = primary). */
    int screen = opts ? opts->screen : 0;
    if (screen < 0) screen = 0;
    s_open_screen = screen;
    s_stretch = opts && opts->widescreen == 2;      /* (the window's shape: window_w) */
    s_stretch_w = opts && opts->res_w > 0 && opts->res_h > 0 ? opts->res_w : 0;
    s_stretch_h = opts && opts->res_w > 0 && opts->res_h > 0 ? opts->res_h : 0;
#ifndef SWOS_WASM_BUILD
    /* Clamp the display index to a real one, then shrink win_scale so the
     * windowed size fits that monitor's USABLE bounds (desktop minus the
     * taskbar/dock). Without this the fixed default (WIN_SCALE=3 →
     * _screen_width*3 × 272*3) overflows a laptop/small screen — the "window is
     * bigger than my monitor" report. Windowed only; fullscreen covers the
     * display regardless. The user can still scale up with +/- to what fits. */
    {
        int nd = SDL_GetNumVideoDisplays();
        if (nd < 1) nd = 1;
        for (int d = 0; d < nd; d++) {  /* (the monitors, for a report: MONITOR's numbers are these + 1) */
            SDL_Rect b = { 0, 0, 0, 0 };
            const char *name = SDL_GetDisplayName(d);
            SDL_GetDisplayBounds(d, &b);
            fprintf(stderr, "[video] monitor %d: \"%s\" %dx%d at %d,%d%s\n", d + 1, name ? name : "?",
                    b.w, b.h, b.x, b.y, d == screen ? " (opening here: [video] screen)" : "");
        }
        if (screen >= nd) screen = 0;
        s_open_screen = screen;
        if (fs_mode == PLATFORM_FULLSCREEN_NONE) {
            SDL_Rect ub;
            if (SDL_GetDisplayUsableBounds(screen, &ub) == 0 && ub.w > 0 && ub.h > 0) {
                while (win_scale > 1 &&
                       (window_w(win_scale) > ub.w ||
                        _screen_height * win_scale > ub.h)) {
                    win_scale--;
                }
            }
        }
    }
#endif
#ifdef SWOS_MOBILE_BUILD
    /* Phones: the whole screen, always (docs/MOBILE.md). */
    fs_mode = PLATFORM_FULLSCREEN_DESKTOP;
#endif
#ifdef SWOS_WASM_BUILD
    /* Web: fullscreen is browser-managed (F11) — SDL desktop-fullscreen at boot
     * is user-gesture-gated and would stretch the canvas — so force windowed
     * mode regardless of SWOS.ini. win_scale + vsync come from SWOS.ini (main.c
     * defaults: native scale, vsync off — the canvas CSS upscales to the
     * viewport, and we pace via emscripten_sleep). */
    fs_mode = PLATFORM_FULLSCREEN_NONE;
#endif
    s_win_scale_current = win_scale;

    if (opts) {
        arcade_resolve_key(&s_arcade_key_p1_credit, opts->arcade_key_p1_credit);
        arcade_resolve_key(&s_arcade_key_p2_credit, opts->arcade_key_p2_credit);
        arcade_resolve_key(&s_arcade_key_p1_start,  opts->arcade_key_p1_start);
        arcade_resolve_key(&s_arcade_key_p2_start,  opts->arcade_key_p2_start);
        arcade_resolve_key(&s_arcade_key_service,   opts->arcade_key_service);
    }
    s_fullscreen_mode   = fs_mode;
    /* Repoint `custom` at our stub storage *before* the tick timer
     * starts -- the first VBlank ISR firing reads custom->intreqr. */
    Platform_RewireCustom();
    Platform_PreArmIsrGlobals();

    /* SDL_WINDOW_RESIZABLE: lets the user resize/maximise the desktop window (content
     * is letterboxed by SDL_RenderSetLogicalSize below), and on macOS it's what enables
     * the green title-bar zoom/fullscreen button (greyed out without it).
     * NOT on WASM: emscripten's SDL2 sizes the <canvas> element to the SDL window when
     * it's resizable, which overrides the shell.html responsive CSS (height:100vh /
     * object-fit:contain) and pins the canvas to a small fixed size letterboxed in the
     * page. On the web the page CSS owns the canvas display size, so leave it off. */
    Uint32 wflags = SDL_WINDOW_SHOWN;
#ifndef SWOS_WASM_BUILD
    wflags |= SDL_WINDOW_RESIZABLE;
#endif
#ifdef SWOS_MOBILE_BUILD
    wflags |= SDL_WINDOW_ALLOW_HIGHDPI;     /* (the screen's own pixels, not iOS's points) */
#endif
    if (fs_mode == PLATFORM_FULLSCREEN_DESKTOP) {
        /* Borderless window sized to the desktop, no display-mode
         * change. SDL_RenderSetLogicalSize letterboxes 336x272 inside
         * whatever resolution the desktop is at. Fast to toggle. On
         * Windows XP the taskbar can occasionally show through above
         * a borderless window — use --fullscreen=exclusive there. */
        wflags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    } else if (fs_mode == PLATFORM_FULLSCREEN_EXCLUSIVE) {
        /* True fullscreen, in the desktop's mode. Always covers the
         * taskbar (even XP). Slower toggle, may flicker on multi-monitor
         * rigs, and the desktop resolution is restored on exit. */
        wflags |= SDL_WINDOW_FULLSCREEN;
    }

    /* The GPU presenter wants an OpenGL window, its context's attributes set first. If it
     * cannot start on it after all, SDL's renderer takes the same window. */
    /* AUTO: as the GPU by choice, but a Direct3D that draws on the CPU is left for SDL's software
     * renderer (platform_sdl.h). */
    const int renderer_auto = renderer_mode == PLATFORM_RENDERER_AUTO;
    if (renderer_auto)
        renderer_mode = PLATFORM_RENDERER_ACCEL;
    GpuPresent_AllowOnCpu(!renderer_auto);
    int gpu_wanted = renderer_mode == PLATFORM_RENDERER_ACCEL && GpuPresent_Compiled();
    if (gpu_wanted) {
        GpuPresent_ConfigureWindow();
        wflags |= GpuPresent_WindowFlags();
    }

    /* Open (and, for fullscreen, cover) the requested monitor. CENTERED_DISPLAY
     * places the window on display `screen`; on WASM SDL only has display 0. */
    /* The build goes in the title bar as well as on the main menu: a windowed
     * screenshot then carries it even when the shot crops to the game area. */
    static char s_title[96];
    snprintf(s_title, sizeof s_title, PROJECT_NAME " %s %s (%s)", Build_Product(), Build_Id(), Build_Platform());

    /* [video] resolution is the picture's SHAPE (VIDEO OPTIONS' PICTURE SHAPE: 21:9 is written
     * 2560x1080), never the window's size: the window is the picture times a whole number, so
     * every pixel is as big as the next. From 2026-09-22 a WxH there was the client area -- 21:9
     * on a 1920 wide monitor became a 1920x810 window, 2.98 times the picture, its rows of
     * pixels unequal (2026-11-25). */
    int client_w = window_w(win_scale);
    int client_h = _screen_height * win_scale;
#ifdef SWOS_OGXBOX_BUILD
    /* Original Xbox: the window IS the TV picture nxdk set up (640x480), and
     * nxdk's SDL asserts when a window is bigger than the video mode -- 2x the
     * Amiga's 320x256 is 640x512. The renderer scales the game into it. */
    client_w = 640;
    client_h = 480;
    wflags = SDL_WINDOW_SHOWN;
    gpu_wanted = 0;
    /* With the NV2A presenter, the picture's own size: SDL never scales, the GPU does. */
    if (Ogx_PresentInit()) {
        client_w = _screen_width;
        client_h = _screen_height;
    }
#endif
    int pinned = 0;
#ifndef SWOS_OGXBOX_BUILD       /* (its presenter is given the game's picture, not the TV's size: black else) */
    if (fs_mode == PLATFORM_FULLSCREEN_EXCLUSIVE) {
        SDL_DisplayMode dm;             /* (exclusive_in_desktop_mode: the window's size is the mode's) */
        if (SDL_GetDesktopDisplayMode(screen, &dm) == 0 && dm.w > 0 && dm.h > 0) {
            client_w = dm.w;
            client_h = dm.h;
        }
    }
#endif
    pinned = test_fullscreen(&client_w, &client_h);
    s_pinned_w = s_pinned_h = 0;
#ifdef SWOS_OGXBOX_BUILD
    pinned = 1;     /* (the post-creation fit below would shrink it to a whole multiple again) */
#endif
    s_window = SDL_CreateWindow(
        s_title,
        SDL_WINDOWPOS_CENTERED_DISPLAY(screen),
        SDL_WINDOWPOS_CENTERED_DISPLAY(screen),
        client_w, client_h,
        wflags);
    if (!s_window && gpu_wanted) {
        /* No OpenGL window here (SDL's dummy driver of the headless rigs, a driver without GL):
         * a plain one, on SDL's renderer. */
        fprintf(stderr, "[gpu] no OpenGL window (%s): SDL's renderer instead\n", SDL_GetError());
        gpu_wanted = 0;
        wflags &= ~GpuPresent_WindowFlags();
        s_window = SDL_CreateWindow(s_title, SDL_WINDOWPOS_CENTERED_DISPLAY(screen),
                                    SDL_WINDOWPOS_CENTERED_DISPLAY(screen), client_w, client_h, wflags);
    }
    if (!s_window) {
        fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return -1;
    }
    set_window_icon(s_window);
    if (fs_mode == PLATFORM_FULLSCREEN_EXCLUSIVE)
        exclusive_in_desktop_mode();

#ifndef SWOS_WASM_BUILD
    s_display_index = SDL_GetWindowDisplayIndex(s_window);  /* (the one it opened on: check_display) */
    /* AUTO started in fullscreen: the most whole times the picture fits this monitor, as a window
     * would have it -- the fit below is the window's only, and VIDEO OPTIONS said AUTO (8X), the
     * highest there is, on a 1920x1080 screen that takes 3x (2026-12-11). */
    if (fs_mode != PLATFORM_FULLSCREEN_NONE && s_win_scale_auto)
        s_win_scale_current = Platform_WindowScaleMax();
    /* Post-creation window fit (windowed only). The pre-creation scale clamp
     * uses SDL_GetDisplayUsableBounds, which can under-shrink (DPI virtualization
     * on Windows, work-area quirks) and CANNOT account for the title bar — that's
     * added by the OS OUTSIDE the client rect. CENTERED_DISPLAY then centers the
     * CLIENT rect, so a tall window pushes its title bar above the screen top:
     * "the window opens inside the screen but I can't see the close/maximize
     * buttons" (16" laptop, 1920x1080). Redo the fit with the REAL decorated
     * geometry: shrink the integer scale until the framed window fits the usable
     * area, then move it so the whole frame — title bar included — is on-screen. */
    if (fs_mode == PLATFORM_FULLSCREEN_NONE) {
        int disp = SDL_GetWindowDisplayIndex(s_window);
        if (disp < 0) disp = screen;
        SDL_Rect ub, db;
        int have_ub = (SDL_GetDisplayUsableBounds(disp, &ub) == 0 && ub.w > 0 && ub.h > 0);
        int have_db = (SDL_GetDisplayBounds(disp, &db) == 0 && db.w > 0 && db.h > 0);
        if (!have_ub && have_db) { ub = db; have_ub = 1; }   /* usable query failed */
        if (have_ub && have_db) {
            /* Never trust usable bounds bigger than the physical display — some
             * multi-monitor drivers return the whole virtual desktop for a single
             * display index, which is why the tester's 4x (1936x1088) window was
             * NOT shrunk below his 1920x1080 panel. Cap to the display's real
             * size/origin so the fit reflects the monitor the window is on. */
            if (ub.w > db.w) ub.w = db.w;
            if (ub.h > db.h) ub.h = db.h;
            if (ub.x < db.x) ub.x = db.x;
            if (ub.y < db.y) ub.y = db.y;
        }
        if (have_ub) {
            /* Border thicknesses; bt = title-bar height. 0 if unsupported. */
            int bt = 0, bl = 0, bb = 0, br = 0;
            SDL_GetWindowBordersSize(s_window, &bt, &bl, &bb, &br);

            /* Shrink until the DECORATED window fits the usable area. A PINNED client
             * size is left alone: the player asked for that many pixels, and shrinking it
             * to an integer multiple of the render size is exactly what this change is
             * undoing. It still gets moved on-screen below. */
            if (!pinned) {
                while (win_scale > 1 &&
                       (window_w(win_scale) + bl + br > ub.w ||
                        _screen_height * win_scale + bt + bb > ub.h)) {
                    win_scale--;
                }
                SDL_SetWindowSize(s_window,
                                  window_w(win_scale),
                                  _screen_height * win_scale);
            }
            s_win_scale_current = win_scale;

            /* Reposition so the full frame (client + borders) sits inside the
             * usable bounds; guarantee the title bar is never above the top. */
            int wx, wy, ww, wh;
            SDL_GetWindowPosition(s_window, &wx, &wy);
            SDL_GetWindowSize(s_window, &ww, &wh);
            int outerW = ww + bl + br, outerH = wh + bt + bb;
            if (wx - bl < ub.x)                    wx = ub.x + bl;
            if (wy - bt < ub.y)                    wy = ub.y + bt;
            if (wx - bl + outerW > ub.x + ub.w)    wx = ub.x + ub.w - outerW + bl;
            if (wy - bt + outerH > ub.y + ub.h)    wy = ub.y + ub.h - outerH + bt;
            if (wx - bl < ub.x)                    wx = ub.x + bl;   /* re-pin if too wide */
            if (wy - bt < ub.y)                    wy = ub.y + bt;   /* title bar on-screen */
            SDL_SetWindowPosition(s_window, wx, wy);
        }

        /* Diagnostic: the actual window geometry + the monitor it fits, so a
         * tester's SWOS.log tells us whether the fit worked (and DPI is sane). */
        {
            int wx = 0, wy = 0, ww = 0, wh = 0;
            SDL_GetWindowPosition(s_window, &wx, &wy);
            SDL_GetWindowSize(s_window, &ww, &wh);
            SDL_Rect ub2 = { 0, 0, 0, 0 };
            SDL_GetDisplayUsableBounds(disp, &ub2);
            fprintf(stderr,
                    "[video] window %dx%d @%d,%d scale=%d display=%d usable=%dx%d\n",
                    ww, wh, wx, wy, s_win_scale_current, disp, ub2.w, ub2.h);
        }
    }
#endif

    /* Renderer choice. Hardware (accelerated) is the default — vsync
     * gives a 50 Hz monitor user free perfect pacing. Software is
     * available as an opt-in for hosts where the hardware backend
     * misbehaves; it permits cross-thread RenderFrame calls from the
     * SDL_AddTimer worker (used as a fallback during loader-intro
     * spins). */
    if (gpu_wanted && GpuPresent_Init(s_window, vsync) == 0) {
        s_gpu = 1;
        s_renderer_is_hw = 1;
        s_vsync_asked = vsync;
        s_vsync_enabled = GpuPresent_Vsync();
        s_scale_targets_ok = 1;
    } else {
    if (gpu_wanted && GpuPresent_OnCpuOnly()) {
        /* (no graphics card's driver: SDL's accelerated renderer would be the same Direct3D on
         *  the CPU -- its software renderer, several times quicker there, gpu_present.h) */
        fprintf(stderr, "[gpu] no graphics card's driver on this machine: SDL's software renderer instead\n");
        renderer_mode = PLATFORM_RENDERER_SOFTWARE;
    } else if (gpu_wanted)
        fprintf(stderr, "[gpu] no GPU presenter on this machine: SDL's renderer instead\n");
    if (gpu_wanted && GpuPresent_WindowFlags() && (SDL_GetWindowFlags(s_window) & GpuPresent_WindowFlags())) {
        /* The window was made for the presenter: its OpenGL (Metal) flag, and the context
         * attributes GpuPresent_ConfigureWindow set -- OpenGL 4.1 core, forward compatible. SDL's
         * renderer takes those as they are: on a GLES-only handheld (Mali under KMSDRM) its GLES2
         * context was refused as the presenter's was, its software one had no surface, and the
         * game stopped at start-up ("Couldn't find matching render driver", PortMaster, 2026-11-21).
         * A plain window and SDL's default attributes, as before the presenter. */
        int x = 0, y = 0, w = 0, h = 0;
        SDL_GetWindowPosition(s_window, &x, &y);
        SDL_GetWindowSize(s_window, &w, &h);
        SDL_DestroyWindow(s_window);
        SDL_GL_ResetAttributes();
        wflags &= ~GpuPresent_WindowFlags();
        s_window = SDL_CreateWindow(s_title, x, y, w, h, wflags);
        if (!s_window) {
            fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
            return -1;
        }
        set_window_icon(s_window);
    }
    if (renderer_mode == PLATFORM_RENDERER_SDL)
        renderer_mode = PLATFORM_RENDERER_ACCEL;   /* (SDL's hardware renderer, by choice) */
    Uint32 rflags;
    if (renderer_mode == PLATFORM_RENDERER_SOFTWARE) {
        rflags = SDL_RENDERER_SOFTWARE;
        s_renderer_is_hw = 0;
        s_vsync_enabled  = 0;            /* software ignores PRESENTVSYNC */
    } else {
        rflags = SDL_RENDERER_ACCELERATED;
        if (vsync) rflags |= SDL_RENDERER_PRESENTVSYNC;
        s_renderer_is_hw = 1;
        s_vsync_enabled  = vsync;
    }

    /* Optional accel-backend override ([video] render_driver). SDL_CreateRenderer
     * with index -1 picks the first driver matching SDL_HINT_RENDER_DRIVER; unset
     * = SDL's platform default (D3D11 on Windows). On Windows the D3D11 backend
     * serialises presents on CPU-idle frames, so cheap-per-frame content like the
     * arcade attract replays crawls even though live play is fine — "opengl" sides
     * around it. The env var SDL_RENDER_DRIVER overrides this too. */
    if (opts && opts->render_driver[0] &&
        SDL_strcasecmp(opts->render_driver, "auto") != 0) {
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, opts->render_driver);
        fprintf(stderr, "[render] requested driver '%s' via [video] render_driver\n",
                opts->render_driver);
    }

    s_renderer = SDL_CreateRenderer(s_window, -1, rflags);
    if (!s_renderer) {
        /* Fall back to software if the requested mode failed. */
        fprintf(stderr,
            "SDL_CreateRenderer (%s%s) failed: %s — falling back to software\n",
            renderer_mode == PLATFORM_RENDERER_ACCEL ? "accel" : "software",
            (renderer_mode == PLATFORM_RENDERER_ACCEL && vsync) ? "+vsync" : "",
            SDL_GetError());
        s_renderer = SDL_CreateRenderer(s_window, -1, SDL_RENDERER_SOFTWARE);
        s_renderer_is_hw = 0;
        s_vsync_enabled  = 0;
    }
    if (!s_renderer) {
        fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
        return -1;
    }
    }   /* (SDL's renderer) */
    Gfx_BindSdl(s_renderer, s_window);

    s_subpixel_wanted = s_subpixel_scroll = opts ? opts->subpixel_scroll : 1;
#ifdef SWOS_OGXBOX_BUILD
    if (opts)
        Platform_SetSmoothMotion(opts->ogx_smooth_motion);
#endif
    s_scaling_smooth  = opts ? opts->scaling_smooth  : 1;
    s_pixel_perfect   = opts && opts->pixel_perfect;
    if (opts)
        Platform_SetDisplayOptions(opts);   /* (launcher options, agent B: DISPLAY OPTIONS) */
    {
        CrtEffectsConfig cfx;
        cfx.mask          = opts ? (CrtMaskKind)opts->crt_mask : CRT_MASK_OFF;
        cfx.mask_strength = opts ? opts->crt_mask_strength : 0;
        cfx.vignette      = opts ? opts->crt_vignette : 0;
        cfx.corners       = opts ? opts->crt_corners : 0;
        CrtEffects_Configure(&cfx);
    }

    /* Report what we actually GOT, not what we asked for. Ruff n Tumble's loop
     * does the same (SDL_SetRenderVSync then SDL_GetRenderVSync to confirm, and
     * it warns when vsync is unavailable) and it is the right instinct: a
     * requested PRESENTVSYNC can be silently dropped by the driver or overridden
     * in the GPU control panel, and without this line a tester report saying
     * "vsync on, still stutters" is unfalsifiable.
     *
     * The refresh rate matters just as much for triage. Our pacing rate is 50 Hz
     * (70 in DOS mode); if the panel divides evenly (100/150/200/300 Hz at 50)
     * every game frame gets a whole number of refreshes and pacing is exact, so
     * any remaining unevenness is NOT a pacing problem and must be chased
     * elsewhere — see present_frame_copy and docs/AMIGA_60.md. */
    {
        SDL_RendererInfo info;
        if (s_gpu)
            fprintf(stderr, "[render] driver=gpu (sokol) vsync: requested=%s actual=%s\n",
                    vsync ? "on" : "off", s_vsync_enabled ? "on" : "off");
        if (!s_gpu && SDL_GetRendererInfo(s_renderer, &info) == 0) {
            int got_vsync = (info.flags & SDL_RENDERER_PRESENTVSYNC) ? 1 : 0;
            /* Pass 1 renders into a texture. The software renderer and a few
             * exotic backends can't, so ask before relying on it rather than
             * failing per-frame. */
            s_scale_targets_ok = (info.flags & SDL_RENDERER_TARGETTEXTURE) ? 1 : 0;
#ifndef SWOS_OGXBOX_BUILD   /* (the Xbox draws its picture itself: src/ogxbox_present.c) */
            s_sw_draw = !s_renderer_is_hw || (info.flags & SDL_RENDERER_SOFTWARE) != 0;
            if (s_sw_draw)
                s_subpixel_scroll = 0;
#endif
#if SDL_VERSION_ATLEAST(2, 0, 10)
            if (s_sw_draw)                  /* (with SWOS_PERF: each span its own drawing, perf_stats.h) */
                Perf_SetMarkFlush(perf_flush_drawing);
#endif
            fprintf(stderr, "[render] driver=%s flags=0x%x hw=%d vsync: requested=%s actual=%s\n",
                    info.name ? info.name : "?", info.flags, s_renderer_is_hw,
                    s_vsync_enabled ? "on" : "off",
                    got_vsync ? "on" : "off");
            /* Only BELIEVE the flag on a hardware renderer. The software
             * renderer reports PRESENTVSYNC (flags 0xd) while doing nothing of
             * the sort, which is why the branch above deliberately forces
             * s_vsync_enabled = 0 for it — don't let the readback undo that. */
            if (s_renderer_is_hw) {
                if (s_vsync_enabled && !got_vsync)
                    fprintf(stderr, "[render] WARNING: vsync requested but the renderer did "
                                    "not enable it — frames are paced by the timer only\n");
                s_vsync_enabled = got_vsync;
            }
        }
        SDL_DisplayMode dm;
        if (SDL_GetCurrentDisplayMode(screen, &dm) == 0 && dm.refresh_rate > 0) {
            s_display_hz = dm.refresh_rate;
            int fps = Platform_ActivePacingFps();
            fprintf(stderr, "[render] display=%d %dx%d @%dHz, game paces at %dHz%s\n",
                    screen, dm.w, dm.h, dm.refresh_rate, fps,
                    (fps > 0 && dm.refresh_rate % fps == 0)
                        ? " (exact multiple — pacing is exact)"
                        : " (not a multiple — some pulldown judder is inherent)");
        }
        fprintf(stderr, "[render] scaling=%s%s | subpixel_scroll=%s | pacing: %s\n",
                s_scaling_smooth ? "smooth" : "sharp",
                !s_scaling_smooth ? ""
                    : !s_renderer_is_hw   ? " (inactive — hardware renderer only)"
                    : !s_scale_targets_ok ? " (inactive — backend has no render-to-texture)"
                    : "",
                s_subpixel_scroll ? "on" : s_sw_draw && s_subpixel_wanted ? "off (the software renderer: not there)" : "off",
                (s_vsync_enabled && s_display_hz > 0 &&
                 s_display_hz == Platform_ActivePacingFps())
                    ? "vsync alone (timer disabled — rates match)"
                    : "software timer");
        if (frame_skip_on())
            fprintf(stderr, "[render] frame skip: on (vsync, and the game paces faster than the monitor) -- "
                            "a frame that starts late is not shown\n");

#ifndef SWOS_WASM_BUILD   /* the browser paces a WASM frame; SDL_Delay there only busy-waits */
        /* What a 1 ms sleep really costs on this machine. The software timer
         * sleeps to within 2 ms of each deadline, so anything much over 2 ms
         * here makes vsync-off pacing uneven -- 15.6 is Windows' default tick,
         * i.e. the timer-resolution request did not take. Five samples, ~5 ms. */
        Uint64 t0 = SDL_GetPerformanceCounter(), worst = 0;
        for (int32_t i = 0; i < 5; i++) {
            SDL_Delay(1);
            Uint64 t1 = SDL_GetPerformanceCounter();
            if (t1 - t0 > worst) worst = t1 - t0;
            t0 = t1;
        }
        fprintf(stderr, "[render] SDL_Delay(1) sleeps up to %.1f ms\n",
                (double)worst * 1000.0 / (double)SDL_GetPerformanceFrequency());
#endif
    }

    /* HUD layer + its conversion scratch. Allocation failure is not fatal:
     * Platform_HudLayerBuffer() then returns NULL and the HUD simply stays in
     * the main framebuffer, i.e. today's behaviour with a wobble. */
    /* (At the widest picture, as the textures and s_frame_rgba below: the width can grow
     * after start-up -- the window moved to a wider display (main.c Video_DisplayChanged).
     * Each is used at the current width, its strides and upload rects _screen_width.) */
    s_hud_layer = (uint8_t *)SDL_calloc(1, (size_t)PITCH_VIEW_MAX_WIDTH * PLATFORM_SCREEN_H);
    if (!s_hud_layer)
        fprintf(stderr, "[render] HUD layer alloc failed — the HUD will ride the "
                        "sub-pixel shift (harmless, slightly jittery)\n");
    Platform_HudLayerReset();

    /* No separate HUD texture: the overlay rides in the scratch strip of the
     * frame texture and is drawn from it. See PLATFORM_TEX_H / compose_hud_strip. */
    fprintf(stderr, "[render] hud_layer=%s\n", s_hud_layer ? "on" : "off (no buffer)");

    /* The picture's own size, both runtime (display.h): what gets letterboxed
     * into whatever client area the window has -- or stretched over it. */
    apply_picture_scaling();
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    SDL_EventState(SDL_MOUSEMOTION, SDL_DISABLE);

    s_tex_idx = 0;
#ifdef SWOS_OGXBOX_BUILD
    /* (The NV2A presenter draws in place, render_frame_ogx: neither SDL's texture nor the RAM
     * frame is used -- 2.9 MB the Xbox keeps.) */
    if (Ogx_PresentOn())
        goto frame_buffers_done;
#endif
    for (int ti = 0; ti < PLATFORM_TEX_RING && !s_gpu; ti++) {
        s_textures[ti] = SDL_CreateTexture(
            s_renderer,
            SDL_PIXELFORMAT_ARGB8888,
            SDL_TEXTUREACCESS_STREAMING,
            PITCH_VIEW_MAX_WIDTH, PLATFORM_TEX_H);
        if (!s_textures[ti]) {
            fprintf(stderr, "SDL_CreateTexture[%d]: %s\n", ti, SDL_GetError());
            return -1;
        }
        (void)0;
    }
    s_frame_rgba = (uint32_t *)SDL_malloc((size_t)PITCH_VIEW_MAX_WIDTH * PLATFORM_TEX_H * 4);
    if (!s_frame_rgba) {
        fprintf(stderr, "frame buffer alloc failed (%d x %d)\n", _screen_width, PLATFORM_SCREEN_H);
        return -1;
    }
#ifdef SWOS_OGXBOX_BUILD
frame_buffers_done:
#endif

    /* Bring up the audio + input subsystems. Failures here are non-fatal —
     * we'd still rather see graphics than nothing. */
    (void)AudioSDL_Init(opts ? opts->audio_mono : 1);
    (void)InputSDL_Init();

    /* Bump the OS timer resolution so SDL_Delay() doesn't oversleep.
     * Windows' default scheduler tick is 15.6 ms, which means a 20 ms
     * sleep often becomes 30+ ms — making the 50 Hz pacing loop alternate
     * between 20 ms and 30 ms frames and producing the "choppy / uneven
     * framerate" testers report. SDL_HINT_TIMER_RESOLUTION asks a real SDL2
     * for `timeBeginPeriod(1)`, but it is a no-op under sdl2-compat (what
     * Cygwin ships), so main() already made that call itself —
     * Platform_RaiseTimerResolution, src/platform_timer.c. The hint stays for
     * a native SDL2 build and is harmless everywhere else. */
    SDL_SetHint(SDL_HINT_TIMER_RESOLUTION, "1");

    s_perf_freq = SDL_GetPerformanceFrequency();
    s_next_frame_perf = SDL_GetPerformanceCounter();
    Perf_Init();                        /* (SWOS_PERF=1: what the steps cost, perf_stats.h) */

    s_render_mtx = SDL_CreateMutex();
    s_isr_mtx    = SDL_CreateMutex();
    s_dump_frames = (getenv("SWOS_DUMP_FRAMES") != NULL);

    s_harness_turbo = (getenv("SWOS_HARNESS_TURBO") != NULL);
    /* Harness fast-boot: skip the (slow) loader intro under the harness too. */
    { extern volatile uint8_t _skipLoaderIntro; if (s_harness_turbo) _skipLoaderIntro = 1; }
    if (s_harness_turbo)
        fprintf(stderr,
            "[harness] TURBO: 50 Hz pacing + ISR throttle + 20 ms timer "
            "disabled — frames run CPU-bound for the gdb harness (no "
            "wall-clock waits to balloon under WSL2/gdb starvation)\n");

    {
        const char *si = getenv("SWOS_SCREENSHOT_INTERVAL");
        if (si && *si) {
            int n = atoi(si);
            if (n > 0) {
                s_screenshot_interval = n;
                fprintf(stderr,
                    "[screenshot] interval mode: writing every %d frame(s) "
                    "(swos_shotNNN.png), capped at 200 files\n", n);
            }
        }
    }
    s_present_stats = (getenv("SWOS_PRESENT_STATS") != NULL);
#ifndef SWOS_OGXBOX_BUILD              /* (the Xbox's own is set above) */
    s_smooth_motion = (opts && opts->smooth_motion) || getenv("SWOS_SMOOTH") ? 2 : 0;
    if (s_smooth_motion)
        fprintf(stderr, "[render] smooth motion: on ([video] smooth_motion)\n");
#endif
#if defined(GPU_NATIVE) && defined(SOKOL_D3D11)
    if (s_present_stats && s_gpu)
        GpuNative_LatencyOn();
#endif
    s_frame_skip    = (getenv("SWOS_FRAME_SKIP") != NULL);
    {
        const char *pc = getenv("SWOS_PRESENT_CAPTURE");
        const char *from = getenv("SWOS_PRESENT_CAPTURE_FROM");
        if (from && *from)
            s_present_capture_from = atoi(from);
        if (pc && *pc) {
            int n = atoi(pc);
            if (n > 0) {
                s_present_capture = n;
                fprintf(stderr,
                    "[present] capture mode: reading back the PRESENTED output every "
                    "%d frame(s) (swos_presentNNN.png), capped at 60 files\n", n);
            }
        }
    }
    fprintf(stderr,
        "[screenshot] hotkeys: F12 / Shift+F12 "
        "(env SWOS_SCREENSHOT_INTERVAL=N for auto-capture every N frames, "
        "SWOS_PRESENT_CAPTURE=N for the presented output)\n");

    /* 20 ms = 50 Hz, the PAL VBlank rate the game expects. */
#ifndef SWOS_WASM_BUILD
    /* Single-threaded on WASM: Platform_VBlank already pumps the ISR + render +
     * audio every frame, so this fallback timer is redundant (and pthreads on
     * wasm need SharedArrayBuffer/COOP+COEP — avoided entirely). */
    SDL_InitSubSystem(SDL_INIT_TIMER);
    s_tick_timer = SDL_AddTimer((Uint32)(1000 / Platform_ActivePacingFps()), tick_timer_cb, NULL);
#ifdef __amigaos4__
    /* Many paths leave through exit() without Platform_Shutdown (the "No game data" box, errors).
     * On OS4 SDL's threads are tasks of their own and outlive the program -- the audio pump kept
     * running on a closed device. Stop them on every exit. */
    { static int s_atexitDone; if (!s_atexitDone) { s_atexitDone = 1; atexit(os4_stop_threads); } }
#endif
#endif

    return 0;
}

void Platform_Shutdown(void)
{
#ifdef __amigaos4__
    /* SDL_RemoveTimer does not wait for a callback already running: the 50 Hz one could be inside
     * AudioSDL_Tick (SDL_GetQueuedAudioSize) as AudioSDL_Shutdown closed the device -- a DSI in the
     * SDLTimer thread on OS4. Quiesce first: it flags the callback to return at once and waits out
     * the one in flight. */
    Platform_QuiesceTimerThread();
#endif
    if (s_tick_timer) { SDL_RemoveTimer(s_tick_timer); s_tick_timer = 0; }
    if (s_render_mtx) { SDL_DestroyMutex(s_render_mtx); s_render_mtx = NULL; }
    if (s_isr_mtx)    { SDL_DestroyMutex(s_isr_mtx);    s_isr_mtx    = NULL; }
    InputSDL_Shutdown();
    AudioSDL_Shutdown();

    for (int ti = 0; ti < PLATFORM_TEX_RING; ti++)
        if (s_textures[ti]) { SDL_DestroyTexture(s_textures[ti]); s_textures[ti] = NULL; }
    if (s_scale_target) { SDL_DestroyTexture(s_scale_target); s_scale_target = NULL; s_scale_n = 0; }
    CrtEffects_Shutdown();
    if (s_gpu) { GpuPresent_Shutdown(); s_gpu = 0; }
    if (s_frame_rgba) { SDL_free(s_frame_rgba); s_frame_rgba = NULL; }
    if (s_hud_layer)  { SDL_free(s_hud_layer);  s_hud_layer  = NULL; }
    if (s_renderer) { SDL_DestroyRenderer(s_renderer); s_renderer = NULL; }
    if (s_window)   { SDL_DestroyWindow(s_window);     s_window = NULL; }
}

/* Which display the window is on. It decides the picture's width and the refresh the pacing
 * keys on, both taken at start-up -- a window moved to another monitor kept its first one's
 * (a 16:10 laptop's picture on a 21:9 monitor, even fullscreen: a tester, macOS, 2026-10-31).
 * Checked on every window event: SDL_WINDOWEVENT_DISPLAY_CHANGED where SDL has it (2.0.18+),
 * a move or resize anywhere. */
static int window_is_fullscreen(void);
static void check_display(void)
{
#ifndef SWOS_WASM_BUILD
    if (!s_window)
        return;
    const int d = SDL_GetWindowDisplayIndex(s_window);
    if (d < 0 || d == s_display_index)
        return;
    const int first = s_display_index < 0;
    s_display_index = d;
    SDL_DisplayMode dm;
    if (first || SDL_GetDesktopDisplayMode(d, &dm) != 0)
        return;
    fprintf(stderr, "[video] the window is on display %d now: %dx%d @%dHz\n", d, dm.w, dm.h, dm.refresh_rate);
    {   /* (the next start opens there: [video] screen, MONITOR) */
        extern PlatformInitOptions *g_arcadeOpts;
        extern const char *g_arcadeIniPath;
        if (g_arcadeOpts && g_arcadeOpts->screen != d) {
            g_arcadeOpts->screen = d;
            if (g_arcadeIniPath)
                Settings_Save(g_arcadeOpts, g_arcadeIniPath);
        }
    }
    if (dm.refresh_rate > 0)
        s_display_hz = dm.refresh_rate;
    {
        extern void Video_DisplayChanged(int dw, int dh);
        Video_DisplayChanged(dm.w, dm.h);
    }
    /* AUTO: the scale this monitor takes (a window moved from a laptop to a big screen). */
    if (s_win_scale_auto && s_pinned_w <= 0 && !window_is_fullscreen() &&
        !(SDL_GetWindowFlags(s_window) & SDL_WINDOW_MAXIMIZED) &&
        Platform_WindowScaleMax() != s_win_scale_current)
        Platform_SetWindowScale(0);
    else if (s_stretch && s_stretch_w <= 0)
        Platform_ViewChanged();         /* (STRETCH, AUTO's shape: this monitor's) */
#endif
}

/* Fullscreen, by SDL's flags or by the window covering its display. macOS's green button puts the
 * window in a fullscreen Space without setting SDL's flags (SDL 2.30: only SDL_SetWindowFullscreen
 * sets them), so a resize there "for the windowed size" shrank the window inside the Space: the
 * picture top-left at its windowed size, black around it -- the first fullscreen after moving to
 * another monitor, whose display change is seen as the Space opens (issue #5). */
static int window_is_fullscreen(void)
{
    if (SDL_GetWindowFlags(s_window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP))
        return 1;
#ifndef SWOS_WASM_BUILD
    {
        SDL_Rect b;
        int w = 0, h = 0;
        const int d = SDL_GetWindowDisplayIndex(s_window);
        SDL_GetWindowSize(s_window, &w, &h);
        if (d >= 0 && SDL_GetDisplayBounds(d, &b) == 0 && b.w > 0 && w >= b.w && h >= b.h)
            return 1;
    }
#endif
    return 0;
}

void Platform_ToggleFullscreen(void)
{
#ifdef SWOS_WASM_BUILD
    /* The web: the page does Alt+Enter itself (wasm/shell.html), as its fullscreen button does --
     * the canvas scaled by the page, never resized. SDL's own fullscreen resized the canvas to the
     * screen and, leaving it, left SDL with the screen's size: a black picture (2026-11-08). */
    return;
#endif
    if (!s_window) return;
    Uint32 flags = SDL_GetWindowFlags(s_window);
    int currently_fullscreen =
        (flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) != 0;

    if (currently_fullscreen) {
        const int d = SDL_GetWindowDisplayIndex(s_window);     /* (asked while it still covers it) */
        SDL_SetWindowFullscreen(s_window, 0);
        /* Back to the size the window actually had: the one [video] resolution
         * named, or the scale when it said 'auto'. */
        if (s_pinned_w > 0 && s_pinned_h > 0)
            SDL_SetWindowSize(s_window, s_pinned_w, s_pinned_h);
        else {
            /* (AUTO's scale for this monitor, a chosen one no bigger than fits: a game started in
             *  fullscreen had never sized a window, and AUTO stood at the most there is -- a window
             *  of 8x, larger than the screen and stuck there, 2026-12-07) */
            const int most = Platform_WindowScaleMax();
            if (s_win_scale_auto || s_win_scale_current > most)
                s_win_scale_current = most;
            SDL_SetWindowSize(s_window,
                window_w(s_win_scale_current),
                _screen_height * s_win_scale_current);
        }
        /* The window in the middle of the monitor it covered: where SDL puts it back is where a
         * window stood before the fullscreen -- for a game started in fullscreen nowhere it ever
         * was, and it came out beyond the screen's edge (2026-12-07). */
        if (d >= 0)
            SDL_SetWindowPosition(s_window, SDL_WINDOWPOS_CENTERED_DISPLAY(d), SDL_WINDOWPOS_CENTERED_DISPLAY(d));
        SDL_ShowCursor(SDL_ENABLE);
    } else {
        /* Toggle into the flavour the user launched with. If they
         * launched windowed, default to DESKTOP-style fullscreen since
         * that's the friendlier of the two. */
        Uint32 fs_flag = (s_fullscreen_mode == PLATFORM_FULLSCREEN_EXCLUSIVE)
                         ? SDL_WINDOW_FULLSCREEN
                         : SDL_WINDOW_FULLSCREEN_DESKTOP;
        if (fs_flag == SDL_WINDOW_FULLSCREEN)
            exclusive_in_desktop_mode();
        SDL_SetWindowFullscreen(s_window, fs_flag);
        SDL_ShowCursor(SDL_DISABLE);
    }
}

/* ---- SWOS 2020's VIDEO OPTIONS (SWOS 2020 port, agent A; src/settings_menus.c) ----
 * WINDOW MODE: windowed, or one of the two fullscreens, now -- what Alt+Enter toggles between,
 * picked by name. The kind of fullscreen is also what the next Alt+Enter goes to. */
void Platform_SetFullscreenMode(PlatformFullscreenMode mode)
{
#ifdef SWOS_WASM_BUILD
    (void)mode;
    return;                             /* (the page owns fullscreen: Platform_ToggleFullscreen) */
#else
    if (!s_window)
        return;
    if (mode != PLATFORM_FULLSCREEN_NONE)
        s_fullscreen_mode = mode;
    if (mode == Platform_GetFullscreenMode())
        return;
    if (mode == PLATFORM_FULLSCREEN_NONE) {
        Platform_ToggleFullscreen();    /* (back to the window's own size) */
        return;
    }
    if (mode == PLATFORM_FULLSCREEN_EXCLUSIVE)
        exclusive_in_desktop_mode();
    SDL_SetWindowFullscreen(s_window, mode == PLATFORM_FULLSCREEN_EXCLUSIVE ? SDL_WINDOW_FULLSCREEN
                                                                            : SDL_WINDOW_FULLSCREEN_DESKTOP);
    SDL_ShowCursor(SDL_DISABLE);
#endif
}

/* The picture's pixel under the window's point wx, wy (the letterbox and the scaling undone,
 * as SDL draws the picture): 0 when it is on the picture (menu_mouse.c). */
int Platform_MouseToPicture(int wx, int wy, int *x, int *y)
{
    if (s_gpu) {        /* the window's point -> the drawable's -> the picture's (gpu_present.c) */
        int ww = 0, wh = 0, dw = 0, dh = 0;
        float px, py, pw, ph;
        SDL_GetWindowSize(s_window, &ww, &wh);
        GpuPresent_OutputSize(&dw, &dh);
        GpuPresent_PictureRect(&px, &py, &pw, &ph);
        if (ww <= 0 || wh <= 0 || pw <= 0.0f || ph <= 0.0f)
            return -1;
        const float fx = ((float)wx * dw / ww - px) / pw * _screen_width;
        const float fy = ((float)wy * dh / wh - py) / ph * _screen_height;
        *x = (int)SDL_floorf(fx);
        *y = (int)SDL_floorf(fy);
        return fx >= 0.0f && fy >= 0.0f && *x < _screen_width && *y < _screen_height ? 0 : -1;
    }
#if SDL_VERSION_ATLEAST(2, 0, 18)
    float lx, ly, px, py, pw, ph;
    if (!s_renderer)
        return -1;
    if (Platform_CropRect(&px, &py, &pw, &ph)) {        /* (placed by hand: no logical size to ask) */
        int ww = 0, wh = 0, dw = 0, dh = 0;
        SDL_GetWindowSize(s_window, &ww, &wh);
        output_size(&dw, &dh);
        if (ww <= 0 || wh <= 0)
            return -1;
        lx = ((float)wx * dw / ww - px) / pw * _screen_width;
        ly = ((float)wy * dh / wh - py) / ph * _screen_height;
    } else
        SDL_RenderWindowToLogical(s_renderer, wx, wy, &lx, &ly);
    *x = (int)lx;
    *y = (int)ly;
    return lx >= 0 && ly >= 0 && *x < _screen_width && *y < _screen_height ? 0 : -1;
#else
    (void)wx; (void)wy; (void)x; (void)y;
    return -1;
#endif
}

/* ---- launcher options (agent A) ----
 * AUTO CENTERING (SWOS 2020's --auto-centering, controls.cpp setAutoCenteringWindow): a window
 * resized, maximized or moved goes back to the middle of its display -- the one it is on now, so
 * dragging it to another monitor centres it there. Windowed only; [video] auto_centering. */
static int s_auto_center;
static void auto_centre(Uint8 event);

void Platform_SetAutoCentering(int on)
{
    s_auto_center = on != 0;
    if (s_auto_center)
        auto_centre(SDL_WINDOWEVENT_SIZE_CHANGED);
}

static void auto_centre(Uint8 event)
{
#if !defined(SWOS_WASM_BUILD) && !defined(SWOS_MOBILE_BUILD)
    int d;
    if (!s_auto_center || !s_window || window_is_fullscreen())
        return;
    if (event != SDL_WINDOWEVENT_SIZE_CHANGED && event != SDL_WINDOWEVENT_MAXIMIZED &&
        event != SDL_WINDOWEVENT_MOVED)
        return;
    if (SDL_GetWindowFlags(s_window) & SDL_WINDOW_MAXIMIZED)
        return;                         /* (a maximized window fills its display already) */
    d = SDL_GetWindowDisplayIndex(s_window);
    if (d < 0)
        d = 0;
    {
        SDL_Rect r;
        int w, h, x, y;
        if (SDL_GetDisplayBounds(d, &r) != 0)     /* (what SDL_WINDOWPOS_CENTERED_DISPLAY centres in) */
            return;
        SDL_GetWindowSize(s_window, &w, &h);
        SDL_GetWindowPosition(s_window, &x, &y);
        if (x != r.x + (r.w - w) / 2 || y != r.y + (r.h - h) / 2)
            SDL_SetWindowPosition(s_window, SDL_WINDOWPOS_CENTERED_DISPLAY(d), SDL_WINDOWPOS_CENTERED_DISPLAY(d));
    }
#else
    (void)event;
#endif
}

/* The mouse cursor over the window: shown in a menu while the mouse is used (menu_mouse.c). */
void Platform_ShowMouseCursor(int on)
{
    if ((SDL_ShowCursor(SDL_QUERY) == SDL_ENABLE) != (on != 0))
        SDL_ShowCursor(on ? SDL_ENABLE : SDL_DISABLE);
}

int Platform_GetWindowScale(void)
{
    return s_win_scale_current;
}

int Platform_WindowScaleAuto(void) { return s_win_scale_auto; }

/* SMOOTH SCROLLING and SCALING at once: both are read at every frame presented. */
int Platform_RendererInUse(void)
{
    return s_gpu ? PLATFORM_RENDERER_ACCEL : s_renderer_is_hw && !s_sw_draw ? PLATFORM_RENDERER_SDL
                                                                            : PLATFORM_RENDERER_SOFTWARE;
}

void Platform_SetSubpixelScroll(int on)
{
    s_subpixel_wanted = on ? 1 : 0;
    s_subpixel_scroll = s_subpixel_wanted && !s_sw_draw;   /* (not on SDL's software renderer: s_sw_draw) */
}
void Platform_SetScalingSmooth(int on)  { s_scaling_smooth = on ? 1 : 0; apply_picture_scaling(); }
void Platform_SetPixelPerfect(int on)   { s_pixel_perfect = on ? 1 : 0; apply_picture_scaling(); }

int Platform_DisplayCount(void)
{
#ifndef SWOS_WASM_BUILD
    const int n = SDL_GetNumVideoDisplays();
    return n > 0 ? n : 1;
#else
    return 1;
#endif
}

int Platform_WindowDisplay(void)
{
    const int d = s_window ? SDL_GetWindowDisplayIndex(s_window) : 0;
    return d > 0 ? d : 0;
}

void Platform_DisplayDesc(int display, char *out, int cap)
{
    SDL_DisplayMode dm;
    if (SDL_GetDesktopDisplayMode(display, &dm) == 0)
        snprintf(out, (size_t)cap, "%dX%d", dm.w, dm.h);
    else
        snprintf(out, (size_t)cap, "?");
}

void Platform_MoveToDisplay(int display)
{
#ifndef SWOS_WASM_BUILD
    if (!s_window || display < 0 || display >= Platform_DisplayCount())
        return;
    const Uint32 fsFlags = SDL_GetWindowFlags(s_window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (fsFlags)
        SDL_SetWindowFullscreen(s_window, 0);           /* (a fullscreen window cannot be moved) */
    if (SDL_GetWindowFlags(s_window) & SDL_WINDOW_MAXIMIZED)
        SDL_RestoreWindow(s_window);
    SDL_SetWindowPosition(s_window, SDL_WINDOWPOS_CENTERED_DISPLAY(display), SDL_WINDOWPOS_CENTERED_DISPLAY(display));
    if (fsFlags) {
        if (fsFlags == SDL_WINDOW_FULLSCREEN)
            exclusive_in_desktop_mode();                /* (that monitor's) */
        SDL_SetWindowFullscreen(s_window, fsFlags);
    } else if (s_win_scale_auto && s_pinned_w <= 0)
        Platform_SetWindowScale(0);                     /* (that monitor's scale, centred there) */
    fprintf(stderr, "[video] window moved to monitor %d\n", display + 1);
    check_display();
#else
    (void)display;
#endif
}

/* The most whole times the picture, framed (title bar and borders), fits the usable area of the
 * monitor the window is on -- what Platform_Init's fit does at the start, for any time after. */
int Platform_WindowScaleMax(void)
{
#ifndef SWOS_WASM_BUILD
    SDL_Rect ub, db;
    int s = kWinScaleMax, bt = 0, bl = 0, bb = 0, br = 0;
    const int d = s_window ? SDL_GetWindowDisplayIndex(s_window) : 0;
    if (d < 0 || SDL_GetDisplayUsableBounds(d, &ub) != 0 || ub.w <= 0 || ub.h <= 0)
        return s_win_scale_current;
    if (SDL_GetDisplayBounds(d, &db) == 0 && db.w > 0 && db.h > 0) {
        if (ub.w > db.w) ub.w = db.w;   /* (a driver's whole virtual desktop: Platform_Init) */
        if (ub.h > db.h) ub.h = db.h;
    }
    if (s_window)
        SDL_GetWindowBordersSize(s_window, &bt, &bl, &bb, &br);
    while (s > 1 && (window_w(s) + bl + br > ub.w || _screen_height * s + bt + bb > ub.h))
        s--;
    return s;
#else
    return s_win_scale_current;
#endif
}

PlatformFullscreenMode Platform_GetFullscreenMode(void)
{
    /* Return the *current* mode, not the launch one — Alt+Enter at
     * runtime can land us in fullscreen even if we launched windowed,
     * and we want SWOS.ini to remember that. The mode value reflects
     * the SDL window flags right now. */
    if (s_window) {
        Uint32 flags = SDL_GetWindowFlags(s_window);
        if (flags & SDL_WINDOW_FULLSCREEN) {
            /* Distinguish DESKTOP (FULLSCREEN_DESKTOP includes FULLSCREEN
             * bit) from EXCLUSIVE (FULLSCREEN bit set, DESKTOP bit not). */
            if ((flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP)
                return PLATFORM_FULLSCREEN_DESKTOP;
            return PLATFORM_FULLSCREEN_EXCLUSIVE;
        }
    }
    return PLATFORM_FULLSCREEN_NONE;
}

void Platform_ViewChanged(void)
{
    if (!s_renderer && !s_gpu) return;
    apply_picture_scaling();

    /* And the WINDOW follows the view, so the picture keeps its whole-pixel
     * scale instead of being letterboxed inside a window sized for the other
     * one: 336x272 x3 in the menus, 320x200 x3 in a DOS-view match. The window
     * used to stay put, which left bars in the match -- and then a trip through
     * fullscreen "fixed" it, because the restore recomputes from the CURRENT
     * view. Two sizes for the same state is worse than a window that resizes.
     *
     * Not when fullscreen (SDL letterboxes, which is right), and not when
     * [video] resolution pinned a client area -- that was asked for by name. */
    if (!s_window || s_pinned_w > 0 || full_screen_now()) return;
    {   /* (a picture of another size: AUTO's scale for it, a chosen one no bigger than fits) */
        const int most = Platform_WindowScaleMax();
        if (s_win_scale_auto || s_win_scale_current > most)
            s_win_scale_current = most;
    }
    SDL_SetWindowSize(s_window,
                      window_w(s_win_scale_current),
                      _screen_height * s_win_scale_current);
}

/* VIDEO OPTIONS' PICTURE SHAPE changed (w x h, 0 x 0 AUTO): with STRETCH the window takes it now. */
/* STRETCH on or off while the game runs (VIDEO OPTIONS, between ORIGINAL and a stretched shape):
 * the picture is the same one either way, so only the window's shape and the scaling change --
 * the window kept the stretched shape until the next start. */
void Platform_SetStretch(int on)
{
    if (s_stretch == (on != 0))
        return;
    s_stretch = on != 0;
    Platform_ViewChanged();
}

void Platform_SetStretchShape(int w, int h)
{
    s_stretch_w = w > 0 && h > 0 ? w : 0;
    s_stretch_h = w > 0 && h > 0 ? h : 0;
    if (s_stretch)
        Platform_ViewChanged();
}

void Platform_SetWindowScale(int scale)
{
    if (!s_window) return;
#ifdef SWOS_OGXBOX_BUILD
    return;                         /* (the TV is the window: nothing to scale) */
#endif
    const int most = Platform_WindowScaleMax();
    s_win_scale_auto = scale <= 0;
    if (scale < 1 || scale > most)      /* (AUTO, or more than the monitor takes) */
        scale = most;
    s_win_scale_current = scale;
    fprintf(stderr, "[video] window scale %s%dx (the monitor takes %dx)\n",
            s_win_scale_auto ? "AUTO: " : "", scale, most);
    /* Choosing a scale by hand overrides whatever [video] resolution pinned, and
     * keeps it overridden for the rest of the session -- otherwise the next
     * fullscreen round trip would undo what the player just pressed. */
    s_pinned_w = s_pinned_h = 0;
    /* Only resize when actually windowed — fullscreen ignores the size
     * (SDL_RenderSetLogicalSize handles letterboxing for us). */
    if (!window_is_fullscreen()) {
        /* A maximized window keeps its size whatever is asked: back to a plain one first. */
        if (SDL_GetWindowFlags(s_window) & SDL_WINDOW_MAXIMIZED)
            SDL_RestoreWindow(s_window);
        SDL_SetWindowSize(s_window,
            window_w(scale),
            _screen_height * scale);
        /* Re-centre on the desktop after a size change so a 4× window
         * doesn't end up clipped against the bottom-right of the screen. */
        {   /* (on the monitor it is on: SDL_WINDOWPOS_CENTERED is the first monitor's) */
            int d = SDL_GetWindowDisplayIndex(s_window);
            if (d < 0) d = 0;
            SDL_SetWindowPosition(s_window, SDL_WINDOWPOS_CENTERED_DISPLAY(d), SDL_WINDOWPOS_CENTERED_DISPLAY(d));
        }
    }
}

/* ---- Palette refresh ---------------------------------------------- */
/* The Amiga copper list contains "MOVE COLORxx, value" pairs. The value is
 * either 0x0RGB (OCS, 12-bit) or split high/low across two MOVE pairs (AGA).
 * For now we extract OCS-style. AGA support comes when we wire up the
 * copperlist offsets COP_PAL_B*_C*_OFF. */
/* The palette entry nearest an RGB colour, in the palette last shown: for a debugging
 * overlay drawn into the 8bpp frame (the playback page's prediction lines, replay_v2.c).
 * Entry 0 is left out -- it is the colour nothing is drawn with. */
uint8_t Platform_NearestColour(uint8_t r, uint8_t g, uint8_t b)
{
    int32_t i, best = 1, bestD = 0x7FFFFFFF;
    for (i = 1; i < 256; i++) {
        int32_t dr = s_palette[i].r - r, dg = s_palette[i].g - g, db = s_palette[i].b - b;
        int32_t d = dr * dr + dg * dg + db * db;
        if (d < bestD) {
            bestD = d;
            best = i;
        }
    }
    return (uint8_t)best;
}

void Platform_PaletteColour(uint8_t index, uint8_t *r, uint8_t *g, uint8_t *b)
{
    *r = s_palette[index].r;
    *g = s_palette[index].g;
    *b = s_palette[index].b;
}

/* ---- a cutscene over the whole picture (the PC cutscenes mod: ModApi_Cutscene*, src/mod_api.c) ----
 * While one is up, the presenter shows its picture and palette instead of the game's frame and
 * copper palette: the game's frame buffers and palette are never touched, so the menu under it is
 * there again, as it was, the moment it ends. Nothing drawn over the game's frame is drawn over
 * it either (the mods' frameDrawn, the menus' backdrop and opacity, the HUD layer, the overlays of
 * the online menus and the credits): the CRT effects, the FPS counter and the touch controls are. */
static uint8_t *s_cut_buf;
static size_t   s_cut_cap;
static SDL_Color s_cut_pal[256];

static void cutscene_show_locked(const uint8_t *pixels, int w, int h, const uint8_t *rgb, int level);

void Platform_CutsceneShow(const uint8_t *pixels, int w, int h, const uint8_t *rgb, int level)
{
    if (s_render_mtx)
        SDL_LockMutex(s_render_mtx);    /* (the timer thread's fallback render reads it too) */
    cutscene_show_locked(pixels, w, h, rgb, level);
    if (s_render_mtx)
        SDL_UnlockMutex(s_render_mtx);
}

/* An upscaled clip's frame (Platform_CutsceneShowHD): RGBA at its own size, drawn over the picture
 * where the original clip is -- the whole picture, stretched -- at the window's resolution
 * (draw_overlays: gfx.h, either presenter). The picture under it is black. */
static const uint8_t *s_cut_hd;
static int      s_cut_hdW, s_cut_hdH, s_cut_hdOrigW, s_cut_hdOrigH, s_cut_hdLevel;
static uint32_t s_cut_hdSerial, s_cut_hdUploaded;
static GfxTexture *s_cut_hdTex;
static int      s_cut_hdTexW, s_cut_hdTexH;

void Platform_CutsceneShowHD(const uint8_t *rgba, int w, int h, int origW, int origH, int level, int changed)
{
    static const uint8_t black[768];
    if (s_render_mtx)
        SDL_LockMutex(s_render_mtx);
    if (!rgba) {
        s_cut_hd = NULL;
        cutscene_show_locked(NULL, 0, 0, NULL, 0);
    } else {
        s_cut_hd = rgba;
        s_cut_hdW = w;
        s_cut_hdH = h;
        s_cut_hdOrigW = origW;
        s_cut_hdOrigH = origH;
        s_cut_hdLevel = level < 0 ? 0 : level > 256 ? 256 : level;
        if (changed)
            s_cut_hdSerial++;
        {   /* (the picture under it: black -- one blank frame of the original's size) */
            static uint8_t *blank;
            static size_t blankCap;
            const size_t need = (size_t)origW * (size_t)origH;
            if (need > blankCap) {
                free(blank);
                blank = (uint8_t *)calloc(need, 1);
                blankCap = blank ? need : 0;
            }
            if (blank)
                cutscene_show_locked(blank, origW, origH, black, 256);
        }
    }
    if (s_render_mtx)
        SDL_UnlockMutex(s_render_mtx);
}

/* (draw_overlays, first: under the CRT effects and the FPS counter) */
static void cutscene_hd_draw(void)
{
    if (!s_cut_on || !s_cut_hd)
        return;
    if (!s_cut_hdTex || s_cut_hdTexW != s_cut_hdW || s_cut_hdTexH != s_cut_hdH) {
        if (s_cut_hdTex)
            Gfx_DestroyTexture(s_cut_hdTex);
        s_cut_hdTex = Gfx_CreateTexture(s_cut_hdW, s_cut_hdH, 1);
        s_cut_hdTexW = s_cut_hdW;
        s_cut_hdTexH = s_cut_hdH;
        s_cut_hdUploaded = s_cut_hdSerial - 1;
    }
    if (!s_cut_hdTex)
        return;
    if (s_cut_hdUploaded != s_cut_hdSerial) {
        Gfx_UpdateTexture(s_cut_hdTex, s_cut_hd, s_cut_hdW * 4);
        s_cut_hdUploaded = s_cut_hdSerial;
    }
    /* (stretched over the whole picture, as the original clip is: cutscene_show_locked) */
    const float x = 0.0f, y = 0.0f, x1 = (float)_screen_width, y1 = (float)_screen_height;
    const Uint8 l = (Uint8)(s_cut_hdLevel >= 256 ? 255 : s_cut_hdLevel);
    GfxVertex v[4];
    SDL_memset(v, 0, sizeof v);
    v[0].position.x = x;  v[0].position.y = y;  v[0].tex_coord.x = 0; v[0].tex_coord.y = 0;
    v[1].position.x = x1; v[1].position.y = y;  v[1].tex_coord.x = 1; v[1].tex_coord.y = 0;
    v[2].position.x = x1; v[2].position.y = y1; v[2].tex_coord.x = 1; v[2].tex_coord.y = 1;
    v[3].position.x = x;  v[3].position.y = y1; v[3].tex_coord.x = 0; v[3].tex_coord.y = 1;
    for (int i = 0; i < 4; i++) {
        v[i].color.r = v[i].color.g = v[i].color.b = l;
        v[i].color.a = 255;
    }
    static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
    Gfx_SetSpace(GFX_SPACE_PICTURE);
    Gfx_SetBlend(GFX_BLEND_NONE);
    Gfx_Geometry(s_cut_hdTex, v, 4, idx, 6);
    Gfx_SetBlend(GFX_BLEND_ALPHA);
}

static void cutscene_show_locked(const uint8_t *pixels, int w, int h, const uint8_t *rgb, int level)
{
    if (!pixels) {
        s_cut_on = 0;
        return;
    }
    const int sw = _screen_width, sh = _screen_height, stride = FRONTBUFFER_ROW_STRIDE_BYTES;
    const size_t need = (size_t)stride * (size_t)sh;
    if (need > s_cut_cap) {
        uint8_t *nb = (uint8_t *)realloc(s_cut_buf, need);
        if (!nb)
            return;
        s_cut_buf = nb;
        s_cut_cap = need;
    }
    if (level < 0) level = 0; else if (level > 256) level = 256;
    int black = 0, dark = 1 << 30;      /* (around the picture: its darkest colour) */
    for (int i = 0; i < 256; i++) {
        const int d = rgb[i * 3] + rgb[i * 3 + 1] + rgb[i * 3 + 2];
        if (d < dark) { dark = d; black = i; }
        s_cut_pal[i].r = (uint8_t)(rgb[i * 3] * level / 256);
        s_cut_pal[i].g = (uint8_t)(rgb[i * 3 + 1] * level / 256);
        s_cut_pal[i].b = (uint8_t)(rgb[i * 3 + 2] * level / 256);
        s_cut_pal[i].a = 255;
    }
    memset(s_cut_buf, black, need);
    {   /* stretched over the whole picture, whatever its width (Playa, 2026-11-20: no borders in
         * widescreen): each pixel the clip's nearest */
        for (int ty = 0; ty < sh; ty++) {
            const uint8_t *row = pixels + (size_t)(ty * h / sh) * w;
            uint8_t *out = s_cut_buf + (size_t)ty * stride;
            for (int tx = 0; tx < sw; tx++)
                out[tx] = row[tx * w / sw];
        }
    }
    (void)black;
    s_cut_on = 1;
}

/* Key presses, mouse buttons, pad buttons and touches since the start (the pump counts them):
 * a cutscene is skipped when this moves. */
static volatile uint32_t s_press_count;
uint32_t Platform_PressCount(void) { return s_press_count; }

/* A palette entry finer than the copper's 4 bits a channel (Platform_PaletteFine): kept while the
 * copper still holds the word it was given with, and for 100 ms -- a fade writing the entry, or the
 * caller stopping, ends it. */
static struct { uint16_t cop; uint8_t r, g, b, on; Uint64 at; } s_palFine[256];

void Platform_PaletteFine(int idx, uint16_t copperWord, uint8_t r, uint8_t g, uint8_t b)
{
    if (idx < 0 || idx > 255)
        return;
    s_palFine[idx].cop = copperWord;
    s_palFine[idx].r = r;
    s_palFine[idx].g = g;
    s_palFine[idx].b = b;
    s_palFine[idx].on = 1;
    s_palFine[idx].at = Platform_NowMs();
}

static void refresh_palette_from_copper(void)
{
    if (s_cut_on) {
        memcpy(s_palette, s_cut_pal, sizeof s_palette);
        return;
    }
    /* DOS graphics use the full 256-colour DOS palette, but ONLY during a
     * match. The intro, title and menu screens are still Amiga graphics and
     * need their normal Amiga (copper) palette — otherwise they render with the
     * wrong colours (olive backgrounds etc.). playGame is set at kickoff and
     * cleared when the match ends; playHighlightFlag does the same for HIL
     * highlight playback, which renders the in-match pitch/players but never
     * sets playGame. Either flag means the DOS pitch is on screen, so we must
     * use the DOS palette. (DOS menu backgrounds are a separate follow-up.) */
    extern volatile uint16_t _playGame, _playHighlightFlag;
    extern int32_t Pitch_DrawnThisMatch(void);
    extern void    Pitch_ResetDrawn(void);

    /* ... and only once the pitch is actually ON SCREEN, which is later than
     * "a match has started": _playGame is set on the first line of
     * StartMatchSequence, while the frontbuffer still holds the pre-match team
     * line-up that InitGameSaveTeams has yet to fade out. Without this the
     * line-up is displayed through the DOS PITCH palette for those frames --
     * the "distorted VS background for a frame or two" (reported 2026-09-22).
     * The highlights path avoids the same trap by setting its flag after the
     * fade (game_loop.c, ViewHighLightsMain); the live-match path cannot,
     * because _playGame means other things to the game logic, so the display
     * asks the pitch instead. */
    if (!_playGame && !_playHighlightFlag)
        Pitch_ResetDrawn();
    /* SWOS_VSDEBUG=1 counts the frames this gate saves. It is how the bug was
     * proved and is the cheapest regression check for it: on the rig path it
     * reports 1, and through the real menus one per frame of the VS fade. */
    {
        static int32_t dbg = -1, n;
        if (dbg < 0) dbg = getenv("SWOS_VSDEBUG") != NULL;
        if (dbg && _gDosGraphics && (_playGame || _playHighlightFlag)
            && !Pitch_DrawnThisMatch() && ++n <= 20)
            fprintf(stderr, "[vsdebug] blocked the DOS pitch palette before the pitch "
                            "was on screen (#%d)\n", n);
    }
    if (_gDosGraphics && (_playGame || _playHighlightFlag) && Pitch_DrawnThisMatch()) {
        /* The pitch-condition overlay keys off the low byte of
         * pitchNumberAndType (the high byte is which pitch graphic). */
        extern uint16_t _pitchNumberAndType;
        uint8_t rgb[768];
        DosGfx_BuildPalette((int)(_pitchNumberAndType & 0xFF), rgb);
        /* Apply the current fade level so fades work on the DOS palette like the
         * copper path does (g_fadeLevel: 0x80 bright .. 0 black; rgb*level/0x80).
         * DosGfx_BuildPalette rebuilds full-bright RGB each frame, so without
         * this scaling fade in/out had no visible effect on DOS pitches. */
        extern int g_fadeLevel;
        int fl = g_fadeLevel;
        if (fl < 0) fl = 0; else if (fl > 0x80) fl = 0x80;
        for (int i = 0; i < 256; ++i) {
            s_palette[i].r = (uint8_t)((rgb[i * 3 + 0] * fl) >> 7);
            s_palette[i].g = (uint8_t)((rgb[i * 3 + 1] * fl) >> 7);
            s_palette[i].b = (uint8_t)((rgb[i * 3 + 2] * fl) >> 7);
            s_palette[i].a = 255;
        }
        return;
    }
#ifdef AGA
    /* AGA: 256 colours across 8 banks of 32. WriteCopperPalette wrote each
     * bank's 32 value words starting at COP_PAL_Bx_C0_VAL_OFF with a 4-byte
     * stride (copper reg+val pairs), exactly like the OCS block below but for
     * 8 banks. Each value is a 12-bit 0x0RGB word; expand each nibble to 8-bit
     * (*17 maps 0xF→255). Fades are already baked into these copper values. */
    static const uint32_t aga_bank_val_off[8] = {
        COP_PAL_B0_C0_VAL_OFF, COP_PAL_B1_C0_VAL_OFF,
        COP_PAL_B2_C0_VAL_OFF, COP_PAL_B3_C0_VAL_OFF,
        COP_PAL_B4_C0_VAL_OFF, COP_PAL_B5_C0_VAL_OFF,
        COP_PAL_B6_C0_VAL_OFF, COP_PAL_B7_C0_VAL_OFF
    };
    for (int bank = 0; bank < 8; ++bank) {
        const uint8_t *base = _copperListBuffer + aga_bank_val_off[bank];
        for (int j = 0; j < 32; ++j) {
            uint16_t v = *(const uint16_t *)(base + j * 4);
            int idx = bank * 32 + j;
            s_palette[idx].r = (uint8_t)(((v >> 8) & 0x0F) * 17);
            s_palette[idx].g = (uint8_t)(((v >> 4) & 0x0F) * 17);
            s_palette[idx].b = (uint8_t)(((v >> 0) & 0x0F) * 17);
            s_palette[idx].a = 255;
            if (s_palFine[idx].on) {            /* (its finer colour, while it is still the one) */
                if (s_palFine[idx].cop == (v & 0x0FFF) && Platform_NowMs() - s_palFine[idx].at < 100) {
                    s_palette[idx].r = s_palFine[idx].r;
                    s_palette[idx].g = s_palFine[idx].g;
                    s_palette[idx].b = s_palFine[idx].b;
                } else
                    s_palFine[idx].on = 0;
            }
        }
    }
#else
    /* OCS: two palette blocks of 16 colours immediately at known offsets.
     * Each MOVE pair is 4 bytes [reg_word][value_word], we want value_word. */
    const uint16_t *cop = (const uint16_t *)_copperListBuffer;
    /* Bank 0 starts at COP_PAL_B0_C0_VAL_OFF (0x72). Each entry is 4 bytes. */
    const uint16_t *bank0 = (const uint16_t *)(_copperListBuffer + 0x72);
    for (int i = 0; i < 16; ++i) {
        uint16_t v = bank0[i * 2];          /* skip the [reg] word */
        uint8_t  r = (uint8_t)(((v >> 8) & 0x0F) * 17);
        uint8_t  g = (uint8_t)(((v >> 4) & 0x0F) * 17);
        uint8_t  b = (uint8_t)(((v >> 0) & 0x0F) * 17);
        s_palette[i].r = r;
        s_palette[i].g = g;
        s_palette[i].b = b;
        s_palette[i].a = 255;
    }
    (void)cop;
#endif
}

/* The frame to show (see chunky_to_rgba): the GPU presenter takes it as it is. */
/* The menus' true-colour backdrop (Platform_SetMenuBackdrop). For SDL's renderer, `s_bdSmall`
 * is the image covering the game's own frame size, sampled once per size. */
static const uint8_t *s_bd;
static int            s_bdW, s_bdH;
static uint32_t       s_bdSerial;
static uint32_t      *s_bdSmall;
static int            s_bdSmallW, s_bdSmallH;
static uint32_t       s_bdSmallSerial;

static int s_bdRule;                    /* Platform_SetMenuBackdropRule */
static int s_bdTint = 255;              /* the intro's fade: the backdrop's brightness, 0..255 */
void Platform_SetMenuBackdropRule(int rule) { s_bdRule = rule; }

void Platform_SetMenuBackdrop(const uint8_t *rgba, int w, int h)
{
    /* (a picture is new only when it is another one: none in between -- the intro's ends, the
     *  menus set the same picture again -- keeps the last one's serial, so the GPU keeps its
     *  texture: a 7680 x 2160 upload is ~380 ms, a stall as the main menu comes up) */
    static const uint8_t *s_bdLast;
    static int s_bdLastW, s_bdLastH;
    static uint32_t s_bdLastSum;
    if (s_render_mtx)
        SDL_LockMutex(s_render_mtx);    /* (the timer thread's fallback render reads it too) */
    if (rgba && w > 0 && h > 0) {
        /* (and a sample of it: another picture where a freed one was is new too) */
        uint32_t sum = 2166136261u;
        const size_t n = (size_t)w * (size_t)h;
        for (size_t k = 0; k < 256; k++) {
            uint32_t px;
            memcpy(&px, rgba + (n * k / 256) * 4, 4);
            sum = (sum ^ px) * 16777619u;
        }
        if (rgba != s_bdLast || w != s_bdLastW || h != s_bdLastH || sum != s_bdLastSum) {
            s_bdSerial++;
            s_bdLast = rgba;
            s_bdLastW = w;
            s_bdLastH = h;
            s_bdLastSum = sum;
        }
    }
    s_bd = rgba && w > 0 && h > 0 ? rgba : NULL;
    s_bdW = w;
    s_bdH = h;
    if (s_render_mtx)
        SDL_UnlockMutex(s_render_mtx);
}

int Platform_MenuBackdropOn(void)
{
    return s_bd != NULL;
}

/* The intro's backdrop (Platform_SetIntroBackdrop): the menus' picture behind the intro's pictures
 * (Playa, 2026-11-23), faded with them -- the presenter draws a picture as it is, so it gets a copy
 * darkened to the palette's fade level (g_fadeLevel, 0x80 bright .. 0 black), made again only when
 * the level changes. */
static const uint8_t *s_introSrc;
static int            s_introW, s_introH, s_introLevel = -1;
static uint8_t       *s_introFaded;

void Platform_SetIntroBackdrop(const uint8_t *rgba, int w, int h)
{
    /* Under the render lock: during the intro the TIMER thread draws (its wait loops never reach
     * WaitForVSync), and its backdrop_shown() reads and remakes s_introFaded -- freed here at the
     * intro's end. Unlocked, a frame drawn as the intro ended read the freed picture: SWOS United
     * crashed at the end of POWERED BY on testers' Windows PCs (2026-11-24). (SDL's mutex is
     * recursive: Platform_SetMenuBackdrop takes it again.) */
    if (s_render_mtx)
        SDL_LockMutex(s_render_mtx);
    s_introSrc = rgba && w > 0 && h > 0 ? rgba : NULL;
    s_introW = w;
    s_introH = h;
    s_introLevel = -1;
    if (!s_introSrc) {
        Platform_SetMenuBackdrop(NULL, 0, 0);
        free(s_introFaded);
        s_introFaded = NULL;
        s_bdTint = 255;
    }
    if (s_render_mtx)
        SDL_UnlockMutex(s_render_mtx);
}

static void intro_backdrop_update(void)
{
    extern int g_fadeLevel;
    const int level = g_fadeLevel < 0 ? 0 : g_fadeLevel > 0x80 ? 0x80 : g_fadeLevel;
    if (level == s_introLevel && s_bd == s_introSrc)
        return;
    /* (the fade a brightness the presenter draws it with: a darkened copy at each step was a
     *  7680 x 2160 picture copied and sent to the GPU again, the intro stalling, 2026-11-25) */
    s_introLevel = level;
    s_bdTint = level >= 0x80 ? 255 : level * 2;
    Platform_SetMenuBackdrop(s_introSrc, s_introW, s_introH);
}

/* The backdrop shows: there is one, and the menus are up (in a match or a replay the key colour
 * is anything) -- or the intro's (Platform_SetIntroBackdrop). */
static int backdrop_shown(void)
{
    extern int32_t ModApi_InMenus(void);
    extern int _gArcadeMode;
    if (s_introSrc) {
        intro_backdrop_update();
        return s_bd != NULL && !s_cut_on;
    }
    extern int32_t ReplayMenu_ExitMenuUp(void);
    return s_bd && !_gArcadeMode && (ModApi_InMenus() || ReplayMenu_ExitMenuUp()) && !s_cut_on;
}

/* The menus' fade over their backdrop picture: the game fades a menu in and out through its
 * palette, from and to black -- but the backdrop is a picture of its own, bright throughout, so
 * the menu's text and buttons came up black on it before they were white. Over the backdrop
 * the menu fades as its opacity instead: its palette full bright (the palette the fade steps
 * from, fade.c ApplyFadeStep), the fade's level its alpha (s_fadeA, 255 none) -- the GPU's
 * palette alpha, chunky_to_rgba's blend, the menus' own-colour pictures and their .png ones
 * (Platform_MenuFadeAlpha). Not the intro's backdrop: that one fades with the picture. Called
 * after refresh_palette_from_copper, each frame. */
static int s_fadeA = 255;
static uint32_t blend_argb(SDL_Color c, uint32_t under, int a);

static void menu_fade_over_backdrop(void)
{
    extern int g_fadeLevel;
    extern void *_paletteTable[];
    extern uint16_t _paletteIndex;
    extern volatile uint16_t _playGame, _playHighlightFlag;
    const int level = g_fadeLevel < 0 ? 0 : g_fadeLevel > 0x80 ? 0x80 : g_fadeLevel;
    s_fadeA = 255;
    if (level >= 0x80 || s_cut_on || s_introSrc || _playGame || _playHighlightFlag || !backdrop_shown())
        return;
    const uint16_t *pal = (const uint16_t *)_paletteTable[_paletteIndex];
    if (!pal)
        return;
    for (int i = 0; i < 256; i++) {
        const uint16_t v = pal[i];
        s_palette[i].r = (uint8_t)(((v >> 8) & 0x0F) * 17);
        s_palette[i].g = (uint8_t)(((v >> 4) & 0x0F) * 17);
        s_palette[i].b = (uint8_t)((v & 0x0F) * 17);
        s_palette[i].a = 255;
    }
    s_fadeA = level * 255 / 0x80;
}

int Platform_MenuFadeAlpha(void) { return s_fadeA; }

SDL_Color Platform_MenuFadeTint(void)
{
    extern int g_fadeLevel;
    const int fade = g_fadeLevel < 0 ? 0 : g_fadeLevel > 0x80 ? 0x80 : g_fadeLevel;
    const uint8_t lit = (uint8_t)(s_fadeA < 255 ? 255 : fade * 255 / 0x80);
    const SDL_Color c = { lit, lit, lit, (uint8_t)s_fadeA };
    return c;
}

/* An ARGB colour of the menu, its fade's alpha over the backdrop (`under`; NULL: the GPU's,
 * drawn under -- the alpha kept). */
static uint32_t fade_over(uint32_t argb, const uint32_t *under, int fadeA)
{
    if (fadeA >= 255)
        return argb;
    if (under) {
        const SDL_Color c = { (uint8_t)(argb >> 16), (uint8_t)(argb >> 8), (uint8_t)argb, 255 };
        return blend_argb(c, *under, fadeA);
    }
    return ((((argb >> 24) * (uint32_t)fadeA) / 255u) << 24) | (argb & 0xFFFFFFu);
}

/* The backdrop at w x h, covering it (cropped to its aspect, centred): ARGB, for SDL's renderer. */
static const uint32_t *backdrop_small(int w, int h)
{
    static int smallTint = -1, smallRule = -1;
    static float smallPs = -1.0f;
    float ps = 1.0f;                    /* (screen pixels a picture pixel: the window's scale) */
    if (s_renderer) {
        float sy = 1.0f;
        SDL_RenderGetScale(s_renderer, &ps, &sy);
        ps = sy > 0.0f ? sy : ps;
    }
    if (s_bdSmall && s_bdSmallW == w && s_bdSmallH == h && s_bdSmallSerial == s_bdSerial &&
        smallTint == s_bdTint && smallRule == s_bdRule && (s_bdRule == 0 || smallPs == ps))
        return s_bdSmall;
    smallTint = s_bdTint;
    smallRule = s_bdRule;
    smallPs = ps;
    {   /* (kept for a smaller frame: freed after a match and asked for again, the original Xbox had
         *  no room for it and the menus lost their picture, 2026-12-12) */
        static size_t room;
        const size_t need = (size_t)w * (size_t)h * 4;
        if (!s_bdSmall || room < need) {
            free(s_bdSmall);
            s_bdSmall = (uint32_t *)malloc(need);
            room = s_bdSmall ? need : 0;
        }
    }
    if (!s_bdSmall)
        return NULL;
    {
        /* (the frame's pixels are not square: it is shown at the window's aspect, so cover the
         * picture's display aspect -- the logical size's -- not w : h) */
        /* rule 0 covers the picture; rule 1 (ours): 1:1 to the screen at 3X, below 3X scaled with
         * the picture, scaled up only where it no longer fills -- in the frame's pixels: a frame
         * pixel is `ps` screen pixels */
#ifdef SWOS_OGXBOX_BUILD
        /* Original Xbox: a frame pixel is always a picture pixel, and the TV shows the part of the
         * frame Ogx_VisibleRect says (the menus' 484x272 as their middle 426x240). The backdrop
         * covers that part, the same size whatever the frame's: by the frame's own size it came
         * out smaller in the first menu frames after a match (still the match's 426x240), then
         * grew (a tester, 2026-12-03). */
        int vx, vy, vw, vh;
        (void)ps;
        Ogx_VisibleRect(w, h, &vx, &vy, &vw, &vh);
        {
            extern int Ogx_View240Width(void), Ogx_View240Height(void);
            if (vw > Ogx_View240Width())  vw = Ogx_View240Width();
            if (vh > Ogx_View240Height()) vh = Ogx_View240Height();
        }
        const float cover = SDL_max((float)vw / (float)s_bdW, (float)vh / (float)s_bdH);
        const float scale = s_bdRule == 1 ? SDL_max(1.0f, cover) : cover;   /* (ours pixel for pixel) */
#else
        const float cover = SDL_max((float)w * ps / (float)s_bdW, (float)h * ps / (float)s_bdH);
        const float base = ps / 3.0f < 1.0f ? ps / 3.0f : 1.0f;
        const float scale = s_bdRule == 1 ? SDL_max(base, cover) / ps
                                          : SDL_max((float)w / (float)s_bdW, (float)h / (float)s_bdH);
#endif
        const float cw = (float)w / scale, ch = (float)h / scale;
        const float x0 = ((float)s_bdW - cw) / 2.0f, y0 = ((float)s_bdH - ch) / 2.0f;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int sx = (int)(x0 + ((float)x + 0.5f) * cw / (float)w);
                int sy = (int)(y0 + ((float)y + 0.5f) * ch / (float)h);
                sx = sx < 0 ? 0 : sx >= s_bdW ? s_bdW - 1 : sx;
                sy = sy < 0 ? 0 : sy >= s_bdH ? s_bdH - 1 : sy;
                const uint8_t *p = s_bd + ((size_t)sy * s_bdW + sx) * 4;
                s_bdSmall[(size_t)y * w + x] = 0xFF000000u | ((uint32_t)(p[0] * s_bdTint / 255) << 16) |
                                               ((uint32_t)(p[1] * s_bdTint / 255) << 8) | (uint32_t)(p[2] * s_bdTint / 255);
            }
    }
    s_bdSmallW = w;
    s_bdSmallH = h;
    s_bdSmallSerial = s_bdSerial;
    return s_bdSmall;
}

/* ---- launcher options (agent B): DISPLAY OPTIONS' menu opacity and pixel filter ----
 * MENU OPACITY (SWOS 2020's --alpha-blending-menu, render.cpp updateMenuScreen*): in the menus the
 * frame's coloured parts -- buttons, boxes -- are blended over the backdrop at that opacity, its
 * text and frames left solid (SWOS 2020's colours 1, 2, 7, 9 and pure white). "The backdrop" is the
 * one the menu was drawn on: the backgrounds mod's picture where there is one (the GPU presenter
 * draws it under the frame and the palette's alpha does the rest), else the game's own backdrop
 * from the mask buffer DrawMenu copies it from (here, on the CPU). Never in a match, a replay or
 * the arcade.
 * PIXEL FILTER and CRT's shaders (include/pixel_filter.h) are slang presets the GPU presenter draws
 * (GpuPresent_SetOptionPreset), in place of the Retro TV mod's. It reads or changes nothing but the
 * picture shown. */
static int       s_menu_alpha = 255;    /* [video] menu_opacity as 0-255; 255 solid */

void Platform_SetDisplayOptions(const PlatformInitOptions *o)
{
    int a = o->menu_opacity;
    a = a < 0 ? 0 : a > 100 ? 100 : a;
    s_menu_alpha = (a * 255 + 50) / 100;
#ifndef SWOS_OGXBOX_BUILD         /* (no FILTER on the Xbox: an ini's left over is not used) */
    GpuPresent_SetOptionPreset(PixelFilter_Preset(o->pixel_filter, o->crt_shader), o->pixel_filter > 0);
#endif
    _gImprovedPitchPalette = o->improved_pitch_palette ? 1 : 0;
}

/* The menus' opacity this frame, 0-255: 255 (solid) outside the menus. */
static int menu_alpha_now(void)
{
    extern int32_t ModApi_InMenus(void);
    extern int _gArcadeMode;
    if (s_menu_alpha >= 255 || _gArcadeMode || !ModApi_InMenus() || s_cut_on)
        return 255;
    return s_menu_alpha;
}

/* A menu colour that stays solid at any opacity (SWOS 2020's: the text and the frames). */
static int menu_solid(int idx)
{
    const SDL_Color c = s_palette[idx];
    return idx == 1 || idx == 2 || idx == 7 || idx == 9 || (c.r == 255 && c.g == 255 && c.b == 255);
}

static uint32_t blend_argb(SDL_Color c, uint32_t under, int a)
{
    const int ur = (int)(under >> 16) & 255, ug = (int)(under >> 8) & 255, ub = (int)under & 255;
    const int r = (c.r * a + ur * (255 - a) + 127) / 255;
    const int g = (c.g * a + ug * (255 - a) + 127) / 255;
    const int b = (c.b * a + ub * (255 - a) + 127) / 255;
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static const uint8_t *frame_source(void)
{
    if (s_cut_on)
        return s_cut_buf;
    if (_usePlaneOffsetFlag != 0)
        return _frontbufferMaskBuffer;
    if (_useAltBaseFlag != 0)
        return (const uint8_t *)(uintptr_t)_frontbufferBasePtr;
    return (const uint8_t *)(uintptr_t)_frontbufferBaseAltPtr;
}

/* The 8bpp frame this present shows (frame_source), FRONTBUFFER_ROW_STRIDE_BYTES a row: for a
 * mod drawing over the picture from what it holds (ModDef frameDrawn). */
const uint8_t *Platform_FrameShown(void)
{
    return frame_source();
}

/* ---- 8bpp chunky → RGBA ------------------------------------------- */
/* The frontbuffer is now 1 byte per pixel (palette index). Each frame
 * we walk SCREEN_WIDTH x SCREEN_HEIGHT bytes and look each one up in
 * the current palette to write an ARGB8888 pixel into the streaming
 * SDL texture. Same shape as swos-port-c's `updateScreen`. */
static const uint8_t *frame_source(void);

/* ---- the menus' pictures in their own colours (Platform_TrueColourPixel) ----
 * A menu's picture (menu_extras.c: the main menu's logo, its TV, the icons) is drawn into the
 * 8bpp frame as each colour's nearest palette entry -- the menu palette has 16 steps a channel
 * and few greys, so a picture of many colours lost them (the TV's fifteen greys came out as a
 * few brownish ones). Beside that, each of its pixels gives its own colour here; the frame is
 * shown with it wherever the pixel still holds the entry it was drawn with (anything drawn on
 * top afterwards wins), darkened with the menus' fade. Given again every menu frame: a picture
 * not given for 100 ms out of the menus (a match) is gone; in them it stays, each pixel only where
 * the frame still holds its entry (the window moved on Windows: frames the menu did not draw). */
static uint32_t *s_tc;                  /* 0xRRGGBB | 0xFF000000 when set, per frame pixel */
static uint8_t  *s_tcIdx;               /* the palette entry the frame got there */
static int       s_tcW, s_tcH, s_tcCount;
static Uint64    s_tcStamp;

void Platform_TrueColourBegin(void)
{
    const int w = _screen_width, h = _screen_height;
    if (w != s_tcW || h != s_tcH || !s_tc) {
        SDL_free(s_tc);
        SDL_free(s_tcIdx);
        s_tc = (uint32_t *)SDL_calloc((size_t)w * (size_t)h, sizeof *s_tc);
        s_tcIdx = (uint8_t *)SDL_calloc((size_t)w * (size_t)h, 1);
        s_tcW = s_tc && s_tcIdx ? w : 0;
        s_tcH = s_tc && s_tcIdx ? h : 0;
    } else if (s_tcCount) {
        SDL_memset(s_tc, 0, (size_t)w * (size_t)h * sizeof *s_tc);
    }
    s_tcCount = 0;
    s_tcStamp = Platform_NowMs();
}

void Platform_TrueColourPixel(int x, int y, uint8_t index, uint32_t rgb)
{
    if (!s_tc || x < 0 || y < 0 || x >= s_tcW || y >= s_tcH)
        return;
    s_tc[(size_t)y * s_tcW + x] = 0xFF000000u | (rgb & 0xFFFFFFu);
    s_tcIdx[(size_t)y * s_tcW + x] = index;
    s_tcCount++;
}

static void chunky_to_rgba(uint32_t *dst, int dst_pitch_pixels)
{
    /* Double-buffer semantics — read the *completed* frame, not the
     * one the game is currently drawing into.
     *
     * `SwapBuffersAndCameraViewState()` runs at each VBlank and flips
     * the two pointers: post-swap, `frontbufferBasePtr` is the next
     * draw target (main thread is about to fill it), and
     * `frontbufferBaseAltPtr` is the just-finished frame. Reading
     * `frontbufferBasePtr` means we're reading the buffer main is
     * writing into — any async timer render or even a slow main-path
     * render will catch it half-complete and tear sprites. Reading
     * `frontbufferBaseAltPtr` gives us a stable completed frame and
     * also eliminates the 1-frame lag that the pre-swap ↔ post-swap
     * pointer aliasing hid. `useAltBaseFlag` inverts this when the
     * game code wants to display the drawing target directly (used by
     * transient overlay paths). */
    const uint8_t *fb = frame_source();
    if (!fb) return;

    /* Originally applied the Amiga copper Y offset:
     *     fb += cameraYMod320 * FRONTBUFFER_ROW_STRIDE_BYTES;
     * That simulates the Amiga's bitplane-base-pointer vertical scroll,
     * which the match code uses alongside incremental scroll-blits into
     * the wrap region (lines 200–272 of the 273-line frontbuffer).
     *
     * On SDL we now redraw the entire visible pitch to lines 0–199
     * each frame from the chunky tile bank (pitch.c:DrawChunkyPitch),
     * so applying cameraYMod320 here compounds two different scroll
     * schemes and produces "two pitch views stitched vertically"
     * flicker. Always read from line 0 on SDL; cameraYMod320 is
     * irrelevant to the chunky frontbuffer. */
    (void)_cameraYMod320;

    const uint32_t *bd = backdrop_shown() ? backdrop_small(_screen_width, _screen_height) : NULL;
    const int keyed = backdrop_shown();
    const int alpha = menu_alpha_now();     /* (launcher options, agent B: the menus' opacity) */
    const uint8_t *under = alpha < 255 && fb != _frontbufferMaskBuffer ? _frontbufferMaskBuffer : NULL;
    extern int g_fadeLevel;
    extern int32_t ModApi_InMenus(void);
    /* (in the menus as long as they are up: the window shows frames the menu did not draw -- moved
     *  on Windows, its loop held -- and each pixel is checked against its entry anyway) */
    const int tcOn = s_tcCount && s_tcW == _screen_width && s_tcH == _screen_height &&
                     (ModApi_InMenus() || Platform_NowMs() - s_tcStamp < 100);
    const int fadeA = keyed ? s_fadeA : 255;    /* (the fade as the menu's alpha over the backdrop) */
    const int tcFade = fadeA < 255 ? 0x80 : g_fadeLevel < 0 ? 0 : g_fadeLevel > 0x80 ? 0x80 : g_fadeLevel;
    if (!tcOn && !keyed && !under && fadeA >= 255) {
        /* Nothing but the palette (a match, most menus): one table look-up a pixel, the
         * same colours the loop below makes -- it costs a branch or four a pixel, which
         * on the original Xbox's 733 MHz CPU was a good part of a frame. */
        uint32_t lut[256];
        for (int i = 0; i < 256; i++)
            lut[i] = 0xFF000000u | ((uint32_t)s_palette[i].r << 16) | ((uint32_t)s_palette[i].g << 8) |
                     (uint32_t)s_palette[i].b;
        for (int y = 0; y < _screen_height; ++y) {
            const uint8_t *line = fb + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES;
            uint32_t      *out  = dst + (size_t)y * dst_pitch_pixels;
            for (int x = 0; x < _screen_width; ++x)
                out[x] = lut[line[x]];
        }
        return;
    }
    for (int y = 0; y < _screen_height; ++y) {
        const uint8_t *line = fb + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES;
        const uint8_t *uline = under ? under + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES : NULL;
        uint32_t      *out  = dst + (size_t)y * dst_pitch_pixels;
        const uint32_t *tc = tcOn ? s_tc + (size_t)y * s_tcW : NULL;
        const uint8_t  *tci = tcOn ? s_tcIdx + (size_t)y * s_tcW : NULL;
        for (int x = 0; x < _screen_width; ++x) {
            if (tc && tc[x] && tci[x] == line[x]) {     /* a menu picture's own colour */
                const uint32_t c = tc[x];
                const uint32_t px = 0xFF000000u | ((((c >> 16) & 0xFF) * (uint32_t)tcFade >> 7) << 16) |
                         ((((c >> 8) & 0xFF) * (uint32_t)tcFade >> 7) << 8) | ((c & 0xFF) * (uint32_t)tcFade >> 7);
                out[x] = fade_over(px, bd ? &bd[(size_t)y * _screen_width + x] : NULL, fadeA);
                continue;
            }
            if (keyed && line[x] == MENU_BACKDROP_KEY) {   /* the menus' true-colour backdrop */
                out[x] = bd ? bd[(size_t)y * _screen_width + x] : 0u;
                continue;
            }
            if (uline && uline[x] != line[x] && !menu_solid(line[x])) {
                const SDL_Color mc = s_palette[line[x]];
                uint32_t px;
                if (keyed && uline[x] == MENU_BACKDROP_KEY)
                    px = bd ? blend_argb(mc, bd[(size_t)y * _screen_width + x], alpha)
                            : ((uint32_t)alpha << 24) | ((uint32_t)mc.r << 16) | ((uint32_t)mc.g << 8) | mc.b;
                else {
                    const SDL_Color uc = s_palette[uline[x]];
                    px = blend_argb(mc, 0xFF000000u | ((uint32_t)uc.r << 16) | ((uint32_t)uc.g << 8) | uc.b, alpha);
                }
                out[x] = fade_over(px, bd ? &bd[(size_t)y * _screen_width + x] : NULL, fadeA);
                continue;
            }
            /* (one store a pixel, never read back: on the original Xbox `out` is the GPU's
             * write-combined texture, where a read costs as much as a cache miss) */
            SDL_Color c = s_palette[line[x]];
            uint32_t px = ((uint32_t)0xFFu << 24) |
                          ((uint32_t)c.r  << 16) |
                          ((uint32_t)c.g  <<  8) |
                          ((uint32_t)c.b  <<  0);
            if (fadeA < 255)
                px = fade_over(px, bd ? &bd[(size_t)y * _screen_width + x] : NULL, fadeA);
            out[x] = px;
        }
    }
}

/* For a mod painting the menus' boxes over the picture (dosmenus' PC look): what MENU OPACITY
 * shows through the frame's pixel at x, y. 1, with the colour under it (the game's backdrop's
 * entry, or the backdrop picture's pixel) and the opacity 0-255, where chunky_to_rgba (or the
 * GPU's palette alpha) blends that pixel: under 100 %, in the menus, a coloured part over
 * something else. 0 where it is solid. The mod mixes its own colour so: painted solid over the
 * picture, its boxes were solid at any opacity (Playa, 2026-11-26). */
/* Whether the menu shows anything through it now (MENU OPACITY under 100%): else
 * Platform_MenuUnder is 0 for every pixel, and a caller can leave it out. */
int Platform_MenuSeeThrough(void) { return menu_alpha_now() < 255; }

int Platform_MenuUnder(int x, int y, uint32_t *rgb, int *alpha)
{
    const int a = menu_alpha_now();
    const uint8_t *fb = frame_source();
    if (a >= 255 || !fb || fb == _frontbufferMaskBuffer || x < 0 || y < 0 ||
        x >= _screen_width || y >= _screen_height)
        return 0;
    const size_t at = (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES + (size_t)x;
    const uint8_t c = fb[at], u = _frontbufferMaskBuffer[at];
    if (u == c || menu_solid(c))
        return 0;
    if (backdrop_shown() && u == MENU_BACKDROP_KEY) {
        const uint32_t *bd = backdrop_small(_screen_width, _screen_height);
        if (!bd)
            return 0;
        *rgb = bd[(size_t)y * _screen_width + x] & 0xFFFFFFu;
    } else {
        const SDL_Color uc = s_palette[u];
        *rgb = ((uint32_t)uc.r << 16) | ((uint32_t)uc.g << 8) | uc.b;
    }
    *alpha = a;
    return 1;
}

/* Optional debug dump: every N frames write the converted chunky
 * frame to /tmp/swos_frame_NNNN.ppm. Enabled when the env var
 * SWOS_DUMP_FRAMES is set. Useful for headless smoke-testing. */
static int bytes_nonzero(const uint8_t *p, int n)
{
    int k = 0;
    for (int i = 0; i < n; ++i) if (p[i]) ++k;
    return k;
}

/* F12 screenshot writer. Called from Platform_RenderFrame while the
 * render mutex is held, so the ARGB buffer is guaranteed consistent.
 * The player's go to screenshots/ in their folder; a test's (the interval, the
 * autopilot, SWOS_SCREENSHOT_DIR) to `swos_shotNNN.png` in the working directory.
 * PNG (via stb_image_write) is used rather than BMP so review tools
 * can read the file directly without an external converter step. */
extern int stbi_write_png(char const *filename, int w, int h, int comp,
                          const void *data, int stride_in_bytes);

/* A player's screenshot said for three seconds: where it was saved. Over the picture in the
 * window's own pixels (draw_overlays), so no screenshot or recording carries it. */
static char     s_shot_note[1200];
static char     s_note_lead[32];        /* what stands before it ("Screenshot saved: "; "" a note of its own) */
static uint32_t s_shot_noted;           /* SDL_GetTicks() when it was written, 0 none */
static int      s_note_drawn;           /* this picture has it: a screenshot waits for the next one */

/* Shift is held (a key of the game's that has a second meaning with it: F8). */
/* (not Ctrl as well: Ctrl is the keyboard's fire) */
int32_t Platform_ShiftHeld(void) { return (SDL_GetModState() & KMOD_SHIFT) != 0; }

/* A line said the same way, for something the game did by itself (a world's mod turned on). */
void Platform_ShowNote(const char *text)
{
    snprintf(s_shot_note, sizeof s_shot_note, "%s", text ? text : "");
    s_note_lead[0] = '\0';
    s_shot_noted = SDL_GetTicks() | 1u;
}

static void draw_shot_note(void)
{
    extern int32_t MatchChat_DrawnPx(void);
    char line[1300];
    s_note_drawn = 0;
    if (!s_shot_noted || s_screenshot_key)     /* (a screenshot is due: its picture without the note) */
        return;
    const uint32_t age = SDL_GetTicks() - s_shot_noted;
    if (age > 3000) {
        s_shot_noted = 0;
        return;
    }
    const GfxSpace space = Gfx_Space();
    const GfxBlend blend = Gfx_Blend();
    Gfx_SetSpace(GFX_SPACE_OUTPUT);
    Gfx_SetBlend(GFX_BLEND_ALPHA);
    int ow, oh;
    Gfx_SpaceSize(&ow, &oh);
    int32_t px = oh / 38;
    if (px < 12) px = 12;
    if (px > 48) px = 48;
    if (MatchChat_DrawnPx())            /* (the chat is up: its size, the glyphs made once) */
        px = MatchChat_DrawnPx();
    if (ChatFont_Prepare(px) == 0) {
        const float alpha = age > 2500 ? 1.0f - (float)(age - 2500) / 500.0f : 1.0f;
        const float pad = SDL_floorf(px * 0.5f);
        const char *path = s_shot_note;
        snprintf(line, sizeof line, "%s%s", s_note_lead, path);
        /* (too long for the window: the path's end, from a folder on) */
        while (s_note_lead[0] && ChatFont_Measure(line, -1) > ow - 4 * pad && path[0]) {
            const char *next = strpbrk(path + 1, "/\\");
            if (!next)
                break;
            path = next;
            snprintf(line, sizeof line, "%s...%s", s_note_lead, path);
        }
        const float w = ChatFont_Measure(line, -1), h = (float)ChatFont_LineHeight();
        const SDL_FRect box = { SDL_floorf((ow - w) / 2) - pad, oh - h - 3 * pad, w + 2 * pad, h + pad };
        s_note_drawn = 1;
        Gfx_FillRect(&box, (SDL_Color){ 0, 0, 0, (Uint8)(170 * alpha) });
        ChatFont_Draw(box.x + pad, box.y + pad / 2, line, -1, (SDL_Color){ 255, 255, 255, (Uint8)(255 * alpha) });
    }
    Gfx_SetBlend(blend);
    Gfx_SetSpace(space);
}

/* Where a screenshot goes. The player's (a key): <player's folder>/screenshots/2026-08-10
 * 12_08_33.png, a second one of the same second numbered. A test's, or with SWOS_SCREENSHOT_DIR
 * (tests running side by side: each its own): swos_shotNNN.png. */
static void shot_path(char *path, size_t cap, int player)
{
    const char *dir = getenv("SWOS_SCREENSHOT_DIR");
    const char *user = swos_user_dir();
    if (player && !dir && user && user[0]) {
        char folder[1100], stamp[32];
        const time_t now = time(NULL);
        const struct tm *tm = localtime(&now);
        snprintf(folder, sizeof folder, "%s/screenshots", user);
#ifdef _WIN32
        _mkdir(folder);
#else
        mkdir(folder, 0755);
#endif
        if (!tm || !strftime(stamp, sizeof stamp, "%Y-%m-%d %H_%M_%S", tm))
            snprintf(stamp, sizeof stamp, "screenshot");
        snprintf(path, cap, "%s/%s.png", folder, stamp);
        for (int n = 2; n < 100; n++) {
            FILE *f = fopen(path, "rb");
            if (!f)
                break;
            fclose(f);
            snprintf(path, cap, "%s/%s (%d).png", folder, stamp, n);
        }
    } else
        snprintf(path, cap, "%s%sswos_shot%03d.png", dir ? dir : "", dir ? "/" : "", s_screenshot_index++);
}

/* The player's screenshot is said on the screen: where it went. */
static void shot_noted(const char *path)
{
    snprintf(s_shot_note, sizeof s_shot_note, "%s", path);
#ifdef _WIN32
    for (char *c = s_shot_note; *c; c++)
        if (*c == '/') *c = '\\';
#endif
    snprintf(s_note_lead, sizeof s_note_lead, "Screenshot saved: ");
    s_shot_noted = SDL_GetTicks() | 1u;
}

static void write_screenshot(const uint32_t *argb)
{
    /* stb_image_write wants RGBA byte order in memory. Our ARGB8888 SDL
     * buffer stores pixels as 0xAARRGGBB uint32, which on LE is bytes
     * BB,GG,RR,AA — i.e. BGRA in memory. Convert to RGBA before write. */
    const int N = _screen_width * _screen_height;
    uint8_t *rgba = (uint8_t *)malloc((size_t)N * 4);
    if (!rgba) {
        fprintf(stderr, "[screenshot] malloc failed\n");
        return;
    }
    /* The player's where the window cannot be read: the game's own pixels, with the menu's pictures -- the logo, the
     * buttons' icons -- put in as their pixel versions; they are drawn over the frame. A test's
     * shot stays the frame alone. */
    uint32_t *with = NULL;
    if (s_screenshot_request == 2 && (with = (uint32_t *)malloc((size_t)N * 4)) != NULL) {
        extern void MenuExtras_IntoShot(uint32_t *fb, int pitch, int hd);
        memcpy(with, argb, (size_t)N * 4);
        MenuExtras_IntoShot(with, _screen_width, 1);    /* (the HD copies: below, at the shot's size) */
        argb = with;
    }
    for (int i = 0; i < N; ++i) {
        uint32_t p = argb[i];
        rgba[i * 4 + 0] = (uint8_t)(p >> 16); /* R */
        rgba[i * 4 + 1] = (uint8_t)(p >>  8); /* G */
        rgba[i * 4 + 2] = (uint8_t)(p >>  0); /* B */
        rgba[i * 4 + 3] = 0xFF;               /* A (opaque) */
    }
    /* The player's: each pixel three times each way (kShotScale), so the picture is a size to
     * look at and still the game's pixels exactly -- 484 x 272 becomes 1452 x 816. */
    enum { kShotScale = 3 };
    int ow = _screen_width, oh = _screen_height;
    uint8_t *out = rgba;
    if (s_screenshot_request == 2) {
        uint8_t *big = (uint8_t *)malloc((size_t)N * 4 * kShotScale * kShotScale);
        if (big) {
            ow *= kShotScale;
            oh *= kShotScale;
            for (int y = 0; y < oh; y++) {
                const uint8_t *src = rgba + (size_t)(y / kShotScale) * _screen_width * 4;
                uint8_t *dst = big + (size_t)y * ow * 4;
                for (int x = 0; x < ow; x++)
                    memcpy(dst + (size_t)x * 4, src + (size_t)(x / kShotScale) * 4, 4);
            }
            out = big;
            {   /* the pictures shown as their HD copies, at this size: the logo as the window has it */
                extern void MenuExtras_IntoShotHD(uint8_t *rgba, int w, int h, int scale);
                MenuExtras_IntoShotHD(big, ow, oh, kShotScale);
            }
        }       /* (no memory for that size: the picture at 1x, without the HD copies) */
    }
    char path[1200];
    shot_path(path, sizeof path, s_screenshot_request == 2);
    if (stbi_write_png(path, ow, oh, 4, out, ow * 4)) {
        fprintf(stderr, "[screenshot] wrote %s (%dx%d%s)\n", path, ow, oh,
                out != rgba ? ", the game's pixels x3" : "");
        if (s_screenshot_request == 2)
            shot_noted(path);
    }
    else
        fprintf(stderr, "[screenshot] stbi_write_png %s failed\n", path);
    if (out != rgba)
        free(out);
    free(rgba);
    free(with);
}

/* ---- SWOS 2020's in-match volume keys and their two seconds on screen ---- */
static uint32_t s_volume_shown;         /* SDL_GetTicks() when a key changed one, 0 none */

void Platform_VolumeKey(int key)
{
    extern PlatformInitOptions *g_arcadeOpts;
    extern const char *g_arcadeIniPath;
    extern void AudioSDL_SetKindVolumes(int music, int chants, int commentary, int effects);
    PlatformInitOptions *o = g_arcadeOpts;
    if (!o)
        return;
    int *v = key < 2 ? &o->vol_chants : key < 4 ? &o->vol_commentary : &o->vol_effects;
    *v += (key & 1) ? 5 : -5;
    *v = *v < 0 ? 0 : *v > 100 ? 100 : *v;
    AudioSDL_SetKindVolumes(o->vol_music, o->vol_chants, o->vol_commentary, o->vol_effects);
    s_volume_shown = SDL_GetTicks() | 1u;
    if (g_arcadeIniPath)
        Settings_Save(o, g_arcadeIniPath);
}

/* The volumes over the match (showClockScoresAndOthers: three lines at the top left). From the
 * match's frame, after its sprites. */
void Platform_DrawVolumes(void)
{
    extern void *_charTables[];
    extern PlatformInitOptions *g_arcadeOpts;
    char buf[48];
    if (!s_volume_shown || !g_arcadeOpts)
        return;
    if (SDL_GetTicks() - s_volume_shown > 2000) {
        s_volume_shown = 0;
        return;
    }
    const PlatformInitOptions *o = g_arcadeOpts;
    snprintf(buf, sizeof buf, "   CHANTS VOLUME : %d%%", o->vol_chants);
    DrawMenuText(4, 30, 2, (uint8_t *)buf, (uint8_t *)_charTables[0]);
    snprintf(buf, sizeof buf, "   COMMENTARY VOLUME : %d%%", o->vol_commentary);
    DrawMenuText(4, 41, 2, (uint8_t *)buf, (uint8_t *)_charTables[0]);
    snprintf(buf, sizeof buf, "   BALL AND WHISTLE VOLUME : %d%%", o->vol_effects);
    DrawMenuText(4, 52, 2, (uint8_t *)buf, (uint8_t *)_charTables[0]);
}

/* A highlights scene was taken in a match that cannot show the black frame (an online one:
 * netplay_match.c): said for two seconds instead, under the volumes' lines. On this machine
 * alone, and drawn only -- never the match. */
static Uint32 s_highlight_noted;
void Platform_NoteHighlight(void) { s_highlight_noted = SDL_GetTicks() | 1u; }
void Platform_DrawHighlightNote(void)
{
    extern void *_charTables[];
    if (!s_highlight_noted)
        return;
    if (SDL_GetTicks() - s_highlight_noted > 2000) {
        s_highlight_noted = 0;
        return;
    }
    DrawMenuText(4, s_volume_shown ? 63 : 30, 2, (uint8_t *)"HIGHLIGHT SAVED", (uint8_t *)_charTables[0]);
}

/* Capture what is actually PRESENTED — not what was drawn into the framebuffer.
 *
 * write_screenshot() reads `fb`, which is UPSTREAM of present_frame_copy, so it
 * cannot see the scale, the sub-pixel shift, the HUD strip or the two-pass
 * path. That blind spot is not hypothetical: a framebuffer screenshot looked
 * perfect while the GPU was drawing nothing at all (11d4918, HUD layer never
 * presented). This reads the render output itself, after every draw and before
 * the swap, so it is the only capture that can verify a present-path change.
 *
 * SWOS_PRESENT_CAPTURE=N writes every Nth frame to swos_presentNNN.png at the
 * OUTPUT resolution (letterbox bars included). */
static int read_presented(uint8_t *px, int ow, int oh)
{
    int rc;
    if (s_gpu)
        return GpuPresent_ReadPixels(px, ow, oh);
    /* (it reads the viewport, which is the picture's and may be larger than the screen: the whole output) */
    SDL_RenderSetIntegerScale(s_renderer, SDL_FALSE);
    SDL_RenderSetLogicalSize(s_renderer, 0, 0);
    SDL_RenderSetScale(s_renderer, 1.0f, 1.0f);
    SDL_RenderSetViewport(s_renderer, NULL);
    rc = SDL_RenderReadPixels(s_renderer, NULL, SDL_PIXELFORMAT_ABGR8888, px, ow * 4);
    apply_picture_scaling();
    return rc;
}

static void capture_presented_frame(void)
{
    static int mod, count, presented;
    if (s_screenshot_key && !s_note_drawn) {    /* (the key came after the note was drawn: the next picture) */
        s_screenshot_key = 0;
        int ow = 0, oh = 0;
        if (s_gpu)
            GpuPresent_OutputSize(&ow, &oh);
        else if (SDL_GetRendererOutputSize(s_renderer, &ow, &oh) != 0)
            ow = oh = 0;
        uint8_t *px = ow > 0 && oh > 0 ? (uint8_t *)malloc((size_t)ow * oh * 4) : NULL;
        if (px && read_presented(px, ow, oh) == 0) {
            for (size_t i = 0; i < (size_t)ow * oh; i++)
                px[i * 4 + 3] = 0xFF;            /* (opaque: the bars' alpha is not the picture's) */
            char path[1200];
            shot_path(path, sizeof path, 1);    /* (the player's folder, named by its date) */
            if (stbi_write_png(path, ow, oh, 4, px, ow * 4)) {
                fprintf(stderr, "[screenshot] wrote %s (%dx%d, as the window shows it)\n", path, ow, oh);
                shot_noted(path);
            } else
                fprintf(stderr, "[screenshot] stbi_write_png %s failed\n", path);
        } else {
            /* (no picture to read back -- a renderer without it: the frame alone, as before) */
            fprintf(stderr, "[screenshot] could not read the window's picture: the frame instead\n");
            s_screenshot_request = 2;
        }
        free(px);
    }
    if (s_present_capture <= 0 || count >= 60) return;
    /* SWOS_PRESENT_CAPTURE_FROM=F: start at the F-th presented frame, so the 60 files
     * can be spent late in a run (after a match, say) rather than on the boot. */
    if (++presented < s_present_capture_from) return;
    if (++mod < s_present_capture) return;
    mod = 0;

    int ow = 0, oh = 0;
    if (s_gpu)
        GpuPresent_OutputSize(&ow, &oh);
    else if (SDL_GetRendererOutputSize(s_renderer, &ow, &oh) != 0)
        return;
    if (ow <= 0 || oh <= 0)
        return;

    /* ABGR8888 is 0xAABBGGRR, i.e. R,G,B,A byte order on a little-endian host —
     * exactly what stb_image_write wants, so no conversion pass. */
    uint8_t *px = (uint8_t *)malloc((size_t)ow * oh * 4);
    if (!px) return;
    if (read_presented(px, ow, oh) == 0) {
        char path[64];
        snprintf(path, sizeof path, "swos_present%03d.png", count++);
        if (stbi_write_png(path, ow, oh, 4, px, ow * 4))
            fprintf(stderr, "[present] wrote %s (%dx%d — the presented pixels)\n", path, ow, oh);
        else
            fprintf(stderr, "[present] stbi_write_png %s failed\n", path);
    } else {
        fprintf(stderr, "[present] SDL_RenderReadPixels failed: %s\n", SDL_GetError());
        s_present_capture = 0;
    }
    free(px);
}

static void maybe_dump_frame(const uint32_t *argb)
{
    if (!s_dump_frames) return;
    int n = s_frame_count++;
    if ((n & 0x0F) != 0) return;            /* every 16th frame */
    if (n > 16 * 24) return;                 /* cap at ~24 dumps */
    char path[64];
    snprintf(path, sizeof(path), "/tmp/swos_frame_%04d.ppm", n);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", _screen_width, _screen_height);
    for (int i = 0; i < _screen_width * _screen_height; ++i) {
        uint32_t p = argb[i];
        uint8_t rgb[3] = { (uint8_t)(p >> 16), (uint8_t)(p >> 8), (uint8_t)p };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);

    /* Single-line summary: count distinct colors on a mid-screen row. */
    int d = 0;
    uint32_t seen[16] = {0}; int sn = 0;
    const uint32_t *mid = argb + (_screen_height / 2) * _screen_width;
    for (int i = 0; i < _screen_width; ++i) {
        uint32_t p = mid[i] & 0xFFFFFF;
        int found = 0;
        for (int j = 0; j < sn; ++j) if (seen[j] == p) { found = 1; break; }
        if (!found && sn < 16) { seen[sn++] = p; ++d; }
    }
    fprintf(stderr, "[dump] frame=%d mid-row-distinct=%d\n", n, d);
}

/* ---- Per-frame pump (no pacing). May be called from any thread.
 * The s_render_mtx serializes the renderer + texture access between
 * the game (main) thread and the SDL_AddTimer thread. */
/* Drain SDL's event queue. Called from both the main thread (via
 * Platform_VBlank from WaitForVSync) AND the SDL_Timer thread. The
 * loader-intro spin loops on currentGameTick and never touches
 * WaitForVSync, so main-thread-only polling misses the X-button
 * SDL_QUIT during the intro. In practice SDL_PollEvent is safe to
 * call from multiple threads: the queue is internally locked, events
 * are consumed by whichever pump grabs them first, and Platform_RequestQuit
 * is safe from any thread. */
#ifdef SWOS_MOBILE_BUILD
/* The phones' on-screen controls (src/touch_controls.c): an event, with the output's size. */
extern void TouchControls_HandleEvent(const SDL_Event *e, int w, int h);
extern void TouchControls_Draw(void);
static void touch_event(const SDL_Event *e)
{
    int w = 0, h = 0;
    Gfx_OutputSize(&w, &h);
    TouchControls_HandleEvent(e, w, h);
}
#endif

static void pump_events_any_thread(void)
{
    SDL_Event ev;
#ifdef SWOS_OGXBOX_BUILD
    { extern void OgxKbd_Pump(void); OgxKbd_Pump(); }     /* a USB keyboard's reports as SDL events */
#endif
    while (SDL_PollEvent(&ev)) {
        if ((ev.type == SDL_KEYDOWN && !ev.key.repeat) || ev.type == SDL_MOUSEBUTTONDOWN ||
            ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_JOYBUTTONDOWN || ev.type == SDL_FINGERDOWN)
            s_press_count++;            /* (Platform_PressCount: what skips a cutscene) */
        if ((ev.type == SDL_KEYDOWN && !ev.key.repeat) || ev.type == SDL_KEYUP ||
            ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONUP ||
            ev.type == SDL_CONTROLLERAXISMOTION || ev.type == SDL_JOYBUTTONDOWN ||
            ev.type == SDL_JOYBUTTONUP || ev.type == SDL_JOYAXISMOTION || ev.type == SDL_JOYHATMOTION) {
            extern void InputLatency_Event(Uint32 stampMs);     /* perf_stats.c: SWOS_INPUT_LATENCY */
            InputLatency_Event(ev.common.timestamp);
        }
        if (ev.type == SDL_KEYDOWN) {
            extern void InputSDL_KeyPressed(void);  /* (no pad: a field it opens has the real keyboard) */
            InputSDL_KeyPressed();
        }
        /* An online match's chat: TAB, F3, the quick keys, and everything typed into an open
         * line -- the game never sees those (src/match_chat.c); with the match's line open its
         * arrows, Ctrl and the player's own keys still play, and every release gets through. */
        if ((ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP || ev.type == SDL_TEXTINPUT ||
             ev.type == SDL_TEXTEDITING) && MatchChat_Event(&ev))
            continue;
        switch (ev.type) {
        case SDL_DROPFILE:
#ifdef SWOS_IOS_BUILD
            /* iOS hands a URL the app was opened with (OpenSWOS Setup's Wi-Fi copy) over as a
             * dropped file, whenever its run loop gets to it -- often before the start-up's
             * data check looks: kept here, or this pump threw it away (src/mobile.c). */
            { extern void Mobile_LinkDropped(const char *link); Mobile_LinkDropped(ev.drop.file); }
#endif
            SDL_free(ev.drop.file);
            break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEWHEEL:
            { extern void MenuMouse_Event(const SDL_Event *e); MenuMouse_Event(&ev); }
            { extern void InputSDL_MousePressed(void); InputSDL_MousePressed(); }
            break;
        case SDL_QUIT:
            Platform_RequestQuit();
            /* Hide the window immediately so the main-menu unwind
             * after a mid-match X-press happens off-screen instead
             * of flashing the menu UI for a frame or two. The audio
             * gate in TryPlayMusic stops the menu music from
             * starting; this kills the visual half. */
            if (s_window) SDL_HideWindow(s_window);
            /* Pause + clear audio at the driver. SDL queues ~80-250 ms
             * of samples ahead of the playback cursor, so without this
             * the crowd chant or whatever's playing leaks past the X
             * click while the game loop unwinds. */
            AudioSDL_PauseAndClear();
            break;
        case SDL_WINDOWEVENT:
            check_display();                /* (another monitor: its shape, its refresh) */
            auto_centre(ev.window.event);   /* ([video] auto_centering) */
            if (ev.window.event == SDL_WINDOWEVENT_CLOSE) {
                Platform_RequestQuit();
                if (s_window) SDL_HideWindow(s_window);
                AudioSDL_PauseAndClear();
            } else if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                /* Alt-Tab takes focus before SDL delivers KEYUP for the
                 * Alt that triggered the switch — so without clearing
                 * here our keyState[AKEY_LALT] / keyBuffer FIFO entry
                 * stay "pressed" indefinitely. On focus return the
                 * loader-intro key-skip and the menu fire-poll see that
                 * stuck press and (a) skip the intro and (b) fire the
                 * highlighted menu entry. Drop everything; new presses
                 * after focus returns will repopulate via KEYDOWN. */
                InputSDL_ClearKeyState();
#ifdef SWOS_MOBILE_BUILD
                /* (and a finger whose lift went to a message box or the system) */
                { extern void TouchControls_ReleaseAll(void); TouchControls_ReleaseAll(); }
#endif
            } else if (ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
                /* Defence-in-depth: also clear on regain in case any
                 * KEYDOWN slipped in between FOCUS_LOST and the actual
                 * loss of input focus. Cheap to do. */
                InputSDL_ClearKeyState();
            }
            break;
        case SDL_KEYDOWN:
            /* ESC at the top-level main menu quits the game; everywhere
             * else it stays passed through to the menu/game-loop layer
             * (in-game pause/end-match menu, sub-menus' EXIT, etc.). */
            if (ev.key.repeat == 0 && ev.key.keysym.sym == SDLK_ESCAPE) {
                extern volatile uintptr_t _currentMenuPtr;
                extern uint8_t _swosMainMenu[];
                extern volatile uint16_t _playGame, _playHighlightFlag;
                extern int32_t GameLoop_Active(void);
                /* A match a mod plays from a main-menu entry (MODES, a challenge, the
                 * practice) runs inside the menu's callback, so the pointer still names
                 * the main menu all through it: ESC must reach the match (and its
                 * loading and exit) there (the5ar, af534dca). */
                if (_currentMenuPtr == (uintptr_t)_swosMainMenu &&
                    !_playGame && !_playHighlightFlag && !GameLoop_Active()) {
#ifdef SWOS_WASM_BUILD
                    /* In a browser ESC is pressed for the browser too (out of fullscreen): the
                     * main menu's QUIT asks first there (mod_menus2020.c). Without that menu
                     * on the screen, it quits as everywhere. */
                    extern int32_t ModMenus2020_EscAsksQuit(void);
                    if (ModMenus2020_EscAsksQuit())
                        continue;
#endif
                    Platform_RequestQuit();
                    if (s_window) SDL_HideWindow(s_window);
                    AudioSDL_PauseAndClear();
                    continue;   /* swallow — don't also reach the menu */
                }
            }
            /* Alt+Enter: toggle fullscreen. Swallow the event so it
             * doesn't also reach the menu input layer as ENTER (which
             * would fire the currently-selected button). */
            if (ev.key.repeat == 0 &&
                (ev.key.keysym.sym == SDLK_RETURN ||
                 ev.key.keysym.sym == SDLK_KP_ENTER) &&
                (ev.key.keysym.mod & KMOD_ALT)) {
                Platform_ToggleFullscreen();
                continue;
            }
            /* SWOS 2020's volume keys in a match: Shift+1 / 2 the crowd chants down / up, 3 / 4
             * the commentary, 5 / 6 the ball and whistle; shown for two seconds, kept in
             * SWOS.ini ([audio] *_volume). */
            if (ev.key.repeat == 0 && !_gTextInputActive && (ev.key.keysym.mod & KMOD_SHIFT) &&
                ev.key.keysym.sym >= SDLK_1 && ev.key.keysym.sym <= SDLK_6) {
                extern int32_t ModApi_InMatch(void);
                if (ModApi_InMatch()) {
                    Platform_VolumeKey((int)(ev.key.keysym.sym - SDLK_1));
                    continue;
                }
            }
            /* A recording being viewed: its controls (src/replay_v2.c, the viewer's: P, I,
             * the arrows, Home, End, PgUp, PgDn), before the game's own pause. */
            if (ev.key.repeat == 0 && !_gTextInputActive) {
                extern int32_t ReplayV2_ViewerKey(int32_t key);
                if (ReplayV2_ViewerKey((int32_t)ev.key.keysym.sym))
                    continue;
            }
            /* The screenshot key that works everywhere: Shift+F12 -- the window's picture, as F12
             * (below). Before a mod's match keys, and the key goes no further. (F12 alone: below,
             * after them -- it is TEAM TRAINING's kick-off again, and its other drills are F1-F11.
             * No key with Ctrl: Ctrl is the keyboard's fire. Not PrintScreen: the system's own
             * screenshot tools take that key as well, and their picture caught this one's note.) */
#ifndef SWOS_WASM_BUILD                 /* (the web: F12 is the browser's, wasm/shell.html; a picture
                                         *  would land in the page's own file system, out of reach) */
            if (ev.key.repeat == 0 && ev.key.keysym.sym == SDLK_F12 && (ev.key.keysym.mod & KMOD_SHIFT)) {
                s_screenshot_key = 1;           /* (the player's: the window's picture, to screenshots/) */
                continue;
            }
#endif
            /* A key for a mod during a match (ModDef.matchKey: SWOS 2020's training drills,
             * F1-F12, ALT, 9, 0, - and =), before the game's and the window's own. */
            if (ev.key.repeat == 0 && !_gTextInputActive) {
                extern int32_t ModApi_InMatch(void);
                extern int32_t ModHooks_MatchKey(const char *key);
                if (ModApi_InMatch() && ModHooks_MatchKey(SDL_GetKeyName(ev.key.keysym.sym)))
                    continue;
            }
            /* F12 alone: a screenshot wherever a mod's match has not taken the key (TEAM
             * TRAINING: Shift+F12 there). */
#ifndef SWOS_WASM_BUILD
            if (ev.key.repeat == 0 && ev.key.keysym.sym == SDLK_F12) {
                s_screenshot_key = 1;
                continue;
            }
#endif
            /* +/- keys: cycle the windowed scale 1..4. Both the typing-
             * row keys and the keypad ones work. SDLK_EQUALS is the
             * same physical key as SDLK_PLUS on most layouts (US),
             * so we accept either. Swallowed so they don't reach the
             * menu/game layer. No-op while fullscreen (the runtime
             * scaler ignores the size change). Not while a name is being
             * typed: '-' is a letter there. */
            if (ev.key.repeat == 0 && !_gTextInputActive &&
                (ev.key.keysym.sym == SDLK_EQUALS ||
                 ev.key.keysym.sym == SDLK_PLUS   ||
                 ev.key.keysym.sym == SDLK_KP_PLUS)) {
                Platform_SetWindowScale(s_win_scale_current + 1);
                continue;
            }
            if (ev.key.repeat == 0 && !_gTextInputActive &&
                (ev.key.keysym.sym == SDLK_MINUS ||
                 ev.key.keysym.sym == SDLK_KP_MINUS)) {
                Platform_SetWindowScale(s_win_scale_current - 1);
                continue;
            }
            /* A mod's hotkey (ModApi_AddHotkey): only keys the game leaves alone, never
             * while a name is being typed. */
            if (ev.key.repeat == 0 && !_gTextInputActive) {
                extern int32_t ModApi_Hotkey(int32_t key, int32_t mods);
                if (ModApi_Hotkey((int32_t)ev.key.keysym.sym, (int32_t)ev.key.keysym.mod))
                    continue;
            }
            /* Arcade cabinet inputs (MAME convention): 5 = coin P1, 6 = coin P2,
             * F2 = service, 1 = P1 start, 2 = P2 start. Only when arcade mode is
             * on; swallowed so they don't also reach the game/menu layer. */
            {
                extern int _gArcadeMode;
                if (ev.key.repeat == 0 && _gArcadeMode) {
                    SDL_Keycode k = ev.key.keysym.sym;
                    if (k == s_arcade_key_p1_credit) { s_arcade_coin1++;   continue; }
                    if (k == s_arcade_key_p2_credit) { s_arcade_coin2++;   continue; }
                    if (k == s_arcade_key_service)   { s_arcade_service++; continue; }
                    if (k == s_arcade_key_p1_start)  { s_arcade_start1++;  continue; }
                    if (k == s_arcade_key_p2_start)  { s_arcade_start2++;  continue; }
                }
            }
            /* fallthrough */
        case SDL_KEYUP:
        case SDL_TEXTINPUT:             /* (a password's characters: InputSDL_RawText) */
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP:
        case SDL_CONTROLLERAXISMOTION:
        case SDL_CONTROLLERDEVICEADDED:
        case SDL_CONTROLLERDEVICEREMOVED:
        case SDL_JOYBUTTONDOWN:         /* (a joystick without a mapping opened a text field) */
        case SDL_JOYDEVICEADDED:
        case SDL_JOYDEVICEREMOVED:
#ifdef SWOS_MOBILE_BUILD
            if (ev.type == SDL_CONTROLLERBUTTONDOWN)
                touch_event(&ev);           /* (a controller played: the on-screen controls go) */
#endif
            InputSDL_HandleEvent(&ev);
            break;
#ifdef SWOS_MOBILE_BUILD
        case SDL_FINGERDOWN:
        case SDL_FINGERMOTION:
        case SDL_FINGERUP:
            touch_event(&ev);
            break;
        case SDL_APP_WILLENTERBACKGROUND:   /* (the app sent away: no lift comes for a held finger) */
            { extern void TouchControls_ReleaseAll(void); TouchControls_ReleaseAll(); }
            break;
#endif
        default:
            break;
        }
    }
    MatchChat_Tick();                   /* (the repeats of a chat line just sent) */
    InputSDL_PostFrame();
}

/* Lightweight pump used by the tick timer when the main thread is
 * rendering — only services window/quit events and hotkeys. Leaves game
 * input (keydown/keyup into keyState + InputSDL_PostFrame) to the main
 * thread so the 50 Hz timer thread doesn't race with it. */
static void pump_quit_only(void)
{
    SDL_Event ev;
    while (SDL_PeepEvents(&ev, 1, SDL_GETEVENT,
                          SDL_QUIT, SDL_QUIT) > 0) {
        Platform_RequestQuit();
        AudioSDL_PauseAndClear();
    }
    while (SDL_PeepEvents(&ev, 1, SDL_GETEVENT,
                          SDL_WINDOWEVENT, SDL_WINDOWEVENT) > 0) {
        if (ev.window.event == SDL_WINDOWEVENT_CLOSE)
            Platform_RequestQuit();
    }
}

/* ---- Sub-pixel scroll presentation ---------------------------------------
 * The game draws at the INTEGER camera position, so a true scroll velocity of
 * 1.5 px/frame renders as an alternating 1,2,1,2 px step (38% of consecutive
 * moving frames change step size — measured on the corpus). Shifting the
 * finished frame by the fractional remainder makes that motion continuous.
 * Everything on screen is drawn relative to the camera, so ONE uniform shift
 * is correct for the whole scene; camera.c publishes the residual.
 *
 * TWO things this must not break:
 *
 * 1. ONE upload, ONE main copy. A previous release tanked on Windows/D3D
 *    because of how the frame reached the GPU; the fix was the single bulk
 *    SDL_UpdateTexture from cached RAM above. This adds no upload and no
 *    per-pixel work — just a float dest rect on the same copy.
 *
 * 2. NO BLUR. We render nearest-neighbour (SDL_HINT_RENDER_SCALE_QUALITY "0")
 *    and a fractional dest under nearest would either snap back to whole
 *    source pixels or, with linear filtering, smear the pixel art. So the
 *    shift is QUANTISED TO WHOLE OUTPUT PIXELS: at integer scale N we get
 *    N steps per source pixel, exactly representable, still crisp. On a 4-5x
 *    window that is a 4-5x finer scroll than today for free.
 *
 * The shift uncovers a sliver at the trailing edge (< 1 source pixel wide).
 * It is filled by re-copying the edge column/row into it — clamp-to-edge, and
 * visually indistinguishable from the neighbouring pixels. Stretching the main
 * rect instead would make nearest duplicate an interior column whose position
 * moves with the fraction, i.e. a shimmer. */
/* camera.c, SDL-only — declared here rather than pulling in game_types.h,
 * which this file deliberately does not include. */
extern int Render_ScrollSubpixel(uint16_t *fx, uint16_t *fy);

/* Compose this frame's HUD into the texture's scratch strip, in the SAME cached
 * RAM buffer the world was just converted into, so it goes to the GPU in the one
 * upload below. Palette index 0 becomes alpha 0, which is what keeps this a real
 * overlay rather than a box stamped on the pitch.
 *
 * ONE UPLOAD is the rule here. Per-pixel work belongs in cached RAM and the frame
 * reaches the GPU in a single SDL_UpdateTexture -- writing the mapped texture
 * directly is ~100x slower on D3D11 and once cost 43 ms/frame (see s_frame_rgba).
 * An overlay in its own texture meant a second upload every frame; folding it into
 * the strip keeps the upload count at one and costs only the extra rows it uses.
 *
 * Returns the number of scratch rows used, so the upload can cover exactly
 * PLATFORM_SCREEN_H + that and no more. */
static int compose_hud_strip(uint32_t *fb, int fbpx)
{
    s_hud_strip_w = s_hud_strip_h = 0;
    if (!hud_layer_pending()) return 0;

    const int x0 = s_hud_x0, y0 = s_hud_y0;
    const int rw = s_hud_x1 - x0, rh = s_hud_y1 - y0;
    if (rw <= 0 || rh <= 0 || rh > PLATFORM_SCREEN_H || rw > fbpx) return 0;

    for (int y = 0; y < rh; y++) {
        const uint8_t *src = s_hud_layer + (size_t)(y0 + y) * _screen_width + x0;
        uint32_t      *dst = fb + (size_t)(PLATFORM_SCREEN_H + y) * fbpx;
        for (int x = 0; x < rw; x++) {
            uint8_t ci = src[x];
            if (ci) {
                SDL_Color c = s_palette[ci];
                dst[x] = ((uint32_t)0xFFu << 24) | ((uint32_t)c.r << 16) |
                         ((uint32_t)c.g << 8)    | (uint32_t)c.b;
            } else {
                dst[x] = 0u;            /* index 0 = transparent */
            }
        }
    }
    s_hud_strip_w = rw; s_hud_strip_h = rh;
    s_hud_dst_x   = x0; s_hud_dst_y   = y0;
    return rh;
}

/* Draw the HUD strip back to its screen position, UNSHIFTED -- the whole point
 * of the layer. Same texture as the world, so no extra upload; blending is
 * enabled only for this draw so the opaque world copy stays on the fast path.
 *
 * `n` is the whole-number source->destination scale of whatever we are drawing
 * into: 1 when that is the screen (SDL's logical size does the scaling for us),
 * or the pre-scale factor when it is the two-pass render target. */
static void present_hud_strip(SDL_Texture *tex, int n)
{
    if (s_hud_strip_w <= 0) return;
    SDL_Rect src = { 0, PLATFORM_SCREEN_H, s_hud_strip_w, s_hud_strip_h };
    SDL_Rect dst = { s_hud_dst_x * n, s_hud_dst_y * n,
                     s_hud_strip_w * n, s_hud_strip_h * n };
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_RenderCopy(s_renderer, tex, &src, &dst);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
}

/* Draw the world -- shifted by the sub-pixel remainder -- and then the HUD on
 * top of it, unshifted, into whatever is currently the render target.
 *
 * `n` is that target's whole-number scale (1 = straight to the screen). qx/qy
 * are the shift ALREADY quantised, in the destination's own units. */
static void draw_world_and_hud(SDL_Texture *tex, int n, float qx, float qy)
{
    const float w = (float)(_screen_width * n);
    const float h = (float)(_screen_height * n);

    /* The texture is TALLER than the screen (PLATFORM_TEX_H) -- the rows below
     * hold the HUD scratch strip -- so every world draw must name the visible
     * region explicitly. A NULL src would stretch the strip into the picture. */
    const SDL_Rect worldSrc = { 0, 0, _screen_width, _screen_height };

    if (qx == 0.0f && qy == 0.0f) {
        if (n == 1) {
            SDL_RenderCopy(s_renderer, tex, &worldSrc, NULL);   /* unchanged fast path */
        } else {
            SDL_FRect d = { 0.0f, 0.0f, w, h };
            SDL_RenderCopyF(s_renderer, tex, &worldSrc, &d);
        }
        present_hud_strip(tex, n);
        return;
    }

    /* The frame was drawn at floor(camera); the true camera is that much
     * further along, so the picture belongs that much further BACK. */
    SDL_FRect dst = { -qx, -qy, w, h };
    SDL_RenderCopyF(s_renderer, tex, &worldSrc, &dst);

    if (qx > 0.0f) {                    /* right sliver: clamp the last column */
        SDL_Rect  src = { _screen_width - 1, 0, 1, _screen_height };
        SDL_FRect d   = { w - qx, -qy, qx, h + qy };
        SDL_RenderCopyF(s_renderer, tex, &src, &d);
    }
    if (qy > 0.0f) {                    /* bottom sliver: clamp the last row */
        SDL_Rect  src = { 0, _screen_height - 1, _screen_width, 1 };
        SDL_FRect d   = { -qx, h - qy, w + qx, qy };
        SDL_RenderCopyF(s_renderer, tex, &src, &d);
    }

    /* The HUD goes on LAST and UNSHIFTED -- the whole point of the layer. */
    present_hud_strip(tex, n);
}

/* The whole number to pre-multiply the frame by before the final resample, or
 * 0 to skip the two-pass path entirely. See the s_scale_target comment block.
 *
 * 0 when the output is already a whole multiple of the logical size, which is
 * every windowed scale -- nearest is exact there and the extra pass would only
 * cost a blit. Rounding to NEAREST rather than up keeps the leftover fraction
 * as close to 1:1 as possible (5.29 -> 5 resamples by 1.06, not 6 -> 0.88). */
static int scale_pass_factor(void)
{
    if (!(s_scaling_smooth || s_stretch) || !s_scale_targets_ok) return 0;   /* (STRETCH: always smooth) */

    /* HARDWARE ONLY. On a GPU pass 1 is one blit the driver runs asynchronously.
     * On the software renderer it is real CPU work in the calling thread, and
     * measured here it costs 2.0 ms/frame at 3440x1440 against 0.006 ms for the
     * single copy (SDL defers the single copy to RenderPresent; a render target
     * cannot be deferred) — 10% of a 20 ms frame before pass 2's linear resample
     * is even counted. The software renderer is the fallback for hosts where the
     * hardware path already misbehaves; it does not get to pay for this. */
    if (!s_renderer_is_hw) return 0;

    float sx = 1.0f, sy = 1.0f;
    SDL_RenderGetScale(s_renderer, &sx, &sy);

    /* Below 1.5x there is not enough output resolution for the pre-scale to
     * buy anything, and at 1x it would only blur. */
    if (sx < 1.5f || sy < 1.5f) return 0;

    /* Already whole on both axes? Then the plain copy is already exact. */
    if (SDL_fabsf(sx - SDL_floorf(sx + 0.5f)) < 0.001f &&
        SDL_fabsf(sy - SDL_floorf(sy + 0.5f)) < 0.001f) return 0;

    float s = (sx > sy) ? sx : sy;
    int   n = (int)SDL_floorf(s + 0.5f);
    if (n < 2) n = 2;
    if (n > 8) n = 8;                   /* 8x of 672x272 is a 46 MB target; enough */
    return n;
}

/* The pass-1 target at factor `n`, rebuilt when `n` changes (a resize or a
 * fullscreen toggle moves the output scale). NULL disables the two-pass path
 * for the rest of the run -- a backend that cannot give us one now will not
 * start being able to. */
static SDL_Texture *scale_target_for(int n)
{
    /* ...or when the PICTURE changes size: a DOS-view match is 320x200 where the menus
     * are 336x272. Keyed on the factor alone, a window where both round to the same
     * one (640x480 stretched: 1.9 and 2.4) kept the menus' target -- the match was
     * drawn into its top-left corner, with the last menu still showing around it
     * (ReportBot 0029's follow-up). */
    static int target_w, target_h;
    if (s_scale_target && s_scale_n == n &&
        target_w == _screen_width && target_h == _screen_height) return s_scale_target;

    if (s_scale_target) {
        SDL_DestroyTexture(s_scale_target);
        s_scale_target = NULL;
        s_scale_n      = 0;
    }

    SDL_Texture *t = SDL_CreateTexture(s_renderer, SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_TARGET,
                                       _screen_width * n, _screen_height * n);
    if (!t) {
        fprintf(stderr, "[render] scaling=smooth: %dx%d render target failed (%s) "
                        "— falling back to the single nearest copy\n",
                _screen_width * n, _screen_height * n, SDL_GetError());
        s_scale_targets_ok = 0;
        return NULL;
    }
    /* LINEAR is the whole point: pass 2 resamples the leftover fraction. The
     * frame textures stay NEAREST -- pass 1 hits them at exactly n, so nearest
     * is not an approximation there, it is the correct answer. */
    SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);

    s_scale_target = t;
    s_scale_n      = n;
    target_w       = _screen_width;
    target_h       = _screen_height;
    if (!s_scale_logged) {
        float sx = 1.0f, sy = 1.0f;
        SDL_RenderGetScale(s_renderer, &sx, &sy);
        fprintf(stderr, "[render] scaling=smooth: output scale %.3fx%.3f is not whole — "
                        "pre-scaling %dx (target %dx%d), then resampling %.3f\n",
                sx, sy, n, _screen_width * n, _screen_height * n, sx / (float)n);
        s_scale_logged = 1;
    }
    return t;
}

static void present_frame_copy(SDL_Texture *tex)
{
    uint16_t fx = 0, fy = 0;
    int shift = s_subpixel_scroll && !s_cut_on && Render_ScrollSubpixel(&fx, &fy) && (fx || fy);

    int          n  = scale_pass_factor();
    SDL_Texture *rt = n ? scale_target_for(n) : NULL;

    if (rt && SDL_SetRenderTarget(s_renderer, rt) == 0) {
        /* Pass 1. The shift quantises to whole TARGET pixels, i.e. 1/n of a
         * source pixel -- finer than the old floor(outputScale) steps, and
         * exact rather than a fraction that has to survive another scale. */
        float qx = 0.0f, qy = 0.0f;
        if (shift) {
            qx = SDL_floorf((float)fx / 65536.0f * (float)n + 0.5f);
            qy = SDL_floorf((float)fy / 65536.0f * (float)n + 0.5f);
        }
        draw_world_and_hud(tex, n, qx, qy);

        /* Pass 2. Back on the screen SDL restores the logical size it saved
         * when we set the target, so the aspect and letterbox behave exactly
         * as they did before this path existed. */
        SDL_SetRenderTarget(s_renderer, NULL);
        SDL_RenderCopy(s_renderer, rt, NULL, NULL);
        return;
    }
    if (rt) SDL_SetRenderTarget(s_renderer, NULL);   /* the set failed — undo it */

    /* Single-pass: the original path, unchanged.
     *
     * Below 2x there is NO sub-pixel resolution -- the quantiser could only
     * return 0 or a whole pixel, which does not smooth anything. It merely
     * rounds the camera instead of flooring it, and rounding shifts the phase
     * of the 1,2,1,2 pattern without making it any more even, while still
     * costing the trailing-edge sliver. So leave 1x completely alone. */
    float sx = 1.0f, sy = 1.0f, qx = 0.0f, qy = 0.0f;
    SDL_RenderGetScale(s_renderer, &sx, &sy);
    if (shift) {
        if (sx >= 2.0f) qx = SDL_floorf((float)fx / 65536.0f * sx + 0.5f) / sx;
        if (sy >= 2.0f) qy = SDL_floorf((float)fy / 65536.0f * sy + 0.5f) / sy;
    }
    draw_world_and_hud(tex, 1, qx, qy);
}

/* Screenshots and frame dumps read the FRAMEBUFFER, which no longer contains
 * the HUD — it lives in the overlay and is composited by the GPU at present
 * time. Paste it back into a throwaway copy so a capture still looks like the
 * screen. A copy, not fb itself: compositing in place would put the HUD in the
 * world texture as well, and it would then be drawn twice — once shifted,
 * once not — as a ghost. Captures are rare, so the allocation is free.
 * Returns fb unchanged when there is nothing to composite; free via
 * screenshot_frame_release. */
static uint32_t *screenshot_frame_with_hud(uint32_t *fb)
{
    if (!hud_layer_pending()) return fb;
    /* Only the visible frame, not the scratch strip below it. */
    size_t n = (size_t)_screen_width * _screen_height;
    uint32_t *tmp = (uint32_t *)SDL_malloc(n * 4);
    if (!tmp) return fb;                       /* capture without the HUD */
    SDL_memcpy(tmp, fb, n * 4);
    for (int y = s_hud_y0; y < s_hud_y1; y++) {
        const uint8_t *src = s_hud_layer + (size_t)y * _screen_width;
        uint32_t      *dst = tmp + (size_t)y * _screen_width;
        for (int x = s_hud_x0; x < s_hud_x1; x++) {
            uint8_t ci = src[x];
            if (!ci) continue;
            SDL_Color c = s_palette[ci];
            dst[x] = ((uint32_t)0xFFu << 24) | ((uint32_t)c.r << 16) |
                     ((uint32_t)c.g << 8)    | (uint32_t)c.b;
        }
    }
    return tmp;
}

static void screenshot_frame_release(uint32_t *shot, uint32_t *fb)
{
    if (shot != fb) SDL_free(shot);
}

/* What goes over the picture, on either presenter (gfx.h). */
static void draw_overlays(void)
{
    cutscene_hd_draw();             /* (an upscaled cutscene's frame: in place of the picture) */
    /* The built-in mods' drawing over the frame (src/mod_hooks.c: the weather), before the
     * CRT effects so the grille and the glass sit on top of it too. */
    if (!s_cut_on)
        ModHooks_FrameDrawn();
#ifdef SWOS_OGXBOX_BUILD
    Perf_Mark("present: CRT, chat, FPS, the lobby's and CREDITS' overlays");
#endif
    /* CRT effects go on LAST, over the finished frame and its HUD, so the
     * grille and the glass edge sit on the picture rather than under it. */
    Perf_Mark("present: CRT, chat, FPS, the lobby's and CREDITS' overlays");
    CrtEffects_Apply();
    MatchChat_Draw();                /* (an online match's chat: over the CRT, to be read) */
    draw_shot_note();                /* (F12: where the screenshot went) */
    { extern void FpsOverlay_Draw(void); FpsOverlay_Draw(); }   /* ([video] show_fps: src/fps_overlay.c) */
#ifdef SWOS_OGXBOX_BUILD
    static int s_ogxMark = -1;      /* (SWOS.env's SWOS_SMOOTH_MARK=1: g_perfOn is always on there) */
    if (s_ogxMark < 0)
        s_ogxMark = getenv("SWOS_SMOOTH_MARK") != NULL;
    if (s_smooth_motion && s_ogxMark && Render_ScrollMotion(&(int32_t){0}, &(int32_t){0}, &(int32_t){0}, &(int32_t){0})) {
        /* (a test's only -- smooth motion's mark, top left, in a match: green the camera and the
         *  figures, blue the camera alone, yellow it cannot here) */
        extern int Ogx_ShiftPossible(void), Ogx_SmoothNoRoom(void);
        const int can = s_subpixel_scroll && Ogx_ShiftPossible() && !Ogx_SmoothNoRoom() && s_display_hz > 0 &&
                        Platform_ActivePacingFps() != s_display_hz;
        /* (in the frame's pixels, in the corner the TV shows -- as the FPS corner -- and pinned there) */
        extern void Ogx_VisibleRect(int fw, int fh, int *x, int *y, int *w, int *h);
        const GfxSpace space = Gfx_Space();
        int ow = 0, oh = 0, vx = 0, vy = 0, vw = 0, vh = 0;
        Gfx_SetSpace(GFX_SPACE_OUTPUT);
        Gfx_OutputSize(&ow, &oh);
        Ogx_VisibleRect(ow, oh, &vx, &vy, &vw, &vh);
        const SDL_FRect mark = { (float)(vx + 2), (float)(vy + 2), 4.0f, 4.0f };
        Platform_PinRect(vx + 2, vy + 2, 4, 4);
        Gfx_FillRect(&mark, !can ? (SDL_Color){ 255, 220, 0, 255 } :
                            s_smooth_motion == 2 ? (SDL_Color){ 0, 255, 0, 255 } : (SDL_Color){ 0, 160, 255, 255 });
        Gfx_SetSpace(space);
    }
#else
    if (s_smooth_motion && g_perfOn) {      /* (only while measuring, SWOS_PERF -- the mark, top left: green the camera and the figures, blue the camera alone, yellow it cannot here) */
        const SDL_FRect mark = { 2.0f, 2.0f, 4.0f, 4.0f };
        /* (yellow too where there is nothing for it to do: the game at the screen's own rate with
         *  vsync, every frame shown once as it is -- as on the Xbox) */
        Gfx_FillRect(&mark, !smooth_motion_on() || !s_smooth_deferred ? (SDL_Color){ 255, 220, 0, 255 } :
                            s_smooth_motion == 2 ? (SDL_Color){ 0, 255, 0, 255 } : (SDL_Color){ 0, 160, 255, 255 });
    }
#endif
    if (!s_cut_on) {
        { extern void OnlineMenus_DrawOverlay(void); OnlineMenus_DrawOverlay(); }   /* (the lobby's chat) */
        { extern void CreditsMenu_DrawOverlay(void); CreditsMenu_DrawOverlay(); }   /* (FULL CREDITS' scrolling text) */
    }
#ifdef SWOS_MOBILE_BUILD
    TouchControls_Draw();            /* (the phones' on-screen controls, over everything) */
#endif
}

static void frame_captures(uint32_t *fb, int pump_full);
static int frame_captures_wanted(int pump_full);

/* The GPU presenter's frame (gpu_present.c): the 8bpp frame and the HUD layer go up as they are,
 * the shader colours and scales them. RGBA is made on the CPU only when something needs it: the
 * arcade's screens and overlay, and the captures. */
static void render_frame_gpu(int pump_full)
{
    SDL_LockMutex(s_render_mtx);
    Perf_Begin(PERF_PRESENT);
    Perf_Mark("present: palette, fade");
    refresh_palette_from_copper();
    menu_fade_over_backdrop();

    GpuFrame f;
    SDL_memset(&f, 0, sizeof f);
    f.w = _screen_width;
    f.h = _screen_height;
    f.palette = s_palette;

    extern int _gArcadeMode;
    uint32_t *fb = NULL;
    /* (launcher options, agent B) the menus' opacity over the game's own backdrop: the frame made
     * on the CPU. Not with a slang preset (a filter of its own). */
    const int slang = GpuSlang_Active();
    const int menuAlpha = menu_alpha_now();
    const int cpuAlpha = menuAlpha < 255 && !slang && !backdrop_shown();
    if (_gArcadeMode || frame_captures_wanted(pump_full) || cpuAlpha) {
        Perf_Mark("present: the frame's 8 bits to 32 on the CPU (chunky_to_rgba), captures");
        fb = s_frame_rgba;
        int arcade_full = 0;
        if (_gArcadeMode) {
            extern int Arcade_RenderFullScreen(uint32_t *, int, int, int);
            arcade_full = Arcade_RenderFullScreen(fb, _screen_width, _screen_width, _screen_height);
        }
        if (!arcade_full) {
            chunky_to_rgba(fb, _screen_width);
            if (_gArcadeMode) {
                extern void Arcade_CompositeOverlay(uint32_t *, int, int, int);
                Arcade_CompositeOverlay(fb, _screen_width, _screen_width, _screen_height);
            }
        }
        frame_captures(fb, pump_full);
        if (_gArcadeMode || cpuAlpha)
            f.argb = fb;
    }
    Perf_Mark("present: the frame's layers, smooth motion's figures");
    {   /* the menus' opacity over a backdrop picture: the palette's alpha (the shader blends) */
        static uint8_t alphas[256];
        if ((menuAlpha < 255 || s_fadeA < 255) && backdrop_shown()) {   /* (and its fade's: s_fadeA) */
            for (int i = 0; i < 256; i++)
                alphas[i] = (uint8_t)((menu_solid(i) ? 255 : menuAlpha) * s_fadeA / 255);
            f.paletteAlpha = alphas;
        }
    }
    if (!f.argb) {
        f.index = frame_source();
        f.indexPitch = FRONTBUFFER_ROW_STRIDE_BYTES;
    }
    if (hud_layer_pending()) {
        f.hud = s_hud_layer;
        f.hudPitch = _screen_width;
    }
    if (!s_subpixel_scroll || s_cut_on || !Render_ScrollSubpixel(&f.fracX, &f.fracY))
        f.fracX = f.fracY = 0;
    f.subpixel = s_subpixel_scroll;
    f.shiftOn = smooth_motion_shift(&f.shiftX, &f.shiftY);     /* (smooth motion, an experiment) */
    if (smooth_motion_on() && sprite_atlas_pending()) {
        f.sprites = s_atlas.buf;
        f.spritesSerial = s_atlas.serial;
        f.hudPitch = _screen_width;
        f.spriteCount = smooth_motion_sprites(f.shiftOn ? f.shiftX : (float)f.fracX / 65536.0f,
                                              f.shiftOn ? f.shiftY : (float)f.fracY / 65536.0f);
#ifndef SWOS_OGXBOX_BUILD
        f.spriteList = s_atlas.list;
#endif
        if (s_over && s_over_serial == s_atlas.serial) {
            f.over = s_over;
            f.overKey = kOverKey;
        }
    }
    f.smooth = s_scaling_smooth || s_stretch;   /* (STRETCH is no whole multiple: always smooth) */
    f.stretch = s_stretch;
    f.multiple = crop_now();
    if ((f.index || (f.argb && f.argbScale > 1)) && backdrop_shown()) {
        f.backdrop = s_bd;
        f.backdropW = s_bdW;
        f.backdropH = s_bdH;
        f.backdropKey = MENU_BACKDROP_KEY;
        f.backdropSerial = s_bdSerial;
        f.backdropRule = s_bdRule;
        f.backdropTint = s_bdTint;
    }

    Perf_Mark("present: to the GPU (the uploads, the picture drawn)");
    if ((f.index || f.argb) && GpuPresent_Begin(&f, NULL)) {
        Perf_Mark("present: the overlays (draw_overlays)");
        Gfx_BeginFrame();
        draw_overlays();
        Gfx_EndFrame();
        capture_presented_frame();
        Perf_End(PERF_PRESENT);         /* (not the present itself: the wait for the screen) */
        Perf_Mark("present: the GPU's present");
        GpuPresent_End();
        Perf_Mark("present: after the GPU's present");
        if (s_present_stats) {          /* (how many pictures a second reach the presenter) */
            static Uint64 since;
            static int32_t count;
            const Uint64 now = SDL_GetPerformanceCounter();
            if (!since)
                since = now;
            if (++count >= 300) {
                fprintf(stderr, "[present] %.1f pictures a second handed over%s\n",
                        (double)count * (double)s_perf_freq / (double)(now - since),
                        smooth_motion_on() ? " (smooth motion)" : "");
                count = 0;
                since = now;
            }
        }
    }
    Perf_End(PERF_PRESENT);
    SDL_UnlockMutex(s_render_mtx);
}

/* The frame's screenshots and dumps (F12, SWOS_DUMP_FRAMES, SWOS_SCREENSHOT_INTERVAL), from the
 * RGBA frame `fb`. Only the main-thread render (pump_full) writes the F12 shot; the timer-thread
 * fallback would race the draw. */
static int frame_captures_wanted(int pump_full)
{
    return s_dump_frames || (pump_full && s_screenshot_request) || s_screenshot_interval > 0;
}

static void frame_captures(uint32_t *fb, int pump_full)
{
    /* Screenshots read the packed RAM buffer directly (always the right stride now,
     * so the old pitch-mismatch skip is gone). Only write the F12 shot from the
     * main-thread render (pump_full); the timer-thread fallback would race the draw. */
    if (s_dump_frames) {
        uint32_t *shot = screenshot_frame_with_hud(fb);
        maybe_dump_frame(shot);
        screenshot_frame_release(shot, fb);
    }
    if (pump_full && s_screenshot_request) {
        uint32_t *shot = screenshot_frame_with_hud(fb);
        write_screenshot(shot);
        screenshot_frame_release(shot, fb);
        s_screenshot_request = 0;
    }
    if (s_screenshot_interval > 0) {
        static int frame_mod, presented, from = -1, cap = 200;
        /* SWOS_SCREENSHOT_FROM=N: start the interval shots at the N-th present, so the
         * 200 of them can cover one moment of a long replay (docs/NETPLAY_GHOSTING.md).
         * SWOS_SCREENSHOT_MAX=N raises the 200, e.g. to film a whole highlight. */
        if (from < 0) {
            const char *v = getenv("SWOS_SCREENSHOT_FROM");
            from = (v && v[0]) ? atoi(v) : 0;
            v = getenv("SWOS_SCREENSHOT_MAX");
            if (v && atoi(v) > 0) cap = atoi(v);
        }
        if (++presented < from)
            return;
        if (++frame_mod >= s_screenshot_interval) {
            frame_mod = 0;
            if (s_screenshot_auto_count < cap) {
                uint32_t *shot = screenshot_frame_with_hud(fb);
                write_screenshot(shot);
                screenshot_frame_release(shot, fb);
                s_screenshot_auto_count++;
            } else if (s_screenshot_auto_count == cap) {
                fprintf(stderr,
                    "[screenshot] interval mode hit the %d-shot cap; disabling\n", cap);
                s_screenshot_interval = 0;
                s_screenshot_auto_count++;
            }
        }
    }
}

#ifdef SWOS_OGXBOX_BUILD
/* The original Xbox, with the NV2A presenter: the frame is drawn ONCE, straight into the
 * GPU's texture. The window's surface -- what SDL's software renderer draws the overlays
 * into -- is pointed at the next of the presenter's textures (Ogx_NextTexture), the 8bpp
 * frame converted into it, the HUD layer written over it, and the overlays drawn by SDL on
 * top; the presenter then shows that texture as it is. Before, the frame went to the TV in
 * four copies: converted into RAM, uploaded into SDL's texture, copied by SDL into the
 * window and memcpy'd into the GPU's texture -- 15 ms of a 16.7 ms frame at 426x240 (a
 * tester's log, 2026-12-02). Everything here writes the texture and never reads it: it is
 * write-combined, where a read costs as much as a cache miss. */
extern void *Ogx_NextTexture(int *pitch);

static uint32_t *ogx_frame_target(int *pitchPx)
{
    SDL_Surface *s = SDL_GetWindowSurface(s_window);
    if (s && (s->w != _screen_width || s->h != _screen_height)) {  /* (the view changed) */
        SDL_SetWindowSize(s_window, _screen_width, _screen_height);
        s = SDL_GetWindowSurface(s_window);
    }
    if (!s || s->w != _screen_width || s->h != _screen_height || s->format->BytesPerPixel != 4)
        return NULL;
    int pitch = 0;
    void *t = Ogx_NextTexture(&pitch);
    if (!t || pitch < s->w * 4)
        return NULL;
    if (!(s->flags & SDL_PREALLOC)) {   /* (SDL's own pixels, once: ours from now on, never freed by it) */
        SDL_SIMDFree(s->pixels);
        s->flags |= SDL_PREALLOC;
    }
    s->pixels = t;
    s->pitch  = pitch;
    *pitchPx  = pitch / 4;
    s_ogxFrame.pixels = t;
    s_ogxFrame.w      = s->w;
    s_ogxFrame.h      = s->h;
    s_ogxFrame.pitch  = pitch;
    return (uint32_t *)t;
}

/* The HUD layer (clock, names, score) over the frame: its non-zero entries, as
 * present_hud_strip's blend of compose_hud_strip's strip would put them -- unshifted, the
 * Xbox's picture is never shifted by a sub-pixel. */
static void ogx_hud_over(uint32_t *fb, int fbpx)
{
    s_hud_strip_w = s_hud_strip_h = 0;
    if (!hud_layer_pending())
        return;
    for (int y = s_hud_y0; y < s_hud_y1; y++) {
        const uint8_t *src = s_hud_layer + (size_t)y * _screen_width;
        uint32_t      *dst = fb + (size_t)y * fbpx;
        for (int x = s_hud_x0; x < s_hud_x1; x++) {
            const uint8_t ci = src[x];
            if (ci) {
                const SDL_Color c = s_palette[ci];
                dst[x] = 0xFF000000u | ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | (uint32_t)c.b;
            }
        }
    }
}

/* The frame's own pixels (ARGB) while the overlays are drawn, where the frame is drawn in place
 * (the original Xbox): a layer under everything (dosmenus' PC shading) is written straight into
 * it instead of blended through SDL's software renderer -- at the same point of the overlays'
 * order, so under what is drawn after it, as the layer was. NULL elsewhere. */
static uint32_t *s_directFrame;
static int       s_directPitch;

/* The overlays' parts that stay where they are while the picture moves (smooth motion on the
 * Xbox: ogxbox_present.c's pins), in the frame's pixels; collected while they are drawn. */
enum { kPins = 8 };
static int16_t s_pinRects[4 * kPins];
static uint8_t s_pinOpaque[kPins];
static int     s_pinN;
static int     s_directIsLayer;         /* s_directFrame is the HUD's layer (premultiplied ARGB) */
static void pin_rect(int x, int y, int w, int h, int opaque)
{
    if (s_pinN < kPins && w > 0 && h > 0) {
        s_pinRects[4 * s_pinN] = (int16_t)x; s_pinRects[4 * s_pinN + 1] = (int16_t)y;
        s_pinRects[4 * s_pinN + 2] = (int16_t)w; s_pinRects[4 * s_pinN + 3] = (int16_t)h;
        s_pinOpaque[s_pinN] = (uint8_t)opaque;
        s_pinN++;
    }
}
/* SDL drew it (opaque, its pixels without alpha: made opaque in the layer) */
void Platform_PinRect(int x, int y, int w, int h) { pin_rect(x, y, w, h, 1); }
/* written into Platform_OverlayLayer with its alpha (kept as it is) */
void Platform_LayerRect(int x, int y, int w, int h) { pin_rect(x, y, w, h, 0); }

#ifdef SWOS_OGXBOX_BUILD
/* The pad's pointer in the menus (menu_mouse.c): there is no system pointer, it is drawn by hand
 * into the frame -- last, after SDL's renderer has put what it queued there (the menu's logo):
 * drawn before it, the logo covered it. */
static void ogx_draw_pad_pointer(uint32_t *fb, int pitch)
{
    extern int  MenuMouse_PadPointer(int *x, int *y);
    extern void MouseCursors_DrawInto(uint32_t *fb, int pitch, int fw, int fh, int x, int y);
    int px, py;
    if (fb && MenuMouse_PadPointer(&px, &py))
        MouseCursors_DrawInto(fb, pitch, _screen_width, _screen_height, px, py);
}
#endif

/* Where an overlay with see-through parts goes with its alpha, premultiplied (the colour times
 * the alpha), when it does not go into the frame: the Xbox's HUD layer, shown over the moving
 * picture with its alpha. NULL: into the frame (Gfx), as ever. The frame's pixels, its pitch. */
uint32_t *Platform_OverlayLayer(int *pitch_px)
{
    if (!s_directIsLayer || !s_directFrame)
        return NULL;
    *pitch_px = s_directPitch;
    return s_directFrame;
}

uint32_t *Platform_DirectFrame(int *pitch_px)
{
    if (pitch_px)
        *pitch_px = s_directPitch;
    return s_directFrame;
}

extern int Render_ScrollMotion(int32_t *curX, int32_t *curY, int32_t *prevX, int32_t *prevY);
/* ---- Smooth motion on the original Xbox: an EXPERIMENT (ported from branch vsync-experiment) ----
 * The Amiga's match makes 50 frames a second, the TV shows 60: the pitch scrolls in uneven steps.
 * The finished frame is shown again for every refresh before the next one is due, moved as far
 * towards its own camera as the time since it was made says -- from the camera of the frame
 * before it to its own, a frame later -- and every present carries the camera's remainder below
 * a pixel, snapped to TV pixels (a third of one in 720p). The HUD goes on a layer of its own that
 * stays (Ogx_HudTarget); what the overlays draw (the FPS) still moves with the picture. A camera
 * more than 24 pixels from the last frame's is a cut. On with SMOOTH SCROLLING ([video]
 * subpixel_scroll), in a match, where the picture is one quad (not sharp's two passes). */
static Uint64        s_ogx_frame_perf;       /* when the game's frame on screen was made */
static Uint64        s_ogx_frame_dur;        /* how long the frame before it stood (perf ticks): this one's way
                                              * takes as long -- a frame of the pacing, three in a replay's
                                              * slow motion (Platform_Present) */
static Uint64        s_vbl_period;
/* How far behind a frame's time (its start) smooth motion shows it. A frame is there to be shown only
 * once it is made: 4 ms after its start in a match alone, 11 in an online one (GGPO keeps the game's
 * state every frame) -- and until the next one was, the last one's way was over: held at 1.3 of it,
 * then put back to 1.0, half the pictures (steps of 0.1 to 2.6 pixels for an even 1.7, 2026-12-23).
 * So much later that a frame's way lasts until the next one is made (ogx_note_made). */
static volatile uint32_t s_ogx_behind;
static volatile int      s_sa_held;     /* pictures past the end of their frame's way, for the log */
static Uint64        s_lead;            /* (below, with the thread) */
static void ogx_note_made(void)
{
    static Uint64 made;                 /* (what most frames take, not the odd slow one: up in 16 steps, down in 64) */
    const int fps = Platform_ActivePacingFps() > 0 ? Platform_ActivePacingFps() : 50;
    const Uint64 one = s_perf_freq / (Uint64)fps, now = SDL_GetPerformanceCounter();
    if (now < s_ogx_frame_perf || now - s_ogx_frame_perf >= one)
        return;                         /* (a stall, a frame shown again) */
    const Uint64 took = now - s_ogx_frame_perf;
    if (!made)
        made = took;
    else if (took > made)
        made += (took - made) / 16;
    else
        made -= (made - took) / 64;
    const Uint64 need = made + s_lead + s_perf_freq / 1000, spare = one * 3 / 10;
    s_ogx_behind = (uint32_t)(need > spare ? need - spare : 0);
}
static struct { uint32_t *at; int x0, y0, x1, y1, px; } s_hudl[4];  /* each HUD layer's last box (to clear) */

static struct {
    unsigned long present_n;            /* the blank counter at the game frame's queued swap */
    long          serial;               /* the presenter's count of frames then */
    int32_t       cx, cy, px, py;       /* its camera and the one before (Render_ScrollMotion) */
    int32_t       ex, ey;               /* a replay's smoothed camera less the drawn one */
    int           motion;               /* (the camera known) */
    Uint64        t_frame, dur;              /* when the frame was made */
    int           atlas, nfig;          /* its figures: the atlas texture (-1: none), how many */
    int           mode;                 /* the picture: 0 as it is, 1 the camera's remainder, 2 smooth motion */
    struct { int16_t cx, cy, w, h; float bx, by, dx, dy; } fig[128];
} s_snapb[2];                           /* (written after the present: the game writes the one not
                                         *  current, then makes it current) */
static volatile int     s_snapi;        /* the current one */
/* No locks between the two: the thread is above the game's priority on one CPU, so what it does
 * between two waits the game never sees half done -- and a spin lock it waited on, held by the
 * game, would never be let go (the game does not run while it spins): the hang of 7885241c. The
 * game's writes are made whole by the swapped copy (s_snapb) and the plain words (s_rf_*); the
 * thread's blank clock is read by the game with a sequence number (s_vbl_seq). */
static volatile unsigned s_vbl_seq;     /* (odd: the thread writing the blank clock) */
static volatile int     s_smooth_live;  /* the game's say: smooth motion on, frames slower than the TV */
static volatile int     s_sa_again, s_sa_late, s_sa_busy, s_sa_newer, s_sa_blanks, s_sa_raced, s_sa_gpulate;
static char             s_tr[2][160];   /* a trace a blank: frames queued since the last, the thread's say */
static volatile int     s_trw, s_trn;   /* (the half being written, its length) */
static volatile int      s_rf_busy;     /* the game in render_frame_ogx, since s_rf_start */
static volatile uint32_t s_rf_start;    /* (the performance counter's low word) */
static volatile uint32_t s_rf_dur;      /* how long it takes to the queued swap (an average) */
/* (s_lead, above: how long before the blank the picture again is queued
                                         * (it has to be drawn by the GPU in time: learnt) */
static SDL_Thread      *s_smooth_thread;

/* The TV's vertical blanks by their number (pbkit's VBlank counter): one seen exactly -- the
 * counter changing while a wait polls it -- and the period between two seen a second or more
 * apart. Blank n is at s_vbl_ref_t + (n - s_vbl_ref_n) periods. */
static unsigned long s_vbl_ref_n, s_vbl_base_n;
static Uint64        s_vbl_ref_t, s_vbl_base_t;

static void ogx_vbl_exact(unsigned long n, Uint64 t)
{
    if (!s_vbl_period)
        s_vbl_period = s_perf_freq * 1001 / 60000;     /* (59.94 Hz until measured) */
    if (!s_vbl_base_t || n <= s_vbl_base_n) {
        s_vbl_base_n = n;
        s_vbl_base_t = t;
    } else if (n - s_vbl_base_n >= 60) {
        const Uint64 p = (t - s_vbl_base_t) / (n - s_vbl_base_n);
        if (p * 10 > s_vbl_period * 9 && p * 10 < s_vbl_period * 11)
            s_vbl_period = p;
        s_vbl_base_n = n;
        s_vbl_base_t = t;
    }
    s_vbl_ref_n = n;
    s_vbl_ref_t = t;
}

static Uint64 ogx_vbl_time(unsigned long n)
{
    return s_vbl_ref_t + (Uint64)((int64_t)(long)(n - s_vbl_ref_n) * (int64_t)s_vbl_period);
}

/* When a present queued now is on the TV: the next vertical blank. */
static Uint64 ogx_next_vbl(void)
{
    extern unsigned long Ogx_VblCounter(void);
    const Uint64 now = SDL_GetPerformanceCounter();
    if (!s_vbl_period)
        s_vbl_period = s_perf_freq * 1001 / 60000;
    Uint64 t;
    unsigned q;
    do {                                /* (the thread finishes a write before the game runs again) */
        q = s_vbl_seq;
        __asm__ volatile("" ::: "memory");
        t = s_vbl_ref_t ? ogx_vbl_time(Ogx_VblCounter() + 1) : now + s_vbl_period / 2;
        __asm__ volatile("" ::: "memory");
    } while ((q & 1) || q != s_vbl_seq);
    return t > now ? t : now;
}

static int ogx_smooth_on(void)
{
    extern int Ogx_ShiftPossible(void);
    int32_t cx, cy, px, py;
    return s_subpixel_scroll && !s_cut_on && Ogx_ShiftPossible() && Render_ScrollMotion(&cx, &cy, &px, &py);
}

/* The shift of a present on the TV at `t_show`, in the frame's pixels: from the frame's camera
 * (cx, cy), the one before it (px, py) and when it was made (t_frame). */
static int ogx_shift_of(int32_t cx, int32_t cy, int32_t px, int32_t py, int32_t ex, int32_t ey,
                        Uint64 t_frame, Uint64 dur, Uint64 t_show, float *sx, float *sy)
{
    double dx, dy, a = 1.0;
    dx = (double)(cx - px) / 65536.0;
    dy = (double)(cy - py) / 65536.0;
    if (dx > 24.0 || dx < -24.0 || dy > 24.0 || dy < -24.0)
        return 0;                       /* (a cut, not a move: the frame where it is) */
    if (s_display_hz <= 0 || Platform_ActivePacingFps() != s_display_hz) {
        /* (as vsync-experiment's smooth_motion_alpha: a little past the frame -- a refresh just
         *  after the next frame is due, 70 on 60 as well -- and a frame that stands, the match
         *  paused, where the game has it) */
        const Uint64 from = t_frame + s_ogx_behind;
        a = (t_show > from ? (double)(t_show - from) : 0.0) /
            (dur ? (double)dur : (double)s_perf_freq / (double)Platform_ActivePacingFps());
        a = a > 1.5 ? 1.0 : a > 1.3 ? 1.3 : a;
    }
    /* (ex, ey: how far a replay's smoothed camera is from the one the frame is drawn at) */
    *sx = (float)(((double)((uint32_t)(cx - ex) & 0xFFFFu) + (double)ex) / 65536.0 - (1.0 - a) * dx);
    *sy = (float)(((double)((uint32_t)(cy - ey) & 0xFFFFu) + (double)ey) / 65536.0 - (1.0 - a) * dy);  /* (signed: ex can be < 0) */
    return 1;
}

static void ogx_hud_layer_clear(int slot)
{
    if (slot >= 0 && slot < 4 && s_hudl[slot].at)
        for (int y = s_hudl[slot].y0; y < s_hudl[slot].y1; y++)
            memset(s_hudl[slot].at + (size_t)y * s_hudl[slot].px + s_hudl[slot].x0, 0,
                   (size_t)(s_hudl[slot].x1 - s_hudl[slot].x0) * 4);
    if (slot >= 0 && slot < 4)
        s_hudl[slot].at = NULL;
}

/* The HUD into its layer (opaque where it is, see-through elsewhere) instead of into the frame. */
static void ogx_hud_layer(uint32_t *hud, int fbpx, int slot, int over)
{
    int bx0 = 1 << 30, by0 = 1 << 30, bx1 = 0, by1 = 0;
    s_hud_strip_w = s_hud_strip_h = 0;
    ogx_hud_layer_clear(slot);
    if (over) {                         /* (smooth motion: what the game drew over the figures, under the HUD) */
        for (int y = 0; y < _screen_height; y++) {
            const uint8_t *src = s_over + (size_t)y * _screen_width;
            uint32_t      *dst = hud + (size_t)y * fbpx;
            for (int x = 0; x < _screen_width; x++) {
                const uint8_t ci = src[x];
                if (ci != kOverKey) {
                    const SDL_Color c = s_palette[ci];
                    dst[x] = 0xFF000000u | ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | (uint32_t)c.b;
                    if (x < bx0) bx0 = x;
                    if (x >= bx1) bx1 = x + 1;
                    if (y < by0) by0 = y;
                    by1 = y + 1;
                }
            }
        }
    }
    if (hud_layer_pending()) {
        for (int y = s_hud_y0; y < s_hud_y1; y++) {
            const uint8_t *src = s_hud_layer + (size_t)y * _screen_width;
            uint32_t      *dst = hud + (size_t)y * fbpx;
            for (int x = s_hud_x0; x < s_hud_x1; x++) {
                const uint8_t ci = src[x];
                if (ci) {
                    const SDL_Color c = s_palette[ci];
                    dst[x] = 0xFF000000u | ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | (uint32_t)c.b;
                }
            }
        }
        if (s_hud_x0 < bx0) bx0 = s_hud_x0;
        if (s_hud_y0 < by0) by0 = s_hud_y0;
        if (s_hud_x1 > bx1) bx1 = s_hud_x1;
        if (s_hud_y1 > by1) by1 = s_hud_y1;
    }
    if (slot >= 0 && slot < 4 && bx1 > bx0 && by1 > by0) {
        s_hudl[slot].at = hud;
        s_hudl[slot].px = fbpx;
        s_hudl[slot].x0 = bx0; s_hudl[slot].y0 = by0;
        s_hudl[slot].x1 = bx1; s_hudl[slot].y1 = by1;
    }
}

/* ---- Smooth motion's figures on the Xbox (the atlas: Platform_SpriteCell) ----
 * A frame's figures went into the atlas's cells: converted into one of the two atlas textures
 * (the other is the frame's before, which the thread may still show), and each gets its place at
 * the frame (base) and its way over it (from the last frame's place: dx, dy) -- where it is at a
 * refresh is base - (1 - a) * way, a the share of the frame's time gone by then. When the GPU
 * cannot show them (no memory, sharp's two passes) they go back into the frame. */
typedef struct { int16_t cx, cy, w, h; float x, y; } OgxFig;   /* (ogxbox_present.c's) */
typedef struct { int16_t cx, cy, w, h; float bx, by, dx, dy; } OgxFigWay;
static OgxFigWay s_figway[kAtlasSprites];
static int       s_figway_n, s_figway_atlas = -1;
static int       s_atlas_tex_i, s_atlas_tex_rows[2];
static int       s_ogx_fig_ready;               /* the atlas texture and the HUD's layer are there */

static int smooth_figures_on(void)
{
    extern int Ogx_ShiftPossible(void);
    return s_smooth_motion == 2 && s_ogx_fig_ready && s_subpixel_scroll && !s_cut_on && s_display_hz > 0 &&
           Platform_ActivePacingFps() != s_display_hz && Ogx_PresentOn() && Ogx_ShiftPossible();
}

static double ogx_alpha(Uint64 t_frame, Uint64 dur, Uint64 t_show)
{
    double a = 1.0;
    if (s_display_hz <= 0 || Platform_ActivePacingFps() != s_display_hz) {
        /* (as vsync-experiment's smooth_motion_alpha: a little past the frame -- a refresh just
         *  after the next frame is due, 70 on 60 as well -- and a frame that stands, the match
         *  paused, where the game has it) */
        const Uint64 from = t_frame + s_ogx_behind;
        a = (t_show > from ? (double)(t_show - from) : 0.0) /
            (dur ? (double)dur : (double)s_perf_freq / (double)Platform_ActivePacingFps());
        a = a > 1.5 ? 1.0 : a > 1.3 ? 1.3 : a;
    }
    return a;
}

/* The figures where they are at `a`. */
static int ogx_figs_at(const OgxFigWay *way, int n, double a, OgxFig *out)
{
    for (int i = 0; i < n; i++) {
        out[i].cx = way[i].cx; out[i].cy = way[i].cy; out[i].w = way[i].w; out[i].h = way[i].h;
        out[i].x = (float)((double)way[i].bx - (1.0 - a) * (double)way[i].dx);
        out[i].y = (float)((double)way[i].by - (1.0 - a) * (double)way[i].dy);
    }
    return n;
}

/* The atlas's cells and the layer over them into the frame (8-bit), as the game would have drawn them. */
static void ogx_figures_into_frame(int over)
{
    uint8_t *frame = (uint8_t *)frame_source();
    if (!frame)
        return;
    for (int i = 0; i < s_atlas.count; i++) {
        const int x = s_atlas.s[i].x, y = s_atlas.s[i].y, w = s_atlas.s[i].w, h = s_atlas.s[i].h;
        for (int r = 0; r < h; r++) {
            const int fy = y + r;
            if (fy < 0 || fy >= _screen_height)
                continue;
            const uint8_t *src = s_atlas.buf + (size_t)(s_atlas.s[i].cy + r) * _screen_width + s_atlas.s[i].cx;
            uint8_t *dst = frame + (size_t)fy * FRONTBUFFER_ROW_STRIDE_BYTES;
            for (int c = 0; c < w; c++) {
                const int fx = x + c;
                if (fx >= 0 && fx < _screen_width && src[c])
                    dst[fx] = src[c];
            }
        }
    }
    if (over)
        for (int y = 0; y < _screen_height; y++) {
            const uint8_t *src = s_over + (size_t)y * _screen_width;
            uint8_t *dst = frame + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES;
            for (int x = 0; x < _screen_width; x++)
                if (src[x] != kOverKey)
                    dst[x] = src[x];
        }
}

/* This frame's figures to the GPU: the atlas converted, each figure's place and way (s_figway). */
static int ogx_figures_prepare(void)
{
    extern uint32_t *Ogx_AtlasTarget(int i, int *pitchPx);
    static uint32_t preparedSerial;
    static int prepared;
    if (prepared && preparedSerial == s_atlas.serial)
        return 1;                       /* (the same frame presented again: a replay's slow motion) */
    const int ai = !s_atlas_tex_i;
    int pitch = 0;
    uint32_t *tex = Ogx_AtlasTarget(ai, &pitch);
    if (!tex)
        return 0;
    const int rows = s_atlas.shelfY + s_atlas.shelfH <= OGX_ATLAS_H ? s_atlas.shelfY + s_atlas.shelfH : OGX_ATLAS_H;
    for (int y = 0; y < rows; y++) {
        const uint8_t *src = s_atlas.buf + (size_t)y * _screen_width;
        uint32_t *dst = tex + (size_t)y * pitch;
        for (int x = 0; x < _screen_width; x++) {
            const uint8_t ci = src[x];
            if (ci) {
                const SDL_Color c = s_palette[ci];
                dst[x] = 0xFF000000u | ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | (uint32_t)c.b;
            } else {
                dst[x] = 0;
            }
        }
    }
    for (int y = rows; y < s_atlas_tex_rows[ai]; y++)
        memset(tex + (size_t)y * pitch, 0, (size_t)_screen_width * 4);
    s_atlas_tex_rows[ai] = rows;
    s_atlas_tex_i = ai;
    sprite_atlas_pair();
    prepared = 1;
    preparedSerial = s_atlas.serial;
    {
        const int moving = s_atlas.prevStamp && s_atlas.stamp - s_atlas.prevStamp <= 100;
        int n = 0;
        for (int i = 0; i < s_atlas.count && n < kAtlasSprites; i++) {
            OgxFigWay *f = &s_figway[n++];
            const double dx = (double)(s_atlas.s[i].worldX - s_atlas.s[i].prevX) / 65536.0,
                         dy = (double)(s_atlas.s[i].worldY - s_atlas.s[i].prevY) / 65536.0;
            f->cx = (int16_t)s_atlas.s[i].cx; f->cy = (int16_t)s_atlas.s[i].cy;
            f->w = (int16_t)s_atlas.s[i].w;   f->h = (int16_t)s_atlas.s[i].h;
            const float wx = (float)((double)s_atlas.s[i].worldX / 65536.0), wy = (float)((double)s_atlas.s[i].worldY / 65536.0);
            const int way = moving && s_atlas.s[i].moved && dx <= 24.0 && dx >= -24.0 && dy <= 24.0 && dy >= -24.0;
            const int pk = s_atlas.s[i].pk;
            /* A replay's places are whole pixels (the camera's too): steps of 1, 2, 1, 2 for a
             * steady 1.5 -- moved from one to the next each refresh, the figure lurched. Its place
             * and way smoothed (an alpha-beta filter: predicted from the last, a part of what it
             * missed by taken in), and moved along that; a jump starts it again. The match's places
             * have their fractions: as they are. */
            if (!s_atlas.s[i].id && way && pk >= 0) {
                const float pfx = s_atlas.prev[pk].fx, pfy = s_atlas.prev[pk].fy;
                const float ex = wx - (pfx + s_atlas.prev[pk].vx), ey = wy - (pfy + s_atlas.prev[pk].vy);
                if (ex > 3.0f || ex < -3.0f || ey > 3.0f || ey < -3.0f) {
                    s_atlas.s[i].fx = wx; s_atlas.s[i].fy = wy;
                    s_atlas.s[i].vx = (float)dx; s_atlas.s[i].vy = (float)dy;
                    f->dx = (float)dx;  /* (started again: its own way, from where it was drawn) */
                    f->dy = (float)dy;
                } else {
                    s_atlas.s[i].fx = pfx + s_atlas.prev[pk].vx + 0.4f * ex;
                    s_atlas.s[i].fy = pfy + s_atlas.prev[pk].vy + 0.4f * ey;
                    s_atlas.s[i].vx = s_atlas.prev[pk].vx + 0.12f * ex;
                    s_atlas.s[i].vy = s_atlas.prev[pk].vy + 0.12f * ey;
                    f->dx = s_atlas.s[i].fx - pfx;
                    f->dy = s_atlas.s[i].fy - pfy;
                }
            } else {
                s_atlas.s[i].fx = wx; s_atlas.s[i].fy = wy;
                s_atlas.s[i].vx = way ? (float)dx : 0.0f;
                s_atlas.s[i].vy = way ? (float)dy : 0.0f;
                f->dx = way ? (float)dx : 0.0f;
                f->dy = way ? (float)dy : 0.0f;
            }
            f->bx = (float)((double)s_atlas.s[i].x + (s_atlas.s[i].fx - s_atlas.s[i].drawnX));
            f->by = (float)((double)s_atlas.s[i].y + (s_atlas.s[i].fy - s_atlas.s[i].drawnY));
        }
        /* A replay's ball shadow is the ball's, a pixel right and down on the ground: smoothed each
         * by itself, the two parted by up to a pixel. The shadow takes the ball's smoothing -- its
         * horizontal always, its vertical with the ball on the ground (a ball in the air leaves it). */
        for (int i = 0; i < s_atlas.count && i < n; i++) {
            if (s_atlas.s[i].id || s_atlas.s[i].kind != 1069 + 1)
                continue;
            const float sx = (float)((double)s_atlas.s[i].worldX / 65536.0), sy = (float)((double)s_atlas.s[i].worldY / 65536.0);
            int b = -1;
            float best = 4.0f;
            for (int k = 0; k < s_atlas.count && k < n; k++) {
                if (k == i || s_atlas.s[k].id || s_atlas.s[k].w > 8 || s_atlas.s[k].h > 8)
                    continue;
                const float bx = (float)((double)s_atlas.s[k].worldX / 65536.0);
                const float d = bx - sx > 0 ? bx - sx : sx - bx;
                if (d < best && (float)((double)s_atlas.s[k].worldY / 65536.0) <= sy + 2.0f) {
                    best = d;
                    b = k;
                }
            }
            if (b < 0)
                continue;
            const float bwx = (float)((double)s_atlas.s[b].worldX / 65536.0), bwy = (float)((double)s_atlas.s[b].worldY / 65536.0);
            const int pk = s_atlas.s[i].pk;
            const float pfx = pk >= 0 ? s_atlas.prev[pk].fx : sx, pfy = pk >= 0 ? s_atlas.prev[pk].fy : sy;
            s_atlas.s[i].fx = sx + (s_atlas.s[b].fx - bwx);
            s_atlas.s[i].vx = s_atlas.s[b].vx;
            if (sy - bwy <= 3.0f) {
                s_atlas.s[i].fy = sy + (s_atlas.s[b].fy - bwy);
                s_atlas.s[i].vy = s_atlas.s[b].vy;
            }
            OgxFigWay *f = &s_figway[i];
            if (f->dx != 0.0f || f->dy != 0.0f) {
                f->dx = s_atlas.s[i].fx - pfx;
                f->dy = s_atlas.s[i].fy - pfy;
                if (f->dx > 24.0f || f->dx < -24.0f || f->dy > 24.0f || f->dy < -24.0f)
                    f->dx = f->dy = 0.0f;
            }
            f->bx = (float)((double)s_atlas.s[i].x + (s_atlas.s[i].fx - s_atlas.s[i].drawnX));
            f->by = (float)((double)s_atlas.s[i].y + (s_atlas.s[i].fy - s_atlas.s[i].drawnY));
        }
        s_figway_n = n;
        s_figway_atlas = ai;
    }
    return 1;
}

/* ---- The picture again, for the refresh without a frame of its own ----
 * A thread above the game's priority wakes at every vertical blank (pbkit's event: its time is
 * the blank's). When the game's last frame was queued just before this blank -- on the TV from
 * now -- it sleeps until shortly before the next blank and looks: no newer frame queued (the game
 * is still making it, at 50 on 60 one time in five), and the presenter not busy, it queues that
 * frame again, moved for the next refresh. Decided at the last moment, not guessed from how long
 * frames take: the next frame then comes a refresh later only when it is queued in the last
 * ~1.5 ms before the blank. The frame's camera and time are a copy taken at its present (the
 * game makes the next one meanwhile). */

static volatile int s_bigShift, s_bigShiftX, s_bigShiftY;
static void ogx_tr(char c)
{
    char *t = s_tr[s_trw];
    if (s_trn < (int)sizeof s_tr[0] - 1)
        t[s_trn++] = c;
}

/* For the watchdog (platform_ogxbox.c): where the thread is, and a count of its blanks. It runs
 * above the game: stuck in a wait, nothing else ran -- the log too just stopped. */
volatile const char *g_ogxSmoothStage = "not started";
volatile long        g_ogxSmoothBeat;
volatile long        g_ogxSmoothSleepMs;  /* (the sleep it is in, for the watchdog) */
/* The clock (rdtsc) seen going back between two blanks, or a sleep that would have run past the
 * next blank: neither can happen with a clock that only goes forward -- counted, the last one's
 * values kept, logged by the game's thread (ogx_smooth_stats). A freeze (2026-12-04): the thread
 * and the game both stopped in their sleeps, the blanks going on. */
static volatile long   s_clkBack, s_clkLong;
static volatile Uint64 s_clkWas, s_clkNow, s_clkDecide;

static int SDLCALL ogx_smooth_thread_fn(void *unused)
{
    extern unsigned long Ogx_VblCounter(void);
    extern void Ogx_WaitVbl(void), Ogx_ThreadHigh(void), Ogx_SleepMs(int);
    extern unsigned long Ogx_PresentAgainAt(long serial, int on, float sx, float sy, int atlas, int n,
                                            const void *figs), Ogx_Scanout(void);
    static OgxFig figs[kAtlasSprites];
    const Uint64 ms = s_perf_freq / 1000;
    unsigned long shownBuf = 0, shownBlank = 0;
    long lastSerial = 0;
    (void)unused;
    /* (an exception in here into the log as well: the frame lives on this thread's stack) */
    void *crashFrame[2];
    { extern void Ogx_CrashLogInstall(void *frame); Ogx_CrashLogInstall(crashFrame); }
    Ogx_ThreadHigh();
    s_lead = ms * 4;
    for (;;) {
        g_ogxSmoothStage = "waiting for the blank";
        Ogx_WaitVbl();
        g_ogxSmoothBeat++;
        g_ogxSmoothStage = "after the blank";
        const Uint64 t = SDL_GetPerformanceCounter();
        {
            static Uint64 tLast;
            if (tLast && t < tLast) {
                s_clkWas = tLast; s_clkNow = t;
                s_clkBack++;
            }
            tLast = t;
        }
        const unsigned long m = Ogx_VblCounter();
        s_vbl_seq++;
        __asm__ volatile("" ::: "memory");
        ogx_vbl_exact(m, t);
        __asm__ volatile("" ::: "memory");
        s_vbl_seq++;
        const Uint64 next = t + s_vbl_period;   /* (blank m + 1) */
        s_sa_blanks++;
        if (shownBuf) {                 /* (the last picture: on the TV at the blank it was for?) */
            if (m == shownBlank) {
                if (Ogx_Scanout() != shownBuf) {
                    s_lead = s_lead + ms < ms * 8 ? s_lead + ms : ms * 8;   /* (a late picture is a hitch: */
                    s_sa_gpulate++;                                         /*  a millisecond more, and */
                    ogx_tr('!');                                            /*  back only very slowly) */
                } else if (s_lead > ms * 3) {
                    s_lead -= s_lead / 1024;
                }
            }
            shownBuf = 0;
        }
        if (!s_smooth_live) {
            ogx_tr('.');
            continue;
        }
        const Uint64 decide = next - s_lead - ms;   /* (the sleep wakes up to a tick late) */
        Uint64 now = SDL_GetPerformanceCounter();
        g_ogxSmoothStage = "sleeping to its moment";
        if (decide > now && decide - now > s_vbl_period) {     /* (never past the next blank) */
            s_clkNow = now; s_clkDecide = decide; s_clkWas = t;
            s_clkLong++;
        } else if (decide > now) {
            g_ogxSmoothSleepMs = (long)((decide - now) / ms);
            Ogx_SleepMs((int)((decide - now) / ms));
            g_ogxSmoothSleepMs = 0;
        }
        g_ogxSmoothStage = "making the picture";
        now = SDL_GetPerformanceCounter();
        if (now + s_lead * 3 / 4 > next) {
            s_sa_late++;
            ogx_tr('L');
            continue;
        }
        /* The game's latest frame, where everything in it is at the next blank. (The game writes
         * the copy that is not current; one the game is just presenting is not taken: the
         * presenter's serial is not the copy's yet.) */
        const typeof(s_snapb[0]) *snap = &s_snapb[s_snapi];
        if (!s_smooth_live || snap->serial == 0) {
            ogx_tr('.');
            continue;
        }
        float sx = 0.0f, sy = 0.0f;
        int on = 0;
        if (snap->mode == 2)
            on = ogx_shift_of(snap->cx, snap->cy, snap->px, snap->py, snap->ex, snap->ey, snap->t_frame, snap->dur, next, &sx, &sy);
        else if (snap->mode == 1) {     /* (SMOOTH SCROLLING without smooth motion: the remainder alone) */
            sx = (float)((uint32_t)snap->cx & 0xFFFFu) / 65536.0f;
            sy = (float)((uint32_t)snap->cy & 0xFFFFu) / 65536.0f;
            on = 1;
        }
        const int nf = snap->atlas >= 0 ? snap->nfig : 0;
        const double a = ogx_alpha(snap->t_frame, snap->dur, next);
        if (snap->mode == 2 && next > snap->t_frame + s_ogx_behind + snap->dur * 13 / 10)
            s_sa_held++;
        for (int i = 0; i < nf; i++) {
            figs[i].cx = snap->fig[i].cx; figs[i].cy = snap->fig[i].cy;
            figs[i].w = snap->fig[i].w;   figs[i].h = snap->fig[i].h;
            figs[i].x = (float)((double)snap->fig[i].bx - (1.0 - a) * (double)snap->fig[i].dx);
            figs[i].y = (float)((double)snap->fig[i].by - (1.0 - a) * (double)snap->fig[i].dy);
        }
        {   /* (a picture moved further than a camera's frame could: logged by the game's thread) */
            const float m = sx > 0 ? sx : -sx, n = sy > 0 ? sy : -sy;
            if (on && (m > 6.0f || n > 6.0f || sx != sx || sy != sy)) {
                s_bigShift++;
                s_bigShiftX = (int)(sx * 16.0f); s_bigShiftY = (int)(sy * 16.0f);
            }
        }
        const long serial = snap->serial;
        g_ogxSmoothStage = "presenting (the presenter's stage says where)";
        if ((shownBuf = Ogx_PresentAgainAt(serial, on, sx, sy, snap->atlas, nf, figs)) != 0) {
            shownBlank = m + 1;
            { extern void FpsOverlay_Extra(void); FpsOverlay_Extra(); }  /* (the FPS: the TV's pictures) */
            if (serial == lastSerial) {
                s_sa_again++;           /* (a frame shown again) */
                ogx_tr('A');
            } else {
                s_sa_newer++;
                ogx_tr('N');
            }
            lastSerial = serial;
        } else {
            s_sa_raced++;               /* (the game between its copy and its frame: the picture stays) */
            ogx_tr('R');
        }
    }
    return 0;
}

/* Once a second, from the game's thread (the log is not the thread's to write). */
static void ogx_smooth_stats(int frames)
{
    static Uint32 t0;
    static int lines, nframes;
    const Uint32 now = SDL_GetTicks();
    nframes += frames;
    if (!t0)
        t0 = now;
    if (now - t0 < 1000)
        return;
    if (s_smooth_live && lines < 300) {         /* (what the thread draws from: the latest frame) */
        extern uint16_t _replayState;
        extern volatile uint16_t _playHighlightFlag;
        const typeof(s_snapb[0]) *sn = &s_snapb[s_snapi];
        int moving = 0;
        for (int i = 0; i < sn->nfig; i++)
            moving += sn->fig[i].dx != 0.0f || sn->fig[i].dy != 0.0f;
        fprintf(stderr, "[ogxbox] smooth frame: mode %d, camera %s (%d,%d px), %d figures (%d moving), its way %d us%s\n",
                sn->mode, sn->motion ? "moving" : "still", (int)((sn->cx - sn->px) / 65536), (int)((sn->cy - sn->py) / 65536),
                sn->nfig, moving, (int)(sn->dur * 1000000 / s_perf_freq), _playHighlightFlag || _replayState ? "; a replay" : "");
    }
    if (s_clkBack || s_clkLong) {
        fprintf(stderr, "[ogxbox] clock: %ld times back between two blanks, %ld sleeps past the next blank not slept "
                        "(the last: t %08lx%08lx, now %08lx%08lx, until %08lx%08lx; a blank %lu ticks)\n",
                (long)s_clkBack, (long)s_clkLong, (unsigned long)(s_clkWas >> 32), (unsigned long)s_clkWas,
                (unsigned long)(s_clkNow >> 32), (unsigned long)s_clkNow, (unsigned long)(s_clkDecide >> 32),
                (unsigned long)s_clkDecide, (unsigned long)s_vbl_period);
        s_clkBack = s_clkLong = 0;
    }
    if (s_bigShift) {
        fprintf(stderr, "[ogxbox] smooth: %d pictures moved further than 6 px (the last by %d,%d, 1/16 px)\n",
                s_bigShift, s_bigShiftX, s_bigShiftY);
        s_bigShift = 0;
    }
    if (s_smooth_live && lines++ < 300)         /* (whole numbers: nxdk's printf has no %f) */
        fprintf(stderr, "[ogxbox] smooth: %d frames, %d blanks: %d a new frame, %d one again; not drawn: %d woken too late, "
                        "%d the game mid-frame; %d on the TV a blank late; the game's frame takes %d us, a picture "
                        "is queued %d us before the blank, the TV's %d us; %d past their way, shown %d us behind\n",
                nframes, s_sa_blanks, s_sa_newer, s_sa_again, s_sa_late, s_sa_raced, s_sa_gpulate,
                (int)((Uint64)s_rf_dur * 1000000 / s_perf_freq), (int)(s_lead * 1000000 / s_perf_freq),
                (int)(s_vbl_period * 1000000 / s_perf_freq), s_sa_held,
                (int)((Uint64)s_ogx_behind * 1000000 / s_perf_freq));
    if (s_smooth_live && lines < 40) {          /* (the trace, a blank a letter: N a new frame drawn, A the
                                                 *  frame again, R the game mid-frame, L woken late, ! the
                                                 *  last picture a blank late, . off) */
        const int w = s_trw, n = s_trn;
        s_trw = !w;
        s_trn = 0;
        s_tr[w][n < (int)sizeof s_tr[0] ? n : (int)sizeof s_tr[0] - 1] = 0;
        fprintf(stderr, "[ogxbox] smooth trace: %s\n", s_tr[w]);
    }
    s_sa_held = s_sa_again = s_sa_late = s_sa_busy = s_sa_newer = s_sa_blanks = s_sa_raced = s_sa_gpulate = 0;
    nframes = 0;
    t0 = now;
}

static void render_frame_ogx(void)
{
    SDL_LockMutex(s_render_mtx);
    const Uint64 rf_start = SDL_GetPerformanceCounter();
    struct { int32_t cx, cy, px, py, ex, ey; int motion; } cam = {0};
    s_rf_start = (uint32_t)rf_start;    /* (smooth motion's thread: the game presenting) */
    s_rf_busy = 1;
    Perf_Begin(PERF_PRESENT);
    Perf_Mark("present: palette, fade");
    refresh_palette_from_copper();
    menu_fade_over_backdrop();

    int fbpx = 0;
    Perf_Mark("present: the frame to 32 bits (ogx_frame_target)");
    uint32_t *fb = ogx_frame_target(&fbpx);
    Perf_Mark("present: the HUD layer, smooth motion's setup");
    if (!fb) {
        Perf_End(PERF_PRESENT);
        s_rf_busy = 0;
        SDL_UnlockMutex(s_render_mtx);
        return;
    }
    /* (smooth motion: this frame's figures in the atlas and what was drawn over them in a layer --
     *  shown by the GPU, each where it is at the refresh; or, if it cannot, put back in the frame) */
    extern uint32_t *Ogx_HudTarget(const void *fb);
    const int figs_drawn = sprite_atlas_pending();
    const int over_drawn = figs_drawn && s_over && s_over_serial == s_atlas.serial;
    uint32_t *hud = ogx_smooth_on() ? Ogx_HudTarget(fb) : NULL;
    int figs_gpu = 0;
    if (hud) {
        int unused;
        extern uint32_t *Ogx_AtlasTarget(int i, int *pitchPx);
        s_ogx_fig_ready = Ogx_AtlasTarget(0, &unused) != NULL;
    }
    if (figs_drawn) {
        figs_gpu = hud && ogx_figures_prepare();
        if (!figs_gpu)
            ogx_figures_into_frame(over_drawn);
    }
    int arcade_full = 0;
    { extern int _gArcadeMode;
      extern int Arcade_RenderFullScreen(uint32_t *, int, int, int);
      if (_gArcadeMode)
          arcade_full = Arcade_RenderFullScreen(fb, fbpx, _screen_width, _screen_height); }
    Perf_Mark("present: the frame's 8 bits to 32 (chunky_to_rgba)");
    if (!arcade_full) {
        chunky_to_rgba(fb, fbpx);
        { extern int _gArcadeMode;
          extern void Arcade_CompositeOverlay(uint32_t *, int, int, int);
          if (_gArcadeMode)
              Arcade_CompositeOverlay(fb, fbpx, _screen_width, _screen_height); }
    }
    {   /* (smooth motion: the HUD on its layer, the picture's move for the refresh it is shown at) */
        extern int Ogx_RingIndex(const void *fb);
        const int slot = Ogx_RingIndex(fb);
        extern void Ogx_PresentHud(int on), Ogx_PresentShift(int on, float sx, float sy);
        extern void Ogx_PresentFigures(int atlas, int n, const void *figs);
        static int told;
        static OgxFig figs[kAtlasSprites];
        float sx = 0.0f, sy = 0.0f;
        Perf_Mark("present: the HUD layer / ogx_hud_over");
        ogx_smooth_stats(1);
        if (hud) {
            ogx_hud_layer(hud, fbpx, slot, figs_gpu && over_drawn);
            {   extern void Ogx_PresentHudRect(const void *fb, int x0, int y0, int x1, int y1);
                if (slot >= 0 && slot < 4 && s_hudl[slot].at)
                    Ogx_PresentHudRect(fb, s_hudl[slot].x0, s_hudl[slot].y0, s_hudl[slot].x1, s_hudl[slot].y1);
                else
                    Ogx_PresentHudRect(fb, 0, 0, 0, 0);
            }
            Ogx_PresentHud(1);
            cam.motion = Render_ScrollMotion(&cam.cx, &cam.cy, &cam.px, &cam.py);
            {   /* A replay's camera is in whole pixels as its figures are (ogx_figures_prepare):
                 * smoothed as they are, once a frame -- not again when the same frame is presented
                 * again (slow motion); the picture moved by how far it is from the drawn one. */
                extern uint16_t _replayState;
                extern volatile uint16_t _playHighlightFlag;
                static double fx, fy, vx, vy;
                static int fon;
                static uint32_t fserial;
                const int rep = _replayState || _playHighlightFlag;
                if (!rep || !cam.motion) {
                    fon = 0;
                } else {
                    const double wx = cam.cx / 65536.0, wy = cam.cy / 65536.0;
                    double pfx = fx, pfy = fy;
                    if (!fon || fserial != s_atlas.serial) {
                        const double ex = wx - (fx + vx), ey = wy - (fy + vy);
                        if (!fon || ex > 3.0 || ex < -3.0 || ey > 3.0 || ey < -3.0) {
                            pfx = cam.px / 65536.0; pfy = cam.py / 65536.0;
                            fx = wx; fy = wy; vx = wx - pfx; vy = wy - pfy;
                        } else {
                            fx = pfx + vx + 0.4 * ex; fy = pfy + vy + 0.4 * ey;
                            vx += 0.12 * ex;          vy += 0.12 * ey;
                        }
                        fon = 1;
                        fserial = s_atlas.serial;
                        cam.px = (int32_t)(pfx * 65536.0); cam.py = (int32_t)(pfy * 65536.0);
                        const int32_t ncx = (int32_t)(fx * 65536.0), ncy = (int32_t)(fy * 65536.0);
                        cam.ex = ncx - cam.cx; cam.ey = ncy - cam.cy;
                        cam.cx = ncx; cam.cy = ncy;
                    }
                }
            }
            {
                const Uint64 show = ogx_next_vbl();
                if (s_smooth_motion)
                    Ogx_PresentShift(cam.motion && ogx_shift_of(cam.cx, cam.cy, cam.px, cam.py, cam.ex, cam.ey,
                                                                s_ogx_frame_perf, s_ogx_frame_dur, show, &sx, &sy), sx, sy);
                else {          /* (SMOOTH SCROLLING alone: the camera's remainder below a pixel, as on a PC) */
                    sx = (float)((uint32_t)cam.cx & 0xFFFFu) / 65536.0f;
                    sy = (float)((uint32_t)cam.cy & 0xFFFFu) / 65536.0f;
                    Ogx_PresentShift(cam.motion, sx, sy);
                }
                if (figs_gpu)
                    Ogx_PresentFigures(s_figway_atlas,
                                       ogx_figs_at(s_figway, s_figway_n, ogx_alpha(s_ogx_frame_perf, s_ogx_frame_dur, show), figs), figs);
                else
                    Ogx_PresentFigures(-1, 0, NULL);
            }
            if (!told && figs_gpu) {
                told = 1;
                fprintf(stderr, "[ogxbox] smooth motion: on (SMOOTH SCROLLING; the game at %d, the TV at %d Hz%s; "
                                "%d figures)\n", Platform_ActivePacingFps(), s_display_hz,
                        s_smooth_thread ? "; the refresh thread runs" : "", s_figway_n);
            }
        } else {
            Ogx_PresentFigures(-1, 0, NULL);
            ogx_hud_layer_clear(slot);
            Ogx_PresentHud(0);
            Ogx_PresentShift(0, 0.0f, 0.0f);
            ogx_hud_over(fb, fbpx);
        }
    }
    /* The game's rate not the TV's (the Amiga's 50, DOS's 70 on 60 Hz): the refresh thread draws
     * every refresh from the latest frame, the game only hands its frames over -- it runs at its
     * own rate, not held to the TV's by the presents (DOS ran at 60, too slow), as the swos.eu
     * replayer does. Moved for each refresh with smooth motion; as it is without. */
    s_smooth_live = s_display_hz > 0 && Platform_ActivePacingFps() != s_display_hz;
    if (s_smooth_live && !s_smooth_thread)
        s_smooth_thread = SDL_CreateThread(ogx_smooth_thread_fn, "smooth", NULL);
    /* (no SDL_RenderClear and no copy of the frame: it is in place already) */
    Perf_Mark("present: the overlays (draw_overlays)");
    Gfx_BeginFrame();
    s_directFrame = fb;
    s_directPitch = fbpx;
    s_pinN = 0;
    {   /* With the HUD on its layer (the picture moves under it) the overlays -- the FPS corner, the
         * mark -- go there too, unmoved, as a PC draws them over the presented picture: SDL's
         * renderer drawn into the layer for them, which it writes see-through (its pixels have no
         * alpha), made opaque where they are (Platform_PinRect) and added to the layer's box. */
        SDL_Surface *ws = hud ? SDL_GetWindowSurface(s_window) : NULL;
        void *keep = ws ? ws->pixels : NULL;
        /* (SDL's renderer queues its drawing and does it at the present or a flush: what was queued
         *  for the frame done into the frame, the overlays done into the layer while it is there) */
        if (ws)
            SDL_RenderFlush(s_renderer);
        if (ws) {
            ws->pixels = hud;
            s_directFrame = hud;
            s_directIsLayer = 1;
        }
        draw_overlays();
        s_directIsLayer = 0;
        if (ws) {
            SDL_RenderFlush(s_renderer);
            ws->pixels = keep;
            const int slot = Ogx_RingIndex(fb);
            for (int i = 0; i < s_pinN && slot >= 0 && slot < 4; i++) {
                int x0 = s_pinRects[4 * i], y0 = s_pinRects[4 * i + 1];
                int x1 = x0 + s_pinRects[4 * i + 2], y1 = y0 + s_pinRects[4 * i + 3];
                if (x0 < 0) x0 = 0;
                if (y0 < 0) y0 = 0;
                if (x1 > _screen_width) x1 = _screen_width;
                if (y1 > _screen_height) y1 = _screen_height;
                if (x1 <= x0 || y1 <= y0)
                    continue;
                for (int y = y0; y < y1 && s_pinOpaque[i]; y++)
                    for (int x = x0; x < x1; x++)
                        hud[(size_t)y * fbpx + x] |= 0xFF000000u;
                if (!s_hudl[slot].at) {
                    s_hudl[slot].at = hud;
                    s_hudl[slot].px = fbpx;
                    s_hudl[slot].x0 = x0; s_hudl[slot].y0 = y0;
                    s_hudl[slot].x1 = x1; s_hudl[slot].y1 = y1;
                } else {
                    if (x0 < s_hudl[slot].x0) s_hudl[slot].x0 = x0;
                    if (y0 < s_hudl[slot].y0) s_hudl[slot].y0 = y0;
                    if (x1 > s_hudl[slot].x1) s_hudl[slot].x1 = x1;
                    if (y1 > s_hudl[slot].y1) s_hudl[slot].y1 = y1;
                }
            }
            if (s_pinN && slot >= 0 && slot < 4 && s_hudl[slot].at)
                Ogx_PresentHudRect(fb, s_hudl[slot].x0, s_hudl[slot].y0, s_hudl[slot].x1, s_hudl[slot].y1);
        }
    }
    s_directFrame = NULL;
    Gfx_EndFrame();
    Perf_End(PERF_PRESENT);
    Perf_Mark("present: SDL's flush (its queued drawing)");
    SDL_RenderFlush(s_renderer);        /* (the frame finished before it is published: the thread's
                                         *  copy and the presenter's serial then a moment apart) */
    Perf_Mark("present: the pad pointer, the frame for smooth motion's thread");
    ogx_draw_pad_pointer(fb, fbpx);     /* (over everything: the menus' pad pointer) */
    {   /* (smooth motion: this frame for its thread -- it draws every refresh from it; published
         *  before the frame is handed over, with the presenter's serial it will have) */
        extern long Ogx_PresentSerial(void);
        extern void Ogx_PresentDefer(int on);
        const int ni = !s_snapi;
        const int defer = s_smooth_live && s_smooth_thread;
        extern uint16_t _replayState;
        extern volatile uint16_t _playHighlightFlag;
        static uint32_t pubAtlas;
        static Uint64 lastNewT;
        /* (a replay's frame presented again -- slow motion's extra ticks: its way goes on, not
         *  from its start again; a frame's way as long as the one before stood) */
        const int again = (_replayState || _playHighlightFlag) && hud && figs_gpu && s_atlas.serial == pubAtlas &&
                          s_snapb[s_snapi].serial;
        if (again) {
            s_snapb[ni] = s_snapb[s_snapi];
        } else {
        const Uint64 one = s_perf_freq / (Uint64)(Platform_ActivePacingFps() > 0 ? Platform_ActivePacingFps() : 50);
        const Uint64 stood = s_ogx_frame_perf - lastNewT;
        lastNewT = s_ogx_frame_perf;
        pubAtlas = hud && figs_gpu ? s_atlas.serial : 0;
        s_snapb[ni].mode = !hud || !cam.motion ? 0 : s_smooth_motion ? 2 : 1;
        s_snapb[ni].serial = Ogx_PresentSerial() + 1;
        s_snapb[ni].cx = cam.cx; s_snapb[ni].cy = cam.cy; s_snapb[ni].px = cam.px; s_snapb[ni].py = cam.py;
        s_snapb[ni].motion = cam.motion;
        s_snapb[ni].ex = cam.ex; s_snapb[ni].ey = cam.ey;
        s_snapb[ni].t_frame = s_ogx_frame_perf;
        s_snapb[ni].dur = stood > one + one / 4 && stood < one * 4 + one / 2 ? stood : one;
        s_snapb[ni].atlas = hud && figs_gpu ? s_figway_atlas : -1;
        s_snapb[ni].nfig = hud && figs_gpu ? s_figway_n : 0;
        for (int i = 0; i < s_snapb[ni].nfig; i++) {
            s_snapb[ni].fig[i].cx = s_figway[i].cx; s_snapb[ni].fig[i].cy = s_figway[i].cy;
            s_snapb[ni].fig[i].w = s_figway[i].w;   s_snapb[ni].fig[i].h = s_figway[i].h;
            s_snapb[ni].fig[i].bx = s_figway[i].bx; s_snapb[ni].fig[i].by = s_figway[i].by;
            s_snapb[ni].fig[i].dx = s_figway[i].dx; s_snapb[ni].fig[i].dy = s_figway[i].dy;
        }
        }
        s_snapb[ni].serial = Ogx_PresentSerial() + 1;
        if (!again)
            ogx_note_made();
        {   /* (a replay's first frames, one line each: what its smooth motion is made from) */
            extern uint16_t _replayState;
            extern volatile uint16_t _playHighlightFlag;
            static int lines, inReplay;
            static Uint64 tBefore;
            const int rep = _replayState || _playHighlightFlag;
            if (rep && !inReplay)
                lines = 0;
            inReplay = rep;
            if (rep && lines < 150) {
                const typeof(s_snapb[0]) *sn = &s_snapb[ni];
                int k = -1, still = 0;
                for (int i = 0; i < sn->nfig; i++) {
                    if (sn->fig[i].dx != 0.0f || sn->fig[i].dy != 0.0f) { if (k < 0) k = i; }
                    else still++;
                }
                fprintf(stderr, "[ogxbox] replay frame %d%s: +%d us, way %d us, mode %d, camera %d,%d from %d,%d, smoothed by %d,%d "
                                "(1/256 px), %d figures (%d still)%s",
                        lines, again ? " (again)" : "", (int)((sn->t_frame - tBefore) * 1000000 / s_perf_freq), (int)(sn->dur * 1000000 / s_perf_freq),
                        sn->mode, (int)(sn->cx / 256), (int)(sn->cy / 256), (int)(sn->px / 256), (int)(sn->py / 256),
                        (int)(sn->ex / 256), (int)(sn->ey / 256), sn->nfig, still, k < 0 ? "\n" : "");
                if (k >= 0)
                    fprintf(stderr, ", one at %d,%d moved %d,%d (1/16 px)\n", (int)(sn->fig[k].bx * 16), (int)(sn->fig[k].by * 16),
                            (int)(sn->fig[k].dx * 16), (int)(sn->fig[k].dy * 16));
                lines++;
            }
            tBefore = s_snapb[ni].t_frame;
        }
        {   /* (a replay's black pictures: the frame black, or the HUD's layer opaque all over? --
             *  a grid of 8 x 8 points of each, the first 60 such frames) */
            extern uint16_t _replayState;
            extern volatile uint16_t _playHighlightFlag;
            static int told;
            if ((_replayState || _playHighlightFlag) && told < 60) {
                int black = 0, opaque = 0;
                for (int gy = 0; gy < 8; gy++)
                    for (int gx = 0; gx < 8; gx++) {
                        const size_t at = (size_t)((gy * 2 + 1) * _screen_height / 16) * fbpx + (gx * 2 + 1) * _screen_width / 16;
                        black += (fb[at] & 0xFFFFFFu) == 0;
                        opaque += hud && (hud[at] >> 24) != 0;
                    }
                if (black >= 56 || opaque >= 32) {
                    told++;
                    fprintf(stderr, "[ogxbox] replay black? frame %d of 64 points black, the HUD's layer %d opaque; "
                                    "again %d, mode %d, figures %d, shift from camera %d,%d (1/256 px), smoothed by %d,%d, "
                                    "replay state %d\n",
                            black, opaque, again, s_snapb[ni].mode, s_snapb[ni].nfig,
                            (int)((s_snapb[ni].cx - s_snapb[ni].px) / 256), (int)((s_snapb[ni].cy - s_snapb[ni].py) / 256),
                            (int)(s_snapb[ni].ex / 256), (int)(s_snapb[ni].ey / 256), (int)_replayState);
                }
            }
        }
        __asm__ volatile("" ::: "memory");
        s_snapi = ni;
        Ogx_PresentDefer(defer);
        { extern void FpsOverlay_External(int on); FpsOverlay_External(defer); }  /* (its thread counts) */
        Perf_Mark("present: to the GPU (SDL_RenderPresent)");
        SDL_RenderPresent(s_renderer);
        Perf_Mark("present: after the GPU's present");
        Ogx_PresentDefer(0);
    }
    {
        const Uint64 now = SDL_GetPerformanceCounter();
        if (now - rf_start < s_perf_freq / 20)
            s_rf_dur = s_rf_dur ? (uint32_t)((int32_t)s_rf_dur + ((int32_t)(now - rf_start) - (int32_t)s_rf_dur) / 16)
                                : (uint32_t)(now - rf_start);
        s_rf_busy = 0;
    }
    SDL_UnlockMutex(s_render_mtx);
}
#endif

static void render_frame_impl(int pump_full)
{
    /* SDL_PollEvent -> SDL_PumpEvents pulls from the OS window message queue, which on
     * Windows MUST run on the window-owning (main) thread. The SDL_AddTimer worker calls
     * this as a software-renderer fallback (tick_timer_cb) when the main thread stalls
     * >60ms, so off the main thread we pass pump_full=0 and only drain already-queued
     * QUIT/WINDOW events (pump_quit_only / SDL_PeepEvents, thread-safe). Doing the full pump
     * from the worker deadlocks the main thread; an F12 screenshot (which holds s_render_mtx
     * across the blocking PNG file write, stalling main past 60ms) was the reliable trigger. */
    const char *was = NULL;
#ifdef SWOS_OGXBOX_BUILD
    if (pump_full) {
        was = (const char *)g_ogxGameStage;
        OGX_GSTAGE("render: the events");
    }
#endif
    if (pump_full)
        pump_events_any_thread();
    else
        pump_quit_only();
#ifdef SWOS_OGXBOX_BUILD
    if (pump_full)
        OGX_GSTAGE("render: the frame");
#endif
    render_frame_body(pump_full);
#ifdef SWOS_OGXBOX_BUILD
    if (pump_full)
        OGX_GSTAGE(was);
#endif
    (void)was;
}

static void render_frame_body(int pump_full)
{
#ifdef SWOS_WASM_BUILD
    /* The ONLY audio pump on WASM (no timer/worker thread), once per jittery
     * emscripten_sleep frame: AudioSDL_Tick fills the queue to its target. */
#endif
    AudioSDL_Tick();

    if (s_gpu) {
        if (pump_full && s_frame_skip_now) return;
        render_frame_gpu(pump_full);
        return;
    }
#ifdef SWOS_OGXBOX_BUILD
    if (Ogx_PresentOn() && s_renderer) {
        if (pump_full && s_frame_skip_now) return;
        render_frame_ogx();
        return;
    }
#endif
    if (!s_renderer || !s_textures[0]) return;
    if (pump_full && s_frame_skip_now) return;

    SDL_LockMutex(s_render_mtx);
    Perf_Begin(PERF_PRESENT);
    Perf_Mark("present: palette, fade");

    /* Upload into the next texture in the ring (not the one the GPU is still
     * sampling from a recent frame) — see the s_textures[] comment. */
    SDL_Texture *tex = s_textures[s_tex_idx];
    s_tex_idx = (s_tex_idx + 1) % PLATFORM_TEX_RING;

    /* Render the current Amiga framebuffer INTO CACHED RAM (s_frame_rgba), never
     * into the texture's mapped memory — that's the D3D11 write-combined trap. The
     * buffer is tightly packed so the row pitch in pixels is exactly _screen_width. */
    refresh_palette_from_copper();
    menu_fade_over_backdrop();

    uint32_t *fb   = s_frame_rgba;
    const int fbpx = _screen_width;              /* row pitch, in pixels */

    /* Arcade flag-select / service screens render a full RGBA frame; when one is
     * active it replaces the normal 8bpp path. Otherwise convert the framebuffer
     * and (in attract) composite the logo/INSERT-COIN overlay. */
    int arcade_full = 0;
    { extern int _gArcadeMode;
      extern int Arcade_RenderFullScreen(uint32_t *, int, int, int);
      if (_gArcadeMode)
          arcade_full = Arcade_RenderFullScreen(fb, fbpx, _screen_width, _screen_height); }
    if (!arcade_full) {
        Perf_Mark("present: the frame's 8 bits to 32 (chunky_to_rgba)");
        chunky_to_rgba(fb, fbpx);
        Perf_Mark("present: captures, the HUD layer, the pixel filter");
        { extern int _gArcadeMode;
          extern void Arcade_CompositeOverlay(uint32_t *, int, int, int);
          if (_gArcadeMode)
              Arcade_CompositeOverlay(fb, fbpx, _screen_width, _screen_height); }
    }

    frame_captures(fb, pump_full);

#ifndef SWOS_OGXBOX_BUILD
    if (s_sw_draw && !arcade_full && !s_cut_on) {   /* (Platform_DirectFrame) */
        s_directFrame = fb;
        s_directPitch = fbpx;
        ModHooks_FrameInPlace();
        s_directFrame = NULL;
        Perf_Mark("present: captures, the HUD layer, the pixel filter");
    }
#endif

    /* Compose the HUD overlay into the scratch strip of the SAME buffer, then
     * hand frame + overlay to the GPU in ONE bulk upload from cached RAM. The
     * rect covers only the rows actually used, so a frame with a small HUD
     * uploads barely more than the screen itself. */
    {
        int stripRows = compose_hud_strip(fb, _screen_width);
        SDL_Rect up = { 0, 0, _screen_width, PLATFORM_SCREEN_H + stripRows };
        Perf_Mark("present: the frame into SDL's texture (SDL_UpdateTexture)");
        SDL_UpdateTexture(tex, &up, fb, _screen_width * 4);
        Perf_Mark("present: SDL's drawing of the picture (scaling)");
    }

    if (s_stretch || s_cropN || crop_now())
        apply_picture_scaling();       /* the window may have changed size */
    SDL_RenderClear(s_renderer);
    /* SWOS_PRESENT_STATS=1 reports what the present path costs. The draw calls
     * are what changed here (two-pass scaling adds a blit); RenderPresent is
     * deliberately excluded because on a vsynced hardware renderer it is mostly
     * the wait, which would drown the signal. On the software renderer the
     * pixels are pushed inside these calls, so this IS the cost there. */
    if (s_present_stats) {
        Uint64 t0 = SDL_GetPerformanceCounter();
        present_frame_copy(tex);
        s_present_ticks += SDL_GetPerformanceCounter() - t0;
        if (++s_present_frames >= 250) {
            fprintf(stderr, "[present] %.3f ms/frame in the present path (%d frames)\n",
                    1000.0 * (double)s_present_ticks / (double)s_perf_freq / s_present_frames,
                    s_present_frames);
            s_present_ticks = 0; s_present_frames = 0;
        }
    } else {
        present_frame_copy(tex);
    }
    /* The built-in mods' drawing over the frame (src/mod_hooks.c: the weather), before the
     * CRT effects so the grille and the glass sit on top of it too. */
    Perf_Mark("present: the overlays (draw_overlays)");
    Gfx_BeginFrame();
    draw_overlays();
    Gfx_EndFrame();
    capture_presented_frame();     /* after every draw, before the swap */
    Perf_End(PERF_PRESENT);
    Perf_Mark("present: SDL's present (SDL_RenderPresent)");
    SDL_RenderPresent(s_renderer);
    Perf_Mark("present: after SDL's present");

    SDL_UnlockMutex(s_render_mtx);
}

void Platform_RenderFrame(void)
{
    render_frame_impl(1);   /* public entry: runs on the main thread, full SDL event pump */
}

/* ---- Full vblank: render + 50 Hz pacing ---------------------------
 * Called from WaitForVSync on the game/main thread. Pumps SDL events
 * here (main thread only) before rendering the frame. */
static void (*s_frame_hook)(void);

void Platform_SetFrameHook(void (*hook)(void))
{
    s_frame_hook = hook;
}

/* SWOS_KEY_SCRIPT="<frame>:<key> <frame>:<key> ..." (or comma-separated) -- press each key on that frame of
 * Platform_VBlank and release it three frames later. Key names are SDL's (Return,
 * Escape, Up, Down, Left, Right, Space ...). For driving a menu with nobody at the
 * keyboard: pair it with SWOS_PRESENT_CAPTURE to see what the keys did. "Shift+<key>" and "Ctrl+<key>" hold that key;
 * "<key>@<n>" keeps it down n frames, as a hand does (Return@12). Frame counts
 * depend on load times, so leave generous gaps. */
enum { kKeyScriptMax = 256 };
/* typed: a character as a real keyboard types it (`type=`): the key's KEYDOWN -- with SHIFT held
 * for a shifted symbol -- and its SDL_TEXTINPUT, the key let go two frames on. */
static struct { uint32_t frame; SDL_Keycode key; char text[32]; uint8_t typed, shift; uint16_t hold; } s_key_script[kKeyScriptMax];

/* The key a US keyboard types `c` with, and whether SHIFT is held for it. */
static SDL_Keycode typed_key(char c, uint8_t *shift)
{
    static const char kShifted[] = "!@#$%^&*()_+:\"<>?~{}|", kBase[] = "1234567890-=;',./`[]\\";
    const char *at;
    *shift = 0;
    if (c >= 'A' && c <= 'Z') {
        *shift = 1;
        return (SDL_Keycode)(c - 'A' + 'a');
    }
    if (c && (at = strchr(kShifted, c)) != NULL) {
        *shift = 1;
        return (SDL_Keycode)kBase[at - kShifted];
    }
    return (SDL_Keycode)(uint8_t)c;            /* (a-z, 0-9, space and the unshifted symbols) */
}
static int      s_key_script_len = -1;      /* -1 = not read yet */
static uint32_t s_key_script_frame;

static void push_key(SDL_Keycode key, int down)
{
    static int shift, ctrl;             /* a pushed SHIFT or CTRL is held: the keys after it say so */
    SDL_Event ev;
    memset(&ev, 0, sizeof ev);
    if (key == SDLK_LSHIFT)
        shift = down;
    if (key == SDLK_LCTRL)
        ctrl = down;
    ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    ev.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    ev.key.keysym.sym = key;
    ev.key.keysym.scancode = SDL_GetScancodeFromKey(key);
    ev.key.keysym.mod = (Uint16)((shift ? KMOD_LSHIFT : 0) | (ctrl ? KMOD_LCTRL : 0));
    SDL_PushEvent(&ev);
}

void Platform_TestKey(int32_t key, int32_t down) { push_key((SDL_Keycode)key, down); }   /* (a test's: career_autopilot.c) */

static void key_script_tick(void)
{
    if (s_key_script_len < 0) {
        const char *spec = getenv("SWOS_KEY_SCRIPT");
        s_key_script_len = 0;
        while (spec && *spec && s_key_script_len < kKeyScriptMax) {
            char name[32];
            unsigned frame;
            int used = 0;
            /* Entries are separated by spaces OR commas: a test harness that passes
             * environment through a word-split variable (relay_test.sh's HOST_ENV)
             * cannot carry spaces. */
            while (*spec == ',' || *spec == ' ')
                spec++;
            if (sscanf(spec, "%u:%31[^ ,]%n", &frame, name, &used) != 2 || used == 0)
                break;
            s_key_script[s_key_script_len].frame = frame;
            s_key_script[s_key_script_len].text[0] = '\0';
            s_key_script[s_key_script_len].hold = 3;
            if (strncmp(name, "type=", 5) == 0) {
                /* typed characters, one every 4 frames, as a real keyboard sends them; %XX for a
                 * character the script cannot hold (%20 a space, %2C a comma) */
                const char *t = name + 5;
                uint32_t at = frame;
                while (*t && s_key_script_len < kKeyScriptMax) {
                    char c = *t++;
                    unsigned hex;
                    if (c == '%' && sscanf(t, "%2x", &hex) == 1) {
                        c = (char)hex;
                        t += 2;
                    }
                    s_key_script[s_key_script_len].frame = at;
                    s_key_script[s_key_script_len].text[0] = c;
                    s_key_script[s_key_script_len].text[1] = '\0';
                    s_key_script[s_key_script_len].typed = 1;
                    s_key_script[s_key_script_len].key = typed_key(c, &s_key_script[s_key_script_len].shift);
                    s_key_script_len++;
                    at += 4;
                }
                spec += used;
                continue;
            }
            s_key_script[s_key_script_len].typed = 0;
            {
                char *at = strchr(name, '@');
                if (at && at[1] && strncmp(name, "text=", 5) != 0) {
                    const int n = atoi(at + 1);
                    s_key_script[s_key_script_len].hold = (uint16_t)(n > 0 ? n : 3);
                    *at = '\0';
                }
            }
            if (strncmp(name, "text=", 5) == 0) {
                /* typed text (SDL_TEXTINPUT), '_' for a space: the chat (match_chat.c) */
                char *t = s_key_script[s_key_script_len].text;
                snprintf(t, sizeof s_key_script[0].text, "%s", name + 5);
                for (; *t; t++)
                    if (*t == '_')
                        *t = ' ';
                s_key_script[s_key_script_len].key = SDLK_UNKNOWN;
                s_key_script_len++;
            } else if ((s_key_script[s_key_script_len].shift = strncmp(name, "Shift+", 6) == 0 ? 1 :
                                                               strncmp(name, "Ctrl+", 5) == 0 ? 2 : 0),
                       (s_key_script[s_key_script_len].key =
                            SDL_GetKeyFromName(name + (s_key_script[s_key_script_len].shift == 1 ? 6 :
                                                       s_key_script[s_key_script_len].shift == 2 ? 5 : 0))) == SDLK_UNKNOWN)
                fprintf(stderr, "[keys] SWOS_KEY_SCRIPT: unknown key '%s'\n", name);
            else
                s_key_script_len++;
            spec += used;
        }
        if (s_key_script_len > 0)
            fprintf(stderr, "[keys] SWOS_KEY_SCRIPT: %d key presses\n", s_key_script_len);
    }
    if (s_key_script_len == 0)
        return;
    for (int i = 0; i < s_key_script_len; i++) {
        if (s_key_script[i].typed) {
            if (s_key_script[i].frame == s_key_script_frame) {
                SDL_Event ev;
                if (s_key_script[i].shift)
                    push_key(SDLK_LSHIFT, 1);
                push_key(s_key_script[i].key, 1);
                memset(&ev, 0, sizeof ev);
                ev.type = SDL_TEXTINPUT;
                snprintf(ev.text.text, sizeof ev.text.text, "%s", s_key_script[i].text);
                SDL_PushEvent(&ev);
                fprintf(stderr, "[keys] frame %u: typed '%s'%s\n", (unsigned)s_key_script_frame,
                        s_key_script[i].text, s_key_script[i].shift ? " (shift)" : "");
            }
            if (s_key_script[i].frame + 2 == s_key_script_frame) {
                push_key(s_key_script[i].key, 0);
                if (s_key_script[i].shift)
                    push_key(SDLK_LSHIFT, 0);
            }
            continue;
        }
        if (s_key_script[i].text[0]) {
            if (s_key_script[i].frame == s_key_script_frame) {
                SDL_Event ev;
                memset(&ev, 0, sizeof ev);
                ev.type = SDL_TEXTINPUT;
                snprintf(ev.text.text, sizeof ev.text.text, "%s", s_key_script[i].text);
                SDL_PushEvent(&ev);
                fprintf(stderr, "[keys] frame %u: text \"%s\"\n", (unsigned)s_key_script_frame,
                        s_key_script[i].text);
            }
            continue;
        }
        if (s_key_script[i].frame == s_key_script_frame) {
            if (s_key_script[i].shift)          /* ("Shift+F12", "Ctrl+F12") */
                push_key(s_key_script[i].shift == 2 ? SDLK_LCTRL : SDLK_LSHIFT, 1);
            push_key(s_key_script[i].key, 1);
            fprintf(stderr, "[keys] frame %u: %s%s\n", (unsigned)s_key_script_frame,
                    s_key_script[i].shift == 2 ? "Ctrl+" : s_key_script[i].shift ? "Shift+" : "",
                    SDL_GetKeyName(s_key_script[i].key));
        }
        if (s_key_script[i].frame + s_key_script[i].hold == s_key_script_frame) {
            push_key(s_key_script[i].key, 0);
            if (s_key_script[i].shift)
                push_key(s_key_script[i].shift == 2 ? SDLK_LCTRL : SDLK_LSHIFT, 0);
        }
    }
    s_key_script_frame++;
}

int Platform_VBlank(void)
{
    /* Drive the Amiga Level-3 ISR from the main thread too, in case the
     * SDL_Timer worker thread is starved (common on WSL2 where main-
     * thread spin loops can monopolise CPU). The throttle inside the
     * wrapper means double-firing from both threads is harmless. */
    RunInt3HandlerThrottled();
    if (s_frame_hook)
        s_frame_hook();
    return Platform_Present();
}

#ifdef SWOS_WASM_BUILD
/* Platform_DelayNextFrame's wait, for the browser's own pacing (Platform_Present). */
static double s_wasm_extra_ms;
#endif

#ifdef SWOS_OGXBOX_BUILD
static int ogx_vblank_paced(void);
#endif
void Platform_DelayNextFrame(uint32_t us)
{
#ifdef SWOS_WASM_BUILD
    /* The browser paces with its own deadline, below, not s_next_frame_perf: without
     * this a netplay time sync's "slow down a little" went nowhere, the browser that
     * ran ahead stayed ahead, and its peer rolled back (a clean two-browser match:
     * 31 rollbacks on one side, 1 on the other, 2 waits asked for and not taken). */
    s_wasm_extra_ms += us / 1000.0;
    return;
#endif
    if ((s_vsync_enabled && s_display_hz > 0 && s_display_hz == Platform_ActivePacingFps())
#ifdef SWOS_OGXBOX_BUILD
        || ogx_vblank_paced()
#endif
       ) {
        if (us >= 1000)
            SDL_Delay(us / 1000);
        return;
    }
    s_next_frame_perf += (Uint64)us * s_perf_freq / 1000000u;
}

/* Platform_VBlank without the VBlank interrupt: show the finished frame and pace. A
 * netplay match runs the interrupt inside its frame step instead, exactly once per
 * simulated frame (src/netplay_match.c). */
/* SWOS_PRESENT_STATS=1, the other half: how EVENLY frames are shown. The cost above
 * says whether a frame fits its budget; this says whether the frames arrive on a
 * steady beat, which is what a player sees as smooth or stuttering. Measured between
 * successive main-thread presents, against the rate the game is pacing at, so a
 * replay at its own recorded rate is judged against that rate. */
static void present_interval_stats(void)
{
    static Uint64 s_last, s_sum, s_min, s_max;
    static int32_t s_n, s_long, s_short;
    Uint64 now = SDL_GetPerformanceCounter();
    if (s_last) {
        Uint64 d = now - s_last;
        double period = (double)s_perf_freq / (double)Platform_ActivePacingFps();
        if (!s_n || d < s_min) s_min = d;
        if (d > s_max) s_max = d;
        s_sum += d;
        if ((double)d > period * 1.5) s_long++;
        if ((double)d < period * 0.5) s_short++;
        if (++s_n >= 250) {
            double ms = 1000.0 / (double)s_perf_freq;
            fprintf(stderr, "[present] interval %.2f ms mean, %.2f..%.2f ms, target %.2f ms "
                            "(%d Hz): %d long (>1.5x), %d short (<0.5x) of %d\n",
                    (double)s_sum / s_n * ms, (double)s_min * ms, (double)s_max * ms,
                    period * ms, Platform_ActivePacingFps(), s_long, s_short, s_n);
            if (frame_skip_on())
                fprintf(stderr, "[present] frame skip: %d of %d not shown\n",
                        s_frames_skipped, s_n);
            s_frames_skipped = 0;
            s_sum = s_max = 0; s_n = s_long = s_short = 0;
        }
    }
    s_last = now;
}

#ifdef SWOS_OGXBOX_BUILD
/* The original Xbox with the game at the TV's rate (the menus, XBLA's 60): the TV's refreshes
 * are the clock -- one frame each, as a console game -- not the timer as well. Both at once
 * fought: the timer's 60.000 against the TV's 59.94 filled the presenter's queue, the present
 * then waited up to a refresh for the buffer on screen, the frame was late on the timer and
 * the timer dropped it (the menus showed 52 frames a second, 2026-12-04). */
#include <xboxkrnl/xboxkrnl.h>   /* (NtYieldExecution) */
static int ogx_vblank_paced(void)
{
    return Ogx_PresentOn() && s_display_hz > 0 && s_display_hz == Platform_ActivePacingFps();
}

/* After the present: until the refresh after the one the last frame waited for (a frame that
 * took longer than a refresh goes on at once, nothing caught up). */
static void ogx_wait_vblank(void)
{
    extern unsigned long Ogx_VblankCount(void);
    static unsigned long s_last;
    unsigned long v = Ogx_VblankCount();
    while (v == s_last) {
        NtYieldExecution();
        v = Ogx_VblankCount();
    }
    s_last = v;
}
#endif

/* Has this frame already missed its deadline? s_next_frame_perf is still the last
 * frame's, so the frame's own is one period on. */
static int frame_is_late(void)
{
    Uint64 period = (Uint64)s_perf_freq / (Uint64)Platform_ActivePacingFps();
    return s_next_frame_perf && SDL_GetPerformanceCounter() > s_next_frame_perf + period;
}

/* The controls were just read for the frame about to run (SWOS_PRESENT_STATS on Direct3D 11:
 * the clock its latency is measured from, src/sokol_impl_d3d11.c). */
static void latency_input_read(void)
{
#if defined(GPU_NATIVE) && defined(SOKOL_D3D11)
    if (s_present_stats && s_gpu)
        GpuNative_InputRead();
#endif
}

/* ---- Smooth motion: an EXPERIMENT (every GPU presenter; OpenGL and Metal only with vsync, which is
 * where they read the screen's clock -- GpuPresent_UntilRefresh. SCROLL LOCK or INSERT switches it, or SWOS_SMOOTH=1;
 * a green mark top left while it is on) ----
 * The game makes 50 or 70 frames a second and the screen shows 60: the pitch scrolls in uneven
 * steps. Here the frame on screen is shown again for every refresh of the screen, shifted as far
 * towards its own camera as the time since it was made says -- from the camera of the frame
 * before it at the frame's start to its own a frame later (the swos.eu replayer's "smooth
 * motion", the camera's half of it). The picture is the finished frame, moved as a whole: the
 * pitch scrolls evenly, a figure keeps the game's steps over it. The HUD does not move (its
 * layer). Nothing of the match is touched; what is shown is a frame behind at the most.
 * Needs [video] subpixel_scroll (the shift is its). */
#ifndef SWOS_OGXBOX_BUILD              /* (the Xbox has its own, with its presenter: above) */
void Platform_SetSmoothMotion(int on)
{
    s_smooth_motion = on ? 2 : 0;
    fprintf(stderr, "[render] smooth motion: %s (VIDEO OPTIONS)\n", on ? "on" : "off");
}
#endif

int Platform_SmoothMotionNoVsync(void)
{
    return s_gpu && GpuPresent_ClockNeedsVsync() && s_vsync_asked && !GpuPresent_Vsync();
}

/* The screen's clock is known (GpuPresent_UntilRefresh): asked once a frame, in Platform_Present
 * -- smooth_motion_on is asked for every figure drawn. */
static int s_smooth_clock;

/* Not with a shader (a slang preset, Retro TV's): its picture is the game's at its own size, where
 * the camera's shift between two frames could only go in whole pixels and the figures by another
 * rule than the pitch -- it was tried and looked wrong (figures a pixel off the pitch, or the
 * scrolling in jolts). With a shader the game shows its frames as without smooth motion. */
static int smooth_motion_on(void)
{
    return s_smooth_motion && s_gpu && s_subpixel_scroll && s_smooth_clock && !GpuSlang_Active();
}

/* How far the picture handed over now is between the frame before the one on screen (0) and that
 * frame (1): it is on the screen at the next refresh. 0 where that is not known. */
static int smooth_motion_alpha(double *alpha)
{
    double until, a;
    if (!smooth_motion_on() || s_cut_on || !s_smooth_frame_perf)
        return 0;
    until = GpuPresent_UntilRefresh();
    if (until < 0.0)
        return 0;
    a = ((double)(SDL_GetPerformanceCounter() - s_smooth_frame_perf) / (double)s_perf_freq + until) /
        (s_smooth_stood > 0.0 ? s_smooth_stood : 1.0 / (double)Platform_ActivePacingFps());
    /* (a little past the frame: a refresh just after the next is due. A frame that stands -- the
     *  match paused, a menu over it -- is where the game has it: no further) */
    *alpha = a < 0.0 ? 0.0 : a > 1.5 ? 1.0 : a > 1.3 ? 1.3 : a;
    return 1;
}

/* The picture's shift: the camera shown, from the camera the frame was drawn at, in its pixels. */
static int smooth_motion_shift(float *sx, float *sy)
{
    extern int Render_ScrollMotion(int32_t *curX, int32_t *curY, int32_t *prevX, int32_t *prevY);
    int32_t cx, cy, px, py;
    double dx, dy, a;
    if (!smooth_motion_alpha(&a) || !Render_ScrollMotion(&cx, &cy, &px, &py))
        return 0;
    dx = (double)(cx - px) / 65536.0;
    dy = (double)(cy - py) / 65536.0;
    if (dx > 24.0 || dx < -24.0 || dy > 24.0 || dy < -24.0)
        return 0;                       /* (a cut, not a move: the frame where it is) */
    *sx = (float)((double)((uint32_t)cx & 0xFFFFu) / 65536.0 - (1.0 - a) * dx);
    *sy = (float)((double)((uint32_t)cy & 0xFFFFu) / 65536.0 - (1.0 - a) * dy);
    return 1;
}

/* Where each of the frame's figures is shown now: where it was drawn, less the picture's shift
 * (`camX`, `camY`: the camera moves under it), and on its way from the last frame's place -- from
 * the whole pixels it was drawn at to where it is by the refresh. A figure that was not there the
 * frame before, or is more than 24 pixels from where it was, is where the frame has it. */
static int smooth_motion_sprites(float camX, float camY)
{
#ifdef SWOS_OGXBOX_BUILD                /* (ogx_figures_prepare places them there) */
    (void)camX; (void)camY;
    return 0;
#else
    double a = 1.0;
    const int moving = smooth_motion_alpha(&a) && s_atlas.prevStamp && s_atlas.stamp - s_atlas.prevStamp <= 100;
    sprite_atlas_pair();
    for (int i = 0; i < s_atlas.count; i++) {
        double x = (double)s_atlas.s[i].worldX / 65536.0, y = (double)s_atlas.s[i].worldY / 65536.0;
        const double dx = (double)(s_atlas.s[i].worldX - s_atlas.s[i].prevX) / 65536.0,
                     dy = (double)(s_atlas.s[i].worldY - s_atlas.s[i].prevY) / 65536.0;
        if (moving && s_atlas.s[i].moved && dx <= 24.0 && dx >= -24.0 && dy <= 24.0 && dy >= -24.0) {
            x -= (1.0 - a) * dx;
            y -= (1.0 - a) * dy;
        }
        s_atlas.list[i].cx = (int16_t)s_atlas.s[i].cx;
        s_atlas.list[i].cy = (int16_t)s_atlas.s[i].cy;
        s_atlas.list[i].w = (int16_t)s_atlas.s[i].w;
        s_atlas.list[i].h = (int16_t)s_atlas.s[i].h;
        s_atlas.list[i].x = (float)((double)s_atlas.s[i].x - (double)camX + (x - (double)s_atlas.s[i].drawnX));
        s_atlas.list[i].y = (float)((double)s_atlas.s[i].y - (double)camY + (y - (double)s_atlas.s[i].drawnY));
    }
    return s_atlas.count;
#endif
}

static void smooth_wait_until(Uint64 t)
{
    const Uint64 margin = (Uint64)((double)s_perf_freq * 0.002);
    Uint64 now = SDL_GetPerformanceCounter();
    if (t > now + margin) {
        const Uint32 ms = (Uint32)((double)(t - now - margin) * 1000.0 / (double)s_perf_freq);
        if (ms > 0)
            SDL_Delay(ms);
    }
    while (SDL_GetPerformanceCounter() < t) {
    }
}

/* Between two frames of the game: the frame on screen handed over once for EVERY refresh of the
 * screen -- three milliseconds before it (SWOS_SMOOTH_LEAD), or at once when it is nearer. A
 * refresh that comes just after the next frame of the game is due (`deadline`) is this frame's
 * too, handed over before the game runs: the next frame would not be ready for it. (Leaving those
 * out, and the ones nearer than the lead, showed one refresh in six the picture before -- 50
 * pictures a second on a 60 Hz screen.) Returns with time left for the caller's wait. */
static void smooth_motion_show_again(Uint64 deadline)
{
    static double leadMs = -1.0;
    static Uint64 shownFor;             /* the refresh the last picture was handed over for */
    if (leadMs < 0.0) {
        const char *v = getenv("SWOS_SMOOTH_LEAD");
        leadMs = v && atof(v) > 0.0 ? atof(v) : 3.0;
    }
    const Uint64 ms = (Uint64)((double)s_perf_freq / 1000.0);
    const Uint64 lead = (Uint64)((double)s_perf_freq * leadMs / 1000.0), past = ms / 3;
    if (!smooth_motion_on())
        return;
    for (int32_t i = 0; i < 8; i++) {
        const Uint64 now = SDL_GetPerformanceCounter();
        const double until = GpuPresent_UntilRefresh();
        Uint64 refresh, at;
        if (until < 0.0)
            return;
        refresh = now + (Uint64)(until * (double)s_perf_freq);
        if (refresh >= deadline + lead + 2 * ms)
            return;                     /* (the next frame of the game is in time for it) */
        if (shownFor && (refresh > shownFor ? refresh - shownFor : shownFor - refresh) < 4 * ms) {
            /* (this refresh has its picture: handed over before the last frame of the game ran) */
            if (refresh + past >= deadline)
                return;
            smooth_wait_until(refresh + past);
            continue;
        }
        at = refresh > lead ? refresh - lead : now;
        if (at + 2 * ms > deadline)
            at = deadline > 2 * ms ? deadline - 2 * ms : now;   /* (before the game runs) */
        if (at > now)
            smooth_wait_until(at);
        render_frame_impl(1);
        shownFor = refresh;
        if (refresh + past >= deadline)
            return;
        smooth_wait_until(refresh + past);
    }

}

/* Vsync, and the game paces at the screen's own rate: was this frame paced by the screen? The
 * other presenters' present waited for the refresh already. Direct3D 11's does not (its frames are
 * handed over without a queue, src/sokol_impl_d3d11.c's head): the wait for the refresh comes
 * here, after the frame was handed over and before the controls are read for the next. 0 where
 * the screen cannot be waited for, or the wait came back in under half a frame (a screen that is
 * off): the timer paces the frame then. */
static int paced_by_screen(void)
{
#if defined(GPU_NATIVE) && defined(SOKOL_D3D11)
    if (s_gpu) {
        const Uint64 prev = s_next_frame_perf;
        if (!GpuNative_WaitFrame())
            return 0;
        return !prev || (SDL_GetPerformanceCounter() - prev) * 2 >=
                        (Uint64)s_perf_freq / (Uint64)Platform_ActivePacingFps();
    }
#endif
    return 1;
}

static int platform_present(void);
int Platform_Present(void)
{
    /* (where the frame's time goes, perf_stats.h: the frame ends here) */
    Perf_Mark("present: Platform_Present");
    const int r = platform_present();
    Perf_Mark("game: after the present");
    Perf_MarkFrame();
    return r;
}

/* ---- The web's start-up, its sound (Platform_LoadingYield) ----
 * From the window to the main menu the game loads for seconds on end without drawing a frame
 * (the world, the competitions, the teams, the menus: 7.5 s on a desktop, more in a browser) while
 * the title music plays. A desktop's audio thread keeps it going; a browser has one thread, which
 * fills the sound only between frames, and plays it only when the game gives the page its turn --
 * so the music stuttered and broke off all through the loading (2026-12-11). Every file the game
 * opens comes through here (the web build links fopen to __wrap_fopen, fork.mk): at most every
 * 50 ms the sound is filled and the browser gets its turn (emscripten_sleep(0)). Only while
 * starting up, out of the mixer's own code, and not inside itself. */
static double s_yield_last;
static int s_yield_loading = 1, s_yield_inside;
static double yield_now(void) { return SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency(); }

enum { kLoadingQueueMs = 400 };          /* (the sound filled ahead while loading: AudioSDL_SetQueueMs) */

void Platform_LoadingDone(void)
{
    extern void AudioSDL_SetQueueMs(int ms);
    s_yield_loading = 0;
    AudioSDL_SetQueueMs(0);             /* (back to the usual) */
}

void Platform_LoadingYield(void)
{
    extern int AudioSDL_Busy(void);
    if (!s_yield_loading || s_yield_inside || !s_window)
        return;
    const double now = yield_now();
    if (now - s_yield_last < 50.0 || AudioSDL_Busy())
        return;
    s_yield_inside = 1;
#ifdef SWOS_WASM_BUILD
    {
        extern void AudioSDL_SetQueueMs(int ms);
        AudioSDL_SetQueueMs(kLoadingQueueMs);
        AudioSDL_Tick();
    }
    emscripten_sleep(0);
#endif
    s_yield_last = yield_now();
    s_yield_inside = 0;
}

#ifdef SWOS_FOPEN_WRAP
FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
    Platform_LoadingYield();
    return __real_fopen(path, mode);
}
#ifdef __GLIBC__                        /* (glibc's headers make fopen fopen64: the native test) */
FILE *__real_fopen64(const char *path, const char *mode);
FILE *__wrap_fopen64(const char *path, const char *mode)
{
    Platform_LoadingYield();
    return __real_fopen64(path, mode);
}
#endif
#endif

#ifdef SWOS_WASM_BUILD
/* The web: the canvas draws at the size it is shown, in the screen's own pixels (its CSS size
 * times the device pixel ratio), so the game scales the picture itself as on a desktop -- SCALING
 * SMOOTH a whole multiple and then evenly resampled, SHARP whole multiples with a border. Until
 * 2026-12-11 it drew 336x272 and the browser stretched that nearest-neighbour by 3.97 or so: rows
 * of pixels three and four screen pixels high, whatever SCALING said. Every frame, as SDL puts the
 * canvas back to the window's size when that changes (a new picture shape). */
static void web_fit_canvas(void)
{
    double cw = 0.0, ch = 0.0;
    int w = 0, h = 0;
    if (emscripten_get_element_css_size("#canvas", &cw, &ch) != EMSCRIPTEN_RESULT_SUCCESS || cw < 1.0 || ch < 1.0)
        return;
    const double r = emscripten_get_device_pixel_ratio();
    const int want_w = (int)(cw * (r > 0.0 ? r : 1.0) + 0.5), want_h = (int)(ch * (r > 0.0 ? r : 1.0) + 0.5);
    if (emscripten_get_canvas_element_size("#canvas", &w, &h) == EMSCRIPTEN_RESULT_SUCCESS &&
        (w != want_w || h != want_h))
        emscripten_set_canvas_element_size("#canvas", want_w, want_h);
}
#endif

static int platform_present(void)
{
#ifdef SWOS_WASM_BUILD
    web_fit_canvas();
#endif
    s_yield_last = yield_now();      /* (a frame: the browser has had its turn) */
#ifdef SWOS_OGXBOX_BUILD
    if (s_ogx_frame_kept) {
        /* (the frame before shown again -- paused, the statistics, the ESC panel: it keeps its own
         *  time, so it stands where the game has it. Given the present's time as a new frame's it
         *  went its last move over again at every tick, the pitch and the figures shaking.) */
        s_ogx_frame_kept = 0;
    } else {   /* (smooth motion: this frame's time -- its start, the pacing's deadline it waited for: the
         *  frames' moments a frame apart, not shifted by how long each took to make) */
        const Uint64 now = SDL_GetPerformanceCounter();
        const Uint64 before = s_ogx_frame_perf, one = s_perf_freq / (Uint64)(Platform_ActivePacingFps() > 0 ? Platform_ActivePacingFps() : 50);
        /* (the pacing's deadline while the game keeps it; behind it by more than a frame -- a
         *  replay that takes longer to draw -- the frame's own moment, its way as long as it took) */
        s_ogx_frame_perf = s_next_frame_perf && now >= s_next_frame_perf && now - s_next_frame_perf < one
                         ? s_next_frame_perf : now;
        /* (how long the frame before stood: a frame of the pacing, or up to four -- a replay's slow
         *  motion stands three -- its successor's way spread over as long; more is a pause, a frame) */
        const Uint64 stood = s_ogx_frame_perf - before;
        s_ogx_frame_dur = before && stood > one + one / 4 && stood < one * 4 + one / 2 ? stood : one;
    }
#endif
    /* Stamp first so the async timer callback sees a recent main-thread
     * render as soon as we enter RenderFrame — prevents the timer from
     * firing a concurrent render while we're holding the mutex. */
    s_last_main_render_ms = SDL_GetTicks();
    /* Here, not in Platform_VBlank: a live netplay match presents its frames
     * directly, so a key script ticked only from VBlank stopped at kick-off and
     * could never press a key during an online match. */
    key_script_tick();
    if (s_present_stats)
        present_interval_stats();
    s_frame_skip_now = frame_skip_on() && !s_frame_skip_now && frame_is_late();
    s_frames_skipped += s_frame_skip_now;
    {   /* Smooth motion: when the picture on screen was drawn, and how long the one before it stood.
         * A replay's slow motion shows each frame for three ticks (highlight.c): its figures take
         * that long from the last frame's place to this one's -- counted from the tick again each
         * time, they went there and jumped back twice a frame. A frame is new when its figures
         * were drawn (the atlas's serial); with none (a menu) each tick is one. */
        static uint32_t drawn;
        const Uint64 now = SDL_GetPerformanceCounter();
        const double tick = 1.0 / (double)Platform_ActivePacingFps();
        if (s_atlas.serial != drawn || !s_atlas.count) {
            double stood = s_smooth_frame_perf ? (double)(now - s_smooth_frame_perf) / (double)s_perf_freq : tick;
            if (stood < tick * 0.5 || stood > tick * 8.0)
                stood = tick;
            s_smooth_stood = stood;
            s_smooth_frame_perf = now;
            drawn = s_atlas.serial;
        }
    }
    s_frame_serial++;
    /* Smooth motion shows a frame once for each refresh of the screen (smooth_motion_show_again,
     * below) and not here as well -- where the game does not pace at the screen's own rate, and
     * the screen's refreshes are known. */
    s_smooth_deferred = 0;
    s_smooth_clock = s_smooth_motion && s_gpu && GpuPresent_UntilRefresh() >= 0.0;
#ifndef SWOS_OGXBOX_BUILD              /* (its presenter moves the picture itself, and nxdk prints no %f) */
    if (s_smooth_motion) {              /* (what it has, said when that changes and a second on) */
        static int was = -1, frames;
        const int now_on = smooth_motion_on();
        if (now_on != was || ++frames == 60) {
            if (now_on != was)
                frames = 0;
            was = now_on;
            fprintf(stderr, "[render] smooth motion %s: the GPU presenter %d, subpixel_scroll %d, a shader %d (off with one), "
                            "the screen's clock %d (%.2f ms to the refresh), vsync %d, the screen %d Hz, the game %d\n",
                    now_on ? "works" : "cannot work", s_gpu ? 1 : 0, s_subpixel_scroll ? 1 : 0, (int)GpuSlang_Active(),
                    s_smooth_clock,
                    GpuPresent_UntilRefresh() * 1000.0, s_vsync_enabled ? 1 : 0, s_display_hz,
                    Platform_ActivePacingFps());
        }
    }
#endif
    s_smooth_deferred = smooth_motion_on() && !s_harness_turbo &&
                        !(s_vsync_enabled && s_display_hz > 0 && s_display_hz == Platform_ActivePacingFps());
    if (!s_smooth_deferred)
        Platform_RenderFrame();
    Perf_Mark("present: pacing (the wait for the frame's time, the screen's refresh)");

#ifdef SWOS_WASM_BUILD
    /* The browser owns the event loop, so a C program must hand control back
     * every frame or the tab freezes. ASYNCIFY rewinds the C stack here and
     * resumes later — turning "render this frame, return to the browser" out of
     * the same blocking loop the native build runs. This ONE yield paces every
     * blocking loop in the game (match loop, menus, fades, replays), so no
     * per-loop rewrite is needed.
     *
     * Pace to a FIXED frame period that ABSORBS the frame's own work time. A plain
     * emscripten_sleep(period) sleeps the whole period AFTER rendering, so every
     * frame actually took work + period and the real rate fell well below target
     * (~35 fps). And because WASM has no timer thread, the game clock
     * (_currentGameTick) advances exactly once per Platform_VBlank — so a low frame
     * rate makes the whole game run in slow-motion. Sleep only (deadline - now), with
     * an accumulating deadline that self-corrects for setTimeout jitter; if a slow
     * frame overruns, resync instead of building up a backlog (no spiral of death). */
    {
        double period = 1000.0 / Platform_ActivePacingFps();
        static double s_frame_deadline;
        double now = emscripten_get_now();
        if (s_frame_deadline <= 0.0) s_frame_deadline = now;   /* first frame */
        s_frame_deadline += period;
        double sleep_ms = s_frame_deadline - now;
        if (sleep_ms < 1.0) {                 /* work overran the frame budget */
            sleep_ms = 1.0;                   /* still yield so the browser paints + polls input */
            /* Drop the backlog past one frame (s_catchup_frames), as the native limiter does. */
            if (now - s_frame_deadline > period * (s_catchup_frames - 1))
                s_frame_deadline = now + period - period * (s_catchup_frames - 1);
        } else if (sleep_ms > period) {       /* first frame / clock jumped back */
            sleep_ms = period;
            s_frame_deadline = now + period;
        }
        /* A wait netplay asked for (Platform_DelayNextFrame): this frame waits longer
         * and the whole schedule moves with it, as the native limiter's does. */
        if (s_wasm_extra_ms > 0.0) {
            double extra = s_wasm_extra_ms > 100.0 ? 100.0 : s_wasm_extra_ms;
            s_wasm_extra_ms = 0.0;
            sleep_ms += extra;
            s_frame_deadline += extra;
        }
        emscripten_sleep((unsigned)(sleep_ms + 0.5));
    }
    return _quitToDos ? 1 : 0;
#endif

    /* 50 Hz pacing — wait until the next frame boundary on the
     * high-resolution counter. Hybrid sleep + spin: SDL_Delay() for the
     * bulk of the wait (cheap on CPU, releases the core), then a busy
     * spin for the last ~2 ms to land on the deadline accurately. Even
     * with SDL_HINT_TIMER_RESOLUTION=1, SDL_Delay can still wake up
     * 1–2 ms late depending on what the OS scheduler is doing, and that
     * jitter is exactly what looks like "uneven framerate" to a player.
     *
     * Catch-up cap: if we fell behind by more than one frame (e.g. the
     * main thread blocked on a slow asset load), reset the deadline to
     * "now" instead of trying to render N frames back-to-back to catch
     * up — which would just make the next batch of frames feel even
     * more uneven. The 50 Hz audio tick is locked to the same loop so
     * skipping a catch-up keeps music time-aligned with game state. */
    /* Turbo skips the 50 Hz real-time wait entirely: under gdb we drive the
     * inferior frame-by-frame and want frames CPU-bound, not paced to a wall
     * clock the WSL2 scheduler stretches unpredictably. Skipping the
     * SDL_Delay + spin removes the per-frame real-time cost that
     * "timer-thread starvation" was ballooning to 10–120 s per cont. */
    if (s_harness_turbo)
        return _quitToDos ? 1 : 0;

    /* PACE ONCE, NEVER TWICE.
     *
     * When vsync is on AND the monitor refreshes at exactly our frame rate,
     * SDL_RenderPresent above already blocked for precisely one frame — it IS
     * the clock, and it is a better one than any timer, because it is the
     * display's own. Sleeping to a software deadline on top of that is pure
     * damage:
     *
     *  - It adds latency. The sleep sits between the present and the next
     *    frame's input poll, so everything the player does is seen that much
     *    later. A tester on a 50 Hz screen reported exactly this: "with vsync
     *    ON everything is totally smooth... but the input lag seems pretty
     *    huge, bigger than the +0.5 frames you expect from vsync".
     *  - It drifts. Our deadline advances by exactly 1/fps while the panel
     *    runs at its own slightly-different rate, so the gap between the two
     *    walks through the whole frame interval and periodically pushes the
     *    next present past a refresh — a hitch, then it repeats.
     *
     * Only when the two rates are EQUAL. At 60 Hz with a 50 Hz game, or any
     * multiple, present-alone would run the game at the monitor's rate, so the
     * limiter still has to gate it (SDL2's renderer vsync is swap-interval 1;
     * there is no "present every Nth refresh"). This is what Ruff n Tumble's
     * loop does too — vsync XOR a precise sleep, never both.
     *
     * The deadline is kept fresh so a later mode change (a DOS-gameplay
     * toggle, a replay at another rate) does not resume against a stale one. */
    if (s_vsync_enabled && s_display_hz > 0 &&
        s_display_hz == Platform_ActivePacingFps() && paced_by_screen()) {
        s_next_frame_perf = SDL_GetPerformanceCounter();
        pump_events_any_thread();       /* (after the present's own wait: see below) */
        latency_input_read();
        return _quitToDos ? 1 : 0;
    }
#ifdef SWOS_OGXBOX_BUILD
    if (ogx_vblank_paced()) {
        Perf_Mark("present: waiting for the TV's refresh");
        ogx_wait_vblank();
        s_next_frame_perf = SDL_GetPerformanceCounter();
        pump_events_any_thread();
        return _quitToDos ? 1 : 0;
    }
#endif

    /* Read the frame rate live so an in-game DOS-gameplay toggle — or a loaded
     * replay's own recorded framerate — re-paces each frame. */
#ifdef SWOS_OGXBOX_BUILD
    Perf_Mark("present: the timer's wait");
#endif
    k_frame_secs = 1.0 / (double)Platform_ActivePacingFps();
    s_next_frame_perf += (Uint64)((double)s_perf_freq * k_frame_secs);
    Uint64 now = SDL_GetPerformanceCounter();

    {
    const Sint64 frame_perf = (Sint64)((double)s_perf_freq * k_frame_secs);
    /* Skipping is how the frames catch up, so they must be allowed to fall behind. */
    if ((Sint64)(now - s_next_frame_perf) > frame_perf * (frame_skip_on() ? 3 : s_catchup_frames)) {
        /* Further behind than we catch up on (s_catchup_frames: one frame) — drop the
         * rest, and run what is left back to back. */
        s_next_frame_perf = now - (Uint64)(frame_perf * (s_catchup_frames - 1));
        if (s_smooth_deferred)
            Platform_RenderFrame();     /* (no time for the refreshes' loop: shown now) */
    } else {
        /* A deadline further ahead than two frames: the clock went back (it is never set so far
         * ahead) -- the sleep and the spin below would have waited for as long as it jumped
         * (the original Xbox, 2026-12-04: the game stopped in them). Taken from now, and said. */
        if ((Sint64)(s_next_frame_perf - now) > 2 * frame_perf) {
            static int told;
            if (told++ < 20)
                fprintf(stderr, "[timing] the frame's deadline %lld ms ahead (the clock went back?): taken from now\n",
                        (long long)((Sint64)(s_next_frame_perf - now) * 1000 / (Sint64)s_perf_freq));
            s_next_frame_perf = now + (Uint64)frame_perf;
        }
        smooth_motion_show_again(s_next_frame_perf);    /* (an experiment: the frame again for each refresh) */
        Perf_Mark("present: pacing (the wait for the frame's time, the screen's refresh)");
        now = SDL_GetPerformanceCounter();
        /* Sleep almost-to-deadline, leaving a 2 ms margin for the spin. */
        const Uint64 spin_margin = (Uint64)((double)s_perf_freq * 0.002);
        if (s_next_frame_perf > now + spin_margin) {
            double secs = (double)(s_next_frame_perf - now - spin_margin)
                          / (double)s_perf_freq;
            Uint32 ms = (Uint32)(secs * 1000.0);
            if (ms > 0) SDL_Delay(ms);
        }
        /* Spin out the remainder. SDL_Delay typically wakes 0–2 ms late
         * with TIMER_RESOLUTION=1; this loop is at most ~2 ms of spin. */
        while (SDL_GetPerformanceCounter() < s_next_frame_perf) {
            /* tight loop — SDL_GetPerformanceCounter is a CPU register read */
        }
    }
    }

    /* The controls read as late as they can be: the frame's own pump ran before the
     * present and the wait above (most of the 20 ms), so a press during the wait was
     * seen only after the NEXT frame -- a frame of input lag the Amiga never had: it reads
     * the joystick's register (JOY0DAT/JOY1DAT, Player1/2StatusProc) when the frame runs,
     * after its VBlank wait, so a frame sees the stick as it is then (ReportBot 0051:
     * ~40 ms more than a plain SDL game, by a 240 fps camera). Pumped again here, the
     * frame about to run reads what was pressed up to now. */
    pump_events_any_thread();
    latency_input_read();
    return _quitToDos ? 1 : 0;
}

Uint64 Platform_NowMs(void)
{
    return SDL_GetTicks64();
}

/* A bar across the screen, `permille`/1000 full: the phones' Wi-Fi copy of the game's data
 * (src/mobile.c, src/phone_fetch.c), drawn before there are any of the game's graphics. */
void Platform_ShowProgress(int permille)
{
    if (permille < 0) permille = 0;
    if (permille > 1000) permille = 1000;
    if (s_gpu) {
        SDL_PumpEvents();
        static const uint8_t bg[3] = { 13, 17, 23 };
        if (!GpuPresent_Begin(NULL, bg))
            return;
        Gfx_BeginFrame();
        Gfx_SetSpace(GFX_SPACE_OUTPUT);
        int w = 0, h = 0;
        Gfx_SpaceSize(&w, &h);
        SDL_FRect frame = { (float)(w / 8), (float)(h / 2 - h / 32), (float)(w * 3 / 4), (float)(h / 16) };
        if (frame.h < 4.0f) frame.h = 4.0f;
        Gfx_FillRect(&frame, (SDL_Color){ 48, 54, 61, 255 });
        SDL_FRect bar = frame;
        bar.w = (float)((int64_t)(int)frame.w * permille / 1000);
        Gfx_FillRect(&bar, (SDL_Color){ 59, 130, 246, 255 });
        Gfx_EndFrame();
        GpuPresent_End();
        return;
    }
    if (!s_renderer)
        return;
    SDL_PumpEvents();
    int w = 0, h = 0;
    SDL_RenderGetLogicalSize(s_renderer, &w, &h);
    if (s_cropN) {
        w = _screen_width;
        h = _screen_height;
    }
    if (w <= 0 || h <= 0)
        SDL_GetRendererOutputSize(s_renderer, &w, &h);
    SDL_SetRenderTarget(s_renderer, NULL);
    SDL_SetRenderDrawColor(s_renderer, 13, 17, 23, 255);
    SDL_RenderClear(s_renderer);
    SDL_Rect frame = { w / 8, h / 2 - h / 32, w * 3 / 4, h / 16 };
    if (frame.h < 4) frame.h = 4;
    SDL_SetRenderDrawColor(s_renderer, 48, 54, 61, 255);
    SDL_RenderFillRect(s_renderer, &frame);
    SDL_Rect bar = { frame.x, frame.y, (int)((int64_t)frame.w * (permille < 0 ? 0 : permille > 1000 ? 1000 : permille) / 1000), frame.h };
    SDL_SetRenderDrawColor(s_renderer, 59, 130, 246, 255);
    SDL_RenderFillRect(s_renderer, &bar);
    SDL_RenderPresent(s_renderer);
}

#ifdef __CYGWIN__
#include <dlfcn.h>
#endif

/* Windows' scaling (125 % on many a laptop) left to the game, before SDL_Init: the hint main.c sets
 * does nothing in Cygwin's SDL2 (sdl2-compat 2.32.74 on SDL3), and Windows then shows a 1920x1080
 * screen as 1536x864 and enlarges the picture -- 3x with black borders where 4x fills it
 * (2026-12-30). By name, from user32.dll: the newest call the system has. */
void Platform_ScreenPixels(void)
{
#ifdef __CYGWIN__
    typedef int (*SetContextFn)(void *);
    typedef int (*SetAwareFn)(void);
    const char *how = "not set: Windows scales the picture";
    void *lib = dlopen("user32.dll", RTLD_LAZY);
    SetContextFn context = lib ? (SetContextFn)dlsym(lib, "SetProcessDpiAwarenessContext") : NULL;
    SetAwareFn aware = lib ? (SetAwareFn)dlsym(lib, "SetProcessDPIAware") : NULL;
    if (context && context((void *)(intptr_t)-4))           /* ..._PER_MONITOR_AWARE_V2, Windows 10 1703 */
        how = "per monitor";
    else if (context && context((void *)(intptr_t)-3))      /* ..._PER_MONITOR_AWARE, 1607 */
        how = "per monitor (the first kind)";
    else if (aware && aware())
        how = "the first monitor's";
    fprintf(stderr, "[video] the screen's own pixels: %s\n", how);
#endif
}

/* SDL_OpenURL, except in the Windows (Cygwin) build: Cygwin's SDL runs xdg-open, which a Windows
 * machine does not have, so every link button did nothing there -- ShellExecute instead (from
 * SWOS United). */
int Platform_OpenUrl(const char *url)
{
    if (!url || !url[0])
        return -1;
#ifdef __CYGWIN__
    {
        /* ShellExecuteA from shell32.dll, found at run time: no windows.h, no new import. */
        typedef void *(*ShellExecuteAFn)(void *, const char *, const char *, const char *, const char *, int);
        static ShellExecuteAFn fn;
        if (!fn) {
            void *lib = dlopen("shell32.dll", RTLD_LAZY);
            if (lib)
                fn = (ShellExecuteAFn)dlsym(lib, "ShellExecuteA");
        }
        if (fn && (intptr_t)fn(NULL, "open", url, NULL, NULL, 1 /* SW_SHOWNORMAL */) > 32)
            return 0;
        fprintf(stderr, "[url] could not open %s\n", url);
        return -1;
    }
#else
    if (SDL_OpenURL(url) != 0) {
        fprintf(stderr, "[url] could not open %s: %s\n", url, SDL_GetError());
        return -1;
    }
    return 0;
#endif
}

/* One colour of the palette the screen is drawn in (true colour drawn over the picture -- a
 * mod's, the lobby's flags -- picks the game's own colours by index). */
void Platform_PaletteRgb(int index, uint8_t *r, uint8_t *g, uint8_t *b)
{
    const SDL_Color c = s_palette[index & 255];
    *r = c.r;
    *g = c.g;
    *b = c.b;
}
