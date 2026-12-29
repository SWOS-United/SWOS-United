/*
 * season_loop.c -- the season loop's control (include/season_loop.h; the owner, 2026-11-30).
 *
 * FIRE: a tap (released within kTapFrames) toggles the speed -- normal, each screen held as
 * before (menu_system.c's SEASON_UPDATE_MENU_HOLD_FRAMES), or fast, each at once (SPACE's skip,
 * which SPACE still toggles); held, the loop pauses -- the screen up stays (MenuProc dispatches
 * nothing) and the next waits for the release (diy_competition.c, the original's). A release after
 * a hold toggles nothing.
 *
 * The caption: "PRESS (fire) TO SPEED UP" / "TO SLOW DOWN", in the small menu font with the intro's
 * fire button (packaging/intro/fire-button.png, mapped as scripts/make_loader_logos.c maps it:
 * kButton), centred under the menu near the frame's bottom. Its ink and the button's colours are
 * palette entries pulsing as the intro's caption does (LoaderIntro_Glow: 35% .. full, every
 * 1.6 s). SDL takes six entries no pixel of the screen uses (each screen's, scanned once it is
 * drawn), preferring the intro's own; with none free the caption is drawn steady in the menu's
 * white. The Amiga uses the intro's entries (a planar screen is not scanned). The strip under the
 * caption is kept when a screen is up and put back before each draw, so the words can change.
 * At the loop's end the entries get the screen palette's colours back.
 */
#include "season_loop.h"

#include "display.h"
#include "text_render.h"

#include <string.h>
#ifdef SWOS_SDL_BUILD
#include <stdlib.h>
#endif

extern volatile uint16_t _seasonUpdateInProgress;
extern volatile uint16_t _fire;
extern volatile uint16_t _currentKey;
extern volatile uintptr_t _frontbufferBasePtr;
extern uint16_t _cameraXMod320, _cameraYMod320;
extern void *_charTables[];
extern void *_paletteTable[];
extern uint16_t _paletteIndex;
#ifdef AGA
extern void LoaderIntro_Glow(const int16_t *entries, const uint16_t *rgb12, int32_t n, uint32_t frame);
extern void LoaderIntro_GlowSet(const int16_t *entries, const uint16_t *rgb12, int32_t n);
#else   /* 16 colours: none to spare for a glow (pick_entries) */
#define LoaderIntro_Glow(entries, rgb12, n, frame) ((void)0)
#define LoaderIntro_GlowSet(entries, rgb12, n)     ((void)(rgb12))
#endif
#ifdef SWOS_SDL_BUILD
extern volatile uint16_t _pauseSkipRequested;
#endif

enum { kTapFrames = 15 };               /* (0.3 s: longer is a hold) */
enum { kBtn = 11, kGap = 3, kTextH = 6 };
#ifdef AGA
#define kStillRed kIntro[1]
#else
enum { kStillRed = 10 };                /* the menus' red (_menuPalette) */
#endif
enum { kGlowN = 6 };                    /* ink, red, the button's highlights 138 150 158, its ring */

/* The button's pixels: 0 clear, else 1 + its glow entry (kIntro's order). */
static const uint8_t kButton[kBtn][kBtn] = {
    { 0, 0, 0, 2, 2, 2, 2, 2, 0, 0, 0 },
    { 0, 0, 2, 6, 6, 6, 6, 6, 2, 0, 0 },
    { 0, 2, 6, 6, 2, 2, 2, 6, 6, 2, 0 },
    { 2, 6, 6, 2, 5, 4, 2, 2, 6, 6, 2 },
    { 2, 6, 2, 4, 2, 2, 2, 2, 2, 6, 2 },
    { 2, 6, 2, 2, 2, 2, 2, 2, 2, 6, 2 },
    { 2, 6, 2, 2, 2, 2, 2, 3, 2, 6, 2 },
    { 2, 6, 6, 2, 2, 2, 1, 2, 6, 6, 2 },
    { 0, 2, 6, 6, 2, 2, 2, 6, 6, 2, 0 },
    { 0, 0, 2, 6, 6, 6, 6, 6, 2, 0, 0 },
    { 0, 0, 0, 2, 2, 2, 2, 2, 0, 0, 0 },
};
/* The intro's entries (loader_intro.c title_glow) and their colours: white, red, three light reds,
 * the dark ring (12-bit, as the copper's). */
