/*
 * mod_display2020.c -- SWOS 2020's HUD display, as a canonical mod (bin/mods/display2020; brought
 * into OpenSWOS 2026-11-10 with Playaveli's slug and uuid; "SWOS 2020 HUD display" since 2026-12-04,
 * when the scoreboard mod became its SCOREBOARD -- src/mod_scoreboard.c). SWOS 2020's
 * --new-scoreboard, --new-show-result and --remove-darken-banner, as its settings (OPTIONS -> SETTINGS
 * -> DISPLAY; SWOS.ini [mod.display2020]):
 *
 *   scoreboard = top-left | top-right | bottom-left | bottom-right         (src/mod_scoreboard.c)
 *   style = on | off     the game style, small under the result's score (style_drawn)
 *   band: the scoreboard's box and the statistics' rows (gridDraw) as the result's band, below
 *   clock = compact | full | original, names = players | teams     (src/mod_scoreboard.c)
 *   kits = on | off      on the result (half time, full time, a goal) each side's kit, 10 x 15
 *                        (Redhair's drawing), above its team's name at the score's end of it. Till
 *                        2026-12-29 SWOS 2020's --new-show-result: the scoreboard's kits at twice
 *                        their size, far out under the flags.
 *   Online the players' names are small under their teams' on the result, always.
 *   band = smooth | game | off
 *                        the result's band: "smooth" darkened evenly across the width (SWOS 2020's
 *                        drawDarkenRect over the wide screen's sides, render.cpp:4183), in place
 *                        of the Amiga's checker baked into its grid sprites; "game" the game's own
 *                        grid; "off" no band at all -- SWOS 2020's --remove-darken-banner, which
 *                        turns its darkening off (render.cpp:4180), with the grid gone too so
 *                        nothing darkens the pitch under the result.
 *
 * SWOS 2020's scoreboard (--new-scoreboard; SWOS United's first display2020 drew its top-left
 * corner) is the scoreboard mod's (src/mod_scoreboard.c, every corner): not drawn here twice.
 *
 * How: the engine's hooks (include/mod_api.h). spriteDraw leaves the grid sprites out of the
 * picture (band smooth or off), notes the band's rows (and the frame buffer's pixels there before
 * the result's text) and moves the names; frameUnder (under the other mods: the flags go over it)
 * draws the band's darkening and the kits into an RGBA layer the picture's size, over the finished
 * picture through gfx.h -- either presenter. Halving a colour is black at half alpha over it; the
 * band's text (what changed in the frame buffer since the snapshot, or what the HUD layer holds
 * with the sub-pixel scroll on) is left clear, so it stays bright. Drawing only: no sprite, no match
 * state changes. SDL builds.
 */
#include "team_colors.h"
#include "mod_api.h"
#include "mod_hudbox.h"

#ifdef SWOS_SDL_BUILD
#include "mod_micro.h"
#include "netplay_lobby.h"
#include "netplay_match.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_types.h"
#include "display.h"            /* _screen_width, _screen_height, FRONTBUFFER_ROW_STRIDE_BYTES */
#include "gfx.h"
#include "platform_sdl.h"       /* Platform_FrameShown, Platform_HudLayerBuffer, Platform_PaletteRgb */

#define SLUG "display2020"

extern TeamGame  _topTeamInGame, _bottomTeamInGame;
extern uint16_t  _trainingGame, _replayState;
extern uint16_t  _playGame;
extern volatile uintptr_t _frontbufferBasePtr;
extern Sprite    _team1NameSprite, _team2NameSprite;
extern Sprite    _gridUpperRowLeftSprite, _gridUpperRowRightSprite, _gridMiddleRowLeftSprite,
                 _gridMiddleRowRightSprite, _gridBottomRowLeftSprite, _gridBottomRowRightSprite,
                 _gridUpperRowExtraSprite, _gridMiddleRowExtraSprite, _gridBottomRowExtraSprite;

enum { BAND_SMOOTH, BAND_GAME, BAND_OFF };

static int32_t s_test, s_testBand, s_testKits;     /* SWOS_DISPLAY2020_TEST (below) */

static int32_t kits_on(void) { return ModApi_SettingInt(SLUG, "kits", 0); }
static HudBox s_styleBox;              /* the game style on the result (style_drawn) */
static int32_t style_on(void) { return ModApi_SettingInt(SLUG, "style", 0); }

