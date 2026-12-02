/*
 * ogxbox_present.c - the original Xbox's presenter (Makefile.ogxbox, branch
 * ogxbox, experimental): the finished frame to the TV through the NV2A.
 *
 * SDL's software renderer still draws everything -- the picture, the HUD, the
 * overlays -- but into a window the size of the game's own picture (336x272),
 * so it never scales. What SDL_RenderPresent would then do on nxdk (convert
 * the window into the 640x480 framebuffer on the CPU, a write of 1.2 MB a
 * frame to uncached memory, and no vsync) is done here instead: the window's
 * pixels go into a texture, and the GPU draws it over the whole screen,
 * filtered, swapping at the vertical blank (pbkit's triple buffering).
 *
 * Compiles to nothing on every other target.
 */
#ifdef SWOS_OGXBOX_BUILD

#undef WriteFile             /* (swos_platform.h renames the game's) */
#undef fopen
#undef freopen
#undef remove
#undef rename
#undef strtod
#undef strtof
#undef strtold
#undef fread
#include <windows.h>
#include <hal/video.h>
#include <pbkit/pbkit.h>
#include <xboxkrnl/xboxkrnl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define MASK(mask, val) (((val) << (ffs(mask) - 1)) & (mask))
#define OGX_MAXRAM 0x03FFAFFF

static int       s_on;
static uint8_t  *s_tex;                 /* contiguous, write-combined: the GPU reads it */
static int       s_texW, s_texH, s_texPitch;
static float    *s_verts;               /* 4 x (x, y, z, w, u, v) */
static int       s_smooth = 1;
static DWORD     s_mainThread;          /* (Ogx_PresentInit runs on it) */

/* For the watchdog (platform_ogxbox.c): where a present is, and how many have finished. */
volatile const char *g_ogxPresentStage = "none yet";
volatile LONG        g_ogxPresents;
int Ogx_GpuBusy(void) { return s_on ? pb_busy() : -1; }

/* Once a second, what the presents were ([ogxbox-present], at most 900 lines): how many
 * came from the main thread and how many from SDL's timer thread (platform_sdl.c's
 * stand-in render when the main thread has not drawn for 60 ms -- possibly a frame
 * half drawn), the longest gap between two, and the vertical blanks in that second. */
static struct { DWORD t0, last, vbl0; int main, worker, maxGap, lines; LONGLONG us[4]; } s_st;
enum { ST_FLUSH, ST_IDLE, ST_UPLOAD, ST_SWAP };       /* (where a present's time goes) */
static LONGLONG s_qpf;

static LONGLONG now_us(void)
{
    LARGE_INTEGER c;
    if (!s_qpf) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        s_qpf = f.QuadPart;
    }
    QueryPerformanceCounter(&c);
    return c.QuadPart * 1000000 / s_qpf;
}

/* SDL's drawing of the frame happens in SDL_RenderFlush (it batches until then):
 * platform_sdl.c's present times it and says so here. */
void Ogx_PresentNoteFlush(long us) { s_st.us[ST_FLUSH] += us; }

static void present_stats(void)
{
    const DWORD now = GetTickCount();
    if (s_st.t0 == 0) {
        s_st.t0 = s_st.last = now;
        s_st.vbl0 = pb_get_vbl_counter();
    }
    if (GetCurrentThreadId() == s_mainThread) s_st.main++;
    else                                       s_st.worker++;
    if ((int)(now - s_st.last) > s_st.maxGap) s_st.maxGap = (int)(now - s_st.last);
    s_st.last = now;
    if (now - s_st.t0 >= 1000) {
        const DWORD vbl = pb_get_vbl_counter();
        if (s_st.lines++ < 900)
            fprintf(stderr, "[ogxbox-present] %lu ms: %d main + %d timer-thread frames, longest gap %d ms, "
                            "%lu vblanks; ms in SDL drawing %ld, GPU idle wait %ld, upload %ld, swap wait %ld\n",
                    (unsigned long)(now - s_st.t0), s_st.main, s_st.worker,
                    s_st.maxGap, (unsigned long)(vbl - s_st.vbl0), (long)(s_st.us[ST_FLUSH] / 1000),
                    (long)(s_st.us[ST_IDLE] / 1000), (long)(s_st.us[ST_UPLOAD] / 1000),
                    (long)(s_st.us[ST_SWAP] / 1000));
        s_st.t0 = now;
        s_st.vbl0 = vbl;
        s_st.main = s_st.worker = s_st.maxGap = 0;
        memset(s_st.us, 0, sizeof s_st.us);
    }
}

int Ogx_PresentOn(void) { return s_on; }