static const int16_t  kIntro[kGlowN] = { 31, 128, 138, 150, 158, 160 };
static const uint16_t kRgb[kGlowN]   = { 0x0FFF, 0x0F00, 0x0F22, 0x0F55, 0x0F77, 0x0602 };

static uint8_t  s_fast, s_held, s_space, s_active, s_glow, s_taken, s_ignore;
static uint16_t s_holdFrames;
static uint32_t s_frame;
static int16_t  s_entry[kGlowN];
static int16_t  s_stripY;
static uint8_t  s_strip[(kBtn + 2) * FRONTBUFFER_MAX_STRIDE_BYTES];

int32_t SeasonLoop_Fast(void)
{
    return s_fast;
}

void SeasonLoop_SetFast(void)
{
#ifdef SWOS_SDL_BUILD
    if (getenv("SWOS_TEST_LOOP_SLOW"))  /* (the rigs: the loop at normal speed, its caption to see) */
        return;
#endif
    s_fast = 1;
}

int32_t SeasonLoop_Paused(void)
{
    return s_held;
}

/* The screen palette's own colours back in the entries taken. */
static void give_back(void)
{
    if (s_glow) {
        const uint16_t *pal = (const uint16_t *)_paletteTable[_paletteIndex];
        uint16_t rgb[kGlowN];
        for (int32_t k = 0; k < kGlowN; k++)
            rgb[k] = pal[s_entry[k]];
        LoaderIntro_GlowSet(s_entry, rgb, kGlowN);
    }
    s_glow = 0;
}

void SeasonLoop_NewScreen(void)
{
    if (_seasonUpdateInProgress)
        s_taken = 0;                    /* (its strip and entries at its first frame: it is drawn by then) */
}

static uint8_t *row(int32_t y)
{
#ifdef SWOS_SDL_BUILD
    return (uint8_t *)_frontbufferBasePtr + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES;
#else
    return (uint8_t *)_frontbufferBasePtr + (size_t)(y + (int16_t)_cameraYMod320) * FRONTBUFFER_ROW_STRIDE_BYTES;
#endif
}

static void put_pixel(int32_t x, int32_t y, uint8_t idx)
{
    uint8_t *r = row(y);
#ifdef SWOS_SDL_BUILD
    if (x >= 0 && x < (int32_t)_screen_width)
        r[x] = idx;
#else
    x += (int16_t)_cameraXMod320;
    if (x < 0 || x >= PLANE_STRIDE * 8)
        return;
    for (int32_t p = 0; p < NUM_PLANES; p++) {
        uint8_t *b = r + p * PLANE_STRIDE + (x >> 3);
        const uint8_t bit = (uint8_t)(0x80u >> (x & 7));
        *b = (uint8_t)((idx >> p) & 1 ? *b | bit : *b & ~bit);
    }
#endif
}

/* Six entries for the glow: the intro's where the screen leaves them free, else others it leaves
 * free (from the top down). 0 when the screen uses too many. */
static int32_t pick_entries(void)
{
#ifdef SWOS_SDL_BUILD
    static uint8_t used[256];
    int32_t k = 0;
    memset(used, 0, sizeof used);
    used[0] = 1;
    used[8] = 1;                        /* (the text's shadow) */
    for (int32_t y = 0; y < SCREEN_HEIGHT; y++) {
        const uint8_t *r = row(y);
        if (y >= s_stripY && y < s_stripY + kBtn + 2)
            continue;                   /* (the caption's own strip: its last screen's entries) */
        for (int32_t x = 0; x < (int32_t)_screen_width; x++)
            used[r[x]] = 1;
    }
    for (int32_t i = 0; i < kGlowN; i++)    /* (the intro's, when all six are free) */
        if (!used[kIntro[i]])
            s_entry[k++] = kIntro[i];
    if (k < kGlowN) {                       /* (else six free ones, from the top down) */
        k = 0;
        for (int32_t e = 255; e > 16 && k < kGlowN; e--)
            if (!used[e])
                s_entry[k++] = (int16_t)e;
    }
    return k == kGlowN;
#elif !defined(AGA)
    return 0;
#else
    for (int32_t i = 0; i < kGlowN; i++)
        s_entry[i] = kIntro[i];
    return 1;
#endif
}

