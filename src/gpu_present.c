/*
 * gpu_present.c -- the GPU presenter: the game's 8bpp frame coloured and scaled by a shader
 * (gpu_present.h, docs/RENDERING.md), and the GPU side of gfx.h's overlays. SDL builds.
 *
 * What it reproduces from SDL's renderer path (platform_sdl.c render_frame_impl), so the two look
 * the same:
 *   - the letterbox: SDL2's logical size (the picture fitted to the window, its aspect kept,
 *     centred), or the whole window when the picture is stretched;
 *   - "smooth" scaling: nearest to a whole factor n, then linear -- n chosen as
 *     scale_pass_factor chooses it; at a whole scale (every windowed one) nearest alone;
 *   - the sub-pixel scroll: the source moved by the camera's remainder, quantised as
 *     present_frame_copy does, its last row and column clamped;
 *   - the HUD layer over it, unshifted, index 0 transparent.
 * Then the overlays (gfx.h) and the present.
 */
#ifdef SWOS_SDL_BUILD
#include "gpu_present.h"
#include "swos_io.h"          /* swos_user_dir: the shader cache */
#include "pixel_filter.h"     /* VIDEO OPTIONS FILTER's presets: compiled ahead */
#include "gfx.h"
#include "sokol_config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#if SWOS_GPU
#include "shaders/present.glsl.h"
#include "gpu_slang.h"      /* a slang preset's passes (the toOff == 2 frames) */
#include "gpu_native.h"     /* (Metal, Direct3D 11: src/sokol_impl_metal.m, src/sokol_impl_d3d11.c;
                             *  above clock_presented, which asks Metal: undeclared below it on macOS) */

extern int  SokolGl_Load(void);                          /* sokol_impl.c */
extern void SokolGl_ReadPixels(int w, int h, void *rgba);
extern const char *SokolGl_Renderer(void);

#define BATCH_VERTS (64 * 1024)

typedef struct GpuTex GpuTex;
struct GpuTex {
    sg_image image;
    sg_view  view;
    int      w, h, linear;
};

typedef struct { sg_image img; sg_view tex, att; int w, h; } Target;      /* an image drawn into, then read */
struct Draw { GpuTex *tex; GfxBlend blend; int first, n; float x0, y0, x1, y1; };

static struct {
    int           up;
    SDL_Window   *window;
    SDL_GLContext ctx;
    int           vsync;
    sg_pipeline   world, hud, batch[4];       /* (batch: by GfxBlend) */
    sg_sampler    nearest, linear;
    sg_image      index, argb, hudImage, palette;
    sg_view       indexView, argbView, hudView, paletteView;
    sg_image      spritesImage;         /* (smooth motion's atlas) */
    sg_view       spritesView;
    sg_image      overImage;            /* (... and its layer over the figures) */
    sg_view       overView;
    uint32_t      overSerial;
    int           overUp;
    uint32_t      spritesSerial;
    int           spritesUp;
    int           imgW, imgH, imgK;     /* (imgK: the argb image is imgK times the frame, a pixel filter's) */
    uint8_t      *stage;                /* the packed frame / HUD (sokol takes whole images) */
    uint32_t     *palStage;
    GpuTex   *white;
    sg_buffer     vbuf;
    /* the frame */
    int           inPass, outW, outH;
    float         picX, picY, picW, picH;
    int           srcW, srcH;
    /* the batch */
    GfxVertex     verts[BATCH_VERTS];
    int           nverts;
    GpuTex   *batchTex;
    GfxBlend      batchBlend;
    GfxSpace      batchSpace;
    int           batchFull;            /* the buffer's room for this frame is spent */
    /* a slang preset (src/gpu_slang.c): the picture's space drawn into the chain's Original, then
     * its passes onto the screen (crt_resolve) before anything in the window's space */
    int           toOff;                /* 2: this frame's picture space is going into Original */
    GpuTex       *backdrop;             /* the menus' true-colour backdrop (GpuFrame.backdrop) */
    uint32_t      backdropSerial;
    uint32_t      frames;
    /* a pixel filter's chain: what is finer than the game's own picture goes past it (see past_on) */
    int           past;                 /* this frame: fine pictures are kept for after the chain */
    int           under;                /* ... and the backdrop is one: put back at its own resolution */
    int           underHud;             /* (the frame has a HUD layer: part of what covers it) */
    float         underUv[4];           /* the backdrop over the whole window: u0, v0, u1, v1 */
    uint8_t       underTint;
    int           underEven;            /* (the picture's colours are all as solid as each other) */
    sg_image      solid;                /* the palette without its alpha */
    sg_view       solidView;
    Target        cover, fine;
    sg_pipeline   most, behind, over1;  /* (batch shader: the greater; under what is there; premultiplied) */
    struct Draw  *drawn;                /* this frame's overlays in the chain's Original */
    int           ndrawn, capDrawn;
    struct Draw  *late;                 /* what waits for the chain: in lateV, in the picture's pixels */
    int           nlate, capLate;
    GfxVertex    *lateV;
    int           nlateV, capLateV;
} G;

/* The slang preset to show (src/gpu_slang.c): loaded at the next frame -- the presenter may not
 * be up yet when it is chosen. NULL / "" none. */
static char s_preset[1024];
static int  s_presetPending;

void GpuPresent_SetShaderPreset(const char *path)
{
    snprintf(s_preset, sizeof s_preset, "%s", path ? path : "");
    s_presetPending = 1;
}

/* VIDEO OPTIONS' FILTER shader (include/pixel_filter.h): drawn while no mod's (the Retro TV mod's,
 * SWOS_SHADER) is -- a mod the player turned on draws the picture, and FILTER offers no shader
 * meanwhile (GpuPresent_ModShader). */
static char s_optPreset[256];
static int  s_optPixel;         /* ... and it is a pixel filter, not a CRT */
static int  s_chainPixel;       /* the chain drawing now is one (a new one's compiling: the one before) */

int32_t GpuPresent_ModShader(void) { return s_preset[0] != 0; }
int32_t GpuPresent_ShaderLoading(void) { return s_presetPending || GpuSlang_Loading(); }

void GpuPresent_SetOptionPreset(const char *path, int32_t pixelFilter)
{
    s_optPixel = pixelFilter;
    if (strcmp(s_optPreset, path ? path : "") == 0)
        return;
    snprintf(s_optPreset, sizeof s_optPreset, "%s", path ? path : "");
    s_presetPending = 1;
}

/* (toOff 2: a slang chain's Original -- GL draws it first row on top, so upside down: s_flipDst) */
static int s_flipDst;

static void sokol_log(const char *tag, uint32_t level, uint32_t item, const char *msg, uint32_t line,
                      const char *file, void *user)
{
    (void)tag; (void)file; (void)user;
    if (item == SG_LOGITEM_METAL_SHADER_COMPILATION_OUTPUT || item == SG_LOGITEM_D3D11_SHADER_COMPILATION_OUTPUT) {
        /* (the compiler's own words: its errors -- a preset's warnings, D3D's pow() ones above all,
         *  would fill the log) */
        if (msg && strstr(msg, "error"))
            fprintf(stderr, "[gpu] the shader compiler says: %s\n", msg);
        return;
    }
    if (level <= 2)                                    /* panic, error, warning */
        fprintf(stderr, "[gpu] sokol %s %u: %s (line %u)\n", level <= 1 ? "error" : "warning",
                (unsigned)item, msg ? msg : "", (unsigned)line);
}

int32_t GpuPresent_Compiled(void) { return 1; }
int32_t GpuPresent_Active(void) { return G.up; }
/* This frame's picture space still goes into a slang chain (toOff): a draw in the window's space
 * now sends it through, and what the picture space gets after that is drawn past the shader. */
int32_t GpuPresent_PictureShaded(void) { return G.up && G.toOff != 0; }
int32_t GpuPresent_FinePast(void) { return G.up && G.toOff != 0 && G.past; }
int32_t GpuPresent_Vsync(void) { return G.vsync; }

/* ---- The screen's clock, where the backend has none of its own (OpenGL, Metal) ----
 * With vsync the present waits until the screen takes the frame (a free buffer: one at a refresh),
 * so the moments it comes back are refreshes -- not every one (a present that found a free buffer
 * at once comes back early), so a moment counts only where it lies on the beat kept so far, within
 * a quarter refresh, and then pulls the beat a tenth of the way towards it. The beat's length: the
 * display mode's rate, then measured over at least sixty refreshes between two such moments. */
static struct {
    Uint64 freq;
    double period;                      /* a refresh, in counter ticks (0: not known) */
    Uint64 anchor;                      /* a refresh, on the beat */
    Uint64 spanStart;                   /* where the measuring of the length began */
    double spanBeats;
} C;

static void clock_period_from_mode(void)
{
    SDL_DisplayMode dm;
    const int d = G.window ? SDL_GetWindowDisplayIndex(G.window) : -1;
    if (d >= 0 && SDL_GetCurrentDisplayMode(d, &dm) == 0 && dm.refresh_rate >= 20 && dm.refresh_rate <= 500)
        C.period = (double)C.freq / (double)dm.refresh_rate;
}

