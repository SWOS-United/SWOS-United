/*
 * sdl_compat_ogxbox.h - the SDL 2.0.18+ calls United uses, on nxdk's SDL 2.0.9.
 *
 * Force-included after swos_platform.h by Makefile.ogxbox only. nxdk ships the
 * XboxDev fork of SDL 2.0.9 (with the float rect API backported); United is
 * written against 2.0.18+. Everything here is either a pass-through or a
 * reduced stand-in, said so per item:
 *
 *   SDL_RenderGeometry   axis-aligned quads only (what the overlays draw: a
 *                        textured or coloured rectangle as two triangles).
 *                        Anything else is skipped for now.
 *   scale modes          no-op: the software renderer samples nearest anyway.
 *   logical <-> window   identity: the Xbox renders at the logical size.
 *   virtual joysticks,
 *   SDL_OpenURL          fail, as on a platform without them.
 */
#ifndef SDL_COMPAT_OGXBOX_H
#define SDL_COMPAT_OGXBOX_H

/* SDL 2.0.9's SDL_cpuinfo.h, seeing _MSC_VER, claims SSE2 and 3DNow! and, on
 * any __WINDOWS__, sets __ARM_NEON. The Xbox's Pentium III has SSE only: take
 * all three back, or dr_mp3/stb pick SIMD paths the CPU cannot run. */
#define SDL_DISABLE_ARM_NEON_H 1
#include <SDL.h>
#include <math.h>

/* _mkdir, which the _WIN32 paths of src/ call, as mkdir is mapped (include/ogxbox/sys/stat.h):
 * nxdk's own makes no folder from a relative name or one with slashes in it. */
#include <direct.h>
int ogx_mkdir1(const char *path);
#define _mkdir(path) ogx_mkdir1(path)
#undef __ARM_NEON
#undef __SSE2__
#undef __3dNOW__

/* SDL's own file opening (SDL_LoadBMP, SDL_LoadWAV are macros over it) gets
 * the same path translation as fopen (swos_platform.h). */
const char *ogx_rw_path(const char *path, const char *mode);
#define SDL_RWFromFile(f, m) SDL_RWFromFile(ogx_rw_path((f), (m)), (m))

#if !SDL_VERSION_ATLEAST(2, 0, 18)

typedef struct SDL_Vertex {
    SDL_FPoint position;
    SDL_Color  color;
    SDL_FPoint tex_coord;
} SDL_Vertex;

typedef enum {
    SDL_ScaleModeNearest,
    SDL_ScaleModeLinear,
    SDL_ScaleModeBest
} SDL_ScaleMode;

static inline int SDL_SetTextureScaleMode(SDL_Texture *t, SDL_ScaleMode m)
{
    (void)t; (void)m;
    return 0;
}

#define SDL_GetTicks64() ((Uint64)SDL_GetTicks())
#define SDL_roundf roundf

#ifndef SDL_CONTROLLER_BUTTON_PADDLE1
#define SDL_CONTROLLER_BUTTON_PADDLE1  ((SDL_GameControllerButton)16)
#define SDL_CONTROLLER_BUTTON_PADDLE2  ((SDL_GameControllerButton)17)
#define SDL_CONTROLLER_BUTTON_PADDLE3  ((SDL_GameControllerButton)18)
#define SDL_CONTROLLER_BUTTON_PADDLE4  ((SDL_GameControllerButton)19)
#endif
#define SDL_WINDOWEVENT_DISPLAY_CHANGED 0xF0
#define SDL_WINDOW_METAL                0

static inline void SDL_RenderLogicalToWindow(SDL_Renderer *r, float lx, float ly, int *wx, int *wy)
{
    (void)r;
    if (wx) *wx = (int)lx;
    if (wy) *wy = (int)ly;
}

static inline void SDL_RenderWindowToLogical(SDL_Renderer *r, int wx, int wy, float *lx, float *ly)
{
    (void)r;
    if (lx) *lx = (float)wx;
    if (ly) *ly = (float)wy;
}

static inline int SDL_JoystickAttachVirtual(SDL_JoystickType t, int na, int nb, int nh)
{
    (void)t; (void)na; (void)nb; (void)nh;
    return SDL_SetError("no virtual joysticks");
}

static inline int SDL_JoystickSetVirtualButton(SDL_Joystick *j, int b, Uint8 v)
{
    (void)j; (void)b; (void)v;
    return -1;
}

static inline int SDL_OpenURL(const char *url)
{
    (void)url;
    return SDL_SetError("no browser");
}

/* One quad: the bounding box of six (or four indexed) vertices, drawn as a
 * texture copy or a fill with the first vertex's colour. */
static inline void sdlc_quad(SDL_Renderer *r, SDL_Texture *t, const SDL_Vertex *q[], int n)
{
    float x0 = q[0]->position.x, x1 = x0, y0 = q[0]->position.y, y1 = y0;
    float u0 = q[0]->tex_coord.x, u1 = u0, v0 = q[0]->tex_coord.y, v1 = v0;
    for (int i = 1; i < n; i++) {
        const SDL_Vertex *v = q[i];
        if (v->position.x < x0) { x0 = v->position.x; }
        if (v->position.x > x1) { x1 = v->position.x; }
        if (v->position.y < y0) { y0 = v->position.y; }
        if (v->position.y > y1) { y1 = v->position.y; }
        if (v->tex_coord.x < u0) { u0 = v->tex_coord.x; }
        if (v->tex_coord.x > u1) { u1 = v->tex_coord.x; }
        if (v->tex_coord.y < v0) { v0 = v->tex_coord.y; }
        if (v->tex_coord.y > v1) { v1 = v->tex_coord.y; }
    }
    const SDL_FRect dst = { x0, y0, x1 - x0, y1 - y0 };
    const SDL_Color c = q[0]->color;
    if (t) {
        int tw = 0, th = 0;
        SDL_QueryTexture(t, NULL, NULL, &tw, &th);
        const SDL_Rect src = { (int)(u0 * tw + 0.5f), (int)(v0 * th + 0.5f),
                               (int)((u1 - u0) * tw + 0.5f), (int)((v1 - v0) * th + 0.5f) };
        SDL_SetTextureColorMod(t, c.r, c.g, c.b);
        SDL_SetTextureAlphaMod(t, c.a);
        SDL_RenderCopyF(r, t, &src, &dst);
    } else {
        SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
        SDL_RenderFillRectF(r, &dst);
    }
}

static inline int SDL_RenderGeometry(SDL_Renderer *r, SDL_Texture *t, const SDL_Vertex *v, int nv,
                                     const int *idx, int ni)
{
    const SDL_Vertex *q[6];
    const int n = idx ? ni : nv;
    for (int i = 0; i + 5 < n; i += 6) {
        for (int k = 0; k < 6; k++) {
            const int j = idx ? idx[i + k] : i + k;
            if (j < 0 || j >= nv)
                return -1;
            q[k] = &v[j];
        }
        sdlc_quad(r, t, q, 6);
    }
    return 0;
}

#endif /* < 2.0.18 */
#endif