/* the scoreboard (src/mod_scoreboard.c: the scoreboard mod's until 2026-12-04) */
extern int32_t Scoreboard2020_Sprite(const Sprite *sprite, const SpriteGraphics *gfx, int16_t *x, int16_t *y);
extern void    Scoreboard2020_Drawn(int32_t band, int32_t checker, int32_t parity);
extern int32_t Scoreboard2020_Replay(const int16_t goals[2], const int16_t first[2], int32_t minute,
                                     int32_t band, int32_t checker, int32_t parity);
extern void    Scoreboard2020_Kept(void);
extern void    Scoreboard2020_Present(void);
extern void    Scoreboard2020_Frame(void);
extern void    Scoreboard2020_Init(void);

static int32_t band_mode(void)
{
    const char *b = ModApi_Setting(SLUG, "band", "smooth");
    return strcmp(b, "game") == 0 ? BAND_GAME : strcmp(b, "off") == 0 ? BAND_OFF : BAND_SMOOTH;
}

/* When the match last drew its sprites. `_playGame` is match state and stays set when a live match
 * ends early and goes back to the lobby, so the band is drawn only while the match is still drawing
 * (or paused: frameKept) -- the HUD layer's 100 ms rule (platform_sdl.c). */
static uint64_t s_drawnMs;

/* The match's last frame is drawn with `_playGame` already 0 -- the final whistle, or online the
 * session's end, which can come with the statistics up -- and that frame stays on the screen while
 * the match fades out (game_loop.c end_of_match_flow), online after the session has closed too.
 * Still the match's: its statistics get the band, not the game's grid (the grid came up there,
 * after a whole match of the band). */
static int32_t match_drawing(void) { return _playGame || ModApi_InMatch(); }

/* The match is over and its last frame fades out (matchEnded until the fade is done): the band
 * stays on it. */
static int32_t s_endFade;
extern volatile uint16_t _fadeState;

static int32_t fresh(void)
{
    if (s_endFade) {
        if (_fadeState != 0 || ModApi_InMatch())
            return s_drawnMs != 0;
        s_endFade = 0;                  /* (faded out: the menus come, without it) */
        s_drawnMs = 0;
    }
    if (!_playGame && ModApi_InMatch())
        return s_drawnMs != 0;          /* (its last frame, held while an online match's session ends) */
    return s_drawnMs && Platform_NowMs() - s_drawnMs <= 100;
}

static void match_ended(const ModMatchResult *result)
{
    (void)result;
    s_endFade = s_drawnMs != 0;
}

static void frame_kept(void)
{
    if (s_drawnMs)
        s_drawnMs = Platform_NowMs();
    Scoreboard2020_Kept();
    HudBox_Kept(&s_styleBox);
}

/* ---- the layer: RGBA, the picture's size, drawn over it ---- */

static uint32_t   *s_layer;                     /* 0xAARRGGBB, _screen_width a row */
static int32_t     s_layerW, s_layerH;
static GfxTexture *s_tex;
static int32_t     s_texW, s_texH;
static uint8_t    *s_rgba;                      /* (the texture's bytes: R, G, B, A) */
static int32_t     s_dirty;                     /* the layer holds something this frame */

static int32_t layer_ready(void)
{
    if (s_layer && s_layerW == _screen_width && s_layerH == _screen_height)
        return 1;
    free(s_layer);
    free(s_rgba);
    s_layerW = _screen_width;
    s_layerH = _screen_height;
    s_layer = (uint32_t *)calloc((size_t)s_layerW * s_layerH, 4);
#ifdef SWOS_OGXBOX_BUILD
    s_rgba = NULL;                  /* (no texture there: frame_under_layer) */
    return s_layer != NULL;
#else
    s_rgba = (uint8_t *)malloc((size_t)s_layerW * s_layerH * 4);
    return s_layer && s_rgba;
#endif
}

