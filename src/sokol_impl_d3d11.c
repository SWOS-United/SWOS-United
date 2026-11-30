/*
 * sokol_impl_d3d11.c -- sokol_gfx's implementation for the Direct3D 11 backend (Windows), and the
 * GPU presenter's native interface for it (src/gpu_native.h; docs/RENDERING.md). OpenGL compiles
 * sokol in src/sokol_impl.c, Metal in src/sokol_impl_metal.m.
 *
 *   Init                a hardware device (feature level 11.1, else 11.0) and a flip-model swapchain on SDL's
 *                       window (RGBA8, two buffers); vsync is Present's interval
 *   Swapchain           the back buffer's render target view, the buffers resized first when the
 *                       window's client area changed
 *   FrameEnd            Present
 *   WaitFrame           vsync: the wait for the screen's refresh, BEFORE the controls are read for
 *                       the next frame. Present with an interval queues frames -- three by default --
 *                       and holds the game inside Present once the queue is full, so a game that
 *                       makes frames as fast as the screen shows them (or faster) had every frame
 *                       wait behind the queue: 83 ms from the controls to the screen where 26 ms is
 *                       what the window costs anyway (measured: 70 frames a second on a 60 Hz
 *                       screen). The swapchain is a waitable one holding ONE frame (Windows 8.1):
 *                       its handle is set when it takes the next frame, and the game waits on that
 *                       -- then reads the controls, so the frame it makes is the newest there can be.
 *                       Windows 8 and earlier: the queue of one alone (IDXGIDevice1).
 *   Latency*, InputRead SWOS_PRESENT_STATS: the controls' read to the refresh that showed the frame
 *   Read*               a capture: after sg_commit the back buffer copied into a staging texture
 *                       and mapped (before Present, which discards it)
 *   GenerateMipmaps     sokol's images cannot take GENERATE_MIPS: level 0 copied into a helper
 *                       texture that can, GenerateMips, the levels copied back
 *
 * Built by Cygwin's gcc against w32api's headers (d3d11.h, dxgi1_2.h); the HLSL is compiled at
 * run time by d3dcompiler_47.dll, part of Windows 10 (sokol loads it). Cygwin's SDL headers are
 * its Unix ones, so SDL_SysWMinfo names no Win32 member: the window is the first field of the
 * union, which is SDL's ABI.
 */
#include "sokol_config.h"

#if defined(SWOS_SDL_BUILD) && SWOS_GPU && defined(SOKOL_D3D11)

#define COBJMACROS
#define SOKOL_IMPL
#include "../third_party/sokol/sokol_gfx.h"
#include <dxgi1_3.h>
#include <stdio.h>
#include <string.h>
#include <SDL.h>
#include <SDL_syswm.h>

#define SOKOL_SHDC_IMPL
#include "shaders/present.glsl.h"

#include "gpu_native.h"

static struct {
    HWND                    hwnd;
    ID3D11Device           *dev;
    ID3D11DeviceContext    *ctx;
    IDXGISwapChain1        *sc;
    HANDLE                  frameWait;      /* (vsync: the swapchain takes a frame -- GpuNative_WaitFrame) */
    UINT                    scFlags;
    int32_t                 waitDue, waitOff;
    ID3D11RenderTargetView *rtv;
    UINT                    bw, bh;
    int32_t                 vsync;
    ID3D11Texture2D        *staging;
    UINT                    sw, sh;
    char                    name[128];
    struct { ID3D11Texture2D *tex; ID3D11ShaderResourceView *srv; UINT w, h, mips; DXGI_FORMAT fmt; } mip[8];
} D;

#define RELEASE(p) do { if (p) { IUnknown_Release((IUnknown *)(p)); (p) = NULL; } } while (0)

static int make_rtv(void)
{
    ID3D11Texture2D *bb = NULL;
    if (FAILED(IDXGISwapChain1_GetBuffer(D.sc, 0, &IID_ID3D11Texture2D, (void **)&bb)) || !bb)
        return 0;
    if (FAILED(ID3D11Device_CreateRenderTargetView(D.dev, (ID3D11Resource *)bb, NULL, &D.rtv)))
        D.rtv = NULL;
    RELEASE(bb);
    return D.rtv != NULL;
}

