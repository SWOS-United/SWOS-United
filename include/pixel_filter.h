/*
 * pixel_filter.h -- VIDEO OPTIONS' PIXEL FILTER and CRT: libretro's slang shaders the game brings
 * (bin/mods/retrotv/shaders, its libretro/README.md: their authors and licences), drawn by the
 * GPU presenter's slang chain (src/gpu_slang.c). src/pixel_filter.c.
 *
 * [video] pixel_filter = none | xbrz | scalefx -- the pixels' steps rounded: xBRZ freescale, or
 * ScaleFX. Until 2026-12-12 the filters were our own, on the CPU (SIMPLE 2X, SCALE 2X, SCALE 3X):
 * those names now read as xbrz.
 * [video] crt_shader = off | easymode | lottes | lottes-flat -- a CRT: crt-easymode, crt-lottes,
 * crt-lottes without the curved glass. ([video] crt_mask, the overlay drawn over any picture, is
 * apart: VIDEO OPTIONS' CRT row shows the two as one.)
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
    PIXEL_FILTER_SCALEFX,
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
const char *PixelFilter_Name(int32_t filter);           /* "none", "xbrz", "scalefx" */
const char *PixelFilter_Label(int32_t filter);          /* "NONE", "XBRZ", "SCALEFX" (the menu's) */

int32_t     CrtShader_Parse(const char *name);          /* CRT_SHADER_*, -1 not one */
const char *CrtShader_Name(int32_t crt);                /* "off", "easymode", "lottes", "lottes-flat" */
const char *CrtShader_Label(int32_t crt);               /* "OFF", "EASYMODE", "LOTTES", "LOTTES FLAT" */

/* The preset VIDEO OPTIONS' choice draws with: the pixel filter's, else the CRT shader's -- its
 * path under the game's own mods folder -- or "" for none. */
const char *PixelFilter_Preset(int32_t filter, int32_t crt);

#endif