static uint32_t argb_of(int32_t index)
{
    uint8_t r, g, b;
    Platform_PaletteRgb(index & 0xFF, &r, &g, &b);
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

static void put(int32_t x, int32_t y, uint32_t c)
{
    if (x >= 0 && y >= 0 && x < s_layerW && y < s_layerH)
        s_layer[(uint32_t)y * (uint32_t)s_layerW + (uint32_t)x] = c;
}

/* The result's kits (Redhair's drawing, 2026-12-29): '1' the shirt's colour, '2' its second, '3' the
 * shorts, '4' the socks, '+' the shadow. By the shirt's kind: sleeves (the first colour the
 * sleeves', then the other way about), stripes, hoops. */
enum { kKitW = 10, kKitH = 15 };
static const char *const k_shirt[4][6] = {
    { "112222211.", "112222211+", ".+22222+++", "..22222+..", "..22222+..", "..22222+.." },
    { "221111122.", "221111122+", ".+11111+++", "..11111+..", "..11111+..", "..11111+.." },
    { "111212111.", "221212122+", ".+12121+++", "..12121+..", "..12121+..", "..12121+.." },
    { "211111112.", "212222212+", ".+11111+++", "..22222+..", "..11111+..", "..22222+.." },
};
static const char *const k_below[kKitH - 6] = {
    "...+++++..", "..33333...", "..33333+..", "..33+33+..", "...++.++..", "..........",
    "..44.44...", "..44+44+..", "...++.++..",
};
enum { kShadow = 8 };                           /* (the match fonts' shadow, 2 their white) */

static void kit(int32_t x, int32_t y, const TeamGame *t)
{
    for (int32_t j = 0; j < kKitH; j++)
        for (int32_t i = 0; i < kKitW; i++) {
            const char c = (j < 6 ? k_shirt[(uint16_t)t->prShirtType & 3][j] : k_below[j - 6])[i];
            const int32_t col = c == '1' ? TeamColors_PartEntry(t, 0, (uint16_t)t->prShirtCol, 0)
                              : c == '2' ? TeamColors_PartEntry(t, 1, (uint16_t)t->prStripesCol, 0)
                              : c == '3' ? TeamColors_PartEntry(t, 2, (uint16_t)t->prShortsCol, 0)
                              : c == '4' ? TeamColors_PartEntry(t, 3, (uint16_t)t->prSocksCol, 0)
                              : c == '+' ? kShadow : -1;    /* (a kit variant in its own entry) */
            if (col >= 0)
                put(x + i, y + j, argb_of(col));
        }
}

/* ---- the players' names, online ----
 * Kept while the match is shown: the session can close before its last picture goes. */
static char s_players[2][64];

static void players_note(void)
{
    for (int32_t i = 0; i < 2; i++) {
        const LobbyPlayer *p = NetplayMatch_IsLive() ? NetplayLobby_Player(i + 1) : NULL;
        if (p && p->name[0])
            snprintf(s_players[i], sizeof s_players[i], "%s", p->name);
    }
}
const char *Display2020_PlayerName(int32_t side) { return s_players[side & 1]; }

/* ---- the result's band ----
 * DrawQueuedSprites leaves the grid sprites out and notes their rows, with the frame buffer's
 * pixels there before the result's text; at the present the band is darkened wherever the text did
 * not draw, and the kits go over it. Two copies, one per frame buffer (the game draws into one
 * while the other is presented). */
enum { kRects = 24, kRaise = 7 };
typedef struct {
    uintptr_t fb;                   /* the frame buffer it was drawn into */
    int32_t   n;                    /* its boxes: the result's band (its rows, the whole width) and */
    struct { int16_t x0, y0, x1, y1; } r[kRects];   /* the statistics' rows; x1, y1 exclusive */
    int32_t   y0, y1;               /* the rows they cover, y1 exclusive; y1 <= y0: none */
    uint8_t  *snap;                 /* the frame buffer's pixels there before the text */
} Band;
static Band s_band[3];              /* (the frame's two buffers, and the Xbox's layer over the figures:
                                     *  the statistics there with smooth motion, Platform_OverLayerBegin) */
extern uintptr_t Platform_OverLayerBuffer(void);
extern const uint8_t *Platform_OverLayerShown(void);

static int32_t wide_layout(void) { return _screen_width >= 400; }

static Band *band_for(uintptr_t fb, int32_t take)
{
    int32_t i;
    if (!fb)
        return NULL;
    for (i = 0; i < 3; i++)
        if (s_band[i].fb == fb)
            return &s_band[i];
    if (!take)
        return NULL;
    {   /* (a free one, or the one covering the fewest rows) */
        int32_t k = 0;
        for (i = 0; i < 3 && s_band[i].fb; i++)
            if (s_band[i].y1 - s_band[i].y0 < s_band[k].y1 - s_band[k].y0)
                k = i;
        if (i == 3)
            i = k;
    }
    s_band[i].fb = fb;
    s_band[i].y0 = s_band[i].y1 = 0;
    s_band[i].n = 0;
    return &s_band[i];
}

static int32_t is_grid(const Sprite *spr)
{
    return spr == &_gridUpperRowLeftSprite || spr == &_gridUpperRowRightSprite ||
           spr == &_gridMiddleRowLeftSprite || spr == &_gridMiddleRowRightSprite ||
           spr == &_gridBottomRowLeftSprite || spr == &_gridBottomRowRightSprite ||
           spr == &_gridUpperRowExtraSprite || spr == &_gridMiddleRowExtraSprite ||
           spr == &_gridBottomRowExtraSprite;
}

/* A box of the band: noted, and the frame buffer there copied as it is before the text over it.
 * The same box again (the statistics drawn again over a paused frame, the text on it already) is
 * not copied again. 0: the game's own grid, then. */
static int32_t band_box(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    Band *b = band_for(_frontbufferBasePtr, 1);
    if (!b->snap)
        b->snap = (uint8_t *)malloc((size_t)PITCH_VIEW_MAX_WIDTH * 288);
    if (!b->snap)
        return 0;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > _screen_width) x1 = _screen_width;
    if (y1 > _screen_height) y1 = _screen_height;
    if (x1 <= x0 || y1 <= y0)
        return 1;
    for (int32_t i = 0; i < b->n; i++)
        if (b->r[i].x0 == x0 && b->r[i].y0 == y0 && b->r[i].x1 == x1 && b->r[i].y1 == y1)
            return 1;
    if (b->n == kRects)
        return 0;
    for (int32_t r = y0; r < y1; r++)
        memcpy(b->snap + (size_t)r * _screen_width + x0,
               (const uint8_t *)_frontbufferBasePtr + (size_t)r * FRONTBUFFER_ROW_STRIDE_BYTES + x0,
               (size_t)(x1 - x0));
    b->r[b->n].x0 = (int16_t)x0; b->r[b->n].y0 = (int16_t)y0;
    b->r[b->n].x1 = (int16_t)x1; b->r[b->n].y1 = (int16_t)y1;
    b->n++;
    if (b->y1 <= b->y0) {
        b->y0 = y0;
        b->y1 = y1;
    } else {
        if (y0 < b->y0) b->y0 = y0;
        if (y1 > b->y1) b->y1 = y1;
    }
    return 1;
}

