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
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define MASK(mask, val) (((val) << (ffs(mask) - 1)) & (mask))
#define OGX_MAXRAM 0x03FFAFFF

static int       s_on;
/* The picture's textures: contiguous, write-combined (the GPU reads them). FOUR in turn,
 * so the CPU never waits for the GPU: pbkit keeps at most three frames not yet shown, so
 * the one four frames back has been drawn. (Waiting for the GPU to go idle before each
 * upload cost 3 ms a frame: a tester's log, 2026-12-02.) */
/* All four at the largest picture (672x272), allocated once. The game draws straight into
 * them (platform_sdl.c, Ogx_NextTexture): the frame is never copied on its way to the GPU. */
#define TEX_RING 4
static int       s_texCount = TEX_RING;    /* (two when double-buffered: config_frame_buffers) */
#define TEX_W    672                    /* (PITCH_VIEW_MAX_WIDTH) */
#define TEX_H    272                    /* (PLATFORM_SCREEN_H) */
static uint8_t  *s_texRing[TEX_RING];
/* The GPU frame (pbkit's count, pb_ogx_frames_queued) that last read each ring texture and its HUD
 * layer: written again only once the GPU has finished that frame (Ogx_NextTexture). With the
 * refresh thread the game's frames are not one a present -- at 70 a second against the TV's 60
 * the texture four frames back could still be read: the HUD layer cleared and rewritten under the
 * GPU showed its two triangles from different contents, a diagonal flicker (a tester, DOS style,
 * the QUIT THE MATCH panel and the scoreboard, 2026-12-04). */
static volatile DWORD s_ringUse[TEX_RING];
extern DWORD pb_ogx_frames_queued(void), pb_ogx_frames_done(void);
static uint8_t  *s_tex;                 /* (this frame's) */
static int       s_texNext;
static const int s_texPitch = TEX_W * 4;     /* (2688: whole 64 bytes, as the NV2A wants) */
static int       s_vertsChanged;        /* (layout rewrote them: Ogx_Present breaks the GPU's vertex cache) */
static float    *s_verts;               /* 4 x (x, y, z, w, u, v) */
static int       s_smooth = 1;
static int       s_haveExtra;           /* pb_extra_buffers(1) was given (Ogx_PresentInit) */
static DWORD     s_mainThread;          /* (Ogx_PresentInit runs on it) */

/* Smooth motion (platform_sdl.c, an experiment ported from vsync-experiment): the finished
 * picture moved by `s_shiftX/Y` of its pixels (the camera's way since the frame was drawn, at
 * this refresh), the HUD on a layer of its own that stays -- the same layout as a frame in its
 * ring texture, A8R8G8B8, alpha 0 where there is none -- drawn over it with the alpha test. The
 * quads are written for every present, into a few slots in turn (the GPU may still read the last
 * ones). Single-quad layouts only (Ogx_ShiftPossible). */
static int       s_shiftOn, s_hudOn;
static float     s_shiftX, s_shiftY;
static uint8_t  *s_hudTex;              /* one a ring texture (the GPU may still read the last one);
                                         * allocated on first use: Ogx_HudTarget */
static float    *s_dyn;                 /* 8 slots x 2 quads x 4 x (x, y, z, w, u, v) */
static int       s_dynSlot;

/* For the watchdog (platform_ogxbox.c): where a present is, and how many have finished. */
volatile const char *g_ogxPresentStage = "none yet";
volatile LONG        g_ogxPresents;
int Ogx_GpuBusy(void) { return s_on ? pb_busy() : -1; }

/* A hang's report (the watchdog, from its own thread, without a lock: a snapshot only): the GPU's
 * push buffer, pbkit's flip queue and which frame buffer the TV and the next draw are on. */
int Ogx_HangState(char *buf, int size)
{
    extern void pb_ogx_queue_state(int *nxt, int *nxt_vbl, int ready[3], DWORD *scanout, DWORD *get, DWORD *put);
    int nxt = 0, nvbl = 0, rdy[3] = {0, 0, 0};
    DWORD scan = 0, get = 0, put = 0;
    if (!s_on)
        return snprintf(buf, (size_t)size, "presenter off");
    pb_ogx_queue_state(&nxt, &nvbl, rdy, &scan, &get, &put);
    return snprintf(buf, (size_t)size,
                    "GPU busy %d (get %08lx put %08lx); flip queue: next %d, next at a blank %d, ready %d%d%d; "
                    "the TV on %08lx, the draw into %08lx; blank %lu",
                    pb_busy(), (unsigned long)get, (unsigned long)(put & 0x0FFFFFFF), nxt, nvbl, rdy[0], rdy[1], rdy[2],
                    (unsigned long)scan, (unsigned long)((DWORD)pb_back_buffer() & 0x03FFFFFF),
                    (unsigned long)pb_get_vbl_counter());
}

/* Once a second, what the presents were ([ogxbox-present], at most 900 lines): how many
 * came from the main thread and how many from SDL's timer thread (platform_sdl.c's
 * stand-in render when the main thread has not drawn for 60 ms -- possibly a frame
 * half drawn), the longest gap between two, and the vertical blanks in that second. */
static struct { DWORD t0, last, vbl0; int main, worker, maxGap, lines, onScreen, ringWaits; LONGLONG us[4]; } s_st;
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

static unsigned long free_kb(void)
{
    MM_STATISTICS ms;
    ms.Length = sizeof ms;
    ms.AvailablePages = 0;
    MmQueryStatistics(&ms);
    return (unsigned long)ms.AvailablePages * 4;
}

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
        extern void AudioSDL_Stats(uint32_t *queued, uint32_t *pushed);
        static uint32_t pushedBefore;
        uint32_t aq = 0, ap = 0;
        AudioSDL_Stats(&aq, &ap);
        if (s_st.lines++ < 900)
            fprintf(stderr, "[ogxbox-present] %lu ms: %d main + %d timer-thread frames, longest gap %d ms, "
                            "%lu vblanks; ms in SDL drawing %ld, upload %ld, swap wait %ld; "
                            "%d times the back buffer was on screen (%ld ms waited); %d waits for a ring texture; "
                            "sound %lu bytes taken, %lu waiting; %lu KB free\n",
                    (unsigned long)(now - s_st.t0), s_st.main, s_st.worker,
                    s_st.maxGap, (unsigned long)(vbl - s_st.vbl0), (long)(s_st.us[ST_FLUSH] / 1000), (long)(s_st.us[ST_UPLOAD] / 1000),
                    (long)(s_st.us[ST_SWAP] / 1000), s_st.onScreen, (long)(s_st.us[ST_IDLE] / 1000), s_st.ringWaits,
                    (unsigned long)(ap - pushedBefore), (unsigned long)aq, free_kb());
        pushedBefore = ap;
        s_st.t0 = now;
        s_st.vbl0 = vbl;
        s_st.main = s_st.worker = s_st.maxGap = s_st.onScreen = s_st.ringWaits = 0;
        memset(s_st.us, 0, sizeof s_st.us);
    }
}