static void clock_presented(void)
{
    Uint64 now = SDL_GetPerformanceCounter();
    if (!G.vsync)
        return;
#if defined(SOKOL_METAL)
    {
        /* Metal says when a drawable was on the screen: that moment is a refresh exactly (the
         * present itself comes back at once, three drawables deep). On SDL's clock: both count
         * mach_absolute_time. */
        static double seen;
        const double at = GpuNative_LastPresented();
        if (at <= 0.0 || at == seen)
            return;
        seen = at;
        now = (Uint64)(at * (double)SDL_GetPerformanceFrequency());
    }
#endif
    if (!C.freq) {
        C.freq = SDL_GetPerformanceFrequency();
        clock_period_from_mode();
    }
    if (C.period <= 0.0)
        return;
    if (!C.anchor || now < C.anchor) {
        C.anchor = C.spanStart = now;
        C.spanBeats = 0.0;
        return;
    }
    {
        const double since = (double)(now - C.anchor), beats = floor(since / C.period + 0.5);
        const double off = since - beats * C.period;
        if (beats > (double)C.freq / C.period * 2.0) {          /* (two seconds without a present: start again) */
            C.anchor = C.spanStart = now;
            C.spanBeats = 0.0;
            return;
        }
        if (off > C.period * 0.25 || off < -C.period * 0.25)
            return;                                             /* (came back off the beat: not a refresh) */
        C.anchor += (Uint64)(beats * C.period + off * 0.1);
        C.spanBeats += beats;
        if (C.spanBeats >= 60.0) {
            const double p = (double)(now - C.spanStart) / C.spanBeats;
            if (p > (double)C.freq / 500.0 && p < (double)C.freq / 20.0 && p > C.period * 0.9 && p < C.period * 1.1) {
                static double logged;
                const double hz = (double)C.freq / p;
                if (logged == 0.0 || hz - logged > 0.05 || logged - hz > 0.05) {
                    fprintf(stderr, "[gpu] the screen's clock: %.3f Hz, measured\n", hz);
                    logged = hz;
                }
                C.period = p;
            }
            C.spanStart = now;
            C.spanBeats = 0.0;
        }
    }
}


/* (Below gpu_native.h, which says whether this is Direct3D 11's presenter: above it the question
 *  was never true, and Direct3D 11 was given the other presenters' clock, which it does not keep
 *  -- smooth motion never had the screen's clock there, 2026-12-07.) */
double GpuPresent_UntilRefresh(void)
{
    if (!G.up)
        return -1.0;
#if defined(GPU_NATIVE) && defined(SOKOL_D3D11)
    return GpuNative_UntilVblank();
#else
    if (!G.vsync || !C.anchor || C.period <= 0.0)
        return -1.0;
    {
        const Uint64 now = SDL_GetPerformanceCounter();
        const double since = (double)(now - C.anchor);
        if (since < 0.0)
            return -since / (double)C.freq;
        return ((floor(since / C.period) + 1.0) * C.period - since) / (double)C.freq;
    }
#endif
}

int32_t GpuPresent_ClockNeedsVsync(void)
{
#if defined(GPU_NATIVE) && defined(SOKOL_D3D11)
    return 0;
#else
    return 1;
#endif
}

#if defined(GPU_NATIVE)
#define SokolGl_Renderer GpuNative_Renderer
#define SWAP_FORMAT GpuNative_SwapFormat()
#else
#define SWAP_FORMAT SG_PIXELFORMAT_RGBA8
#endif
static int s_committed;     /* (native: a capture committed the frame already) */

void GpuPresent_ConfigureWindow(void)
{
#if defined(GPU_NATIVE)
    return;                             /* (no GL context: the backend makes its own device) */
#elif defined(SOKOL_GLES3)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);      /* sokol-shdc's GLSL 410 */
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
}

#if defined(SOKOL_METAL)
uint32_t GpuPresent_WindowFlags(void) { return SDL_WINDOW_METAL; }
#elif defined(GPU_NATIVE)
uint32_t GpuPresent_WindowFlags(void) { return 0; }
#else
uint32_t GpuPresent_WindowFlags(void) { return SDL_WINDOW_OPENGL; }
#endif

static void batch_layout(sg_pipeline_desc *d)
{
    d->layout.buffers[0].stride = (int)sizeof(GfxVertex);
    d->layout.attrs[ATTR_batch_pos].format = SG_VERTEXFORMAT_FLOAT2;
    d->layout.attrs[ATTR_batch_pos].offset = (int)offsetof(GfxVertex, position);
    d->layout.attrs[ATTR_batch_color0].format = SG_VERTEXFORMAT_UBYTE4N;
    d->layout.attrs[ATTR_batch_color0].offset = (int)offsetof(GfxVertex, color);
    d->layout.attrs[ATTR_batch_texcoord0].format = SG_VERTEXFORMAT_FLOAT2;
    d->layout.attrs[ATTR_batch_texcoord0].offset = (int)offsetof(GfxVertex, tex_coord);
}

/* The batch's program with a blend of its own. */
static sg_pipeline make_blend_pipeline(sg_shader shd, const sg_blend_state *blend, const char *label)
{
    sg_pipeline_desc d;
    memset(&d, 0, sizeof d);
    d.shader = shd;
    d.primitive_type = SG_PRIMITIVETYPE_TRIANGLES;
    d.cull_mode = SG_CULLMODE_NONE;
    d.depth.pixel_format = SG_PIXELFORMAT_NONE;
    d.label = label;
    d.colors[0].blend = *blend;
    batch_layout(&d);
    return sg_make_pipeline(&d);
}

static sg_pipeline make_pipeline(sg_shader shd, int strip, GfxBlend blend, int premultiplied, int vertices,
                                 const char *label)
{
    sg_pipeline_desc d;
    memset(&d, 0, sizeof d);
    d.shader = shd;
    d.primitive_type = strip ? SG_PRIMITIVETYPE_TRIANGLE_STRIP : SG_PRIMITIVETYPE_TRIANGLES;
    d.cull_mode = SG_CULLMODE_NONE;
    d.depth.pixel_format = SG_PIXELFORMAT_NONE;
    d.label = label;
    if (vertices)
        batch_layout(&d);
    sg_blend_state *b = &d.colors[0].blend;
    if (premultiplied) {                                /* the HUD: colour already times alpha */
        b->enabled = true;
        b->src_factor_rgb = SG_BLENDFACTOR_ONE;
        b->dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        b->src_factor_alpha = SG_BLENDFACTOR_ONE;
        b->dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    } else if (blend == GFX_BLEND_ALPHA) {              /* SDL_BLENDMODE_BLEND */
        b->enabled = true;
        b->src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
        b->dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        b->src_factor_alpha = SG_BLENDFACTOR_ONE;
        b->dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    } else if (blend == GFX_BLEND_MOD) {                /* SDL_BLENDMODE_MOD: dst = src * dst */
        b->enabled = true;
        b->src_factor_rgb = SG_BLENDFACTOR_DST_COLOR;
        b->dst_factor_rgb = SG_BLENDFACTOR_ZERO;
        b->src_factor_alpha = SG_BLENDFACTOR_ZERO;
        b->dst_factor_alpha = SG_BLENDFACTOR_ONE;
    } else if (blend == GFX_BLEND_SUB) {                /* dst = dst - src * its alpha */
        b->enabled = true;
        b->src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
        b->dst_factor_rgb = SG_BLENDFACTOR_ONE;
        b->op_rgb = SG_BLENDOP_REVERSE_SUBTRACT;
        b->src_factor_alpha = SG_BLENDFACTOR_ZERO;
        b->dst_factor_alpha = SG_BLENDFACTOR_ONE;
    }
    return sg_make_pipeline(&d);
}

static sg_image make_image(int w, int h, sg_pixel_format fmt, const char *label)
{
    sg_image_desc d;
    memset(&d, 0, sizeof d);
    d.width = w;
    d.height = h;
    d.pixel_format = fmt;
    d.usage.stream_update = true;
    d.label = label;
    return sg_make_image(&d);
}

static sg_view make_view(sg_image img)
{
    sg_view_desc d;
    memset(&d, 0, sizeof d);
    d.texture.image = img;
    return sg_make_view(&d);
}

GpuTex *GpuGfx_CreateTexture(int w, int h, int linear);
void    GpuGfx_UpdateTexture(GpuTex *t, const void *rgba, int pitch);

/* The last GpuPresent_Init found only a GPU API that draws on the CPU and left it (Windows'
 * Basic Render Driver): SDL's software renderer is the quicker one there. */
static int32_t s_onCpuOnly;
int32_t GpuPresent_OnCpuOnly(void) { return s_onCpuOnly; }
void GpuPresent_AllowOnCpu(int32_t allow)
{
#if defined(GPU_NATIVE) && defined(SOKOL_D3D11)
    GpuNative_AllowOnCpu(allow);
#else
    (void)allow;
#endif
}

