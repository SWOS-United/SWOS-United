/*
 * gpu_present.h -- the GPU presenter (src/gpu_present.c, sokol_gfx; docs/RENDERING.md).
 *
 * The game draws its picture as it always has: 8bpp palette indices in the frontbuffer, the HUD
 * in its own 8bpp layer. This presents it: both go to the GPU as R8 textures with the palette as
 * a 256x1 one, and a shader colours and scales them -- in place of SDL's renderer, which needs the
 * frame converted to RGBA on the CPU first (platform_sdl.c chunky_to_rgba). The simulation, the
 * rollback state, replays and recordings only ever see the 8bpp frame: none of them changes.
 *
 * [video] renderer = gpu (the default), accel (SDL's renderer, hardware), software. A machine that
 * cannot have the GPU presenter -- no OpenGL 4.1 / GLES 3 context, a function missing -- runs on
 * SDL's renderer instead, said in the log.
 */
#ifndef SWOS_GPU_PRESENT_H
#define SWOS_GPU_PRESENT_H

#include <SDL.h>
#include <stdint.h>

/* Compiled into this build (sokol_config.h SWOS_GPU). */
int32_t GpuPresent_Compiled(void);

/* Before SDL_CreateWindow: the context's attributes; the window's flags to add. */
void    GpuPresent_ConfigureWindow(void);
uint32_t GpuPresent_WindowFlags(void);

/* The context and sokol on `window`; 0 when it is up (else the caller falls back). */
int32_t GpuPresent_Init(SDL_Window *window, int vsync);
/* 1 when that failed because the machine's GPU API only draws on the CPU (not taken). */
int32_t GpuPresent_OnCpuOnly(void);
/* Before GpuPresent_Init: 1 takes such a GPU API all the same (RENDERER GPU by choice), 0 (AUTO)
 * leaves it. */
void    GpuPresent_AllowOnCpu(int32_t allow);
void    GpuPresent_Shutdown(void);
int32_t GpuPresent_Active(void);
int32_t GpuPresent_Vsync(void);                 /* what the driver gave */
/* The screen's clock (smooth motion): seconds until the screen's next refresh, below 0 when it is
 * not known. Direct3D 11 reads it from the swapchain's statistics; OpenGL and Metal from when the
 * present came back with vsync on -- it waits for a refresh there, so those moments are the
 * screen's refreshes -- at the length of one measured, the display mode's until then. */
double  GpuPresent_UntilRefresh(void);
/* 1 where that clock is read from the presents themselves (OpenGL, Metal): only with vsync. 0 where
 * the backend has the screen's clock (Direct3D 11), and without a presenter. */
int32_t GpuPresent_ClockNeedsVsync(void);

/* A figure in smooth motion's atlas: its cell, and where its top left is shown, in the picture's pixels. */
enum { GPU_SPRITE_ATLAS_H = 512 };
typedef struct GpuSprite {
    int16_t cx, cy, w, h;
    float   x, y;
} GpuSprite;