static void draw_caption(void)
{
    static const char kPress[] = "PRESS", kUp[] = "TO SPEED UP", kDown[] = "TO SLOW DOWN";
    uint8_t *font = (uint8_t *)_charTables[0];
    const char *what = s_fast ? kDown : kUp;
    const int32_t wp = GetTextWidth((uint8_t *)kPress, font), ww = GetTextWidth((uint8_t *)what, font);
    const int32_t w = wp + kGap + kBtn + kGap + ww;
#ifdef SWOS_SDL_BUILD
    const int32_t centre = MENU_MARGIN + 176;
#else
    const int32_t centre = 176;
#endif
    const int32_t x0 = centre - w / 2, by = s_stripY + 1, ty = by + (kBtn - kTextH) / 2;
    const uint16_t ink = (uint16_t)(s_glow ? s_entry[0] : 2);
    const int savedOffset = _menu_draw_x_offset;
    _menu_draw_x_offset = 0;
    DrawMenuText((uint16_t)x0, (uint16_t)ty, ink, (uint8_t *)kPress, font);
    for (int32_t y = 0; y < kBtn; y++)
        for (int32_t x = 0; x < kBtn; x++)
            if (kButton[y][x]) {
                const int32_t e = kButton[y][x] - 1;
                put_pixel(x0 + wp + kGap + x, by + y, (uint8_t)(s_glow ? s_entry[e] : (e == 0 ? 2 : kStillRed)));
            }
    DrawMenuText((uint16_t)(x0 + wp + kGap + kBtn + kGap), (uint16_t)ty, ink, (uint8_t *)what, font);
    _menu_draw_x_offset = savedOffset;
}

/* The loop begun: normal speed; a FIRE already down (the press that started it: FINISH SEASON,
 * NEXT MATCH) is no tap -- it counts from its release. */
static void begin(void)
{
    if (s_active)
        return;
    s_active = 1;
    s_held = 0;
    s_ignore = _fire != 0;
}

void SeasonLoop_Draw(void)
{
    if (!_seasonUpdateInProgress || !_frontbufferBasePtr)
        return;
    begin();
    if (!s_taken) {                     /* a new screen, just drawn: its strip, its free entries */
        s_stripY = (int16_t)(SCREEN_HEIGHT - kBtn - 6);
        give_back();
        s_glow = (uint8_t)pick_entries();
        memcpy(s_strip, row(s_stripY), (size_t)(kBtn + 2) * FRONTBUFFER_ROW_STRIDE_BYTES);
        s_taken = 1;
    }
    memcpy(row(s_stripY), s_strip, (size_t)(kBtn + 2) * FRONTBUFFER_ROW_STRIDE_BYTES);
    draw_caption();
    if (s_glow)
        LoaderIntro_Glow(s_entry, kRgb, kGlowN, s_frame);
}

void SeasonLoop_Frame(void)
{
    if (!_seasonUpdateInProgress) {
        if (s_active) {                 /* the loop over: normal speed, the palette as it was */
            give_back();
            s_active = s_fast = s_held = s_space = s_taken = s_ignore = 0;
        }
        return;
    }
    begin();
    s_frame++;

    /* FIRE: a tap toggles the speed, a hold pauses; SPACE toggles too */
    if (s_ignore) {
        if (!_fire)
            s_ignore = 0;
    } else if (_fire) {
        if (!s_held) {
            s_held = 1;
            s_holdFrames = 0;
        } else if (s_holdFrames < 0xFFFF)
            s_holdFrames++;
    } else if (s_held) {
        s_held = 0;
        if (s_holdFrames < kTapFrames)
            s_fast ^= 1;
    }
#ifdef SWOS_SDL_BUILD
    const uint8_t space = _pauseSkipRequested != 0;
#else
    const uint8_t space = _currentKey == 0x20;
#endif
    if (space && !s_space)
        s_fast ^= 1;
    s_space = space;

    SeasonLoop_Draw();
#ifdef SWOS_SDL_BUILD
    {   /* SWOS_TEST_LOOP_SHOT=<n> (the rigs): a screenshot of the loop's n-th frame */
        const char *e = getenv("SWOS_TEST_LOOP_SHOT");
        if (e && (uint32_t)atoi(e) == s_frame) {
            extern void Platform_RequestScreenshot(void);
            Platform_RequestScreenshot();
        }
    }
#endif
}