int32_t GpuPresent_Init(SDL_Window *window, int vsync)
{
    memset(&G, 0, sizeof G);
    G.window = window;
    sg_desc desc;
    memset(&desc, 0, sizeof desc);
#if defined(GPU_NATIVE)
    {
        int32_t vs = 0;
        const int32_t up = GpuNative_Init(window, vsync, &vs, &desc.environment);
        s_onCpuOnly = up == -2;
        if (up == -2)
            return -1;                  /* (said by the device's code and by the platform) */
        if (up != 0) {
            fprintf(stderr, "[gpu] no %s device: SDL's renderer instead\n",
#if defined(SOKOL_METAL)
                    "Metal"
#else
                    "Direct3D 11"
#endif
                    );
            return -1;
        }
        G.vsync = vs;
    }
#else
    G.ctx = SDL_GL_CreateContext(window);
    if (!G.ctx) {
        fprintf(stderr, "[gpu] no OpenGL context (%s): SDL's renderer instead\n", SDL_GetError());
        return -1;
    }
    SDL_GL_MakeCurrent(window, G.ctx);
    if (SokolGl_Load() != 0) {
        fprintf(stderr, "[gpu] the driver lacks what the presenter needs: SDL's renderer instead\n");
        SDL_GL_DeleteContext(G.ctx);
        G.ctx = NULL;
        return -1;
    }
    if (vsync) {
        if (SDL_GL_SetSwapInterval(1) != 0)
            fprintf(stderr, "[gpu] no vsync: %s\n", SDL_GetError());
    } else {
        SDL_GL_SetSwapInterval(0);
    }
    G.vsync = SDL_GL_GetSwapInterval() != 0;
#endif

    desc.logger.func = sokol_log;
    desc.environment.defaults.color_format = SWAP_FORMAT;
    desc.environment.defaults.depth_format = SG_PIXELFORMAT_NONE;
    desc.environment.defaults.sample_count = 1;
    desc.buffer_pool_size = 16;
    desc.image_pool_size = 256;             /* (a flag a team: mod_flags.c) */
    desc.view_pool_size = 256;
    sg_setup(&desc);
    if (!sg_isvalid()) {
        fprintf(stderr, "[gpu] sokol did not start: SDL's renderer instead\n");
#if defined(GPU_NATIVE)
        GpuNative_Shutdown();
#else
        SDL_GL_DeleteContext(G.ctx);
        G.ctx = NULL;
#endif
        return -1;
    }

    const sg_backend be = sg_query_backend();
    const sg_shader present = sg_make_shader(present_shader_desc(be));
    const sg_shader batch = sg_make_shader(batch_shader_desc(be));
    G.world = make_pipeline(present, 1, GFX_BLEND_NONE, 0, 0, "present-world");
    G.hud = make_pipeline(present, 1, GFX_BLEND_NONE, 1, 0, "present-hud");
    for (int b = 0; b < 4; b++)
        G.batch[b] = make_pipeline(batch, 0, (GfxBlend)b, 0, 1, "batch");

    {   /* a pixel filter's: what is finer than the picture put back behind it (resolve_under) */
        sg_blend_state m, u, o;
        memset(&m, 0, sizeof m);
        m.enabled = true;
        m.src_factor_rgb = m.dst_factor_rgb = m.src_factor_alpha = m.dst_factor_alpha = SG_BLENDFACTOR_ONE;
        u = o = m;
        m.op_rgb = m.op_alpha = SG_BLENDOP_MAX;
        u.src_factor_rgb = u.src_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
        u.dst_factor_rgb = u.dst_factor_alpha = SG_BLENDFACTOR_ZERO;
        o.dst_factor_rgb = o.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        G.most = make_blend_pipeline(batch, &m, "batch-most");
        G.behind = make_blend_pipeline(batch, &u, "batch-behind");
        G.over1 = make_blend_pipeline(batch, &o, "batch-premultiplied");
    }

    sg_sampler_desc s;
    memset(&s, 0, sizeof s);
    s.min_filter = s.mag_filter = SG_FILTER_NEAREST;
    s.wrap_u = s.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
    G.nearest = sg_make_sampler(&s);
    s.min_filter = s.mag_filter = SG_FILTER_LINEAR;
    G.linear = sg_make_sampler(&s);

    G.palette = make_image(256, 1, SG_PIXELFORMAT_RGBA8, "palette");
    G.paletteView = make_view(G.palette);
    G.solid = make_image(256, 1, SG_PIXELFORMAT_RGBA8, "palette-solid");
    G.solidView = make_view(G.solid);
    G.palStage = (uint32_t *)calloc(256, 4);

    sg_buffer_desc bd;
    memset(&bd, 0, sizeof bd);
    bd.size = sizeof G.verts;
    bd.usage.vertex_buffer = true;
    bd.usage.stream_update = true;
    bd.label = "batch";
    G.vbuf = sg_make_buffer(&bd);

    int ok = sg_query_pipeline_state(G.world) == SG_RESOURCESTATE_VALID &&
             sg_query_pipeline_state(G.hud) == SG_RESOURCESTATE_VALID &&
             sg_query_pipeline_state(G.batch[1]) == SG_RESOURCESTATE_VALID &&
             sg_query_view_state(G.paletteView) == SG_RESOURCESTATE_VALID && G.palStage;
    if (!ok) {
        fprintf(stderr, "[gpu] the presenter's shaders did not build: SDL's renderer instead\n");
        sg_shutdown();
#if defined(GPU_NATIVE)
        GpuNative_Shutdown();
#else
        SDL_GL_DeleteContext(G.ctx);
        G.ctx = NULL;
#endif
        return -1;
    }
    G.up = 1;
    static const uint8_t kWhite[4] = { 255, 255, 255, 255 };
    G.white = GpuGfx_CreateTexture(1, 1, 0);
    G.batchBlend = GFX_BLEND_ALPHA;
    G.batchSpace = GFX_SPACE_PICTURE;
#if defined(SWOS_SHADERCC) && !defined(SWOS_WASM_BUILD)
    {   /* the presets' passes compiled once, kept in the player's folder (src/slang.c) */
        extern void Slang_SetCacheDir(const char *dir);
        char dir[1100];
        snprintf(dir, sizeof dir, "%s/shadercache", swos_user_dir());
        Slang_SetCacheDir(dir);
    }
    {   /* FILTER's presets into the cache ahead, a few seconds after the start (gpu_slang.c): the
         * first choice of one is then at once too. Done before (the cache's), each is a moment. */
        int32_t f, c;
        for (c = CRT_SHADER_COUNT - 1; c > 0; c--)
            if (PixelFilter_Installed(PIXEL_FILTER_NONE, c))
                GpuSlang_Prewarm(PixelFilter_Preset(PIXEL_FILTER_NONE, c));
        for (f = PIXEL_FILTER_COUNT - 1; f > 0; f--)     /* (the last given, the first taken: XBRZ first) */
            if (PixelFilter_Installed(f, CRT_SHADER_OFF))
                GpuSlang_Prewarm(PixelFilter_Preset(f, CRT_SHADER_OFF));
    }
#endif
    if (getenv("SWOS_SHADER"))          /* (a slang preset for this run) */
        GpuPresent_SetShaderPreset(getenv("SWOS_SHADER"));
    fprintf(stderr, "[gpu] presenter up: %s, %s, vsync %s\n",
#if defined(SOKOL_METAL)
            "Metal",
#elif defined(SOKOL_D3D11)
            "Direct3D 11",
#elif defined(SOKOL_GLES3)
            "OpenGL ES 3 / WebGL2",
#else
            "OpenGL 4.1 core",
#endif
            SokolGl_Renderer(), G.vsync ? "on" : "off");
    GpuGfx_UpdateTexture(G.white, kWhite, 4);
    return 0;
}

void GpuPresent_Shutdown(void)
{
    if (!G.up)
        return;
    sg_shutdown();
#if defined(GPU_NATIVE)
    GpuNative_Shutdown();
#else
    if (G.ctx)
        SDL_GL_DeleteContext(G.ctx);
#endif
    free(G.stage);
    free(G.palStage);
    G.up = 0;
}

#ifdef SWOS_WASM_BUILD
#include <emscripten/html5.h>
#endif

void GpuPresent_OutputSize(int *w, int *h)
{
#if defined(GPU_NATIVE)
    GpuNative_DrawableSize(w, h);
#elif defined(SWOS_WASM_BUILD)
    /* The web: the canvas's own size, whatever resized it. SDL's idea of it can be stale -- its
     * fullscreen resized the canvas to the screen and told SDL; leaving it put the canvas back
     * and did not, so the picture was drawn 3440x1440 into a 650x272 canvas: black (Firefox:
     * "Drawing to a destination rect smaller than the viewport rect"), 2026-11-08. */
    if (emscripten_get_canvas_element_size("#canvas", w, h) != EMSCRIPTEN_RESULT_SUCCESS)
        SDL_GL_GetDrawableSize(G.window, w, h);
#else
    SDL_GL_GetDrawableSize(G.window, w, h);
#endif
}