/* A grid sprite of the result: left out, its rows -- the whole width -- the band's. It starts kRaise
 * rows higher on a narrow screen, and on a wide one with the kits, which stand 4 rows over the grid. */
static int32_t band_grid(int16_t y, int32_t h)
{
    return band_box(0, y - (wide_layout() && !kits_on() ? 0 : kRaise), _screen_width, y + h);
}

/* The band of the frame shown: black at half alpha (a colour halved) on every pixel the result's
 * text did not draw -- the frame buffer's, against the snapshot, and the HUD layer's (the text is
 * there with the sub-pixel scroll on). */
static int32_t draw_band_on(const uint8_t *fb8, const uint8_t *hud);

static int32_t draw_band(void)
{
    const uint8_t *hud = Platform_HudLayerBuffer();
    if (!fresh())
        return 0;
    /* (the frame, and the layer over its figures where the statistics are with smooth motion) */
    const int32_t frame = draw_band_on(Platform_FrameShown(), hud);
    return draw_band_on(Platform_OverLayerShown(), hud) | frame;
}

static int32_t draw_band_on(const uint8_t *fb8, const uint8_t *hud)
{
    const Band *b = fb8 ? band_for((uintptr_t)fb8, 0) : NULL;
    if (!b || !b->n)
        return 0;
    for (int32_t i = 0; i < b->n; i++)
        for (int32_t y = b->r[i].y0; y < b->r[i].y1 && y < s_layerH; y++) {
            const uint8_t *now = fb8 + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES;
            const uint8_t *was = b->snap + (size_t)y * _screen_width;
            const uint8_t *h = hud ? hud + (size_t)y * _screen_width : NULL;
            uint32_t *p = s_layer + (size_t)y * s_layerW;
            const int32_t x1 = b->r[i].x1 < s_layerW ? b->r[i].x1 : s_layerW;
            for (int32_t x = b->r[i].x0; x < x1; x++)
                if (now[x] == was[x] && !(h && h[x]))
                    p[x] = 0x80000000u;
        }
    s_testBand++;
    return 1;
}

/* Over and under the team names, each at the end of its name that is by the score -- where the
 * scorers' lines end and start (game_state.c ShowResult) -- so in one place whatever the names,
 * the goals and the screen: the kits (the setting), and online the players' names. */