void GpuNative_DrawableSize(int *w, int *h)
{
    RECT r;
    if (D.hwnd && GetClientRect(D.hwnd, &r)) {
        *w = (int)(r.right - r.left);
        *h = (int)(r.bottom - r.top);
    } else {
        *w = *h = 0;
    }
}

int32_t GpuNative_Init(SDL_Window *window, int32_t vsync, int32_t *vsyncOut, sg_environment *env)
{
    SDL_SysWMinfo wm;
    static const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    IDXGIDevice *dxdev = NULL;
    IDXGIAdapter *adapter = NULL;
    IDXGIFactory2 *factory = NULL;
    DXGI_ADAPTER_DESC ad;
    DXGI_SWAP_CHAIN_DESC1 desc;
    int w, h;

    memset(&D, 0, sizeof D);
    SDL_VERSION(&wm.version);
    if (!SDL_GetWindowWMInfo(window, &wm) || wm.subsystem != SDL_SYSWM_WINDOWS) {
        fprintf(stderr, "[gpu] d3d11: not a Windows window (%s)\n", SDL_GetError());
        return -1;
    }
    memcpy(&D.hwnd, &wm.info, sizeof D.hwnd);       /* (info.win.window: see the head) */
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                 levels, 2, D3D11_SDK_VERSION, &D.dev, NULL, &D.ctx)) &&
        FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                 levels + 1, 1, D3D11_SDK_VERSION, &D.dev, NULL, &D.ctx))) {   /* (a runtime without 11.1) */
        fprintf(stderr, "[gpu] d3d11: no feature level 11.0 device\n");
        return -1;
    }
    if (FAILED(ID3D11Device_QueryInterface(D.dev, &IID_IDXGIDevice, (void **)&dxdev)) ||
        FAILED(IDXGIDevice_GetAdapter(dxdev, &adapter)) ||
        FAILED(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory2, (void **)&factory))) {
        fprintf(stderr, "[gpu] d3d11: no DXGI 1.2 factory\n");
        RELEASE(dxdev); RELEASE(adapter); RELEASE(factory);
        GpuNative_Shutdown();
        return -1;
    }
    if (SUCCEEDED(IDXGIAdapter_GetDesc(adapter, &ad)))
        WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, D.name, (int)sizeof D.name, NULL, NULL);
    GpuNative_DrawableSize(&w, &h);
    memset(&desc, 0, sizeof desc);
    desc.Width = (UINT)(w > 0 ? w : 1);
    desc.Height = (UINT)(h > 0 ? h : 1);
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    if (vsync) {        /* (a waitable swapchain, one frame in its queue: the head) */
        IDXGISwapChain2 *sc2 = NULL;
        desc.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        if (SUCCEEDED(IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)D.dev, D.hwnd, &desc, NULL, NULL, &D.sc)) &&
            SUCCEEDED(IDXGISwapChain1_QueryInterface(D.sc, &IID_IDXGISwapChain2, (void **)&sc2)) && sc2) {
            IDXGISwapChain2_SetMaximumFrameLatency(sc2, 1);
            D.frameWait = IDXGISwapChain2_GetFrameLatencyWaitableObject(sc2);
            D.scFlags = desc.Flags;
        }
        RELEASE(sc2);
        if (!D.frameWait) {     /* (Windows 8 and earlier: an ordinary swapchain, the device's queue one frame) */
            IDXGIDevice1 *dev1 = NULL;
            RELEASE(D.sc);
            desc.Flags = 0;
            if (SUCCEEDED(ID3D11Device_QueryInterface(D.dev, &IID_IDXGIDevice1, (void **)&dev1)) && dev1)
                IDXGIDevice1_SetMaximumFrameLatency(dev1, 1);
            RELEASE(dev1);
        }
        fprintf(stderr, "[gpu] d3d11: vsync with a queue of one frame%s\n",
                D.frameWait ? ", the game waits for the screen before it reads the controls" : "");
    }
    if (!D.sc &&
        FAILED(IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)D.dev, D.hwnd, &desc, NULL, NULL, &D.sc))) {
        fprintf(stderr, "[gpu] d3d11: no swapchain on the window\n");
        RELEASE(dxdev); RELEASE(adapter); RELEASE(factory);
        GpuNative_Shutdown();
        return -1;
    }
    IDXGIFactory2_MakeWindowAssociation(factory, D.hwnd, DXGI_MWA_NO_ALT_ENTER);   /* (SDL does fullscreen) */
    RELEASE(dxdev); RELEASE(adapter); RELEASE(factory);
    D.bw = desc.Width;
    D.bh = desc.Height;
    if (!make_rtv()) {
        GpuNative_Shutdown();
        return -1;
    }
    D.vsync = vsync != 0;
    *vsyncOut = D.vsync;
    env->d3d11.device = D.dev;
    env->d3d11.device_context = D.ctx;
    return 0;
}