void GpuPresent_PictureRect(float *x, float *y, float *w, float *h)
{
    *x = G.picX; *y = G.picY; *w = G.picW; *h = G.picH;
}

extern void Platform_PictureAt(int lw, int lh, int ow, int oh, int n, int *x, int *y);  /* platform_sdl.c */

/* Where the picture lands: SDL2's logical size, or the whole window (stretch). `whole`
 * (SCALING SHARP): the picture times the biggest whole number the window takes, centred, so
 * every pixel stays square and as big as the next -- the rest is border (2026-11-25). */
static void picture_rect(int stretch, int lw, int lh, int whole, int multiple)
{
    if (!stretch && multiple > 0 && lw > 0 && lh > 0) {     /* (its edges past the window's: Platform_PictureAt) */
        int x, y;
        Platform_PictureAt(lw, lh, G.outW, G.outH, multiple, &x, &y);
        G.picX = (float)x;
        G.picY = (float)y;
        G.picW = (float)(lw * multiple);
        G.picH = (float)(lh * multiple);
        return;
    }
    if (!stretch && whole && lw > 0 && lh > 0) {
        const int n = G.outW / lw < G.outH / lh ? G.outW / lw : G.outH / lh;
        if (n >= 1) {
            G.picW = (float)(lw * n);
            G.picH = (float)(lh * n);
            G.picX = (float)((G.outW - lw * n) / 2);
            G.picY = (float)((G.outH - lh * n) / 2);
            return;
        }
    }
    if (stretch || lw <= 0 || lh <= 0) {
        G.picX = G.picY = 0.0f;
        G.picW = (float)G.outW;
        G.picH = (float)G.outH;
        return;
    }
    const float want = (float)lw / (float)lh, real = (float)G.outW / (float)G.outH;
    if (fabsf(want - real) < 0.0001f) {
        G.picX = G.picY = 0.0f;
        G.picW = (float)G.outW;
        G.picH = (float)G.outH;
    } else if (want > real) {               /* wider than the window: bars above and below */
        const float s = (float)G.outW / (float)lw;
        G.picW = (float)G.outW;
        G.picH = floorf((float)lh * s);
        G.picX = 0.0f;
        G.picY = floorf(((float)G.outH - G.picH) / 2.0f);
    } else {                                /* narrower: bars at the sides */
        const float s = (float)G.outH / (float)lh;
        G.picH = (float)G.outH;
        G.picW = floorf((float)lw * s);
        G.picY = 0.0f;
        G.picX = floorf(((float)G.outW - G.picW) / 2.0f);
    }
}

/* The frame's images, (re)made at its size. */
static int ensure_images(int w, int h, int k)
{
    if (G.imgW == w && G.imgH == h && G.imgK == k && G.index.id)
        return 1;
    if (G.index.id) {
        sg_destroy_view(G.indexView); sg_destroy_image(G.index);
        sg_destroy_view(G.argbView);  sg_destroy_image(G.argb);
        sg_destroy_view(G.hudView);   sg_destroy_image(G.hudImage);
        sg_destroy_view(G.spritesView); sg_destroy_image(G.spritesImage);
        sg_destroy_view(G.overView); sg_destroy_image(G.overImage);
    }
    free(G.stage);
    G.stage = (uint8_t *)malloc((size_t)w * h * 4);
    G.index = make_image(w, h, SG_PIXELFORMAT_R8, "frame");
    G.argb = make_image(w * k, h * k, SG_PIXELFORMAT_RGBA8, "frame-rgba");
    G.hudImage = make_image(w, h, SG_PIXELFORMAT_R8, "hud");
    G.indexView = make_view(G.index);
    G.argbView = make_view(G.argb);
    G.hudView = make_view(G.hudImage);
    G.spritesImage = make_image(w, GPU_SPRITE_ATLAS_H, SG_PIXELFORMAT_R8, "sprites");
    G.spritesView = make_view(G.spritesImage);
    G.spritesUp = 0;
    G.overImage = make_image(w, h, SG_PIXELFORMAT_R8, "over");
    G.overView = make_view(G.overImage);
    G.overUp = 0;
    G.imgW = w;
    G.imgH = h;
    G.imgK = k;
    return G.stage != NULL;
}

static void upload_r8(sg_image img, const uint8_t *src, int pitch, int w, int h)
{
    for (int y = 0; y < h; y++)
        memcpy(G.stage + (size_t)y * w, src + (size_t)y * pitch, (size_t)w);
    sg_image_data d;
    memset(&d, 0, sizeof d);
    d.mip_levels[0].ptr = G.stage;
    d.mip_levels[0].size = (size_t)w * h;
    sg_update_image(img, &d);
}

static float s_key;     /* draw_picture's: the backdrop's key + 1, 0 none */
static int   s_solid;   /* draw_picture's: the palette without its alpha */
static float s_texK = 1.0f;     /* draw_picture's: an RGBA source this many times the frame (a pixel filter) */
static void draw_picture(sg_pipeline pip, sg_view tex, const float src[4], float n, int hud, int rgba)
{
    vs_present_params_t vp;
    fs_present_params_t fp;
    vp.dst[0] = -1.0f; vp.dst[1] = 1.0f; vp.dst[2] = 1.0f; vp.dst[3] = -1.0f;
    if (s_flipDst) {
        vp.dst[1] = -1.0f;
        vp.dst[3] = 1.0f;
    }
    memcpy(vp.src, src, sizeof vp.src);
    memset(&fp, 0, sizeof fp);
    fp.size[0] = (float)G.srcW * (rgba && !hud ? s_texK : 1.0f);
    fp.size[1] = (float)G.srcH * (rgba && !hud ? s_texK : 1.0f);
    fp.mode[0] = n;
    fp.mode[1] = hud ? 1.0f : 0.0f;
    fp.mode[2] = rgba ? 1.0f : 0.0f;
    fp.mode[3] = hud ? 0.0f : s_key;
    sg_bindings b;
    memset(&b, 0, sizeof b);
    b.views[VIEW_idx_tex] = tex;
    b.views[VIEW_pal_tex] = s_solid ? G.solidView : G.paletteView;
    b.samplers[SMP_idx_smp] = G.nearest;
    b.samplers[SMP_pal_smp] = G.nearest;
    sg_apply_pipeline(pip);
    sg_apply_bindings(&b);
    sg_apply_uniforms(UB_vs_present_params, &(sg_range){ &vp, sizeof vp });
    sg_apply_uniforms(UB_fs_present_params, &(sg_range){ &fp, sizeof fp });
    sg_draw(0, 4, 1);
}

static void begin_screen_pass(const float clear[3])
{
    sg_pass pass;
    memset(&pass, 0, sizeof pass);
    pass.action.colors[0].load_action = SG_LOADACTION_CLEAR;
    pass.action.colors[0].clear_value.r = clear[0];
    pass.action.colors[0].clear_value.g = clear[1];
    pass.action.colors[0].clear_value.b = clear[2];
    pass.action.colors[0].clear_value.a = 1.0f;
    pass.swapchain.width = G.outW;
    pass.swapchain.height = G.outH;
    pass.swapchain.sample_count = 1;
    pass.swapchain.color_format = SWAP_FORMAT;
    pass.swapchain.depth_format = SG_PIXELFORMAT_NONE;
#if defined(GPU_NATIVE)
    GpuNative_Swapchain(&pass.swapchain);
#else
    pass.swapchain.gl.framebuffer = 0;
#endif
    sg_begin_pass(&pass);
}

static float s_clear[3];
static void batch_flush(void);

/* The picture's space is done: through the slang chain onto the screen, and from here every draw
 * is the screen's. */
static void begin_screen_cleared(void) { begin_screen_pass(s_clear); }

/* ---- past a pixel filter ----------------------------------------------
 * A pixel filter rounds the steps of the game's own pixels. A picture that is finer than them --
 * the menus' backdrop, the HD logo, an upscaled cutscene -- would first be made as coarse as they
 * are to go through it. So it does not: whatever has more pixels than the game's picture gives it
 * room for is drawn past the filter, at the window's resolution, as without one (a CRT shader and a
 * mod's still take the whole picture: the glass is over everything).
 *
 * Overlays (G.late): kept and drawn after the chain, with what is drawn over them later.
 * The backdrop: it is UNDER the picture, and a filter has no alpha to say where that shows through.
 * So the chain gets the picture over a coarse backdrop, as ever (its edges meet the right colours),
 * and G.cover, at the picture's size, how much of each pixel the picture and the overlays cover. The
 * backdrop is then drawn once more at the window's size, where nothing covers it (G.fine), over the
 * chain's output -- from half a pixel off what does, so that a corner the filter rounds stays (not
 * with see-through menus: their solid text would get a rim of its button's full colour). */