void Ogx_PresentSmooth(int on) { s_smooth = on ? 1 : 0; }

static void load_shaders(void)
{
    static const uint32_t vs_program[] = {
#include "ogxbox_vs.inl"
    };
    uint32_t *p = pb_begin();
    p = pb_push1(p, NV097_SET_TRANSFORM_PROGRAM_START, 0);
    p = pb_push1(p, NV097_SET_TRANSFORM_EXECUTION_MODE,
                 MASK(NV097_SET_TRANSFORM_EXECUTION_MODE_MODE, NV097_SET_TRANSFORM_EXECUTION_MODE_MODE_PROGRAM)
                 | MASK(NV097_SET_TRANSFORM_EXECUTION_MODE_RANGE_MODE,
                        NV097_SET_TRANSFORM_EXECUTION_MODE_RANGE_MODE_PRIV));
    p = pb_push1(p, NV097_SET_TRANSFORM_PROGRAM_CXT_WRITE_EN, 0);
    pb_end(p);

    p = pb_begin();
    p = pb_push1(p, NV097_SET_TRANSFORM_PROGRAM_LOAD, 0);
    pb_end(p);
    for (unsigned i = 0; i < sizeof vs_program / 16; i++) {
        p = pb_begin();
        pb_push(p++, NV097_SET_TRANSFORM_PROGRAM, 4);
        memcpy(p, &vs_program[i * 4], 16);
        p += 4;
        pb_end(p);
    }

    p = pb_begin();
#include "ogxbox_ps.inl"
    pb_end(p);

    /* A flat picture: no depth test, no culling, no blending. */
    p = pb_begin();
    p = pb_push1(p, NV097_SET_DEPTH_TEST_ENABLE, 0);
    p = pb_push1(p, NV097_SET_CULL_FACE_ENABLE, 0);
    p = pb_push1(p, NV097_SET_BLEND_ENABLE, 0);
    {   /* (the whole depth range: the quad sits at z = 1) */
        const float zmin = 0.0f, zmax = 16777215.0f;
        uint32_t a, b;
        memcpy(&a, &zmin, 4);
        memcpy(&b, &zmax, 4);
        p = pb_push1(p, NV097_SET_CLIP_MIN, a);
        p = pb_push1(p, NV097_SET_CLIP_MAX, b);
    }
    pb_end(p);
}

int Ogx_PresentInit(void)
{
    int err = pb_init();
    if (err) {
        fprintf(stderr, "[ogxbox] pb_init failed (%d): the CPU presents\n", err);
        return 0;
    }
    pb_show_front_screen();
    s_verts = MmAllocateContiguousMemoryEx(4 * 6 * sizeof(float), 0, OGX_MAXRAM, 0,
                                           PAGE_READWRITE | PAGE_WRITECOMBINE);
    if (!s_verts) {
        fprintf(stderr, "[ogxbox] no memory for the presenter's vertices: the CPU presents\n");
        pb_kill();
        return 0;
    }
    load_shaders();
    s_on = 1;
    s_mainThread = GetCurrentThreadId();
    {
        const VIDEO_MODE vm = XVideoGetMode();
        fprintf(stderr, "[ogxbox] NV2A presenter on: %lux%lu at %d Hz, triple-buffered, vsync\n",
                (unsigned long)pb_back_buffer_width(), (unsigned long)pb_back_buffer_height(), vm.refresh);
    }
    return 1;
}

/* The texture, at least w x h (a pitch of whole 64 bytes, as the NV2A wants). */
static int ensure_texture(int w, int h)
{
    if (s_tex && w <= s_texW && h <= s_texH)
        return 1;
    if (s_tex)
        MmFreeContiguousMemory(s_tex);
    s_texPitch = (w * 4 + 63) & ~63;
    s_tex = MmAllocateContiguousMemoryEx((SIZE_T)s_texPitch * h, 0, OGX_MAXRAM, 0,
                                         PAGE_READWRITE | PAGE_WRITECOMBINE);
    if (!s_tex) {
        s_texW = s_texH = 0;
        return 0;
    }
    s_texW = w;
    s_texH = h;
    return 1;
}

static void set_attrib(unsigned index, unsigned size, unsigned stride, const void *data)
{
    uint32_t *p = pb_begin();
    p = pb_push1(p, NV097_SET_VERTEX_DATA_ARRAY_FORMAT + index * 4,
                 MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE, NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F)
                 | MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_SIZE, size)
                 | MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_STRIDE, stride));
    p = pb_push1(p, NV097_SET_VERTEX_DATA_ARRAY_OFFSET + index * 4, (uint32_t)data & 0x03ffffff);
    pb_end(p);
}