int Ogx_PresentOn(void) { return s_on; }
/* The TV's refreshes since the start (pbkit's VBlank interrupt counts them). */
unsigned long Ogx_VblankCount(void) { return s_on ? (unsigned long)pb_get_vbl_counter() : 0; }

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

/* The vertices: room for one quad per row and per column of the screen (sharp's two passes). */
static int s_vertCap;
static int s_fbForPbkit;                /* (nxdk's framebuffer is pbkit's frame buffer #0: above 640x480) */
static int s_frameBuffers = 3;

/* (third_party/pbkit_ogxbox) */
extern void pb_ogx_config(int frame_buffers, int depth, void *outside_front);

/* pbkit's frame buffers for this mode. 640x480 as nxdk's pbkit has them: three, tiled, with a
 * depth buffer (and sharp's extra buffer), 6 MB. Above: two, untiled, no depth buffer (the
 * presenter draws one flat quad), the first of them nxdk's own framebuffer, which would sit
 * unused -- 1080i: 16.6 MB instead of 44 (1920 x 4 bytes is no tile pitch either); 720p:
 * 7.4 MB instead of 18.4, which a start with all the mods on did not have (a tester's log,
 * 2026-12-02: 0 KB free, a black screen). Double buffering is enough: Ogx_Present waits for
 * the buffer on screen anyway. */
static void config_frame_buffers(void)
{
    const VIDEO_MODE vm = XVideoGetMode();
    s_fbForPbkit   = vm.width > 640;
    s_frameBuffers = s_fbForPbkit ? 2 : 3;
    /* Double-buffered, two textures are enough: a frame's present waits until the frame
     * before it is on the screen -- drawn -- so the texture the CPU fills next (that one's
     * texture before it) is no longer read. Triple-buffered, frames can queue: four. */
    s_texCount     = s_frameBuffers == 2 ? 2 : TEX_RING;
    pb_ogx_config(s_frameBuffers, !s_fbForPbkit, s_fbForPbkit ? XVideoGetFB() : NULL);
}

/* The presenter's state and the push buffer: the game's present, and smooth motion's thread
 * showing the last frame again (Ogx_PresentAgainAt) while the game makes the next. */
static RTL_CRITICAL_SECTION s_gpuLock;
static volatile LONG        s_presentSerial;   /* (one more per game frame presented) */

int Ogx_PresentInit(void)
{
    /* The extra buffer is sharp's first pass's (a picture not a whole number of times the
     * screen). At 640x480 only: at 720p it would cost 3.6 MB the game does not have (the
     * 240-line picture is a whole 3x there; anything else is drawn smooth). */
    s_haveExtra = XVideoGetMode().width <= 640;
    if (s_haveExtra)
        pb_extra_buffers(1);
    config_frame_buffers();
    int err = pb_init();
    if (err && XVideoGetMode().width > 640) {
        extern int Ogx_VideoFallback480(void);
        fprintf(stderr, "[ogxbox] pb_init failed (%d) at %dx%d\n", err, XVideoGetMode().width, XVideoGetMode().height);
        if (Ogx_VideoFallback480()) {
            s_haveExtra = 1;
            pb_extra_buffers(1);
            config_frame_buffers();
            err = pb_init();
        }
    }
    if (err) {
        fprintf(stderr, "[ogxbox] pb_init failed (%d): the CPU presents\n", err);
        return 0;
    }
    pb_show_front_screen();
    /* (one quad, but for sharp's two passes, which need the extra buffer: a quad per row and
     *  column. At 1080i that was 288 KB for nothing.) */
    s_vertCap = s_haveExtra ? ((int)pb_back_buffer_width() + (int)pb_back_buffer_height() + 2) * 4 : 4;
    s_verts = MmAllocateContiguousMemoryEx((SIZE_T)s_vertCap * 6 * sizeof(float), 0, OGX_MAXRAM, 0,
                                           PAGE_READWRITE | PAGE_WRITECOMBINE);
    if (!s_verts) {
        fprintf(stderr, "[ogxbox] no memory for the presenter's vertices: the CPU presents\n");
        pb_kill();
        return 0;
    }
    if (!alloc_ring()) {
        fprintf(stderr, "[ogxbox] no memory for the picture's textures: the CPU presents\n");
        pb_kill();
        return 0;
    }
    load_shaders();
    s_on = 1;
    s_mainThread = GetCurrentThreadId();
    RtlInitializeCriticalSection(&s_gpuLock);
    {
        const VIDEO_MODE vm = XVideoGetMode();
        MM_STATISTICS ms;
        ms.Length = sizeof ms;
        ms.AvailablePages = 0;
        MmQueryStatistics(&ms);
        fprintf(stderr, "[ogxbox] NV2A presenter on: %lux%lu at %d Hz, %s-buffered%s, vsync; %lu KB free\n",
                (unsigned long)pb_back_buffer_width(), (unsigned long)pb_back_buffer_height(), vm.refresh,
                s_frameBuffers == 2 ? "double" : "triple", s_fbForPbkit ? " (no depth buffer)" : "",
                (unsigned long)ms.AvailablePages * 4);
    }
    return 1;
}

/* The ring. In the memory nxdk's XVideoSetMode set aside for a framebuffer when it is big
 * enough (1280x720: 3.6 MB, contiguous and write-combined, and never shown -- pbkit has its
 * own): that is 2.9 MB the game keeps. Otherwise allocated. */
static int alloc_ring(void)
{
    const VIDEO_MODE vm = XVideoGetMode();
    const size_t one = (size_t)s_texPitch * TEX_H;
    uint8_t *fb = s_fbForPbkit ? NULL : XVideoGetFB();
    const int inFb = fb && (size_t)vm.width * vm.height * (vm.bpp / 8) >= (size_t)s_texCount * one;
    for (int i = 0; i < s_texCount; i++) {
        s_texRing[i] = inFb ? fb + i * one
                            : MmAllocateContiguousMemoryEx(one, 0, OGX_MAXRAM, 0, PAGE_READWRITE | PAGE_WRITECOMBINE);
        if (!s_texRing[i])
            return 0;
        memset(s_texRing[i], 0, one);
    }
    fprintf(stderr, "[ogxbox] the picture's %d textures: %s\n", s_texCount, inFb ? "in nxdk's unused framebuffer" : "allocated");
    return 1;
}

