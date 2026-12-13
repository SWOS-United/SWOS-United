/*
 * mod_dosmenus.c -- the dosmenus mod (bin/mods/dosmenus; canonical, on by default since 2026-11-08): the menus'
 * buttons shaded as the PC game shades them. SDL only. Needs the PC game's data (grafs_dos/
 * FILL.256, which the setup installs from the player's own copy); without it, nothing changes.
 *
 * HOW THE PC GAME DOES IT (swos.asm DrawEmptyMenuItem): FILL.256 is a 320 x 200 map of shades
 * 0-31 -- a dithered gradient, dark at the bottom left to bright at the top right -- followed by
 * the menus' 256-colour palette, in which each of eight ramps is 32 shades of one colour. A box
 * of menu colour c is drawn pixel by pixel as ramp menuItemColorTable[c] plus the map's shade at
 * that pixel; a box one pixel wide or tall (a frame's line) is drawn flat: the palette's colour
 * of that number (outerFrameColorsTable's pairs: 180 and 72 grey). So a button's shading
 * depends on where it is on the screen, and the buttons' gradients line up across the menu.
 *
 * HERE: the engine says which boxes it fills (ModDef menuFill, menuDrawBegin when the whole menu
 * is drawn again); each frame the window shows, every pixel of those boxes that still has the box's
 * colour (the text and pictures on it have others) is painted over the picture in the PC game's
 * colour for that place, and every line's in its flat colour (colour 0's lines, which clear, left) -- the 336 x 256 menu mapped onto the 320 x 200 shade map. Drawing only.
 *
 * F5 (ModApi_AddHotkey; [mod.dosmenus] hotkey to change it) switches between the PC shading and
 * the Amiga's flat menus while the game runs -- Playa's ask, 2026-11-08 -- and the game's own menu
 * background with them (background_follows). Not remembered: each
 * start shows the look [mod.dosmenus] look says -- amiga | pc, the SWOS United Launcher's "Menu
 * style" (launcher options, agent A), on this mod's page and APPEARANCE OPTIONS' MENU BUTTON LOOK, which
 * change it at once -- and without that line the game's own, PROJECT_MENU_LOOK_AMIGA
 * (include/project_identity.h: the Amiga's flat menus, in OpenSWOS and SWOS United alike).
 */
#ifdef SWOS_SDL_BUILD

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_api.h"
#include "gfx.h"
#include "display.h"            /* _screen_width, _screen_height, FRONTBUFFER_ROW_STRIDE_BYTES */
#include "swos_io.h"            /* swos_data_path */
#include "project_identity.h"   /* PROJECT_MENU_LOOK_AMIGA */
#include "osk.h"                /* Osk_Panel */

#define SLUG "dosmenus"

extern const uint8_t *Platform_FrameShown(void);
extern int Platform_MenuUnder(int x, int y, uint32_t *rgb, int *alpha);
extern uint8_t *Platform_HudLayerBuffer(void);
extern int EscConfirm_Showing(void);
extern int _menu_draw_x_offset;

/* swos.asm's menuItemColorTable: a menu colour's ramp in the PC menus' palette. */
static const uint8_t k_ramp[16] = { 96, 96, 96, 32, 64, 64, 64, 96, 32, 96, 128, 160, 64, 192, 224, 224 };

enum { kMapW = 320, kMapH = 200, kMaxBoxes = 1024 };   /* (a button: its box, 8 lines) */

static struct {
    int      tried, ok;
    uint8_t  shade[kMapW * kMapH];
    uint8_t  rgb[256][3];       /* the PC menus' palette, 8 bits */
} s_pc;

static struct { int32_t colour, x, y, w, h, dx; } s_box[kMaxBoxes];   /* (dx: the entry's "pc_gradient_dx") */
static int32_t s_boxes;

#ifdef SWOS_OGXBOX_BUILD
static uint32_t   *s_layer;     /* the shaded pixels as RGBA bytes (the texture's), clear elsewhere */
static SDL_Rect    s_dirty;     /* the part of s_layer the last frame painted (w 0: none) */
#else
static uint32_t   *s_layer;     /* ARGB: the shaded pixels, clear elsewhere */
static uint8_t    *s_rgba;
#endif
static int32_t     s_lw, s_lh;
static GfxTexture *s_tex;