/* One frame: `pixels` (ARGB8888, which is the NV2A's A8R8G8B8 in memory) over the
 * whole screen. `aspect_w` / `aspect_h` is the picture's shape on a TV (4:3 for
 * the Amiga's 336x272); wider or narrower pictures are letterboxed. */
void Ogx_Present(const void *pixels, int w, int h, int pitch, int aspect_w, int aspect_h)
{
    if (!s_on || w <= 0 || h <= 0)
        return;
    present_stats();
    g_ogxPresentStage = GetCurrentThreadId() == s_mainThread ? "main: waiting for the GPU to go idle"
                                                             : "timer thread: waiting for the GPU to go idle";

    /* The GPU is done with the last frame (its texture and vertices) once idle. */
    LONGLONG t = now_us(), t1;
    while (pb_busy()) {
    }
    t1 = now_us(); s_st.us[ST_IDLE] += t1 - t; t = t1;
    g_ogxPresentStage = "uploading the picture";
    if (!ensure_texture(w, h))
        return;
    for (int y = 0; y < h; y++)
        memcpy(s_tex + (size_t)y * s_texPitch, (const uint8_t *)pixels + (size_t)y * pitch, (size_t)w * 4);

    t1 = now_us(); s_st.us[ST_UPLOAD] += t1 - t; t = t1;
    const float sw = (float)pb_back_buffer_width(), sh = (float)pb_back_buffer_height();
    float dw = sw, dh = sh;
    if (aspect_w > 0 && aspect_h > 0) {
        if (sw * aspect_h > sh * aspect_w)
            dw = sh * aspect_w / aspect_h;      /* narrower than the screen: bars left and right */
        else
            dh = sw * aspect_h / aspect_w;      /* wider: bars above and below */
    }
    const float x0 = (sw - dw) * 0.5f, y0 = (sh - dh) * 0.5f, x1 = x0 + dw, y1 = y0 + dh;
    const float v[4][6] = {                     /* a strip: top left, top right, bottom left, bottom right */
        { x0, y0, 1, 1, 0,        0        },
        { x1, y0, 1, 1, (float)w, 0        },
        { x0, y1, 1, 1, 0,        (float)h },
        { x1, y1, 1, 1, (float)w, (float)h },
    };
    memcpy(s_verts, v, sizeof v);

    g_ogxPresentStage = "pushing the draw";
    pb_reset();
    pb_target_back_buffer();
    if (dw < sw || dh < sh)
        pb_fill(0, 0, (int)sw, (int)sh, 0xff000000);

    uint32_t *p = pb_begin();
    /* stage 0: the picture -- linear A8R8G8B8 (0x12), 2D, one level, from DMA A */
    p = pb_push2(p, NV20_TCL_PRIMITIVE_3D_TX_OFFSET(0), (uint32_t)s_tex & 0x03ffffff, 0x0001122a);
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_NPOT_PITCH(0), (uint32_t)s_texPitch << 16);
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_NPOT_SIZE(0), ((uint32_t)w << 16) | (uint32_t)h);
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_WRAP(0), 0x00030303);         /* clamp */
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_ENABLE(0), 0x4003ffc0);
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_FILTER(0), s_smooth ? 0x02022000 : 0x01012000);
    for (int s = 1; s < 4; s++)
        p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_ENABLE(s), 0x0003ffc0);
    pb_end(p);

    p = pb_begin();
    pb_push(p++, NV097_SET_VERTEX_DATA_ARRAY_FORMAT, 16);   /* every attribute off ... */
    for (int i = 0; i < 16; i++)
        *(p++) = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F;
    pb_end(p);
    set_attrib(0, 4, 6 * sizeof(float), &s_verts[0]);       /* ... but the position */
    set_attrib(9, 2, 6 * sizeof(float), &s_verts[4]);       /* and the texel (TEX0 = v9) */

    p = pb_begin();
    p = pb_push1(p, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_TRIANGLE_STRIP);
    p = pb_push1(p, 0x40000000 | NV097_DRAW_ARRAYS,
                 MASK(NV097_DRAW_ARRAYS_COUNT, 3) | MASK(NV097_DRAW_ARRAYS_START_INDEX, 0));
    p = pb_push1(p, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_END);
    pb_end(p);

    /* Queue the swap for the next vertical blank; with all three buffers waiting, wait. */
    g_ogxPresentStage = "waiting for a free back buffer (pb_finished)";
    while (pb_finished()) {
    }
    s_st.us[ST_SWAP] += now_us() - t;
    g_ogxPresentStage = "between presents";
    InterlockedIncrement(&g_ogxPresents);
}

#endif /* SWOS_OGXBOX_BUILD */