enum { kFineTexels = 125 };             /* (hundredths) texels to a picture's pixel, each way, from which it is finer */

static int target_ensure(Target *t, int w, int h, const char *label)
{
    if (t->img.id && t->w == w && t->h == h)
        return sg_query_view_state(t->att) == SG_RESOURCESTATE_VALID;
    if (t->img.id) {
        sg_destroy_view(t->att);
        sg_destroy_view(t->tex);
        sg_destroy_image(t->img);
    }
    sg_image_desc d;
    sg_view_desc v;
    memset(&d, 0, sizeof d);
    d.width = w;
    d.height = h;
    d.pixel_format = sg_query_desc().environment.defaults.color_format;   /* (the pipelines') */
    d.usage.color_attachment = true;
    d.label = label;
    t->img = sg_make_image(&d);
    t->tex = make_view(t->img);
    memset(&v, 0, sizeof v);
    v.color_attachment.image = t->img;
    t->att = sg_make_view(&v);
    t->w = w;
    t->h = h;
    return sg_query_view_state(t->att) == SG_RESOURCESTATE_VALID;
}

static void begin_target(const Target *t)
{
    sg_pass p;
    memset(&p, 0, sizeof p);
    p.action.colors[0].load_action = SG_LOADACTION_CLEAR;
    p.attachments.colors[0] = t->att;
    sg_begin_pass(&p);
    sg_apply_viewport(0, 0, t->w, t->h, true);
}

/* Vertices into the frame's buffer: where they are in it, -1 when it is full. */
static int append_vertices(const GfxVertex *v, int n)
{
    const size_t bytes = (size_t)n * sizeof *v;
    if (n <= 0 || sg_query_buffer_will_overflow(G.vbuf, bytes))
        return -1;
    return sg_append_buffer(G.vbuf, &(sg_range){ v, bytes });
}

/* ... and drawn: positions in a space w x h. */
static void draw_vertices(sg_pipeline pip, sg_view tex, int linear, int off, int n, float w, float h, int flip)
{
    vs_batch_params_t vp;
    sg_bindings b;
    if (off < 0)
        return;
    memset(&vp, 0, sizeof vp);
    vp.view[0] = w;
    vp.view[1] = h;
    vp.view[2] = flip ? 1.0f : 0.0f;
    memset(&b, 0, sizeof b);
    b.vertex_buffers[0] = G.vbuf;
    b.vertex_buffer_offsets[0] = off;
    b.views[VIEW_tex] = tex;
    b.samplers[SMP_smp] = linear ? G.linear : G.nearest;
    sg_apply_pipeline(pip);
    sg_apply_bindings(&b);
    sg_apply_uniforms(UB_vs_batch_params, &(sg_range){ &vp, sizeof vp });
    sg_draw(0, n, 1);
}

static void quad(GfxVertex v[6], float x0, float y0, float x1, float y1, const float uv[4], uint8_t lit)
{
    const float px[6] = { x0, x1, x0, x1, x1, x0 }, py[6] = { y0, y0, y1, y0, y1, y1 };
    const float tu[6] = { uv[0], uv[2], uv[0], uv[2], uv[2], uv[0] };
    const float tv[6] = { uv[1], uv[1], uv[3], uv[1], uv[3], uv[3] };
    for (int i = 0; i < 6; i++) {
        memset(&v[i], 0, sizeof v[i]);
        v[i].position.x = px[i];
        v[i].position.y = py[i];
        v[i].color.r = v[i].color.g = v[i].color.b = lit;
        v[i].color.a = 255;
        v[i].tex_coord.x = tu[i];
        v[i].tex_coord.y = tv[i];
    }
}

/* G.cover and G.fine, after the picture's pass and before the chain's. 1 when G.fine is to go over it. */
static int make_under(void)
{
    static const float whole[4] = { 0, 0, 1, 1 };
    /* (an overlay's alpha a counts 1 - (1 - a)^4: its soft edge lies on the coarse backdrop in the
     *  chain's picture already, so it is kept nearly whole, not thinned a second time) */
    enum { kOverlayTimes = 4 };
    GfxVertex v[6];
    if (!target_ensure(&G.cover, G.srcW, G.srcH, "cover") || !target_ensure(&G.fine, G.outW, G.outH, "fine"))
        return 0;

    begin_target(&G.cover);
    {
        const float src[4] = { 0.0f, 0.0f, (float)G.srcW, (float)G.srcH };
        draw_picture(G.hud, G.indexView, src, 0.0f, 0, 0);
        if (G.underHud)
            draw_picture(G.hud, G.hudView, src, 0.0f, 1, 0);
    }
    for (int i = 0; i < G.ndrawn; i++) {
        const struct Draw *d = &G.drawn[i];
        if (!d->tex || d->blend == GFX_BLEND_MOD || d->blend == GFX_BLEND_SUB)
            continue;
        for (int k = 0; k < (d->blend == GFX_BLEND_ALPHA ? kOverlayTimes : 1); k++)
            draw_vertices(G.batch[d->blend], d->tex->view, d->tex->linear, d->first, d->n, (float)G.srcW,
                          (float)G.srcH, s_flipDst);
    }
    sg_end_pass();

    begin_target(&G.fine);
    for (int k = G.underEven ? 0 : 4; k < 5; k++) {     /* what is covered, and half a picture's pixel around it */
        const float dx = k < 4 ? (k & 1 ? 0.5f : -0.5f) * G.picW / (float)G.srcW : 0.0f;
        const float dy = k < 4 ? (k & 2 ? 0.5f : -0.5f) * G.picH / (float)G.srcH : 0.0f;
        quad(v, G.picX + dx, G.picY + dy, G.picX + G.picW + dx, G.picY + G.picH + dy, whole, 255);
        draw_vertices(G.most, G.cover.tex, 0, append_vertices(v, 6), 6, (float)G.outW, (float)G.outH, s_flipDst);
    }
    quad(v, 0.0f, 0.0f, (float)G.outW, (float)G.outH, G.underUv, G.underTint);
    draw_vertices(G.behind, G.backdrop->view, 1, append_vertices(v, 6), 6, (float)G.outW, (float)G.outH, s_flipDst);
    sg_end_pass();
    return 1;
}

static void draw_under(void)
{
    static const float whole[4] = { 0, 0, 1, 1 };
    GfxVertex v[6];
    quad(v, 0.0f, 0.0f, (float)G.outW, (float)G.outH, whole, 255);
    sg_apply_viewport(0, 0, G.outW, G.outH, true);
    draw_vertices(G.over1, G.fine.tex, 0, append_vertices(v, 6), 6, (float)G.outW, (float)G.outH, 0);
}

/* The overlays kept for after the chain, in their order. */
static void draw_late(void)
{
    const int off = append_vertices(G.lateV, G.nlateV);
    if (off >= 0) {
        sg_apply_viewportf(G.picX, G.picY, G.picW, G.picH, true);
        for (int i = 0; i < G.nlate; i++) {
            const struct Draw *d = &G.late[i];
            if (d->tex)
                draw_vertices(G.batch[d->blend], d->tex->view, d->tex->linear,
                              off + d->first * (int)sizeof(GfxVertex), d->n, (float)G.srcW, (float)G.srcH, 0);
        }
    }
    G.nlate = G.nlateV = 0;
}

static int grow(void **p, int *cap, int need, size_t size)
{
    if (need <= *cap)
        return 1;
    const int n = need > *cap * 2 ? need : *cap * 2;
    void *q = realloc(*p, (size_t)n * size);
    if (!q)
        return 0;
    *p = q;
    *cap = n;
    return 1;
}

/* Triangles for the picture's space while it goes into a pixel filter's chain: 1 when they are kept
 * for after it -- a texture finer than the picture, or drawn over one that was kept. */
static int keep_late(const GfxVertex *v, int n)
{
    GpuTex *t = G.batchTex ? G.batchTex : G.white;
    float x0 = v[0].position.x, y0 = v[0].position.y, x1 = x0, y1 = y0;
    int fine = 0;
    for (int i = 1; i < n; i++) {
        x0 = fminf(x0, v[i].position.x); x1 = fmaxf(x1, v[i].position.x);
        y0 = fminf(y0, v[i].position.y); y1 = fmaxf(y1, v[i].position.y);
    }
    if (n >= 3) {                       /* (the first triangle's: its texels to its pixels) */
        const float ax = v[1].position.x - v[0].position.x, ay = v[1].position.y - v[0].position.y;
        const float bx = v[2].position.x - v[0].position.x, by = v[2].position.y - v[0].position.y;
        const float au = v[1].tex_coord.x - v[0].tex_coord.x, av = v[1].tex_coord.y - v[0].tex_coord.y;
        const float bu = v[2].tex_coord.x - v[0].tex_coord.x, bv = v[2].tex_coord.y - v[0].tex_coord.y;
        const float pixels = fabsf(ax * by - ay * bx);
        const float texels = fabsf(au * bv - av * bu) * (float)t->w * (float)t->h;
        const float k = kFineTexels / 100.0f;
        fine = pixels > 0.0f && texels >= pixels * k * k;
    }
    for (int i = 0; i < G.nlate && !fine; i++)
        fine = x0 < G.late[i].x1 && x1 > G.late[i].x0 && y0 < G.late[i].y1 && y1 > G.late[i].y0;
    if (!fine || !grow((void **)&G.lateV, &G.capLateV, G.nlateV + n, sizeof *G.lateV) ||
        !grow((void **)&G.late, &G.capLate, G.nlate + 1, sizeof *G.late))
        return 0;
    memcpy(G.lateV + G.nlateV, v, (size_t)n * sizeof *v);
    G.late[G.nlate++] = (struct Draw){ t, G.batchBlend, G.nlateV, n, x0, y0, x1, y1 };
    G.nlateV += n;
    return 1;
}