static void checker_of(const SpriteGraphics *g, int32_t *index, int32_t *parity);
static int16_t s_name2X;                /* team 2's name's left edge on the screen */

static void dot_layer(void *ctx, int32_t x, int32_t y, int32_t ink)
{
    (void)ctx;
    put(x, y, argb_of(ink ? 2 : kShadow));
}

/* The game's own grid under the kits: carried on upwards as the smooth band is (band_grid). */
static int16_t s_gridX, s_gridY, s_gridSeen;    /* its first tile's place this frame, */
static int32_t s_gridIndex, s_gridParity;       /* and its colour (checker_of) */

static void raise_grid(void)
{
    const int32_t idx = s_gridIndex, par = s_gridParity;
    if (band_mode() != BAND_GAME || !s_gridSeen || !idx)
        return;
    for (int32_t y = s_gridY - kRaise; y < s_gridY; y++)
        for (int32_t x = 0; x < s_layerW; x++)
            if (((x - s_gridX + y - s_gridY) & 1) == par)
                put(x, y, argb_of(idx));
}

static int32_t draw_sides(void)
{
    ModResultBanner rb;
    const int32_t kits = kits_on(), named = s_players[0][0] && s_players[1][0];
    if (!(kits || named) || _replayState || _trainingGame || !fresh() || !ModApi_ResultBanner(&rb))
        return 0;
    const int32_t x2 = s_name2X, end1 = x2 - 65;        /* (team 1's: the column after its last) */
    if (kits) {
        const int32_t y = rb.nameTop - 18;
        raise_grid();
        kit(end1 - (kKitW - 1), y, &_topTeamInGame);
        kit(x2, y, &_bottomTeamInGame);
        s_testKits++;
    }
    if (named) {
        char name[2][64];
        for (int32_t i = 0; i < 2; i++)
            Micro_Fit(name[i], (int32_t)sizeof name[i], s_players[i], 120);
        Micro_Text(end1 - Micro_Width(name[0]), rb.nameTop + 8, name[0], dot_layer, NULL);
        Micro_Text(x2, rb.nameTop + 8, name[1], dot_layer, NULL);
    }
    return 1;
}

/* The game's grid (SPR_SQUARE_GRID, the statistics' tiles): its one colour and the (x + y) & 1 of
 * its pixels -- the scoreboard's box with the band "game". */
static void grid_checker(int32_t *index, int32_t *parity)
{
    extern uint8_t *_spriteGraphicsPtr;
    checker_of(_spriteGraphicsPtr ? ((SpriteGraphics **)_spriteGraphicsPtr)[1093] : NULL, index, parity);
}

static void checker_of(const SpriteGraphics *g, int32_t *index, int32_t *parity)
{
    *index = 0;
    *parity = 0;
    const uint8_t *d = g ? (const uint8_t *)(uintptr_t)g->sprData : NULL;
    for (int32_t y = 0; d && y < g->nlines && y < 2; y++)
        for (int32_t x = 0; x < g->pixWidth && x < 2; x++)
            if (d[(size_t)y * g->wquads * 16 + x]) {
                *index = d[(size_t)y * g->wquads * 16 + x];
                *parity = (x + y) & 1;
                return;
            }
}

/* The game style on the result (Redhair, 2026-12-04: every style runs at 60 now, so which one it is
 * is no longer seen in how it moves): small, centred under the band's middle row. */
static char   s_styleText[16];
static int16_t s_gridBottom;            /* the result's grid sprites' last row this frame, 0 none */

static void style_contents(void *ctx)
{
    (void)ctx;
    ModApi_DrawText(0, 0, 2 /* kWhiteText2 */, s_styleText, 1);
}

static void style_drawn(void)
{
    extern int _gGameplayStyle;
    static const char *const k[] = { "AMIGA", "PC DOS", "XBLA", "AMIGA 60", "MOON" };
    ModResultBanner rb;
    if (!style_on() || _replayState || !ModApi_InMatch() || ModApi_InReplay() || !ModApi_ResultBanner(&rb) ||
        _gGameplayStyle < 0 || _gGameplayStyle >= (int)(sizeof k / sizeof k[0])) {
        HudBox_Off(&s_styleBox);
        return;
    }
    snprintf(s_styleText, sizeof s_styleText, "%s", k[_gGameplayStyle]);
    const int32_t w = ModApi_TextWidth(s_styleText, 1), h = 7;
    int32_t sw = 0, sh = 0;
    ModApi_ScreenSize(&sw, &sh);
    const int32_t bottom = s_gridBottom > 0 && s_gridBottom < sh ? s_gridBottom : sh;     /* (the band */
    const int32_t y = bottom - h - 3;                                                       /*  can go on below) */
    HudBox_Draw(&s_styleBox, (rb.left + rb.right - w) / 2, y, w, h, HUDBOX_CLEAR, 0, 0, 0, style_contents, NULL);
}