/* The ring texture `p` lies in, or -1. */
static int ring_of(const void *p)
{
    for (int i = 0; i < s_texCount; i++)
        if ((const uint8_t *)p >= s_texRing[i] && (const uint8_t *)p < s_texRing[i] + (size_t)s_texPitch * TEX_H)
            return i;
    return -1;
}

/* The next texture to draw a frame into (platform_sdl.c): TEX_W x TEX_H, `*pitch` bytes a row.
 * The one four frames back -- drawn by now (pbkit holds three; Ogx_Present waits for the
 * buffer on screen). */
void *Ogx_NextTexture(int *pitch)
{
    if (!s_on)
        return NULL;
    uint8_t *t = s_texRing[s_texNext];
    {   /* (not while the GPU may still read it: see s_ringUse) */
        const DWORD use = s_ringUse[s_texNext];
        if ((LONG)(pb_ogx_frames_done() - use) < 0) {
            const LONGLONG t0 = now_us();
            while ((LONG)(pb_ogx_frames_done() - use) < 0) {
                if (now_us() - t0 > 200000) {           /* (never for good: said, and on) */
                    static int told;
                    if (told++ < 5)
                        fprintf(stderr, "[ogxbox] ring texture %d: the GPU's frame %lu not finished after 200 ms "
                                        "(done %lu)\n", s_texNext, (unsigned long)use,
                                (unsigned long)pb_ogx_frames_done());
                    break;
                }
                NtYieldExecution();
            }
            s_st.ringWaits++;
        }
    }
    s_texNext = (s_texNext + 1) % s_texCount;
    *pitch = s_texPitch;
    return t;
}

/* ---- Smooth motion's figures: an atlas of cells (platform_sdl.c), two textures -- the frame on the
 * TV's (shown again by the thread) and the next frame's. A figure a quad, in the game's order,
 * over the picture and under the HUD; x, y: its top left in the frame's pixels, unshifted. */
enum { OGX_ATLAS_H = 256, OGX_FIGS = 128 };
typedef struct { int16_t cx, cy, w, h; float x, y; } OgxFig;
static uint8_t *s_atlasTex[2];
static int      s_figAtlas = -1, s_figCount;
static OgxFig   s_figs[OGX_FIGS];
enum { DYN_VERTS = 8 + 4 * OGX_FIGS };  /* a slot of s_dyn: the picture, the HUD, the figures */

/* Smooth motion's layers are an extra: taken only while what they leave is enough for the
 * rest of the game -- an online match had 3.6 MB at the kick-off, these took 2.8 and GGPO's
 * next datagram found 40 KB (2026-12-05). Without them the picture just steps. */
enum { SMOOTH_RESERVE_KB = 2048 };
static int s_smoothNoRoom;
int Ogx_SmoothNoRoom(void) { return s_smoothNoRoom; }      /* (the mark is yellow then: platform_sdl.c) */
static int smooth_fits(size_t bytes, const char *what)
{
    const unsigned long freeKb = free_kb(), needKb = (unsigned long)(bytes / 1024);
    static const char *s_said;          /* (asked every frame: said once a kind) */
    s_smoothNoRoom = freeKb < needKb + SMOOTH_RESERVE_KB;
    if (!s_smoothNoRoom)
        return 1;
    if (s_said == what)
        return 0;
    s_said = what;
    fprintf(stderr, "[ogxbox] smooth motion: no room for %s (%lu KB of %lu free; %d kept for the game)\n",
            what, needKb, freeKb, SMOOTH_RESERVE_KB);
    return 0;
}

/* Smooth motion's: where a frame drawn at `fb` (in a ring texture) has its HUD layer -- the same
 * place in the HUD's texture -- or NULL (no memory, or not a ring texture's frame). */
uint32_t *Ogx_HudTarget(const void *fb)
{
    const int r = ring_of(fb);
    if (!s_on || r < 0)
        return NULL;
    if (!s_hudTex) {
        const size_t one = (size_t)s_texPitch * TEX_H * (size_t)s_texCount;
        if (!smooth_fits(one, "the HUD's layer"))
            return NULL;
        s_hudTex = MmAllocateContiguousMemoryEx(one, 0, OGX_MAXRAM, 0, PAGE_READWRITE | PAGE_WRITECOMBINE);
        s_dyn = MmAllocateContiguousMemoryEx(8 * DYN_VERTS * 6 * sizeof(float), 0, OGX_MAXRAM, 0,
                                             PAGE_READWRITE | PAGE_WRITECOMBINE);
        if (!s_hudTex || !s_dyn) {
            fprintf(stderr, "[ogxbox] smooth motion: no memory for the HUD's layer\n");
            if (s_hudTex) MmFreeContiguousMemory(s_hudTex);
            if (s_dyn) MmFreeContiguousMemory(s_dyn);
            s_hudTex = NULL;
            s_dyn = NULL;
            return NULL;
        }
        memset(s_hudTex, 0, one);
        fprintf(stderr, "[ogxbox] smooth motion: the HUD's layer, %u KB\n", (unsigned)(one / 1024));
    }
    return (uint32_t *)(s_hudTex + (size_t)r * s_texPitch * TEX_H + ((const uint8_t *)fb - s_texRing[r]));
}

/* Atlas texture `i` (0, 1) to write, `*pitchPx` pixels a row, OGX_ATLAS_H rows; NULL: no memory. */
uint32_t *Ogx_AtlasTarget(int i, int *pitchPx)
{
    if (!s_on || i < 0 || i > 1)
        return NULL;
    if (!s_atlasTex[0]) {
        const size_t one = (size_t)s_texPitch * OGX_ATLAS_H;
        if (!smooth_fits(one * 2, "the figures' atlas"))
            return NULL;
        uint8_t *m = MmAllocateContiguousMemoryEx(one * 2, 0, OGX_MAXRAM, 0, PAGE_READWRITE | PAGE_WRITECOMBINE);
        if (!m) {
            fprintf(stderr, "[ogxbox] smooth motion: no memory for the figures' atlas\n");
            return NULL;
        }
        memset(m, 0, one * 2);
        s_atlasTex[0] = m;
        s_atlasTex[1] = m + one;
        fprintf(stderr, "[ogxbox] smooth motion: the figures' atlas, %u KB\n", (unsigned)(one * 2 / 1024));
    }
    *pitchPx = s_texPitch / 4;
    return (uint32_t *)s_atlasTex[i];
}

/* The figures of the game's next present: atlas `atlas` (-1: none), `n` of them. */
void Ogx_PresentFigures(int atlas, int n, const void *figs)
{
    if (!s_on)
        return;
    if (n > OGX_FIGS) n = OGX_FIGS;
    RtlEnterCriticalSection(&s_gpuLock);
    s_figAtlas = atlas >= 0 && atlas < 2 && s_atlasTex[0] && n > 0 ? atlas : -1;
    s_figCount = s_figAtlas >= 0 ? n : 0;
    if (s_figCount)
        memcpy(s_figs, figs, (size_t)s_figCount * sizeof(OgxFig));
    RtlLeaveCriticalSection(&s_gpuLock);
}

