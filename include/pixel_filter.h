/*
 * pixel_filter.h -- VIDEO OPTIONS' FILTER: the slang shaders the game brings (bin/data/shaders,
 * libretro/README.md and lqhq/README.md there: their authors and licences; the game's own, not a mod's), drawn by the
 * GPU presenter's slang chain (src/gpu_slang.c). src/pixel_filter.c.
 *
 * [video] pixel_filter = none | xbrz | super-xbr | scalefx | lq2x | lq3x | hq2x | hq3x -- the pixels'
 * steps rounded: xBRZ freescale, Super-xBR, ScaleFX, or the older LQ and HQ filters. Until 2026-12-12 the filters were our own, on the CPU (SIMPLE 2X, SCALE 2X, SCALE 3X):
 * those names now read as xbrz.
 * [video] crt_shader = off | easymode | lottes | lottes-flat -- a CRT: crt-easymode, crt-lottes,
 * crt-lottes without the curved glass. ([video] crt_mask, the overlay drawn over any picture, is
 * apart: VIDEO OPTIONS' FILTER row shows them all as one.)
 *
 * One shader at a time: a pixel filter, else a CRT shader, else the Retro TV mod's (or
 * SWOS_SHADER) -- PixelFilter_Preset. Drawing only: the frame the game drew is read, never
 * changed -- the simulation, the rollback state, replays and recordings never see one.
 */
#ifndef SWOS_PIXEL_FILTER_H
#define SWOS_PIXEL_FILTER_H

#include <stdint.h>

enum {
    PIXEL_FILTER_NONE,
    PIXEL_FILTER_XBRZ,
    PIXEL_FILTER_SUPERXBR,
    PIXEL_FILTER_SCALEFX,
    PIXEL_FILTER_LQ2X,
    PIXEL_FILTER_LQ3X,
    PIXEL_FILTER_HQ2X,
    PIXEL_FILTER_HQ3X,
    PIXEL_FILTER_COUNT
};

enum {
    CRT_SHADER_OFF,
    CRT_SHADER_EASYMODE,
    CRT_SHADER_LOTTES,
    CRT_SHADER_LOTTES_FLAT,
    CRT_SHADER_COUNT
};

int32_t     PixelFilter_Parse(const char *name);        /* PIXEL_FILTER_*, -1 not one */
const char *PixelFilter_Name(int32_t filter);           /* "none", "xbrz" ... "hq3x" */
const char *PixelFilter_Label(int32_t filter);          /* "NONE", "XBRZ" ... "HQ3X" (the menu's) */

int32_t     CrtShader_Parse(const char *name);          /* CRT_SHADER_*, -1 not one */
const char *CrtShader_Name(int32_t crt);                /* "off", "easymode", "lottes", "lottes-flat" */
const char *CrtShader_Label(int32_t crt);               /* "OFF", "EASYMODE", "LOTTES", "LOTTES FLAT" */

/* The preset VIDEO OPTIONS' choice draws with: the pixel filter's, else the CRT shader's -- its
 * path in the game's own data/shaders -- or "" for none. */
const char *PixelFilter_Preset(int32_t filter, int32_t crt);
/* Its preset is there (none needs none): a value whose file is missing is not offered. */
int32_t     PixelFilter_Installed(int32_t filter, int32_t crt);

#endif