const char *GpuNative_Renderer(void) { return D.name; }

sg_pixel_format GpuNative_SwapFormat(void) { return SG_PIXELFORMAT_RGBA8; }

void GpuNative_Shutdown(void)
{
    for (int i = 0; i < 8; i++) {
        RELEASE(D.mip[i].srv);
        RELEASE(D.mip[i].tex);
    }
    RELEASE(D.staging);
    RELEASE(D.rtv);
    if (D.frameWait)
        CloseHandle(D.frameWait);
    D.frameWait = NULL;
    RELEASE(D.sc);
    if (D.ctx)
        ID3D11DeviceContext_ClearState(D.ctx);
    RELEASE(D.ctx);
    RELEASE(D.dev);
}

void GpuNative_FrameBegin(void) {}

void GpuNative_Swapchain(sg_swapchain *sc)
{
    if (sc->width > 0 && sc->height > 0 && ((UINT)sc->width != D.bw || (UINT)sc->height != D.bh)) {
        RELEASE(D.rtv);
        if (SUCCEEDED(IDXGISwapChain1_ResizeBuffers(D.sc, 0, (UINT)sc->width, (UINT)sc->height, DXGI_FORMAT_UNKNOWN, D.scFlags))) {
            D.bw = (UINT)sc->width;
            D.bh = (UINT)sc->height;
        }
        make_rtv();
    }
    sc->d3d11.render_view = D.rtv;
}

/* SWOS_PRESENT_STATS=1 (GpuNative_LatencyOn): how long a frame takes from the controls being read
 * for it to the screen's refresh that showed it, and how long Present itself held the game up --
 * what vsync costs, measured on the player's own machine. The swapchain says which of its presents
 * the screen last showed and the clock at a refresh (GetFrameStatistics); the controls' clock at
 * each present is kept by the present's number. A press comes half a frame before the read on
 * average, which is not in the figure. Every 250 frames shown, a line in SWOS.log. */
enum { kLatRing = 64 };
static struct {
    int      on, seen;
    LONGLONG freq, input, stamp[kLatRing];
    UINT     lastShown, lastSyncRefresh;
    LONGLONG lastSync;
    double   period;                    /* a refresh, in clock ticks (measured) */
    double   sum, lo, hi, psum, phi, wsum, whi;
    int      n, presents;
} L;

static LONGLONG qpc(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

void GpuNative_LatencyOn(void)
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    L.freq = f.QuadPart;
    L.on = L.freq > 0;
}

void GpuNative_InputRead(void)
{
    if (L.on)
        L.input = qpc();
}