/* The HUD's box in the layer of the frame at `fb`, in its pixels (x1 <= x0: none): only it is
 * drawn over the picture, in texels of the ring texture. */
static struct { int u0, v0, u1, v1; } s_hudRect[4];
/* Where the frame drawn in ring texture r has its top left, in texels: the picture shown may be a
 * part of it (the middle 240 lines and the view's width: Ogx_View240*), its figures and pins are
 * in the frame's pixels. */
static struct { int x, y; } s_fbOrg[4];

void Ogx_PresentHudRect(const void *fb, int x0, int y0, int x1, int y1)
{
    const int r = ring_of(fb);
    if (r < 0 || r >= 4)
        return;
    const size_t off = (size_t)((const uint8_t *)fb - s_texRing[r]);
    const int bx = (int)(off % (size_t)s_texPitch) / 4, by = (int)(off / (size_t)s_texPitch);
    RtlEnterCriticalSection(&s_gpuLock);
    s_fbOrg[r].x = bx; s_fbOrg[r].y = by;
    s_hudRect[r].u0 = bx + x0; s_hudRect[r].v0 = by + y0;
    s_hudRect[r].u1 = bx + x1; s_hudRect[r].v1 = by + y1;
    RtlLeaveCriticalSection(&s_gpuLock);
}

/* The frame buffer on the TV just now (pbkit's VBlank handler writes it). */
unsigned long Ogx_Scanout(void) { return *(volatile DWORD *)(0xFD000000 + 0x00600800) & 0x03FFFFFF; }

/* Which of the ring's textures a frame at `fb` is in (-1: none). */
int Ogx_RingIndex(const void *fb) { return s_on ? ring_of(fb) : -1; }

/* This frame's HUD is on its layer (1) or in the picture (0); the picture's shift. */
void Ogx_PresentHud(int on) { s_hudOn = on && s_hudTex && s_dyn; }
void Ogx_PresentShift(int on, float sx, float sy)
{
    if (s_on) RtlEnterCriticalSection(&s_gpuLock);
    s_shiftOn = on;
    s_shiftX = sx;
    s_shiftY = sy;
    if (s_on) RtlLeaveCriticalSection(&s_gpuLock);
}

unsigned long Ogx_VblCounter(void) { return (unsigned long)pb_get_vbl_counter(); }

/* The rest of this time slice to the other threads (a wait on the VBlank counter: a Sleep(1)
 * wakes too late to time the blank by). */
void Ogx_Yield(void) { NtYieldExecution(); }

/* For smooth motion's thread: the next vertical blank (pbkit's event, pulsed by its handler),
 * a priority above the game's, a sleep of whole milliseconds (the kernel's clock tick). */
void Ogx_WaitVbl(void)
{
    if (s_on)
        pb_wait_for_vbl();
    else
        Sleep(1000);        /* (Ogx_PresentStop: there are no blanks any more, and no wait for one) */
}

/* Before the box reboots: no thread draws again, then the GPU is let go of, here. Left to the
 * reboot itself (pbkit's shutdown notification) that happened under the timer's stand-in frames,
 * which begin as the game's own end, and smooth motion's thread went on waiting for a blank on an
 * event that was closed, at the highest priority and so without a pause: a black screen for good. */
void Ogx_PresentStop(void)
{
    if (!s_on)
        return;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    RtlEnterCriticalSection(&s_gpuLock);        /* (kept: who waits for it waits for the reboot) */
    s_on = 0;
    pb_kill();
}
void Ogx_ThreadHigh(void) { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); }
void Ogx_SleepMs(int ms) { if (ms > 0) Sleep((DWORD)ms); }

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

/* Texture stage 0: linear A8R8G8B8 (0x12), 2D, one level, from DMA A; the others off. */
static void set_texture(const void *addr, int w, int h, int pitch, int linear)
{
    uint32_t *p = pb_begin();
    p = pb_push2(p, NV20_TCL_PRIMITIVE_3D_TX_OFFSET(0), (uint32_t)addr & 0x03ffffff, 0x0001122a);
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_NPOT_PITCH(0), (uint32_t)pitch << 16);
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_NPOT_SIZE(0), ((uint32_t)w << 16) | (uint32_t)h);
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_WRAP(0), 0x00030303);         /* clamp */
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_ENABLE(0), 0x4003ffc0);
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_FILTER(0), linear ? 0x02022000 : 0x01012000);
    for (int s = 1; s < 4; s++)
        p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_ENABLE(s), 0x0003ffc0);
    pb_end(p);
}

/* Quads (4 vertices each) from s_verts[first], in batches the draw command takes (256). */
static void draw_quads(int first, int count)
{
    while (count > 0) {
        const int n = count > 256 ? 256 : count;
        uint32_t *p = pb_begin();
        p = pb_push1(p, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_QUADS);
        p = pb_push1(p, 0x40000000 | NV097_DRAW_ARRAYS,
                     MASK(NV097_DRAW_ARRAYS_COUNT, n - 1) | MASK(NV097_DRAW_ARRAYS_START_INDEX, first));
        p = pb_push1(p, NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_END);
        pb_end(p);
        first += n;
        count -= n;
    }
}

static float *put_quad(float *v, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1);

/* A quad cut to the window (wx0, wy0)-(wx1, wy1), its texels with it; nothing left: an empty one. */
static float *put_quad_in(float *v, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                          float wx0, float wy0, float wx1, float wy1)
{
    const float du = x1 > x0 ? (u1 - u0) / (x1 - x0) : 0.0f, dv = y1 > y0 ? (v1 - v0) / (y1 - y0) : 0.0f;
    if (x0 < wx0) { u0 += (wx0 - x0) * du; x0 = wx0; }
    if (x1 > wx1) { u1 -= (x1 - wx1) * du; x1 = wx1; }
    if (y0 < wy0) { v0 += (wy0 - y0) * dv; y0 = wy0; }
    if (y1 > wy1) { v1 -= (y1 - wy1) * dv; y1 = wy1; }
    if (x1 <= x0 || y1 <= y0)
        x1 = x0, y1 = y0;
    return put_quad(v, x0, y0, x1, y1, u0, v0, u1, v1);
}

static float *put_quad(float *v, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1)
{
    const float q[4][6] = {                     /* top left, top right, bottom right, bottom left */
        { x0, y0, 1, 1, u0, v0 }, { x1, y0, 1, 1, u1, v0 },
        { x1, y1, 1, 1, u1, v1 }, { x0, y1, 1, 1, u0, v1 },
    };
    memcpy(v, q, sizeof q);
    return v + 24;
}