static void crt_resolve(void)
{
    if (!G.toOff)
        return;
    batch_flush();
    sg_end_pass();
    const int under = G.under && make_under();
    G.toOff = 0;                        /* a slang chain: its passes, the last onto the screen */
    s_flipDst = 0;
#ifdef SWOS_SHADERCC                    /* (G.toOff is never 2 without it: GpuPresent_Begin) */
    GpuSlang_Run(G.picX, G.picY, G.picW, G.picH, begin_screen_cleared);
#endif
    if (under)
        draw_under();
    if (G.nlate)
        draw_late();
    G.under = G.past = 0;
}

int32_t GpuPresent_Begin(const GpuFrame *f, const uint8_t clear[3])
{
    if (!G.up)
        return 0;
    GpuPresent_OutputSize(&G.outW, &G.outH);
    {   /* (the size it draws at, when it changes: next to the page's [page] lines on the web) */
        static int lastW = -1, lastH = -1;
        if (G.outW != lastW || G.outH != lastH) {
            fprintf(stderr, "[gpu] output %dx%d\n", G.outW, G.outH);
            lastW = G.outW;
            lastH = G.outH;
        }
    }
    if (G.outW <= 0 || G.outH <= 0)
        return 0;

    if (f) {
        G.srcW = f->w;
        G.srcH = f->h;
        const int k = f->argb && f->argbScale > 1 ? f->argbScale : 1;
        if (!ensure_images(f->w, f->h, k))
            return 0;
        /* The images before the pass (one update each a frame, the whole of each). */
        for (int i = 0; i < 256; i++) {
            const SDL_Color c = f->palette[i];
            const uint32_t a = f->paletteAlpha ? f->paletteAlpha[i] : 0xFFu;
            G.palStage[i] = (uint32_t)c.r | ((uint32_t)c.g << 8) | ((uint32_t)c.b << 16) | (a << 24);
        }
        {
            sg_image_data d;
            memset(&d, 0, sizeof d);
            d.mip_levels[0].ptr = G.palStage;
            d.mip_levels[0].size = 256 * 4;
            sg_update_image(G.palette, &d);
            for (int i = 0; i < 256; i++)
                G.palStage[i] |= 0xFF000000u;
            sg_update_image(G.solid, &d);
        }
        if (f->argb) {
            sg_image_data d;
            memset(&d, 0, sizeof d);
            d.mip_levels[0].ptr = f->argb;
            d.mip_levels[0].size = (size_t)f->w * k * f->h * k * 4;
            sg_update_image(G.argb, &d);
        } else if (f->index) {
            upload_r8(G.index, f->index, f->indexPitch, f->w, f->h);
        }
        if (f->hud)
            upload_r8(G.hudImage, f->hud, f->hudPitch, f->w, f->h);
        if (f->sprites && (!G.spritesUp || G.spritesSerial != f->spritesSerial)) {
            upload_r8(G.spritesImage, f->sprites, f->hudPitch, f->w, GPU_SPRITE_ATLAS_H);
            G.spritesSerial = f->spritesSerial;
            G.spritesUp = 1;
        }
        if (f->over && (!G.overUp || G.overSerial != f->spritesSerial)) {
            upload_r8(G.overImage, f->over, f->hudPitch, f->w, f->h);
            G.overSerial = f->spritesSerial;
            G.overUp = 1;
        }
    }

    s_clear[0] = clear ? clear[0] / 255.0f : 0.0f;
    s_clear[1] = clear ? clear[1] / 255.0f : 0.0f;
    s_clear[2] = clear ? clear[2] / 255.0f : 0.0f;
    picture_rect(f ? f->stretch : 0, f ? f->w : 0, f ? f->h : 0, f ? !f->smooth : 0, f ? f->multiple : 0);
    G.frames++;
#if defined(GPU_NATIVE)
    GpuNative_FrameBegin();             /* (GpuNative_FrameEnd in GpuPresent_End) */
#endif
    GpuSlang_Poll();                    /* (a preset compiled meanwhile: on from this frame) */
    if (s_presetPending) {
        s_presetPending = 0;
        GpuSlang_Load(s_preset[0] ? s_preset : s_optPreset);
    }
    if (!GpuPresent_ShaderLoading())
        s_chainPixel = s_optPixel && !s_preset[0];
    G.past = G.under = 0;
    G.ndrawn = G.nlate = G.nlateV = 0;
    G.toOff = 0;
    s_flipDst = 0;
#ifdef SWOS_SHADERCC                    /* (no slang compiler on this build: no chain) */
    if (f && !f->argb && GpuSlang_Active() && G.picW >= 1.0f && G.picH >= 1.0f) {
        const sg_view att = GpuSlang_BeginOriginal(f->w, f->h);
        if (att.id) {                   /* the picture's space into the chain's Original */
            sg_pass pass;
            memset(&pass, 0, sizeof pass);
            pass.action.colors[0].load_action = SG_LOADACTION_CLEAR;
            pass.action.colors[0].clear_value.a = 1.0f;
            pass.attachments.colors[0] = att;
            sg_begin_pass(&pass);
            G.toOff = 2;
#if defined(SOKOL_GLCORE) || defined(SOKOL_GLES3)
            s_flipDst = 1;
#endif
        }
    }
#endif
    if (!G.toOff)
        begin_screen_pass(s_clear);
    G.inPass = 1;
    G.nverts = 0;
    G.batchFull = 0;

    if (!f) {
        G.srcW = G.outW;     /* (a frame with no picture: the overlays' PICTURE space is the window) */
        G.srcH = G.outH;
        return 1;
    }

    /* As scale_pass_factor and present_frame_copy (platform_sdl.c) choose them -- for a filtered
     * frame (argbScale, launcher options agent B) against its own size: the HUD's is the frame's. */
    const int fk = f->argb && f->argbScale > 1 ? f->argbScale : 1;
    const float sx = G.picW / (float)(f->w * fk), sy = G.picH / (float)(f->h * fk);
    const float sxH = G.picW / (float)f->w, syH = G.picH / (float)f->h;
    float n = 0.0f, nHud = 0.0f;
    if (f->smooth && sx >= 1.5f && sy >= 1.5f &&
        !(fabsf(sx - floorf(sx + 0.5f)) < 0.001f && fabsf(sy - floorf(sy + 0.5f)) < 0.001f)) {
        const float s = sx > sy ? sx : sy;
        n = floorf(s + 0.5f);
        if (n < 2.0f) n = 2.0f;
        if (n > 8.0f) n = 8.0f;
    }
    if (f->smooth && sxH >= 1.5f && syH >= 1.5f &&
        !(fabsf(sxH - floorf(sxH + 0.5f)) < 0.001f && fabsf(syH - floorf(syH + 0.5f)) < 0.001f)) {
        const float s = sxH > syH ? sxH : syH;
        nHud = floorf(s + 0.5f);
        if (nHud < 2.0f) nHud = 2.0f;
        if (nHud > 8.0f) nHud = 8.0f;
    }
    float qx = 0.0f, qy = 0.0f;
    if (G.toOff == 2)
        n = nHud = 0.0f;                /* (Original is the picture at its own size: no scaling) */
    if (G.toOff != 2 && f->subpixel && (f->fracX || f->fracY || f->shiftOn)) {
        /* (in the source's pixels: a filtered frame's are fk to the frame's one) */
        const float fx = (f->shiftOn ? f->shiftX : (float)f->fracX / 65536.0f) * (float)fk,
                    fy = (f->shiftOn ? f->shiftY : (float)f->fracY / 65536.0f) * (float)fk;
        if (n > 0.0f) {
            qx = floorf(fx * n + 0.5f) / n;
            qy = floorf(fy * n + 0.5f) / n;
        } else {
            if (sx >= 2.0f) qx = floorf(fx * sx + 0.5f) / sx;
            if (sy >= 2.0f) qy = floorf(fy * sy + 0.5f) / sy;
        }
    }
    s_key = 0.0f;
    if (f->backdrop && (!f->argb || fk > 1)) {
        /* The menus' backdrop under the picture: covering the window (or, into the CRT pass's
         * image, the picture), cropped to its aspect, centred. */
        if (!G.backdrop || G.backdropSerial != f->backdropSerial ||
            G.backdrop->w != f->backdropW || G.backdrop->h != f->backdropH) {
            extern int g_perfOn;
            const Uint64 t0 = g_perfOn ? SDL_GetPerformanceCounter() : 0;
            if (G.backdrop)
                GpuGfx_DestroyTexture(G.backdrop);
            G.backdrop = GpuGfx_CreateTexture(f->backdropW, f->backdropH, 1);
            if (G.backdrop)
                GpuGfx_UpdateTexture(G.backdrop, f->backdrop, f->backdropW * 4);
            G.backdropSerial = f->backdropSerial;
            if (g_perfOn)               /* (SWOS_PERF: the backdrop's upload, perf_stats.h) */
                fprintf(stderr, "[perf] backdrop upload %dx%d: %.1f ms\n", f->backdropW, f->backdropH,
                        1000.0 * (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency());
        }
        if (G.backdrop) {
            const GfxSpace space = G.toOff ? GFX_SPACE_PICTURE : GFX_SPACE_OUTPUT;
            const float W = G.toOff ? (float)f->w : (float)G.outW, H = G.toOff ? (float)f->h : (float)G.outH;
            const int pixel = G.toOff && s_chainPixel && f->index;      /* (as without a filter: over the window) */
            /* (a stretched picture: the backdrop stretched with it, its shapes and the menu's alike --
             *  as SDL's renderer has it, which makes the backdrop in the frame's pixels) */
            const float wide = f->stretch && G.picH > 0.0f && f->w > 0
                             ? G.picW / (float)f->w / (G.picH / (float)f->h) : 1.0f;
            const float aw = (G.toOff && !pixel ? G.picW : (float)G.outW) / wide, ah = G.toOff && !pixel ? G.picH : (float)G.outH;
            /* rule 1, SWOS United's own (menu_backgrounds.c): pixel for pixel at the picture's 3X
             * and above (more of it seen), below 3X scaled with the picture, scaled up only where
             * it no longer fills; rule 0 (a mod's) covers the window */
            const float cover = fmaxf(aw / (float)f->backdropW, ah / (float)f->backdropH);
            const float ps = f->h > 0 ? G.picH / (float)f->h : 1.0f;
            const float scale = f->backdropRule == 1 ? fmaxf(fminf(ps / 3.0f, 1.0f), cover) : cover;
            const uint8_t tint = (uint8_t)(f->backdropTint > 0 && f->backdropTint < 255 ? f->backdropTint
                                           : f->backdropTint <= 0 ? 0 : 255);
            const float cu = aw / scale / (float)f->backdropW, cv = ah / scale / (float)f->backdropH;
            const float u0 = (1.0f - cu) / 2.0f, v0 = (1.0f - cv) / 2.0f;
            float uv[4] = { u0, v0, u0 + cu, v0 + cv };
            GfxVertex v[6];
            if (pixel) {
                G.under = ps / scale * 100.0f >= (float)kFineTexels;
                G.underHud = f->hud != NULL;
                G.underTint = tint;
                G.underEven = 1;
                for (int i = 1; i < 256 && f->paletteAlpha; i++)
                    if (f->paletteAlpha[i] != f->paletteAlpha[0])
                        G.underEven = 0;
                memcpy(G.underUv, uv, sizeof uv);
                /* (the picture's part of it, for the chain) */
                uv[0] = u0 + cu * G.picX / (float)G.outW;
                uv[1] = v0 + cv * G.picY / (float)G.outH;
                uv[2] = uv[0] + cu * G.picW / (float)G.outW;
                uv[3] = uv[1] + cv * G.picH / (float)G.outH;
            }
            quad(v, 0.0f, 0.0f, W, H, uv, tint);
            GpuGfx_SetState(G.backdrop, GFX_BLEND_NONE, space);
            GpuGfx_Push(v, 6);
            batch_flush();
            s_key = (float)f->backdropKey + 1.0f;
        }
    }
    if (G.toOff == 2)
        sg_apply_viewport(0, 0, f->w, f->h, true);
    else if (G.toOff)
        sg_apply_viewport(0, 0, (int)G.picW, (int)G.picH, true);
    else
        sg_apply_viewportf(G.picX, G.picY, G.picW, G.picH, true);
    const float world[4] = { qx, qy, qx + (float)(f->w * fk), qy + (float)(f->h * fk) };
    /* (over a backdrop the picture blends: its key colour is see-through -- the HUD's pipeline) */
    s_texK = (float)fk;
    s_solid = G.under;                  /* (how much shows through it: G.cover's) */
    draw_picture(s_key > 0.0f ? G.hud : G.world, f->argb ? G.argbView : G.indexView, world, n, 0,
                 f->argb != NULL);
    s_solid = 0;
    s_texK = 1.0f;
    if (f->sprites && !f->argb && G.spritesUp)      /* (smooth motion's figures, one by one, in the game's order) */
        for (int i = 0; i < f->spriteCount; i++) {
            const GpuSprite *sp = &f->spriteList[i];
            float x = sp->x, y = sp->y;
            vs_present_params_t vp;
            fs_present_params_t fp;
            sg_bindings b;
            if (n > 0.0f) {
                x = floorf(x * n + 0.5f) / n;
                y = floorf(y * n + 0.5f) / n;
            } else {
                x = sx >= 2.0f ? floorf(x * sx + 0.5f) / sx : floorf(x + 0.5f);
                y = sy >= 2.0f ? floorf(y * sy + 0.5f) / sy : floorf(y + 0.5f);
            }
            vp.dst[0] = x / (float)f->w * 2.0f - 1.0f;
            vp.dst[1] = 1.0f - y / (float)f->h * 2.0f;
            vp.dst[2] = (x + (float)sp->w) / (float)f->w * 2.0f - 1.0f;
            vp.dst[3] = 1.0f - (y + (float)sp->h) / (float)f->h * 2.0f;
            if (s_flipDst) {
                vp.dst[1] = -vp.dst[1];
                vp.dst[3] = -vp.dst[3];
            }
            vp.src[0] = (float)sp->cx;
            vp.src[1] = (float)sp->cy;
            vp.src[2] = (float)(sp->cx + sp->w);
            vp.src[3] = (float)(sp->cy + sp->h);
            memset(&fp, 0, sizeof fp);
            fp.size[0] = (float)f->w;
            fp.size[1] = (float)GPU_SPRITE_ATLAS_H;
            fp.mode[0] = n;
            fp.mode[1] = 1.0f;          /* (index 0 clear, as the HUD's) */
            memset(&b, 0, sizeof b);
            b.views[VIEW_idx_tex] = G.spritesView;
            b.views[VIEW_pal_tex] = G.paletteView;
            b.samplers[SMP_idx_smp] = G.nearest;
            b.samplers[SMP_pal_smp] = G.nearest;
            sg_apply_pipeline(G.hud);
            sg_apply_bindings(&b);
            sg_apply_uniforms(UB_vs_present_params, &(sg_range){ &vp, sizeof vp });
            sg_apply_uniforms(UB_fs_present_params, &(sg_range){ &fp, sizeof fp });
            sg_draw(0, 4, 1);
        }
    if (f->over && !f->argb && G.overUp) {      /* (what the game drew over the figures: over them) */
        const float flat[4] = { 0.0f, 0.0f, (float)f->w, (float)f->h };
        const float key = s_key;
        s_key = (float)f->overKey + 1.0f;
        draw_picture(G.hud, G.overView, flat, nHud, 0, 0);
        s_key = key;
    }
    if (f->hud) {
        const float flat[4] = { 0.0f, 0.0f, (float)f->w, (float)f->h };
        draw_picture(G.hud, G.hudView, flat, nHud, 1, 0);
    }
    G.ndrawn = 0;                       /* (the backdrop's own) */
    G.past = G.toOff == 2 && s_chainPixel;
    return 1;
}

/* ---- the overlays: gfx.h's GPU side ---------------------------------- */

static void batch_flush(void)
{
    if (!G.nverts || !G.inPass)
        return;
    const size_t bytes = (size_t)G.nverts * sizeof(GfxVertex);
    if (G.batchFull || sg_query_buffer_will_overflow(G.vbuf, bytes)) {
        G.batchFull = 1;            /* (more than a frame's room: the rest is not drawn) */
        G.nverts = 0;
        return;
    }
    const int off = sg_append_buffer(G.vbuf, &(sg_range){ G.verts, bytes });
    GpuTex *t = G.batchTex ? G.batchTex : G.white;
    float w, h;
    if (G.batchSpace == GFX_SPACE_OUTPUT && G.toOff) {
        /* the window's space: the picture's is done -- through the CRT first. This batch's
         * vertices are in the buffer already (appended above); the resolve must not flush them. */
        const int n = G.nverts;
        G.nverts = 0;
        crt_resolve();
        G.nverts = n;
    }
    if (G.batchSpace == GFX_SPACE_OUTPUT) {
        sg_apply_viewport(0, 0, G.outW, G.outH, true);
        w = (float)G.outW;
        h = (float)G.outH;
    } else {
        if (G.toOff == 2)
            sg_apply_viewport(0, 0, G.srcW, G.srcH, true);
        else if (G.toOff)
            sg_apply_viewport(0, 0, (int)G.picW, (int)G.picH, true);
        else
            sg_apply_viewportf(G.picX, G.picY, G.picW, G.picH, true);
        w = (float)G.srcW;
        h = (float)G.srcH;
        if (G.under && grow((void **)&G.drawn, &G.capDrawn, G.ndrawn + 1, sizeof *G.drawn))
            G.drawn[G.ndrawn++] = (struct Draw){ t, G.batchBlend, off, G.nverts, 0, 0, 0, 0 };
    }
    /* (s_flipDst: a slang chain's Original on GL: first row on top) */
    draw_vertices(G.batch[G.batchBlend], t->view, t->linear, off, G.nverts, w, h,
                  G.batchSpace != GFX_SPACE_OUTPUT && s_flipDst);
    G.nverts = 0;
}

void GpuGfx_SetState(GpuTex *tex, GfxBlend blend, GfxSpace space)
{
    if (tex != G.batchTex || blend != G.batchBlend || space != G.batchSpace) {
        batch_flush();
        G.batchTex = tex;
        G.batchBlend = blend;
        G.batchSpace = space;
    }
}

void GpuGfx_Push(const GfxVertex *v, int n)
{
    if (G.past && G.toOff && G.batchSpace == GFX_SPACE_PICTURE && n > 0 && keep_late(v, n))
        return;
    while (n > 0) {
        int room = BATCH_VERTS - G.nverts;
        room -= room % 3;
        if (room <= 0) {
            batch_flush();
            continue;
        }
        const int k = n < room ? n : room;
        memcpy(G.verts + G.nverts, v, (size_t)k * sizeof *v);
        G.nverts += k;
        v += k;
        n -= k;
    }
}

void GpuGfx_SpaceSize(GfxSpace space, int *w, int *h)
{
    if (space == GFX_SPACE_OUTPUT) {
        *w = G.outW;
        *h = G.outH;
    } else {
        *w = G.srcW;
        *h = G.srcH;
    }
}

GpuTex *GpuGfx_CreateTexture(int w, int h, int linear)
{
    GpuTex *t = (GpuTex *)calloc(1, sizeof *t);
    if (!t)
        return NULL;
    sg_image_desc d;
    memset(&d, 0, sizeof d);
    d.width = w;
    d.height = h;
    d.pixel_format = SG_PIXELFORMAT_RGBA8;
    d.usage.dynamic_update = true;
    t->image = sg_make_image(&d);
    t->view = make_view(t->image);
    t->w = w;
    t->h = h;
    t->linear = linear;
    return t;
}

void GpuGfx_UpdateTexture(GpuTex *t, const void *rgba, int pitch)
{
    uint8_t *packed = NULL;
    const void *p = rgba;
    if (pitch != t->w * 4) {                        /* (sokol takes rows packed) */
        packed = (uint8_t *)malloc((size_t)t->w * t->h * 4);
        if (!packed)
            return;
        for (int y = 0; y < t->h; y++)
            memcpy(packed + (size_t)y * t->w * 4, (const uint8_t *)rgba + (size_t)y * pitch, (size_t)t->w * 4);
        p = packed;
    }
    sg_image_data d;
    memset(&d, 0, sizeof d);
    d.mip_levels[0].ptr = p;
    d.mip_levels[0].size = (size_t)t->w * t->h * 4;
    sg_update_image(t->image, &d);
    free(packed);
}

void GpuGfx_DestroyTexture(GpuTex *t)
{
    if (!t)
        return;
    if (G.batchTex == t)
        batch_flush(), G.batchTex = NULL;
    for (int i = 0; i < G.ndrawn; i++)  /* (still to be drawn this frame: not any more) */
        if (G.drawn[i].tex == t)
            G.drawn[i].tex = NULL;
    for (int i = 0; i < G.nlate; i++)
        if (G.late[i].tex == t)
            G.late[i].tex = NULL;
    sg_destroy_view(t->view);
    sg_destroy_image(t->image);
    free(t);
}

void GpuGfx_TextureSize(const GpuTex *t, int *w, int *h)
{
    *w = t->w;
    *h = t->h;
}

void GpuPresent_EndPass(void)
{
    if (!G.inPass)
        return;
    batch_flush();
    crt_resolve();                      /* (nothing in the window's space this frame) */
    sg_end_pass();
    G.inPass = 0;
}

int32_t GpuPresent_ReadPixels(uint8_t *rgba, int w, int h)
{
    if (!G.up || w != G.outW || h != G.outH)
        return -1;
#if defined(GPU_NATIVE)
    /* the drawable copied out before its pass ends (and presents it); read once the frame is done */
    if (!G.inPass)
        return -1;
    batch_flush();
    crt_resolve();
    batch_flush();
    {
        const int reading = GpuNative_ReadBeforeEndPass(w, h);
        sg_end_pass();
        G.inPass = 0;
        sg_commit();
        s_committed = 1;
        if (!reading)
            return -1;
        GpuNative_ReadAfterCommit(rgba);
    }
#else
    GpuPresent_EndPass();
    SokolGl_ReadPixels(w, h, rgba);
#endif
    return 0;
}

void GpuPresent_End(void)
{
    if (!G.up)
        return;
    GpuPresent_EndPass();
#if defined(GPU_NATIVE)
    if (!s_committed)
        sg_commit();
    s_committed = 0;
    GpuNative_FrameEnd();               /* (Metal: sokol presented the drawable; D3D11: Present) */
#if !defined(SOKOL_D3D11)
    clock_presented();                  /* (Metal: the next drawable is waited for at the next frame's start; see there) */
#endif
#else
    sg_commit();
    SDL_GL_SwapWindow(G.window);
    clock_presented();
#endif
}

#else /* !SWOS_GPU */

int32_t GpuPresent_Compiled(void) { return 0; }
void    GpuPresent_ConfigureWindow(void) {}
uint32_t GpuPresent_WindowFlags(void) { return 0; }
int32_t GpuPresent_Init(SDL_Window *window, int vsync) { (void)window; (void)vsync; return -1; }
int32_t GpuPresent_OnCpuOnly(void) { return 0; }
void    GpuPresent_AllowOnCpu(int32_t allow) { (void)allow; }
void    GpuPresent_Shutdown(void) {}
int32_t GpuPresent_Active(void) { return 0; }
int32_t GpuPresent_PictureShaded(void) { return 0; }
int32_t GpuPresent_FinePast(void) { return 0; }
int32_t GpuPresent_Vsync(void) { return 0; }
double  GpuPresent_UntilRefresh(void) { return -1.0; }
int32_t GpuPresent_ClockNeedsVsync(void) { return 0; }
int32_t GpuPresent_Begin(const GpuFrame *f, const uint8_t clear[3]) { (void)f; (void)clear; return 0; }
void    GpuPresent_End(void) {}
void    GpuPresent_EndPass(void) {}
void    GpuPresent_SetShaderPreset(const char *path) { (void)path; }
void    GpuPresent_SetOptionPreset(const char *path, int32_t pixelFilter) { (void)path; (void)pixelFilter; }
int32_t GpuPresent_ModShader(void) { return 0; }
int32_t GpuPresent_ShaderLoading(void) { return 0; }
void    GpuPresent_OutputSize(int *w, int *h) { *w = *h = 0; }
void    GpuPresent_PictureRect(float *x, float *y, float *w, float *h) { *x = *y = *w = *h = 0; }
int32_t GpuPresent_ReadPixels(uint8_t *rgba, int w, int h) { (void)rgba; (void)w; (void)h; return -1; }
typedef struct GpuTex GpuTex;
struct GpuTex { int unused; };
void GpuGfx_SetState(GpuTex *tex, GfxBlend blend, GfxSpace space) { (void)tex; (void)blend; (void)space; }
void GpuGfx_Push(const GfxVertex *v, int n) { (void)v; (void)n; }
void GpuGfx_SpaceSize(GfxSpace space, int *w, int *h) { (void)space; *w = *h = 0; }
GpuTex *GpuGfx_CreateTexture(int w, int h, int linear) { (void)w; (void)h; (void)linear; return NULL; }
void GpuGfx_UpdateTexture(GpuTex *t, const void *rgba, int pitch) { (void)t; (void)rgba; (void)pitch; }
void GpuGfx_DestroyTexture(GpuTex *t) { (void)t; }
void GpuGfx_TextureSize(const GpuTex *t, int *w, int *h) { (void)t; *w = *h = 0; }

#endif /* SWOS_GPU */
#endif /* SWOS_SDL_BUILD */