static void load_pc(void)
{
    char path[1024];
    FILE *f;
    uint8_t pal[768];
    s_pc.tried = 1;
    f = fopen(swos_data_path("grafs_dos/FILL.256", path, (uint32_t)sizeof path), "rb");
    if (!f) {
        fprintf(stderr, "[dosmenus] no grafs_dos/FILL.256 (the PC game's data): the menus stay flat\n");
        return;
    }
    s_pc.ok = fread(s_pc.shade, 1, sizeof s_pc.shade, f) == sizeof s_pc.shade &&
              fread(pal, 1, sizeof pal, f) == sizeof pal;
    fclose(f);
    for (int i = 0; s_pc.ok && i < 256; i++)
        for (int c = 0; c < 3; c++)
            s_pc.rgb[i][c] = (uint8_t)((pal[i * 3 + c] & 63) * 255 / 63);
    if (!s_pc.ok)
        fprintf(stderr, "[dosmenus] grafs_dos/FILL.256 is not the PC game's: the menus stay flat\n");
}

static int s_amigaLook = PROJECT_MENU_LOOK_AMIGA;  /* F5: the Amiga's flat menus for now */
static char s_lookSetting[8] = "?";                /* [mod.dosmenus] look as last seen */

/* The setting changed (the mod's page, APPEARANCE OPTIONS' MENU BUTTON LOOK; at start): its look now. */
static void follow_setting(void)
{
    const char *v = ModApi_Setting(SLUG, "look", "");
    if (strcmp(v, s_lookSetting) == 0)
        return;
    snprintf(s_lookSetting, sizeof s_lookSetting, "%s", v);
    s_amigaLook = strcmp(v, "pc") == 0 ? 0 : strcmp(v, "amiga") == 0 ? 1 : PROJECT_MENU_LOOK_AMIGA;
}

/* F5 takes the game's own menu background with it: the PC's blue behind the PC's buttons, the
 * Amiga's purple behind the Amiga's (menu_backgrounds.c). Always: the mod is part of SWOS United
 * and has no page to switch it on. For the run, as the look: [graphics] menu_background is not written. Not
 * while a mod shows a picture of its own behind the menus (the Menu backgrounds mod, unless it is
 * set to "off": then the game's own is the one seen and goes with the look) -- nor where the PC look
 * cannot be shown (DosMenus_PcLook: the PC game's data missing), which keeps the Amiga's. */
int DosMenus_PcLook(void);

static void background_follows(void)
{
    extern int32_t ModHooks_MenuBackdrop(const uint8_t **rgba, int32_t *w, int32_t *h);
    extern void MenuBackgrounds_Choose(int which);
    extern int MenuBackdrop_Pick(const uint8_t **rgba, int32_t *w, int32_t *h, int *rule);
    extern int Platform_MenuBackdropOn(void);
    extern void Platform_SetMenuBackdrop(const uint8_t *rgba, int w, int h);
    extern void Platform_SetMenuBackdropRule(int rule);
    const int shown = Platform_MenuBackdropOn();
    const uint8_t *rgba = NULL;
    int32_t w = 0, h = 0;
    int rule = 0;

    if (ModHooks_MenuBackdrop(&rgba, &w, &h) && rgba)
        return;                                 /* (a mod's picture is the one shown) */
    rgba = NULL;
    if (shown)
        Platform_SetMenuBackdrop(NULL, 0, 0);   /* (the picture shown is freed as the other is taken) */
    MenuBackgrounds_Choose(DosMenus_PcLook() ? 1 : 0);
    /* A menu is up: its backdrop now. Otherwise (a match) the next menu's backdrop takes it. */
    if (shown && MenuBackdrop_Pick(&rgba, &w, &h, &rule) && rgba) {
        Platform_SetMenuBackdropRule(rule);
        Platform_SetMenuBackdrop(rgba, w, h);
    }
}

static void toggle_look(void)
{
    s_amigaLook = !s_amigaLook;
    fprintf(stderr, "[dosmenus] menus: %s\n", s_amigaLook ? "Amiga (flat)" : "PC (shaded)");
    background_follows();
}

/* MOON (src/moon_world.c) is the Amiga's: chosen, its menus go flat for as long as it is played, as
 * F5 would switch them -- for the run, nothing written; left, the look before it again (Redhair,
 * 2026-12-10). F5 still switches meanwhile. */