/* SHARP at a scale that is not a whole number (480 rows from 272): each source pixel stays
 * one solid block, and only the screen pixel a block's edge falls in is a blend of the two
 * -- "sharp bilinear". Where an output pixel centred at source position c samples, with the
 * texture filtered linearly: the blend is squeezed into 1/scale of the texel. */
static float sharp_coord(float c, float scale, int size)
{
    const float f = c - 0.5f;
    const float i = floorf(f);
    float t = (f - i - 0.5f) * scale + 0.5f;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float r = i + 0.5f + t;
    if (r < 0.5f) r = 0.5f;
    if (r > size - 0.5f) r = size - 0.5f;
    return r;
}

/* The layout, worked out again only when something in it changes. */
static struct { int tx, ty, w, h, aw, ah, smooth, sw, sh, rx, ry, rw, rh; int x0, y0, dw, dh, mode, n1, n2; } s_lay;
enum { LAY_SINGLE_LINEAR, LAY_SINGLE_NEAREST, LAY_SHARP_TWO_PASS };

/* The picture is the w x h at (tx, ty) of its texture. */
static void layout(int tx, int ty, int w, int h, int aspect_w, int aspect_h)
{
    const int sw = (int)pb_back_buffer_width(), sh = (int)pb_back_buffer_height();
    /* (the room: what the TV shows of the back buffer, [video] xbox_screen_<mode>) */
    extern void Ogx_ScreenArea(int sw, int sh, int *x, int *y, int *w, int *h);
    int rx, ry, rw, rh;
    Ogx_ScreenArea(sw, sh, &rx, &ry, &rw, &rh);
    if (s_lay.tx == tx && s_lay.ty == ty && s_lay.w == w && s_lay.h == h && s_lay.aw == aspect_w &&
        s_lay.ah == aspect_h && s_lay.smooth == s_smooth && s_lay.sw == sw && s_lay.sh == sh &&
        s_lay.rx == rx && s_lay.ry == ry && s_lay.rw == rw && s_lay.rh == rh)
        return;
    s_lay.tx = tx; s_lay.ty = ty;
    s_lay.w = w; s_lay.h = h; s_lay.aw = aspect_w; s_lay.ah = aspect_h;
    s_lay.smooth = s_smooth; s_lay.sw = sw; s_lay.sh = sh;
    s_lay.rx = rx; s_lay.ry = ry; s_lay.rw = rw; s_lay.rh = rh;
    while (pb_busy()) {                 /* (the vertices below may still be read) */
    }

    /* The display's shape (4:3, 16:9) over sw x sh: its pixels are not square in a 720 wide
     * mode. The picture, aspect_w:aspect_h on the TV, as big as fits. */
    extern void Ogx_DisplayAspect(int *w, int *h);
    int daW = 4, daH = 3;
    Ogx_DisplayAspect(&daW, &daH);
    float dw = (float)aspect_w / aspect_h * sw * daH / daW * rh / sh, dh = (float)rh;
    if (dw > rw) {
        dh = dh * rw / dw;
        dw = (float)rw;
    }
    if (!s_smooth) {                    /* SHARP: a whole number of rows a pixel when it nearly fills */
        const int k = (int)(dh / h);
        if (k >= 1 && k * h >= 0.9f * dh) {
            dw = dw * (k * h) / dh;
            dh = (float)(k * h);
        }
    }
    s_lay.dw = (int)(dw + 0.5f);
    s_lay.dh = (int)(dh + 0.5f);
    if (s_lay.dw > rw) s_lay.dw = rw;
    if (s_lay.dh > rh) s_lay.dh = rh;
    {   /* (moved by SCREEN POSITION, a TV pixel a step, and kept in the room) */
        extern void Ogx_ScreenShift(int *x, int *y);
        int mx, my;
        Ogx_ScreenShift(&mx, &my);
        s_lay.x0 = (sw - s_lay.dw) / 2 + mx;
        s_lay.y0 = (sh - s_lay.dh) / 2 + my;
        if (s_lay.x0 > rx + rw - s_lay.dw) s_lay.x0 = rx + rw - s_lay.dw;
        if (s_lay.x0 < rx) s_lay.x0 = rx;
        if (s_lay.y0 > ry + rh - s_lay.dh) s_lay.y0 = ry + rh - s_lay.dh;
        if (s_lay.y0 < ry) s_lay.y0 = ry;
    }

    float *v = s_verts;
    if (s_smooth || (!s_haveExtra && !(s_lay.dw % w == 0 && s_lay.dh % h == 0))) {
        s_lay.mode = LAY_SINGLE_LINEAR;
    } else if (s_lay.dw % w == 0 && s_lay.dh % h == 0) {
        s_lay.mode = LAY_SINGLE_NEAREST;
    } else {
        s_lay.mode = LAY_SHARP_TWO_PASS;
        /* pass 1, into the extra buffer: the rows (w wide, as they are; dh of them) */
        const float sy = (float)s_lay.dh / h, sx = (float)s_lay.dw / w;
        for (int j = 0; j < s_lay.dh; j++) {
            const float c = sharp_coord((j + 0.5f) * h / s_lay.dh, sy, h);
            v = put_quad(v, 0, (float)j, (float)w, (float)(j + 1), (float)tx, ty + c, (float)(tx + w), ty + c);
        }
        s_lay.n1 = s_lay.dh * 4;
        /* pass 2, onto the screen: the columns, from the rows pass 1 made */
        for (int k = 0; k < s_lay.dw; k++) {
            const float c = sharp_coord((k + 0.5f) * w / s_lay.dw, sx, w);
            const float x = (float)(s_lay.x0 + k);
            v = put_quad(v, x, (float)s_lay.y0, x + 1, (float)(s_lay.y0 + s_lay.dh), c, 0, c, (float)s_lay.dh);
        }
        s_lay.n2 = s_lay.dw * 4;
    }
    if (s_lay.mode != LAY_SHARP_TWO_PASS) {
        put_quad(v, (float)s_lay.x0, (float)s_lay.y0, (float)(s_lay.x0 + s_lay.dw), (float)(s_lay.y0 + s_lay.dh),
                 (float)tx, (float)ty, (float)(tx + w), (float)(ty + h));
        s_lay.n1 = 4;
        s_lay.n2 = 0;
    }
    s_vertsChanged = 1;
    static const char *const kMode[] = { "smooth (bilinear)", "sharp (whole multiples, nearest)",
                                         "sharp (sharp bilinear, two passes)" };
    fprintf(stderr, "[ogxbox] picture %dx%d -> %dx%d at %d,%d on %dx%d: %s\n", w, h, s_lay.dw, s_lay.dh,
            s_lay.x0, s_lay.y0, sw, sh, kMode[s_lay.mode]);
}

