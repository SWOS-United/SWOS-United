/*
 * gpu_slang.h -- a slang preset's passes on the GPU presenter (src/gpu_slang.c; the compiler is
 * src/slang.c). SDL builds with SWOS_SHADERCC and the GPU presenter.
 */
#ifndef SWOS_GPU_SLANG_H
#define SWOS_GPU_SLANG_H

#include <stdint.h>

/* Load a preset (its passes compiled for this backend, its textures read); NULL / "" unloads. The
 * compile on a thread of its own (not the web build's): the chain before is drawn until
 * GpuSlang_Poll, called each frame, finds it done; one that cannot be leaves the game's own
 * picture and a log line. 1 asked for (or loaded), 0 none. */
int32_t GpuSlang_Load(const char *preset);
void    GpuSlang_Poll(void);
/* 1 while the preset asked for last is still being compiled (GpuSlang_Poll has not put it on). */
int32_t GpuSlang_Loading(void);
/* Compile a preset into the shader cache ahead, on the loading thread when it has nothing asked
 * for, so that choosing it later is at once. Several kept (up to 16); the web build: nothing. */
void    GpuSlang_Prewarm(const char *preset);
void    GpuSlang_Unload(void);
int32_t GpuSlang_Active(void);
/* A preset parameter's value (its #pragma parameter name), over the preset's own: kept for presets
 * loaded later, clamped to the parameter's range; a name the preset lacks is left alone. */
void    GpuSlang_SetParameter(const char *name, float value);

#if defined(SWOS_SDL_BUILD) && defined(SWOS_SHADERCC)
#include "sokol_config.h"
#if SWOS_GPU
/* This frame's Original, w x h (the game's picture): the attachment to draw it into -- the first
 * row its top (slang's way: on GL the presenter draws it upside down). */
sg_view GpuSlang_BeginOriginal(int w, int h);
/* Every pass, the last onto the screen in (vx, vy, vw, vh) after beginScreen() began its pass. */
void    GpuSlang_Run(float vx, float vy, float vw, float vh, void (*beginScreen)(void));
#endif
#endif

#endif