void DosMenus_AmigaWhile(int on)
{
    static int forced, before;
    follow_setting();
    if (on == forced)
        return;
    forced = on;
    if (on) {
        before = s_amigaLook;
        if (s_amigaLook)
            return;
        s_amigaLook = 1;
    } else {
        if (s_amigaLook == before)
            return;
        s_amigaLook = before;
    }
    fprintf(stderr, "[dosmenus] menus: %s (%s)\n", s_amigaLook ? "Amiga (flat)" : "PC (shaded)",
            on ? "MOON's" : "MOON left");
    background_follows();
}

/* The PC look is in force (and the PC game's data there): SetUpTacticsButtons' PC colours. */
int DosMenus_PcLook(void)
{
    follow_setting();
    if (!s_pc.tried)
        load_pc();
    return !s_amigaLook && s_pc.ok;
}

/* A frame line's colour in the PC look: drawn flat, the PC menus' palette's colour of that number
 * (frame_drawn) -- not the Amiga palette's of the same number (colour 4's frame is orange here, brown
 * there). For what is tinted with the frame's colour: an icon well (src/menu_extras.c). 0 in the
 * Amiga look. */
int DosMenus_LineColour(int index, uint8_t *r, uint8_t *g, uint8_t *b)
{
    if (!DosMenus_PcLook())
        return 0;
    *r = s_pc.rgb[index & 255][0];
    *g = s_pc.rgb[index & 255][1];
    *b = s_pc.rgb[index & 255][2];
    return 1;
}

static void init(void)
{
    ModApi_AddHotkey(SLUG, "F5", "switches the menus between the PC's shading and the Amiga's", toggle_look);
}

static void draw_begin(void) { s_boxes = 0; }

static void fill(int32_t colour, int32_t x, int32_t y, int32_t w, int32_t h)
{
    int32_t i;
    if (colour < 0 || colour > 15)
        return;
    for (i = 0; i < s_boxes; i++)       /* the same box again (a redrawn entry): its colour now */
        if (s_box[i].x == x && s_box[i].y == y && s_box[i].w == w && s_box[i].h == h)
            break;
    if (i == s_boxes) {
        if (s_boxes == kMaxBoxes)
            return;
        s_boxes++;
    }
    s_box[i].colour = colour;
    {
        extern int32_t MenuSystem_FillGradientDx(void);
        s_box[i].dx = MenuSystem_FillGradientDx();
    }
    s_box[i].x = x;
    s_box[i].y = y;
    s_box[i].w = w;
    s_box[i].h = h;
}

#ifdef SWOS_OGXBOX_BUILD
/* The original Xbox: the shading straight into the frame it draws in place, or the HUD layer
 * (Platform_DirectFrame, Platform_OverlayLayer), in its own turn of the drawing. */
static int ensure_layer(int32_t w, int32_t h)
{
    if (s_layer && s_lw == w && s_lh == h)
        return 1;
    free(s_layer);
    s_layer = (uint32_t *)calloc((size_t)w * h, 4);
    s_dirty.w = 0;
    if (s_tex)
        Gfx_DestroyTexture(s_tex);
    s_tex = s_layer ? Gfx_CreateTexture(w, h, 0) : NULL;
    if (s_tex)                          /* (all clear to start with: later only the painted part) */
        Gfx_UpdateTexture(s_tex, s_layer, w * 4);
    s_lw = w;
    s_lh = h;
    return s_tex != NULL;
}