/* ---- the hooks ---- */
static void frame_under_layer(void);

static void sprites_begin(void)
{
    s_gridBottom = 0;
    s_gridSeen = 0;
    Band *b = band_for(_frontbufferBasePtr, 1);
    b->y0 = b->y1 = 0;
    b->n = 0;
    if ((b = band_for(Platform_OverLayerBuffer(), 0)) != NULL) {     /* (cleared for this frame too) */
        b->y0 = b->y1 = 0;
        b->n = 0;
    }
    s_drawnMs = match_drawing() ? Platform_NowMs() : 0;
    s_endFade = 0;
}

static int32_t sprite_draw(const Sprite *spr, const SpriteGraphics *gfx, int16_t *x, int16_t *y)
{
    if (Scoreboard2020_Sprite(spr, gfx, x, y))
        return 1;
    if (!match_drawing())
        return 0;
    if (spr == &_team2NameSprite) {
        s_name2X = *x;
        return 0;
    }
    if (gfx && is_grid(spr)) {
        const int32_t mode = band_mode();
        if (*y + gfx->nlines > s_gridBottom)
            s_gridBottom = (int16_t)(*y + gfx->nlines);
        if (!s_gridSeen || *y < s_gridY) {
            s_gridX = *x;
            s_gridY = *y;
            s_gridSeen = 1;
            checker_of(gfx, &s_gridIndex, &s_gridParity);
        }
        if (mode == BAND_OFF)
            return 1;                               /* (no band: the result's text on the pitch) */
        if (mode == BAND_SMOOTH)
            return band_grid(*y, gfx->nlines);
    }
    return 0;
}

/* The statistics' rows (mod_api.h gridDraw), as the result's band: smooth, the game's, or none. */
static int32_t grid_draw(int16_t x, int16_t y, int16_t w, int16_t h)
{
    const int32_t mode = band_mode();
    if (!match_drawing() || mode == BAND_GAME)
        return 0;
    if (mode == BAND_OFF)
        return 1;
    s_drawnMs = Platform_NowMs();       /* (the statistics over a paused frame: drawn, so fresh) */
    return band_box(x, y, x + w, y + h);
}

/* A whole-match replay's frame: the score clock, as in a match. 0: the game's own score and clock
 * (the mod off, or the ORIGINAL clock). */
int32_t Display2020_Replay(const int16_t goals[2], const int16_t first[2], int32_t minute)
{
    extern int32_t Mods_IsOn(const char *slug);
    const int32_t mode = band_mode();
    int32_t idx = 0, par = 0;
    if (!Mods_IsOn(SLUG) || minute < 0)
        return 0;
    if (mode == BAND_GAME)
        grid_checker(&idx, &par);
    return Scoreboard2020_Replay(goals, first, minute, mode == BAND_GAME ? 1 : mode == BAND_OFF ? 2 : 0, idx, par);
}

static void match_drawn(void)
{
    const int32_t mode = band_mode();
    int32_t idx = 0, par = 0;
    players_note();
    if (mode == BAND_GAME)
        grid_checker(&idx, &par);
    Scoreboard2020_Drawn(mode == BAND_GAME ? 1 : mode == BAND_OFF ? 2 : 0, idx, par);
    style_drawn();
}

static void frame_under(void)
{
    if (!(match_drawing() || s_endFade))
        s_players[0][0] = s_players[1][0] = '\0';       /* (the match and its last picture are gone) */
    frame_under_layer();
    Scoreboard2020_Present();
    if (ModApi_InMatch() && !ModApi_InReplay())
        HudBox_Present(&s_styleBox);
}