/* Can the picture be moved (one quad: not sharp's two passes)? */
int Ogx_ShiftPossible(void) { return s_on && s_lay.w > 0 && s_lay.mode != LAY_SHARP_TWO_PASS; }

/* Its scale: TV pixels a pixel of the picture, across (to snap a shift to them). */
float Ogx_PictureScaleX(void) { return s_lay.w > 0 ? (float)s_lay.dw / (float)s_lay.w : 1.0f; }

static void present_draw(void);

/* One frame: `pixels` (ARGB8888, which is the NV2A's A8R8G8B8 in memory) on the TV.
 * `aspect_w` / `aspect_h` is the picture's shape on it (4:3 for the Amiga's 336x272). */
static void present_locked(const void *pixels, int w, int h, int pitch, int aspect_w, int aspect_h);

void Ogx_Present(const void *pixels, int w, int h, int pitch, int aspect_w, int aspect_h)
{
    if (!s_on)
        return;
    RtlEnterCriticalSection(&s_gpuLock);
    present_locked(pixels, w, h, pitch, aspect_w, aspect_h);
    InterlockedIncrement(&s_presentSerial);
    RtlLeaveCriticalSection(&s_gpuLock);
}

long Ogx_PresentSerial(void) { return s_presentSerial; }

/* Smooth motion: the game's frames only taken (the texture, the layout), not drawn -- its thread
 * draws one for every refresh (Ogx_PresentAgainAt). */
static int s_defer;
void Ogx_PresentDefer(int on) { s_defer = on; }
/* The calibration frame over the picture (VIDEO OPTIONS' SCREEN POSITION / SIZE while set). */
static volatile int s_calib;
void Ogx_PresentCalib(int on) { s_calib = on ? 1 : 0; }

/* The last frame again with its own shift, unless the game presented another since `serial`
 * (the frame buffer it went into, to see at the next blank whether it made it; 0: not shown).
 * From smooth motion's thread. */
unsigned long Ogx_PresentAgainAt(long serial, int on, float sx, float sy, int atlas, int n, const void *figs)
{
    static OgxFig keep[OGX_FIGS];
    unsigned long shown = 0;
    if (!s_on)
        return 0;
    if (n > OGX_FIGS) n = OGX_FIGS;
    RtlEnterCriticalSection(&s_gpuLock);
    if (s_presentSerial == serial && s_tex && s_lay.w > 0) {
        const int on0 = s_shiftOn, a0 = s_figAtlas, n0 = s_figCount;
        const float x0 = s_shiftX, y0 = s_shiftY;
        s_shiftOn = on; s_shiftX = sx; s_shiftY = sy;
        if (n0) memcpy(keep, s_figs, (size_t)n0 * sizeof(OgxFig));
        s_figAtlas = atlas >= 0 && atlas < 2 && s_atlasTex[0] && n > 0 ? atlas : -1;
        s_figCount = s_figAtlas >= 0 ? n : 0;
        if (s_figCount) memcpy(s_figs, figs, (size_t)s_figCount * sizeof(OgxFig));
        shown = (unsigned long)pb_back_buffer() & 0x03FFFFFF;
        present_stats();
        present_draw();
        s_shiftOn = on0; s_shiftX = x0; s_shiftY = y0;
        s_figAtlas = a0; s_figCount = n0;
        if (n0) memcpy(s_figs, keep, (size_t)n0 * sizeof(OgxFig));
    }
    RtlLeaveCriticalSection(&s_gpuLock);
    return shown;
}

static void present_locked(const void *pixels, int w, int h, int pitch, int aspect_w, int aspect_h)
{
    if (w <= 0 || h <= 0)
        return;
    present_stats();
    g_ogxPresentStage = GetCurrentThreadId() == s_mainThread ? "main: waiting for the GPU to go idle"
                                                             : "timer thread: waiting for the GPU to go idle";

    LONGLONG t = now_us(), t1;
    g_ogxPresentStage = "uploading the picture";
    if (w > TEX_W || h > TEX_H)
        return;
    int tx = 0, ty = 0;
    const int r = ring_of(pixels);
    if (r >= 0 && pitch == s_texPitch) {        /* drawn in place (Ogx_NextTexture): nothing to copy */
        s_tex = s_texRing[r];
        const size_t off = (size_t)((const uint8_t *)pixels - s_tex);
        ty = (int)(off / (size_t)s_texPitch);
        tx = (int)(off % (size_t)s_texPitch) / 4;
    } else {
        int unused;
        s_tex = Ogx_NextTexture(&unused);
        for (int y = 0; y < h; y++)
            memcpy(s_tex + (size_t)y * s_texPitch, (const uint8_t *)pixels + (size_t)y * pitch, (size_t)w * 4);
    }
    if ((int)pb_back_buffer_width() + (int)pb_back_buffer_height() > 0)
        layout(tx, ty, w, h, aspect_w, aspect_h);
    t1 = now_us(); s_st.us[ST_UPLOAD] += t1 - t;
    if (!s_defer)
        present_draw();
}

/* Smooth motion: the last picture again, as Ogx_PresentShift now says (platform_sdl.c, between
 * two of the game's frames: one for each refresh of the TV). */
void Ogx_PresentAgain(void)
{
    if (!s_on || !s_tex || s_lay.w <= 0)
        return;
    present_stats();
    present_draw();
}