static void frame_drawn(void)
{
    const uint8_t *fb;
    int32_t any = 0, stride, xoff, hud = 0;
    follow_setting();
    if (s_amigaLook)
        return;
    if (!s_pc.tried)
        load_pc();
    if (!s_pc.ok || !s_boxes || ModApi_InReplay())
        return;
    if (ModApi_InMatch()) {
        /* In a match only the ESC screen's boxes (QUIT THE MATCH? RESUME / QUIT: esc_confirm.c),
         * which it draws on the HUD layer -- the screen's width, centred, colour 0 clear. */
        if (!EscConfirm_Showing() || !(fb = Platform_HudLayerBuffer()))
            return;
        stride = _screen_width;
        xoff = WIDE_MARGIN;
        hud = 1;
    } else {
        /* The menus, and the screens after a match (REPLAY / EXIT, AFTER THE MATCH). */
        if (!(fb = Platform_FrameShown()))
            return;
        stride = FRONTBUFFER_ROW_STRIDE_BYTES;
        xoff = _menu_draw_x_offset;
    }
    /* Where the frame is drawn in place (the original Xbox), the shading goes straight into it:
     * no layer, no texture, no blend by SDL's software renderer -- the whole cost of the PC look
     * there. Else (and on the HUD layer) through the layer below. */
    extern uint32_t *Platform_DirectFrame(int *pitch_px);
    int dpitch = 0;
    uint32_t *direct = hud ? NULL : Platform_DirectFrame(&dpitch);
    /* (the HUD layer shown with its alpha -- the Xbox's, smooth motion: SDL's drawing goes there
     *  see-through, the figures under it showed through the buttons -- written opaque, itself) */
    extern uint32_t *Platform_OverlayLayer(int *pitch_px);
    extern void Platform_LayerRect(int x, int y, int w, int h);
    int lpitch = 0;
    uint32_t *onLayer = hud ? Platform_OverlayLayer(&lpitch) : NULL;
    if (onLayer) {
        direct = onLayer;
        dpitch = lpitch;
    }
    extern SDL_Color Platform_MenuFadeTint(void);
    const SDL_Color tint = Platform_MenuFadeTint();
    if (!direct && !ensure_layer(_screen_width, _screen_height))
        return;
    if (direct && !onLayer && s_dirty.w) {          /* (the layer's last picture is not drawn any more) */
        for (int32_t y = s_dirty.y; y < s_dirty.y + s_dirty.h; y++)
            memset(s_layer + (size_t)y * s_lw + s_dirty.x, 0, (size_t)s_dirty.w * 4);
        Gfx_UpdateTextureRect(s_tex, &s_dirty, s_layer, s_lw * 4);
        s_dirty.w = 0;
    }
    const int32_t lw = direct ? _screen_width : s_lw, lh = direct ? _screen_height : s_lh;
    if (direct && !onLayer) {
        /* The original Xbox, into the frame itself: the same colours as the loop below, with what
         * is the same across a box or a frame worked out once -- the map's column for each x, the
         * shade's row for each y, whether the menu is see-through or faded at all. Per pixel that
         * loop's divisions and calls cost 3 ms of the main menu's frame (52 fps; 2026-12-04). */
        extern int Platform_MenuSeeThrough(void);
        const int seeThrough = Platform_MenuSeeThrough();
        const int plainTint = tint.r == 255 && tint.g == 255 && tint.b == 255 && tint.a == 255;
        static int16_t mxOf[PITCH_VIEW_MAX_WIDTH + 64];
        for (int32_t b = 0; b < s_boxes; b++) {
            const int32_t c = s_box[b].colour;
            const int32_t line = s_box[b].w == 1 || s_box[b].h == 1;
            if (c == 0 && line)
                continue;
            int32_t x0 = s_box[b].x < 0 ? 0 : s_box[b].x;
            int32_t x1 = s_box[b].x + s_box[b].w > lw ? lw : s_box[b].x + s_box[b].w;
            if (x1 - x0 > (int32_t)(sizeof mxOf / sizeof mxOf[0]))
                x1 = x0 + (int32_t)(sizeof mxOf / sizeof mxOf[0]);
            if (x1 <= x0)
                continue;
            if (!line) {
                const int32_t dx = s_box[b].dx != -32768 ? s_box[b].dx
                                 : 168 - (s_box[b].x - xoff + s_box[b].w / 2);
                for (int32_t x = x0; x < x1; x++) {
                    int32_t mx = (x - xoff + dx) * kMapW / 336;
                    mxOf[x - x0] = (int16_t)(mx < 0 ? 0 : mx >= kMapW ? kMapW - 1 : mx);
                }
            }
            const int32_t ramp = k_ramp[c];
            for (int32_t y = s_box[b].y; y < s_box[b].y + s_box[b].h; y++) {
                if (y < 0 || y >= lh)
                    continue;
                const int32_t my = y * kMapH / 256 < kMapH ? y * kMapH / 256 : kMapH - 1;
                const uint8_t *shadeRow = s_pc.shade + (size_t)my * kMapW;
                const uint8_t *src = fb + (size_t)y * stride;
                uint32_t *o = direct + (size_t)y * dpitch;
                for (int32_t x = x0; x < x1; x++) {
                    if (src[x] != c)
                        continue;
                    const uint8_t *rgb = line ? s_pc.rgb[c] : s_pc.rgb[(ramp + shadeRow[mxOf[x - x0]]) & 255];
                    uint32_t r = rgb[0], g = rgb[1], bl = rgb[2], under;
                    int a;
                    if (seeThrough && Platform_MenuUnder(x, y, &under, &a)) {
                        r  = (r  * (uint32_t)a + ((under >> 16) & 255) * (uint32_t)(255 - a) + 127) / 255;
                        g  = (g  * (uint32_t)a + ((under >> 8) & 255)  * (uint32_t)(255 - a) + 127) / 255;
                        bl = (bl * (uint32_t)a + (under & 255)         * (uint32_t)(255 - a) + 127) / 255;
                    }
                    if (!plainTint) {
                        r = r * tint.r / 255u;
                        g = g * tint.g / 255u;
                        bl = bl * tint.b / 255u;
                        if (tint.a < 255) {
                            const uint32_t d = o[x], ta = tint.a;
                            r  = (r  * ta + ((d >> 16) & 255) * (255 - ta)) / 255u;
                            g  = (g  * ta + ((d >> 8) & 255)  * (255 - ta)) / 255u;
                            bl = (bl * ta + (d & 255)         * (255 - ta)) / 255u;
                        }
                    }
                    o[x] = 0xFF000000u | (r << 16) | (g << 8) | bl;
                }
            }
        }
        return;
    }
    /* Only the boxes' part of the layer is cleared, filled, sent and drawn -- not the whole
     * screen each frame (the Xbox's CPU blends every pixel of it in software). */
    if (!direct)
        for (int32_t y = s_dirty.y; y < s_dirty.y + s_dirty.h; y++)
            memset(s_layer + (size_t)y * s_lw + s_dirty.x, 0, (size_t)s_dirty.w * 4);
    int32_t bx0 = lw, by0 = lh, bx1 = 0, by1 = 0;
    for (int32_t b = 0; b < s_boxes; b++) {
        const int32_t c = s_box[b].colour;
        const int32_t line = s_box[b].w == 1 || s_box[b].h == 1;
        if (c == 0 && (hud || line))
            continue;                   /* (the HUD layer's clear; a line that clears) */
        for (int32_t y = s_box[b].y; y < s_box[b].y + s_box[b].h; y++) {
            if (y < 0 || y >= lh)
                continue;
            /* the menu's 256 rows onto the map's 200 */
            const int32_t my = y * kMapH / 256 < kMapH ? y * kMapH / 256 : kMapH - 1;
            for (int32_t x = s_box[b].x; x < s_box[b].x + s_box[b].w; x++) {
                if (x < 0 || x >= lw || fb[(size_t)y * stride + x] != c)
                    continue;           /* (text, a picture, or the box is gone) */
                /* the menu's 336 columns onto the map's 320 */
                /* as if it stood dx further right; -32768: as if centred across the screen's 336 */
                const int32_t dx = s_box[b].dx != -32768 ? s_box[b].dx
                                 : 168 - (s_box[b].x - xoff + s_box[b].w / 2);
                int32_t mx = (x - xoff + dx) * kMapW / 336;
                mx = mx < 0 ? 0 : mx >= kMapW ? kMapW - 1 : mx;
                const uint8_t *rgb = line ? s_pc.rgb[c]
                                          : s_pc.rgb[(k_ramp[c] + s_pc.shade[my * kMapW + mx]) & 255];
                uint32_t r = rgb[0], g = rgb[1], bl = rgb[2], under;
                int a;
                if (!hud && Platform_MenuUnder(x, y, &under, &a)) {    /* (MENU OPACITY: what shows through) */
                    r  = (r  * (uint32_t)a + ((under >> 16) & 255) * (uint32_t)(255 - a) + 127) / 255;
                    g  = (g  * (uint32_t)a + ((under >> 8) & 255)  * (uint32_t)(255 - a) + 127) / 255;
                    bl = (bl * (uint32_t)a + (under & 255)         * (uint32_t)(255 - a) + 127) / 255;
                }
                if (onLayer) {
                    direct[(size_t)y * dpitch + x] = 0xFF000000u | (r << 16) | (g << 8) | bl;
                    if (x < bx0) bx0 = x;
                    if (x >= bx1) bx1 = x + 1;
                    if (y < by0) by0 = y;
                    if (y >= by1) by1 = y + 1;
                    continue;
                }
                if (direct) {           /* (as SDL drew the layer: the fade's tint, its alpha over the frame) */
                    uint32_t *o = direct + (size_t)y * dpitch + x;
                    r = r * tint.r / 255u;
                    g = g * tint.g / 255u;
                    bl = bl * tint.b / 255u;
                    if (tint.a < 255) {
                        const uint32_t d = *o, ta = tint.a;
                        r  = (r  * ta + ((d >> 16) & 255) * (255 - ta)) / 255u;
                        g  = (g  * ta + ((d >> 8) & 255)  * (255 - ta)) / 255u;
                        bl = (bl * ta + (d & 255)         * (255 - ta)) / 255u;
                    }
                    *o = 0xFF000000u | (r << 16) | (g << 8) | bl;
                    continue;
                }
                s_layer[(size_t)y * s_lw + x] = 0xFF000000u | (bl << 16) | (g << 8) | r;   /* (R,G,B,A bytes) */
                any = 1;
                if (x < bx0) bx0 = x;
                if (x >= bx1) bx1 = x + 1;
                if (y < by0) by0 = y;
                if (y >= by1) by1 = y + 1;
            }
        }
    }
    if (onLayer && bx1 > bx0)
        Platform_LayerRect(bx0, by0, bx1 - bx0, by1 - by0);
    if (direct)
        return;
    {   /* what the texture must take: this frame's part and the last one's (now cleared) */
        SDL_Rect cur = { bx0, by0, bx1 - bx0, by1 - by0 }, up;
        if (!any)
            cur.w = cur.h = 0;
        if (!s_dirty.w)
            up = cur;
        else if (!cur.w)
            up = s_dirty;
        else
            SDL_UnionRect(&cur, &s_dirty, &up);
        if (up.w > 0 && up.h > 0)
            Gfx_UpdateTextureRect(s_tex, &up, s_layer, s_lw * 4);
        s_dirty = cur;
    }
    if (!any)
        return;
    Gfx_SetSpace(GFX_SPACE_PICTURE);
    Gfx_SetBlend(GFX_BLEND_ALPHA);
    /* with the menus' fade, as the frame under it (its text shows through): darkened as the
     * palette is -- or, over the backdrop picture, faded out as the menu is -- else the shading
     * stood full under text still coming up */
    {
        int32_t pw = 0, ph = 0;
        Gfx_SpaceSize(&pw, &ph);
        const float kx = (float)pw / (float)s_lw, ky = (float)ph / (float)s_lh;
        const SDL_FRect d = { s_dirty.x * kx, s_dirty.y * ky, s_dirty.w * kx, s_dirty.h * ky };
        Gfx_DrawTextureTint(s_tex, &s_dirty, &d, tint);
    }
}
#else
static int ensure_layer(int32_t w, int32_t h)
{
    if (s_layer && s_lw == w && s_lh == h)
        return 1;
    free(s_layer);
    free(s_rgba);
    s_layer = (uint32_t *)calloc((size_t)w * h, 4);
    s_rgba = (uint8_t *)malloc((size_t)w * h * 4);
    if (s_tex)
        Gfx_DestroyTexture(s_tex);
    s_tex = s_layer && s_rgba ? Gfx_CreateTexture(w, h, 0) : NULL;
    s_lw = w;
    s_lh = h;
    return s_tex != NULL;
}

