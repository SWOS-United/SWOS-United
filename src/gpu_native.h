/*
 * gpu_native.h -- what the GPU presenter (src/gpu_present.c) needs of a backend that is not
 * OpenGL: its device, its swapchain, the frame's target, a capture, mipmaps (docs/RENDERING.md).
 * One interface, two files: src/sokol_impl_metal.m (Metal: macOS, iOS) and
 * src/sokol_impl_d3d11.c (Direct3D 11: Windows). Each also compiles sokol's implementation for
 * its backend. OpenGL needs none of this: SDL's GL context is the device, and the window's
 * framebuffer 0 the target (src/sokol_impl.c).
 */
#ifndef SWOS_GPU_NATIVE_H
#define SWOS_GPU_NATIVE_H

#include "sokol_config.h"

#if SWOS_GPU && (defined(SOKOL_METAL) || defined(SOKOL_D3D11))
#define GPU_NATIVE 1

#include <stdint.h>
#include <SDL.h>
#ifndef SOKOL_GFX_INCLUDED              /* (an implementation file has it, SOKOL_IMPL and all) */
#include "../third_party/sokol/sokol_gfx.h"
#endif

/* The device on the window: env gets what sg_setup needs. 0 on success; *vsyncOut what it got. */
#ifdef SOKOL_D3D11
void         GpuNative_AllowOnCpu(int32_t allow);   /* (before GpuNative_Init: take a Direct3D on the CPU too) */
#endif
/* 0: up. -1: none here. -2: only a Direct3D that draws on the CPU, not taken (sokol_impl_d3d11.c). */
int32_t      GpuNative_Init(SDL_Window *window, int32_t vsync, int32_t *vsyncOut, sg_environment *env);
void         GpuNative_Shutdown(void);
const char  *GpuNative_Renderer(void);
/* The window's drawable in pixels. */
void         GpuNative_DrawableSize(int *w, int *h);
/* The swapchain's pixel format (the presenter's default colour format). */
sg_pixel_format GpuNative_SwapFormat(void);

/* A frame: Begin before its first pass, Swapchain for the screen pass (once a frame), End after
 * sg_commit -- it presents. */
void         GpuNative_FrameBegin(void);
void         GpuNative_Swapchain(sg_swapchain *sc);
void         GpuNative_FrameEnd(void);

#if defined(SOKOL_D3D11)
/* Vsync: the wait for the screen's next refresh, before the controls are read for the next frame
 * (src/sokol_impl_d3d11.c's head). 1 if it waited, 0 if the caller must pace the frame itself. */
int32_t      GpuNative_WaitFrame(void);
/* SWOS_PRESENT_STATS (Direct3D 11): LatencyOn once; InputRead as the controls are read for the
 * frame about to run -- FrameEnd then logs how long that read took to reach the screen. */
/* Seconds until the screen's next refresh (below 0: not known): smooth motion's. */
double       GpuNative_UntilVblank(void);
void         GpuNative_LatencyOn(void);
void         GpuNative_InputRead(void);
#endif

#if defined(SOKOL_METAL)
/* When the last drawable reached the screen, in seconds of the host clock (CACurrentMediaTime,
 * mach_absolute_time's -- SDL's performance counter's too); 0 when none has yet. Smooth motion's
 * clock (src/gpu_present.c). */
double       GpuNative_LastPresented(void);
#endif

/* A capture of the screen pass: Before while its pass is still open (0: nothing to read), then
 * sg_end_pass + sg_commit, then After -- the pixels as RGBA, top row first. */
int32_t      GpuNative_ReadBeforeEndPass(int w, int h);
void         GpuNative_ReadAfterCommit(uint8_t *rgba);

/* An image's mip levels from its level 0 (a render target the next slang pass reads mipmapped),
 * outside any pass. */
void         GpuNative_GenerateMipmaps(sg_image img);

#endif
#endif