static void latency_frame(LONGLONG before, LONGLONG after)
{
    const double ms = 1000.0 / (double)L.freq;
    DXGI_FRAME_STATISTICS fs;
    UINT last = 0;
    const double held = (double)(after - before) * ms;

    L.psum += held;
    if (held > L.phi)
        L.phi = held;
    L.presents++;
    if (FAILED(IDXGISwapChain1_GetLastPresentCount(D.sc, &last)))
        return;
    L.stamp[last % kLatRing] = L.input;
    memset(&fs, 0, sizeof fs);
    if (FAILED(IDXGISwapChain1_GetFrameStatistics(D.sc, &fs)) || !fs.SyncQPCTime.QuadPart)
        return;                         /* (disjoint after a mode change, or none yet) */
    if (L.lastSync && fs.SyncRefreshCount > L.lastSyncRefresh && fs.SyncRefreshCount - L.lastSyncRefresh < 1000)
        L.period = (double)(fs.SyncQPCTime.QuadPart - L.lastSync) / (double)(fs.SyncRefreshCount - L.lastSyncRefresh);
    L.lastSync = fs.SyncQPCTime.QuadPart;
    L.lastSyncRefresh = fs.SyncRefreshCount;
    if (L.seen && fs.PresentCount != L.lastShown && last - fs.PresentCount < kLatRing &&
        L.stamp[fs.PresentCount % kLatRing]) {
        /* the refresh that showed it: the clock's refresh, less the refreshes since */
        const double shown = (double)fs.SyncQPCTime.QuadPart -
                             (double)(int32_t)(fs.SyncRefreshCount - fs.PresentRefreshCount) * L.period;
        const double lat = (shown - (double)L.stamp[fs.PresentCount % kLatRing]) * ms;
        if (lat > -5.0 && lat < 500.0) {
            if (!L.n || lat < L.lo) L.lo = lat;
            if (!L.n || lat > L.hi) L.hi = lat;
            L.sum += lat;
            L.n++;
        }
    }
    L.lastShown = fs.PresentCount;
    L.seen = 1;
    if (L.n >= 250) {
        fprintf(stderr, "[present] latency, controls read -> shown: %.1f ms mean, %.1f..%.1f ms (%d frames shown of %d "
                        "presented; a refresh %.2f ms); Present held the game %.2f ms mean, %.2f ms at most, the wait "
                        "for the screen %.2f ms mean, %.2f ms at most; vsync %s\n",
                L.sum / L.n, L.lo, L.hi, L.n, L.presents, L.period * ms, L.psum / L.presents, L.phi,
                L.wsum / L.presents, L.whi, D.vsync ? "on" : "off");
        L.sum = L.psum = L.phi = L.wsum = L.whi = 0.0;
        L.n = L.presents = 0;
    }
}

/* A frame was presented with vsync: the swapchain's handle is set when it takes the next one.
 * Not while the window shows nothing (minimised, covered: no refresh comes for it). */
static void present_frame(void)
{
    const HRESULT hr = IDXGISwapChain1_Present(D.sc, D.vsync ? 1 : 0, 0);
    D.waitDue = D.frameWait && D.vsync && hr == S_OK;
}

void GpuNative_FrameEnd(void)
{
    if (!D.sc)
        return;
    if (!L.on) {
        present_frame();
        return;
    }
    {
        const LONGLONG before = qpc();
        present_frame();
        latency_frame(before, qpc());
    }
}

/* Vsync: wait until the swapchain takes the next frame (the head) -- once for each frame presented,
 * so a frame that was not shown (the frame skip) waits for nothing. A refresh that does not come
 * within three (the window gone from the screen in a way Present did not say) is not waited for
 * again for a while: the game's own pace holds then, as without vsync. */
void GpuNative_WaitFrame(void)
{
    if (!D.waitDue)
        return;
    D.waitDue = 0;
    if (D.waitOff > 0) {
        D.waitOff--;
        return;
    }
    {
        const LONGLONG before = L.on ? qpc() : 0;
        if (WaitForSingleObject(D.frameWait, 50) != WAIT_OBJECT_0)
            D.waitOff = 120;
        if (L.on) {
            const double waited = (double)(qpc() - before) * 1000.0 / (double)L.freq;
            L.wsum += waited;
            if (waited > L.whi)
                L.whi = waited;
        }
    }
}

int32_t GpuNative_ReadBeforeEndPass(int w, int h)
{
    return D.sc && (UINT)w == D.bw && (UINT)h == D.bh;
}