static void present_draw(void)
{
    LONGLONG t = now_us(), t1;
    const int w = s_lay.w;

    /* Never draw into the buffer on the TV. pbkit lets up to two finished frames wait
     * for their VBlank while the third buffer is drawn -- and with two waiting, the third
     * IS the one being shown (pb_finished's STALL_PIPELINE, which would hold the GPU, is
     * commented out in pbkit). The game paces a hair faster than the TV (60 against 59.94),
     * so the queue does fill: the GPU drew over the picture being scanned out, which tore
     * at 60 fps (a tester, 2026-12-02). So wait until the TV has moved off it: the scanout
     * address is the one pbkit's VBlank interrupt writes. */
    g_ogxPresentStage = "waiting until the back buffer is off the screen";
    {
        const DWORD back = (DWORD)pb_back_buffer() & 0x03FFFFFF;
        if ((*(volatile DWORD *)(0xFD000000 + 0x00600800) & 0x03FFFFFF) == back) {
            s_st.onScreen++;
            while ((*(volatile DWORD *)(0xFD000000 + 0x00600800) & 0x03FFFFFF) == back)
                NtYieldExecution();
        }
    }
    t1 = now_us(); s_st.us[ST_IDLE] += t1 - t; t = t1;
    g_ogxPresentStage = "pushing the draw";
    {   /* (this frame -- the next pb_finished queues -- reads s_tex and its HUD layer) */
        const int r = ring_of(s_tex);
        if (r >= 0)
            s_ringUse[r] = pb_ogx_frames_queued() + 1;
    }
    pb_reset();

    uint32_t *p = pb_begin();
    pb_push(p++, NV097_SET_VERTEX_DATA_ARRAY_FORMAT, 16);   /* every attribute off ... */
    for (int i = 0; i < 16; i++)
        *(p++) = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F;
    pb_end(p);
    set_attrib(0, 4, 6 * sizeof(float), &s_verts[0]);       /* ... but the position */
    set_attrib(9, 2, 6 * sizeof(float), &s_verts[4]);       /* and the texel (TEX0 = v9) */
    if (s_vertsChanged) {
        /* The NV2A caches vertices by their address: rewritten in place (layout), the old
         * ones are drawn until it is told. The menus' 240-line crop and the match's picture
         * are the same quad with other texel coordinates -- the match was shown from the
         * menus' offset, shifted up and left (a tester's photo, 2026-12-02). */
        s_vertsChanged = 0;
        __asm__ volatile("sfence" ::: "memory");    /* (out of the write-combining buffers first) */
        p = pb_begin();
        p = pb_push1(p, NV097_BREAK_VERTEX_BUFFER_CACHE, 0);
        pb_end(p);
    }

    if (s_lay.mode == LAY_SHARP_TWO_PASS) {
        /* pass 1: the rows, into the extra buffer */
        pb_target_extra_buffer(0);
        set_texture(s_tex, TEX_W, TEX_H, s_texPitch, 1);
        draw_quads(0, s_lay.n1);
        p = pb_begin();                 /* (all of it written before pass 2 reads it) */
        p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_ASK_FOR_IDLE, 0);
        p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_NOP, 0);
        pb_end(p);
        /* pass 2: the columns, onto the screen */
        pb_target_back_buffer();
        if (s_lay.dw < s_lay.sw || s_lay.dh < s_lay.sh)
            pb_fill(0, 0, s_lay.sw, s_lay.sh, 0xff000000);
        set_texture(pb_extra_buffer(0), w, s_lay.dh, (int)pb_back_buffer_pitch(), 1);
        draw_quads(s_lay.n1, s_lay.n2);
    } else if ((s_shiftOn || s_hudOn || s_figCount) && s_dyn) {
        /* smooth motion: the picture moved (snapped to TV pixels), the HUD's layer where it is */
        float *v = s_dyn + (s_dynSlot++ & 7) * DYN_VERTS * 6;
        const float sx = (float)s_lay.dw / (float)s_lay.w, sy = (float)s_lay.dh / (float)s_lay.h;
        const float ox = s_shiftOn ? floorf(s_shiftX * sx + 0.5f) : 0.0f,
                    oy = s_shiftOn ? floorf(s_shiftY * sy + 0.5f) : 0.0f;
        const float x0 = (float)s_lay.x0, y0 = (float)s_lay.y0, x1 = x0 + (float)s_lay.dw, y1 = y0 + (float)s_lay.dh;
        const float u0 = (float)s_lay.tx, v0 = (float)s_lay.ty, u1 = u0 + (float)s_lay.w, v1 = v0 + (float)s_lay.h;
        /* the HUD: only its box (the GPU's time is what a picture again has least of) */
        const int r = ring_of(s_tex);
        int hud = s_hudOn && r >= 0 && r < 4;
        float hu0 = 0, hv0 = 0, hu1 = 0, hv1 = 0;
        if (hud) {
            hu0 = (float)s_hudRect[r].u0; hv0 = (float)s_hudRect[r].v0;
            hu1 = (float)s_hudRect[r].u1; hv1 = (float)s_hudRect[r].v1;
            if (hu0 < u0) hu0 = u0;
            if (hv0 < v0) hv0 = v0;
            if (hu1 > u1) hu1 = u1;
            if (hv1 > v1) hv1 = v1;
            hud = hu1 > hu0 && hv1 > hv0;
        }
        /* The window the picture is shown in: a moved picture's edges went with it -- over the
         * border on one side, a black strip as wide as the move on the other, which changed with
         * the camera: the picture's edge flickered (SMOOTH SCROLLING, 2026-12-04). Fixed now, a
         * pixel of the picture less on the right and at the bottom (what a move up to a pixel
         * uncovers) for as long as the picture moves, and a second after (a cut). */
        static int crop_hold;
        crop_hold = s_shiftOn ? 60 : crop_hold > 0 ? crop_hold - 1 : 0;
        const float cx = crop_hold ? ceilf(sx) : 0.0f, cy = crop_hold ? ceilf(sy) : 0.0f;
        const float wx0 = x0, wy0 = y0, wx1 = x1 - cx, wy1 = y1 - cy;
        put_quad_in(v, x0 - ox, y0 - oy, x1 - ox, y1 - oy, u0, v0, u1, v1, wx0, wy0, wx1, wy1);
        if (s_lay.mode == LAY_SINGLE_LINEAR && crop_hold) {
            /* (bilinear: the last row and column shown take in the texels past the picture -- old
             *  pixels of the texture, more or less of them as the picture moves: they flickered.
             *  The picture's own edge there, as the texture's clamp gives at its own edge.) */
            uint32_t *t = (uint32_t *)s_tex;
            const int pp = s_texPitch / 4, tx = s_lay.tx, ty = s_lay.ty, w = s_lay.w, h = s_lay.h;
            if (tx + w < TEX_W)
                for (int j = 0; j < h; j++)
                    t[(size_t)(ty + j) * pp + tx + w] = t[(size_t)(ty + j) * pp + tx + w - 1];
            if (ty + h < TEX_H)
                memcpy(t + (size_t)(ty + h) * pp + tx, t + (size_t)(ty + h - 1) * pp + tx,
                       (size_t)(w + (tx + w < TEX_W)) * 4);
        }
        if (hud)
            put_quad(v + 4 * 6, x0 + (hu0 - u0) * sx, y0 + (hv0 - v0) * sy, x0 + (hu1 - u0) * sx,
                     y0 + (hv1 - v0) * sy, hu0, hv0, hu1, hv1);
        /* the figures: each where it is at this refresh, snapped to TV pixels, moved with the picture */
        const int nfig = s_figAtlas >= 0 ? s_figCount : 0;
        const float fu = r >= 0 && r < 4 ? (float)s_fbOrg[r].x - u0 : 0.0f,     /* (the frame's origin in */
                    fv = r >= 0 && r < 4 ? (float)s_fbOrg[r].y - v0 : 0.0f;     /*  the picture's pixels) */
        for (int i = 0; i < nfig; i++) {
            const OgxFig *f = &s_figs[i];
            const float fx = x0 + floorf((f->x + fu) * sx + 0.5f) - ox, fy = y0 + floorf((f->y + fv) * sy + 0.5f) - oy;
            put_quad_in(v + (8 + 4 * i) * 6, fx, fy, fx + (float)f->w * sx, fy + (float)f->h * sy,
                        (float)f->cx, (float)f->cy, (float)(f->cx + f->w), (float)(f->cy + f->h), wx0, wy0, wx1, wy1);
        }
        __asm__ volatile("sfence" ::: "memory");
        set_attrib(0, 4, 6 * sizeof(float), &v[0]);
        set_attrib(9, 2, 6 * sizeof(float), &v[4]);
        p = pb_begin();
        p = pb_push1(p, NV097_BREAK_VERTEX_BUFFER_CACHE, 0);
        pb_end(p);
        pb_target_back_buffer();
        {   /* black where the moved picture is not: four strips, not the screen */
            const float qx0 = fmaxf(x0 - ox, wx0), qy0 = fmaxf(y0 - oy, wy0),
                        qx1 = fminf(x1 - ox, wx1), qy1 = fminf(y1 - oy, wy1);
            const int px0 = (int)qx0, py0 = (int)qy0, px1 = (int)qx1, py1 = (int)qy1;
            const int sw = s_lay.sw, sh = s_lay.sh;
            const int cy0 = py0 < 0 ? 0 : py0 > sh ? sh : py0, cy1 = py1 < 0 ? 0 : py1 > sh ? sh : py1;
            if (cy0 > 0) pb_fill(0, 0, sw, cy0, 0xff000000);
            if (cy1 < sh) pb_fill(0, cy1, sw, sh - cy1, 0xff000000);
            if (cy1 > cy0 && px0 > 0) pb_fill(0, cy0, px0 < sw ? px0 : sw, cy1 - cy0, 0xff000000);
            if (cy1 > cy0 && px1 < sw) pb_fill(px1 > 0 ? px1 : 0, cy0, sw - (px1 > 0 ? px1 : 0), cy1 - cy0, 0xff000000);
        }
        set_texture(s_tex, TEX_W, TEX_H, s_texPitch, s_lay.mode == LAY_SINGLE_LINEAR);
        draw_quads(0, 4);
        if (nfig || hud) {
            p = pb_begin();
            p = pb_push1(p, NV097_SET_ALPHA_FUNC, NV097_SET_ALPHA_FUNC_V_GREATER);
            p = pb_push1(p, NV097_SET_ALPHA_REF, 0x7F);
            p = pb_push1(p, NV097_SET_ALPHA_TEST_ENABLE, 1);
            pb_end(p);
        }
        if (nfig) {
            set_texture(s_atlasTex[s_figAtlas], TEX_W, OGX_ATLAS_H, s_texPitch, 0);
            draw_quads(8, 4 * nfig);
        }
        if (hud) {                      /* (with its alpha, premultiplied: the overlays' see-through
                                         *  parts -- the result's band -- blended over the picture) */
            p = pb_begin();
            p = pb_push1(p, NV097_SET_ALPHA_TEST_ENABLE, 0);
            p = pb_push1(p, NV097_SET_BLEND_FUNC_SFACTOR, NV097_SET_BLEND_FUNC_SFACTOR_V_ONE);
            p = pb_push1(p, NV097_SET_BLEND_FUNC_DFACTOR, NV097_SET_BLEND_FUNC_DFACTOR_V_ONE_MINUS_SRC_ALPHA);
            p = pb_push1(p, NV097_SET_BLEND_EQUATION, NV097_SET_BLEND_EQUATION_V_FUNC_ADD);
            p = pb_push1(p, NV097_SET_BLEND_ENABLE, 1);
            pb_end(p);
            set_texture(s_hudTex + (size_t)(r > 0 ? r : 0) * s_texPitch * TEX_H, TEX_W, TEX_H, s_texPitch,
                        s_lay.mode == LAY_SINGLE_LINEAR);
            draw_quads(4, 4);
            p = pb_begin();
            p = pb_push1(p, NV097_SET_BLEND_ENABLE, 0);
            pb_end(p);
        }
        if (nfig || hud) {
            p = pb_begin();
            p = pb_push1(p, NV097_SET_ALPHA_TEST_ENABLE, 0);
            pb_end(p);
        }
        s_vertsChanged = 1;             /* (s_verts' address is the GPU's again next time: tell it) */
    } else {
        pb_target_back_buffer();
        if (s_lay.dw < s_lay.sw || s_lay.dh < s_lay.sh)
            pb_fill(0, 0, s_lay.sw, s_lay.sh, 0xff000000);
        set_texture(s_tex, TEX_W, TEX_H, s_texPitch, s_lay.mode == LAY_SINGLE_LINEAR);
        draw_quads(0, 4);
    }

    if (s_calib) {      /* SCREEN POSITION / SIZE being set: where the picture ends, and its middle */
        const int t = s_lay.sh >= 240 ? s_lay.sh / 240 : 1;        /* (a game pixel: 3 TV pixels in 720p) */
        const int x0 = s_lay.x0, y0 = s_lay.y0, w = s_lay.dw, h = s_lay.dh;
        const int cx = x0 + w / 2, cy = y0 + h / 2;
        const DWORD c = 0xffffffff, m = 0xffff4040;
        pb_fill(x0, y0, w, t, c);                   /* the picture's edge, inside it */
        pb_fill(x0, y0 + h - t, w, t, c);
        pb_fill(x0, y0, t, h, c);
        pb_fill(x0 + w - t, y0, t, h, c);
        pb_fill(cx - t / 2, y0, t, 12 * t, m);      /* each edge's middle, pointing in */
        pb_fill(cx - t / 2, y0 + h - 12 * t, t, 12 * t, m);
        pb_fill(x0, cy - t / 2, 12 * t, t, m);
        pb_fill(x0 + w - 12 * t, cy - t / 2, 12 * t, t, m);
        pb_fill(cx - 8 * t, cy - t / 2, 16 * t, t, m);      /* the middle */
        pb_fill(cx - t / 2, cy - 8 * t, t, 16 * t, m);
    }

    /* Queue the swap for the next vertical blank; with all three buffers waiting, wait. */
    g_ogxPresentStage = "waiting for a free back buffer (pb_finished)";
    while (pb_finished()) {
    }
    s_st.us[ST_SWAP] += now_us() - t;
    g_ogxPresentStage = "between presents";
    InterlockedIncrement(&g_ogxPresents);
}

#endif /* SWOS_OGXBOX_BUILD */