/* The boxes' shaded pixels into `out` (ARGB, opx a row, lw x lh) wherever the frame `fb` still
 * has a box's colour; with `tint` as SDL would draw them over what is there (the menus' fade).
 * 1: something was painted. */
static int32_t paint_boxes(uint32_t *out, int32_t opx, int32_t lw, int32_t lh, const uint8_t *fb,
                           int32_t stride, int32_t xoff, int32_t hud, const SDL_Color *tint)
{
    /* What is the same across a box or a frame worked out once -- the map's column for each x, the
     * shade's row for each y, whether the menu is see-through at all -- not per pixel (as the
     * original Xbox's direct path, b023e931 there). */
    extern int Platform_MenuSeeThrough(void);
    const int seeThrough = !hud && Platform_MenuSeeThrough();
    const int plainTint = !tint || (tint->r == 255 && tint->g == 255 && tint->b == 255 && tint->a == 255);
    int32_t any = 0;
    static int16_t mxOf[PITCH_VIEW_MAX_WIDTH + 64];
    int32_t kx, ky, kw, kh;             /* the on-screen keyboard: it covers the boxes under it */
    const int32_t keys = Osk_Panel(&kx, &ky, &kw, &kh) && !hud;
    for (int32_t b = 0; b < s_boxes; b++) {
        const int32_t c = s_box[b].colour;
        const int32_t line = s_box[b].w == 1 || s_box[b].h == 1;
        if (c == 0 && (hud || line))
            continue;                   /* (the HUD layer's clear; a line that clears) */
        int32_t x0 = s_box[b].x < 0 ? 0 : s_box[b].x;
        int32_t x1 = s_box[b].x + s_box[b].w > lw ? lw : s_box[b].x + s_box[b].w;
        if (x1 - x0 > (int32_t)(sizeof mxOf / sizeof mxOf[0]))
            x1 = x0 + (int32_t)(sizeof mxOf / sizeof mxOf[0]);
        if (x1 <= x0)
            continue;
        if (!line) {
            /* the menu's 336 columns onto the map's 320 */
            /* as if it stood dx further right; -32768: as if centred across the screen's 336 */
            const int32_t dx = s_box[b].dx != -32768 ? s_box[b].dx
                             : 168 - (s_box[b].x - xoff + s_box[b].w / 2);
            for (int32_t x = x0; x < x1; x++) {
                const int32_t mx = (x - xoff + dx) * kMapW / 336;
                mxOf[x - x0] = (int16_t)(mx < 0 ? 0 : mx >= kMapW ? kMapW - 1 : mx);
            }
        }
        const int32_t ramp = k_ramp[c];
        for (int32_t y = s_box[b].y; y < s_box[b].y + s_box[b].h; y++) {
            if (y < 0 || y >= lh)
                continue;
            /* the menu's 256 rows onto the map's 200 */
            const int32_t my = y * kMapH / 256 < kMapH ? y * kMapH / 256 : kMapH - 1;
            const uint8_t *shadeRow = s_pc.shade + (size_t)my * kMapW;
            const uint8_t *src = fb + (size_t)y * stride;
            uint32_t *o = out + (size_t)y * opx;
            const int32_t covered = keys && y >= ky && y < ky + kh;
            for (int32_t x = x0; x < x1; x++) {
                if (covered && x >= kx && x < kx + kw)
                    continue;
                if (src[x] != c)
                    continue;           /* (text, a picture, or the box is gone) */
                const uint8_t *rgb = line ? s_pc.rgb[c] : s_pc.rgb[(ramp + shadeRow[mxOf[x - x0]]) & 255];
                uint32_t r = rgb[0], g = rgb[1], bl = rgb[2], under;
                int a;
                if (seeThrough && Platform_MenuUnder(x, y, &under, &a)) {    /* (MENU OPACITY: what shows through) */
                    r  = (r  * (uint32_t)a + ((under >> 16) & 255) * (uint32_t)(255 - a) + 127) / 255;
                    g  = (g  * (uint32_t)a + ((under >> 8) & 255)  * (uint32_t)(255 - a) + 127) / 255;
                    bl = (bl * (uint32_t)a + (under & 255)         * (uint32_t)(255 - a) + 127) / 255;
                }
                if (tint && !plainTint) {   /* (as SDL drew the layer: the fade's tint, its alpha over the frame) */
                    r = r * tint->r / 255u;
                    g = g * tint->g / 255u;
                    bl = bl * tint->b / 255u;
                    if (tint->a < 255) {
                        const uint32_t d = o[x], ta = tint->a;
                        r  = (r  * ta + ((d >> 16) & 255) * (255 - ta)) / 255u;
                        g  = (g  * ta + ((d >> 8) & 255)  * (255 - ta)) / 255u;
                        bl = (bl * ta + (d & 255)         * (255 - ta)) / 255u;
                    }
                }
                o[x] = 0xFF000000u | (r << 16) | (g << 8) | bl;
                any = 1;
            }
        }
    }
    return any;
}