/* One frame of the picture. */
typedef struct {
    const uint8_t  *index;      /* the 8bpp frame (w x h, `indexPitch` bytes a row), or NULL */
    int             indexPitch;
    const uint32_t *argb;       /* or an ARGB8888 frame (the arcade's own screens), w a row */
    int             w, h;
    const SDL_Color *palette;   /* 256 */
    const uint8_t  *hud;        /* the HUD layer (w x h, `hudPitch` a row), or NULL: none */
    int             hudPitch;
    uint16_t        fracX, fracY;   /* the camera's sub-pixel remainder, 16.16 (0: none) */
    int             subpixel;   /* [video] subpixel_scroll */
    int             shiftOn;    /* smooth motion (an experiment): shiftX, shiftY in place of the remainder -- */
    float           shiftX, shiftY;     /* how far the camera shown is from the one the frame was drawn at, in its pixels */
    /* smooth motion's sprites (an experiment): the match's figures, each drawn into a cell of an
     * atlas of its own (w wide, `hudPitch` a row, GPU_SPRITE_ATLAS_H rows, index 0 clear) in place
     * of the frame, and shown over the picture one by one, in this order */
    const uint8_t  *sprites;
    uint32_t        spritesSerial;      /* changes when the atlas does */
    const struct GpuSprite *spriteList;
    int             spriteCount;
    /* ... and what the game drew after the figures (the bench, the statistics): a layer over them,
     * w x h, `hudPitch` a row, `overKey` its clear index; changes with spritesSerial */
    const uint8_t  *over;
    int             overKey;
    int             smooth;     /* [video] scaling = smooth */
    int             multiple;   /* this many times its size, past the window's edges too; 0: as large as fits */
    int             stretch;    /* the picture fills the window (widescreen = stretch) */
    /* the menus' true-colour backdrop (Platform_SetMenuBackdrop): drawn covering the window, and
     * the frame's `backdropKey` pixels transparent over it; NULL none */
    const uint8_t  *backdrop;   /* R, G, B, A bytes */
    int             backdropW, backdropH, backdropKey;
    uint32_t        backdropSerial;     /* changes when the image does */
    int             backdropRule;       /* 0 covering the window; 1 SWOS United's own (Platform_SetMenuBackdropRule) */
    int             backdropTint;       /* 0..255: its brightness (the intro's fade) */
    /* ---- launcher options (agent B) ---- */
    int             argbScale;  /* `argb` is (w * argbScale) x (h * argbScale): a pixel filter's (0, 1: w x h).
                                 * Over a backdrop its alpha is kept (the picture shows where it is 0) */
    const uint8_t  *paletteAlpha;   /* 256 alphas for the palette over a backdrop (the menus' opacity), NULL solid */
} GpuFrame;

/* Draws the picture; the overlays (gfx.h) can go on after it, until GpuPresent_End. A frame with
 * no picture (`f` NULL) is cleared to `clear` (r, g, b) -- the loading bar's. 0 when there is a
 * frame to draw into (a minimised window has none: then nothing else is to be drawn). */
int32_t GpuPresent_Begin(const GpuFrame *f, const uint8_t clear[3]);
void    GpuPresent_End(void);                   /* commits and swaps */

/* The drawable's size; where the picture lands on it (pixels), and its own size. */
void    GpuPresent_OutputSize(int *w, int *h);
void    GpuPresent_PictureRect(float *x, float *y, float *w, float *h);
/* The frame just drawn, as RGBA top row first (before GpuPresent_End); 0 when read. */
int32_t GpuPresent_ReadPixels(uint8_t *rgba, int w, int h);

/* gfx.h's GPU side (src/gfx.c calls these when Gfx_IsGpu). */
#include "gfx.h"
typedef struct GpuTex GpuTex;
void    GpuGfx_SetState(GpuTex *tex, GfxBlend blend, GfxSpace space);
void    GpuGfx_Push(const GfxVertex *v, int n);          /* triangles, in threes */
void    GpuGfx_SpaceSize(GfxSpace space, int *w, int *h);
GpuTex *GpuGfx_CreateTexture(int w, int h, int linear);
void    GpuGfx_UpdateTexture(GpuTex *t, const void *rgba, int pitch);
void    GpuGfx_DestroyTexture(GpuTex *t);
void    GpuPresent_EndPass(void);                        /* (before a read of the pixels) */
/* A RetroArch slang preset (.slangp) to draw the picture through (src/gpu_slang.c), loaded at the
 * next frame; NULL / "" none. SWOS_SHADER=<preset> sets one for a run. */
void    GpuPresent_SetShaderPreset(const char *path);
/* VIDEO OPTIONS' FILTER preset (include/pixel_filter.h): drawn while the one above (a mod's,
 * SWOS_SHADER) is "" -- GpuPresent_ModShader says when it is not. */
/* `pixelFilter`: it rounds the game's pixels (no CRT) -- a picture finer than they are goes past it. */
void    GpuPresent_SetOptionPreset(const char *path, int32_t pixelFilter);
int32_t GpuPresent_ModShader(void);
/* 1 while a preset asked for is still being compiled (the picture before stays meanwhile). */
int32_t GpuPresent_ShaderLoading(void);
int32_t GpuPresent_PictureShaded(void);          /* this frame's picture space goes through it still */
int32_t GpuPresent_FinePast(void);               /* ... and a texture finer than the picture past it */

#endif
