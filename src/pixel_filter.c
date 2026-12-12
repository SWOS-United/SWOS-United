/*
 * pixel_filter.c -- VIDEO OPTIONS' PIXEL FILTER and CRT: their names and presets
 * (include/pixel_filter.h).
 */
#include "pixel_filter.h"
#include "mods.h"                       /* MODS_CANONICAL_DIR */

#include <stdio.h>
#include <ctype.h>
#include <string.h>

static const char *const k_names[PIXEL_FILTER_COUNT]   = { "none", "xbrz", "scalefx" };
static const char *const k_labels[PIXEL_FILTER_COUNT]  = { "NONE", "XBRZ", "SCALEFX" };
static const char *const k_presets[PIXEL_FILTER_COUNT] = { "", "xbrz.slangp", "scalefx.slangp" };

static const char *const k_crtNames[CRT_SHADER_COUNT]   = { "off", "easymode", "lottes", "lottes-flat" };
static const char *const k_crtLabels[CRT_SHADER_COUNT]  = { "OFF", "EASYMODE", "LOTTES", "LOTTES FLAT" };
static const char *const k_crtPresets[CRT_SHADER_COUNT] = { "", "crt-easymode.slangp", "crt-lottes.slangp",
                                                            "crt-lottes-flat.slangp" };

static int same(const char *a, const char *b)     /* (case aside: not every build has strings.h) */
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
    return *a == *b;
}

int32_t PixelFilter_Parse(const char *name)
{
    if (!name)
        return -1;
    for (int32_t i = 0; i < PIXEL_FILTER_COUNT; i++)
        if (same(name, k_names[i]))
            return i;
    /* (the filters before 2026-12-12, our own on the CPU: the one that rounds now) */
    if (same(name, "simple2x") || same(name, "scale2x") || same(name, "scale3x"))
        return PIXEL_FILTER_XBRZ;
    return -1;
}

const char *PixelFilter_Name(int32_t f)  { return f > 0 && f < PIXEL_FILTER_COUNT ? k_names[f] : k_names[0]; }
const char *PixelFilter_Label(int32_t f) { return f > 0 && f < PIXEL_FILTER_COUNT ? k_labels[f] : k_labels[0]; }

int32_t CrtShader_Parse(const char *name)
{
    if (!name)
        return -1;
    for (int32_t i = 0; i < CRT_SHADER_COUNT; i++)
        if (same(name, k_crtNames[i]))
            return i;
    return -1;
}

const char *CrtShader_Name(int32_t c)  { return c > 0 && c < CRT_SHADER_COUNT ? k_crtNames[c] : k_crtNames[0]; }
const char *CrtShader_Label(int32_t c) { return c > 0 && c < CRT_SHADER_COUNT ? k_crtLabels[c] : k_crtLabels[0]; }

const char *PixelFilter_Preset(int32_t filter, int32_t crt)
{
    static char path[256];
    const char *file = filter > 0 && filter < PIXEL_FILTER_COUNT ? k_presets[filter] :
                       crt > 0 && crt < CRT_SHADER_COUNT ? k_crtPresets[crt] : "";
    if (!file[0])
        return "";
    snprintf(path, sizeof path, "%s/retrotv/shaders/%s", MODS_CANONICAL_DIR, file);
    return path;
}