/* The frame the boxes are in and how it lies (0: nothing to shade now). */
static int32_t shaded_frame(const uint8_t **fb, int32_t *stride, int32_t *xoff, int32_t *hud)
{
    follow_setting();
    if (s_amigaLook)
        return 0;
    if (!s_pc.tried)
        load_pc();
    if (!s_pc.ok || !s_boxes || ModApi_InReplay())
        return 0;
    *hud = 0;
    if (ModApi_InMatch()) {
        /* In a match only the ESC screen's boxes (QUIT THE MATCH? RESUME / QUIT: esc_confirm.c),
         * which it draws on the HUD layer -- the screen's width, centred, colour 0 clear. */
        if (!EscConfirm_Showing() || !(*fb = Platform_HudLayerBuffer()))
            return 0;
        *stride = _screen_width;
        *xoff = WIDE_MARGIN;
        *hud = 1;
    } else {
        /* The menus, and the screens after a match (REPLAY / EXIT, AFTER THE MATCH). */
        if (!(*fb = Platform_FrameShown()))
            return 0;
        *stride = FRONTBUFFER_ROW_STRIDE_BYTES;
        *xoff = _menu_draw_x_offset;
    }
    return 1;
}

/* SDL's software renderer: the shading straight into the frame's pixels before they are shown
 * (Platform_DirectFrame) -- no layer, no texture, no screen-wide blend a pixel at a time there
 * (5.1 ms of the main menu's frame; the original Xbox does the same in its own place). Not the
 * ESC screen's in a match: that is on the HUD's layer, through the layer below as ever. */