static void frame_under_layer(void)
{
    if (!(match_drawing() || s_endFade) || !layer_ready())
        return;                         /* (the match's last frame fading out: still the band's) */
    if (s_dirty) {
        memset(s_layer, 0, (size_t)s_layerW * s_layerH * 4);
        s_dirty = 0;
    }
    s_dirty |= draw_band();
    s_dirty |= draw_sides();
    if (!s_dirty)
        return;
    {   /* The Xbox with the picture moving under the HUD (smooth motion): into the HUD's layer, with
         * its alpha, under what is there -- the band is only where the HUD's text is not, the kits
         * are opaque -- so it stays where the HUD is, as a PC draws it over the presented picture. */
        extern uint32_t *Platform_OverlayLayer(int *pitch_px);
        extern void Platform_LayerRect(int x, int y, int w, int h);
        int lp = 0;
        uint32_t *L = Platform_OverlayLayer(&lp);
        if (L) {
            int32_t bx0 = s_layerW, by0 = s_layerH, bx1 = 0, by1 = 0;
            for (int32_t y = 0; y < s_layerH; y++) {
                const uint32_t *src = s_layer + (size_t)y * s_layerW;
                uint32_t *dst = L + (size_t)y * lp;
                for (int32_t x = 0; x < s_layerW; x++) {
                    const uint32_t v = src[x], a = v >> 24;
                    if (!a)
                        continue;
                    dst[x] = a == 255 ? v : (a << 24) | ((((v >> 16) & 0xFF) * a / 255) << 16) |
                                            ((((v >> 8) & 0xFF) * a / 255) << 8) | ((v & 0xFF) * a / 255);
                    if (x < bx0) bx0 = x;
                    if (x >= bx1) bx1 = x + 1;
                    if (y < by0) by0 = y;
                    by1 = y + 1;
                }
            }
            if (bx1 > bx0)
                Platform_LayerRect(bx0, by0, bx1 - bx0, by1 - by0);
            return;
        }
    }
#ifdef SWOS_OGXBOX_BUILD
    {   /* The picture standing still (the match's last frame held, the camera's motion over): no HUD
         * layer, its text goes into the frame -- and so does this, by hand. The texture below wants
         * 530 KB more, which the end of an online match does not have: the statistics stood on the
         * pitch without their band (2026-12-23). */
        extern uint32_t *Platform_DirectFrame(int *pitch_px);
        int fp = 0;
        uint32_t *F = Platform_DirectFrame(&fp);
        if (F) {
            /* (the frame is write-combined memory: a read a pixel at a time took 18 ms of the band,
             *  so a row's part is taken out sixteen bytes at a time and mixed in the cache) */
            static uint32_t row[1024] __attribute__((aligned(16)));
            for (int32_t y = 0; y < s_layerH && s_layerW <= 1024; y++) {
                const uint32_t *src = s_layer + (size_t)y * s_layerW;
                uint32_t *dst = F + (size_t)y * fp;
                int32_t x0 = 0, x1 = s_layerW;
                while (x0 < x1 && !(src[x0] >> 24))
                    x0++;
                while (x1 > x0 && !(src[x1 - 1] >> 24))
                    x1--;
                if (x0 >= x1)
                    continue;
                x0 &= ~3;
                x1 = (x1 + 3) & ~3;             /* (the frame's rows are wider: whole 64 bytes) */
                if (x1 > s_layerW)
                    x1 = s_layerW;
                if (((uintptr_t)dst & 15) == 0)
                    for (int32_t x = x0; x < x1; x += 4)
                        __asm__ volatile("movaps %1, %%xmm0\n\tmovaps %%xmm0, %0"
                                         : "=m"(*(uint32_t(*)[4])(row + x)) : "m"(*(const uint32_t(*)[4])(dst + x)) : "xmm0");
                else
                    memcpy(row + x0, dst + x0, (size_t)(x1 - x0) * 4);
                for (int32_t x = x0; x < x1; x++) {
                    const uint32_t v = src[x], a = v >> 24, na = 255 - a, d = row[x];
                    if (a == 0x80 && !(v & 0xFFFFFFu))      /* (the band: black, half) */
                        row[x] = 0xFF000000u | ((d >> 1) & 0x7F7F7Fu);
                    else if (a)
                        row[x] = 0xFF000000u | ((((v >> 16) & 0xFF) * a + ((d >> 16) & 0xFF) * na) / 255) << 16 |
                                 ((((v >> 8) & 0xFF) * a + ((d >> 8) & 0xFF) * na) / 255) << 8 |
                                 ((v & 0xFF) * a + (d & 0xFF) * na) / 255;
                }
                memcpy(dst + x0, row + x0, (size_t)(x1 - x0) * 4);
            }
        }
        return;
    }
#endif
    if (!s_tex || s_texW != s_layerW || s_texH != s_layerH) {
        if (s_tex)
            Gfx_DestroyTexture(s_tex);
        s_tex = Gfx_CreateTexture(s_layerW, s_layerH, 0);
        s_texW = s_layerW;
        s_texH = s_layerH;
        if (!s_tex)
            return;
    }
    for (int32_t i = 0; i < s_layerW * s_layerH; i++) {     /* ARGB -> R, G, B, A bytes */
        const uint32_t v = s_layer[i];
        s_rgba[i * 4 + 0] = (uint8_t)(v >> 16);
        s_rgba[i * 4 + 1] = (uint8_t)(v >> 8);
        s_rgba[i * 4 + 2] = (uint8_t)v;
        s_rgba[i * 4 + 3] = (uint8_t)(v >> 24);
    }
    Gfx_UpdateTexture(s_tex, s_rgba, s_layerW * 4);
    {
        const GfxSpace space = Gfx_Space();
        const GfxBlend blend = Gfx_Blend();
        Gfx_SetSpace(GFX_SPACE_PICTURE);
        Gfx_SetBlend(GFX_BLEND_ALPHA);
        Gfx_DrawTexture(s_tex, NULL, NULL);
        Gfx_SetBlend(blend);
        Gfx_SetSpace(space);
    }
}