void GpuNative_ReadAfterCommit(uint8_t *rgba)
{
    ID3D11Texture2D *bb = NULL;
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(IDXGISwapChain1_GetBuffer(D.sc, 0, &IID_ID3D11Texture2D, (void **)&bb)) || !bb)
        return;
    if (!D.staging || D.sw != D.bw || D.sh != D.bh) {
        D3D11_TEXTURE2D_DESC td;
        RELEASE(D.staging);
        ID3D11Texture2D_GetDesc(bb, &td);
        td.Usage = D3D11_USAGE_STAGING;
        td.BindFlags = 0;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        td.MiscFlags = 0;
        if (FAILED(ID3D11Device_CreateTexture2D(D.dev, &td, NULL, &D.staging)))
            D.staging = NULL;
        D.sw = D.bw;
        D.sh = D.bh;
    }
    if (D.staging) {
        ID3D11DeviceContext_CopyResource(D.ctx, (ID3D11Resource *)D.staging, (ID3D11Resource *)bb);
        if (SUCCEEDED(ID3D11DeviceContext_Map(D.ctx, (ID3D11Resource *)D.staging, 0, D3D11_MAP_READ, 0, &m))) {
            for (UINT y = 0; y < D.sh; y++)
                memcpy(rgba + (size_t)y * D.sw * 4, (const uint8_t *)m.pData + (size_t)y * m.RowPitch, (size_t)D.sw * 4);
            ID3D11DeviceContext_Unmap(D.ctx, (ID3D11Resource *)D.staging, 0);
        }
    }
    RELEASE(bb);
}

void GpuNative_GenerateMipmaps(sg_image img)
{
    const sg_d3d11_image_info info = sg_d3d11_query_image_info(img);
    ID3D11Texture2D *tex = (ID3D11Texture2D *)info.tex2d;
    D3D11_TEXTURE2D_DESC td;
    int i, freeSlot = -1;
    if (!tex)
        return;
    ID3D11Texture2D_GetDesc(tex, &td);
    if (td.MipLevels < 2)
        return;
    for (i = 0; i < 8; i++) {
        if (D.mip[i].tex && D.mip[i].w == td.Width && D.mip[i].h == td.Height && D.mip[i].mips == td.MipLevels &&
            D.mip[i].fmt == td.Format)
            break;
        if (!D.mip[i].tex && freeSlot < 0)
            freeSlot = i;
    }
    if (i == 8) {                       /* a helper of this shape: one that can GenerateMips */
        D3D11_TEXTURE2D_DESC hd = td;
        if (freeSlot < 0) {
            freeSlot = 0;
            RELEASE(D.mip[0].srv);
            RELEASE(D.mip[0].tex);
        }
        i = freeSlot;
        hd.Usage = D3D11_USAGE_DEFAULT;
        hd.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        hd.CPUAccessFlags = 0;
        hd.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        if (FAILED(ID3D11Device_CreateTexture2D(D.dev, &hd, NULL, &D.mip[i].tex)) ||
            FAILED(ID3D11Device_CreateShaderResourceView(D.dev, (ID3D11Resource *)D.mip[i].tex, NULL, &D.mip[i].srv))) {
            RELEASE(D.mip[i].tex);
            return;
        }
        D.mip[i].w = td.Width;
        D.mip[i].h = td.Height;
        D.mip[i].mips = td.MipLevels;
        D.mip[i].fmt = td.Format;
    }
    ID3D11DeviceContext_CopySubresourceRegion(D.ctx, (ID3D11Resource *)D.mip[i].tex, 0, 0, 0, 0,
                                              (ID3D11Resource *)tex, 0, NULL);
    ID3D11DeviceContext_GenerateMips(D.ctx, D.mip[i].srv);
    for (UINT l = 1; l < td.MipLevels; l++)
        ID3D11DeviceContext_CopySubresourceRegion(D.ctx, (ID3D11Resource *)tex, l, 0, 0, 0,
                                                  (ID3D11Resource *)D.mip[i].tex, l, NULL);
}

#endif