static int32_t s_inPlace;       /* this frame's shading is in the frame: frame_drawn has none to do */
static void frame_in_place(void)
{
    extern uint32_t *Platform_DirectFrame(int *pitch_px);
    extern SDL_Color Platform_MenuFadeTint(void);
    const uint8_t *fb;
    int32_t stride, xoff, hud;
    int pitch = 0;
    uint32_t *direct = Platform_DirectFrame(&pitch);
    s_inPlace = 0;
    if (!direct || !shaded_frame(&fb, &stride, &xoff, &hud) || hud)
        return;
    const SDL_Color tint = Platform_MenuFadeTint();
    paint_boxes(direct, pitch, _screen_width, _screen_height, fb, stride, xoff, 0, &tint);
    s_inPlace = 1;
}

static void frame_drawn(void)
{
    const uint8_t *fb;
    int32_t any, stride, xoff, hud = 0;
    if (s_inPlace) {            /* (frame_in_place) */
        s_inPlace = 0;
        return;
    }
    if (!shaded_frame(&fb, &stride, &xoff, &hud))
        return;
    if (!ensure_layer(_screen_width, _screen_height))
        return;
    memset(s_layer, 0, (size_t)s_lw * s_lh * 4);
    any = paint_boxes(s_layer, s_lw, s_lw, s_lh, fb, stride, xoff, hud, NULL);
    if (!any)
        return;
    for (int32_t i = 0; i < s_lw * s_lh; i++) {
        const uint32_t v = s_layer[i];
        s_rgba[i * 4 + 0] = (uint8_t)(v >> 16);
        s_rgba[i * 4 + 1] = (uint8_t)(v >> 8);
        s_rgba[i * 4 + 2] = (uint8_t)v;
        s_rgba[i * 4 + 3] = (uint8_t)(v >> 24);
    }
    Gfx_UpdateTexture(s_tex, s_rgba, s_lw * 4);
    Gfx_SetSpace(GFX_SPACE_PICTURE);
    Gfx_SetBlend(GFX_BLEND_ALPHA);
    /* with the menus' fade, as the frame under it (its text shows through): darkened as the
     * palette is -- or, over the backdrop picture, faded out as the menu is -- else the shading
     * stood full under text still coming up */
    extern SDL_Color Platform_MenuFadeTint(void);
    Gfx_DrawTextureTint(s_tex, NULL, NULL, Platform_MenuFadeTint());
}
#endif

const ModDef ModDef_dosmenus = {
    .slug          = SLUG,
    .init          = init,
    .menuDrawBegin = draw_begin,
    .menuFill      = fill,
    .frameUnder    = frame_drawn,      /* (part of the picture: the other mods draw over it) */
#ifndef SWOS_OGXBOX_BUILD
    .frameInPlace  = frame_in_place,   /* (SDL's software renderer: into the frame itself) */
#endif
};

#endif /* SWOS_SDL_BUILD */