/* SWOS_DISPLAY2020_TEST=1 (with SWOS_MOD_MATCH_TEST=1, whose match has the kick-off's result up):
 * at frame 600 PASS when, by its settings, the band and the kits were drawn -- or, band game/off
 * and kits off, were not. */
static void match_frame(void)
{
    Scoreboard2020_Frame();
    if (!s_test || ModApi_MatchFrames() != 600)
        return;
    const int32_t wantBand = band_mode() == BAND_SMOOTH, wantKits = kits_on();
    const int32_t ok = (s_testBand > 0) == wantBand && (s_testKits > 0) == wantKits;
    fprintf(stdout, "DISPLAY2020 TEST %s: band %s drawn %d times, kits %s drawn %d times\n", ok ? "PASS" : "FAIL",
            ModApi_Setting(SLUG, "band", "smooth"), (int)s_testBand, wantKits ? "on" : "off", (int)s_testKits);
    exit(ok ? 0 : 1);
}

static void init(void)
{
    s_test = getenv("SWOS_DISPLAY2020_TEST") != NULL;
    Scoreboard2020_Init();
    {   /* The scoreboard mod became this mod's SCOREBOARD (2026-12-04): once, from what was on --
         * the old mod's corner, or none; with only the scoreboard on before, the result as the game
         * has it (no kits, no style; the bands smooth: the scoreboard's box as it was). */
        extern int32_t Mods_LegacyScoreboard(void);
        const int32_t was = Mods_LegacyScoreboard();
        const char *board;
        if ((was & 4) && !ModApi_Setting(SLUG, "scoreboard", NULL)) {
            ModApi_SetSetting(SLUG, "scoreboard", (was & 1) ? ModApi_Setting("scoreboard", "corner", "top-left") : "off");
            if (!(was & 2)) {
                ModApi_SetSetting(SLUG, "kits", "off");
                ModApi_SetSetting(SLUG, "style", "off");
            }
            fprintf(stderr, "[display2020] scoreboard: %s (the scoreboard mod's, now this mod's)%s\n",
                    ModApi_Setting(SLUG, "scoreboard", ""), (was & 2) ? "" : "; kits and style off (this mod was)");
        }
        /* SCOREBOARD's OFF is SCORE CLOCK's ORIGINAL (2026-12-29): the corner is a setting of its own. */
        if ((board = ModApi_Setting(SLUG, "scoreboard", NULL)) != NULL && strcmp(board, "off") == 0) {
            ModApi_SetSetting(SLUG, "clock", "original");
            ModApi_SetSetting(SLUG, "scoreboard", "top-left");
        }
    }
}

const ModDef ModDef_display2020 = {
    .slug = SLUG,
    .init = init,
    .frameUnder = frame_under,      /* under the flags mod and the rest: the band is shading */
    .spritesBegin = sprites_begin,
    .spriteDraw = sprite_draw,
    .gridDraw = grid_draw,
    .matchDrawn = match_drawn,
    .frameKept = frame_kept,
    .matchEnded = match_ended,
    .matchFrame = match_frame,
};

#endif /* SWOS_SDL_BUILD */
