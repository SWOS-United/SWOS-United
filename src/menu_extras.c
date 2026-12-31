/*
 * menu_extras.c -- what a JSON menu says beyond the packed menu format (docs/MENUS.md §13): a
 * line describing the selected entry, and images drawn in an entry's box. SDL builds.
 *
 *   "description_entry": N        (the menu) its text entry N shows the selected entry's line
 *   "ticker_entry": N             (the menu) the box a ticker mod scrolls its news in
 *   "description": "..."          (an entry) that line
 *   "icon_well": true             (an entry) its icon in a square of its own at the box's left,
 *                                 tinted with the frame's light colour; the text centred in the
 *                                 rest (MenuExtras_EntryWell)
 *   "image": "<path>"             (an entry) a .bmp under the data folder (a mod's overlay first),
 *                                 drawn in the entry's box -- centred, or at "image_x" / "image_y"
 *                                 from its top left (negative: out over its edge; the box is what
 *                                 is chosen and framed, the picture may be bigger) -- each colour the nearest in the palette on
 *                                 screen (mapped again when it changes: a menu fades in), and
 *                                 shown in its own colour (Platform_TrueColourPixel); black /
 *                                 magenta (255, 0, 255) transparent. Drawn every menu frame, over
 *                                 the box but not the chosen entry's frame line (DrawSelectedMenuItemFrame).
 *                                 A .png instead: its alpha kept -- see-through in part at its soft
 *                                 edges -- so not drawn into the 8bpp frame at all but over the
 *                                 finished picture (MenuExtras_Present, through gfx.h: either
 *                                 presenter, blended with whatever is under it, the menus' backdrop
 *                                 picture too), in the picture's pixels, darkened with the fade.
 *
 * The packed format has no room for them, so the loader (menu_load_json.c) gives them here as it
 * builds, filed under the menu's final packed bytes: the pointer ShowMenu is given and
 * _currentMenuPtr holds. Only the picture: nothing here is match or menu state.
 */
#ifdef SWOS_SDL_BUILD

#include "display.h"
#include "gfx.h"
#include "menu_system.h"
#include "platform_sdl.h"
#include "swos_io.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "../third_party/stb_image/stb_image.h"

enum { kMaxMenus = 64, kMaxEntries = 128, kCentred = -32768 };

typedef struct {
    char    *description;
    char    *imagePath;
    int32_t  imageX, imageY;    /* its place in the box (kCentred: centred) */
    int32_t  well;              /* "icon_well": the icon's square at the box's left (see below) */
    int32_t  flat;              /* "flat": the box without its frame (a field text is typed in) */
    int32_t  fieldFont;         /* "font": "field" 1, "field_mono" 2: its text in the field font (field_font.h) */
    struct { char key[16]; int16_t color; } state[12]; /* "state_colors": {"ready": 14, "ready_text": 2, ...} (MenuExtras_StateColor) */
    int32_t  nStates;
    struct { char key[16]; int8_t on; } flatState[8];  /* "state_flat": {"join": false, ...} (MenuExtras_StateFlat) */
    int32_t  nFlatStates;
    int32_t  pcGradientDx;      /* "pc_gradient_dx": shaded in the PC look as if it stood n px further right (MenuExtras_PcGradientDx) */
    uint8_t *wellRgba;          /* ... its picture, RGBA: the tint, a .bmp icon over it */
    GfxTexture *wellTex;        /* ... its texture (made / updated at the next present) */
    uint32_t wellKey;           /* ... what it was made for (size, colour, icon): made again on a change */
    int32_t  wellN, wellDirty;
    uint8_t *iconIdx;           /* an icon given as palette indices (ModApi_SetMenuIconPixels), 0xFF clear */
    uint32_t *rgb;              /* the image, 0xRRGGBB, 0xFF000000 transparent; NULL until drawn */
    uint8_t *pixels;            /* ... as palette indices (0xFF transparent), for `paletteHash` */
    uint32_t paletteHash;
    int32_t  w, h, failed;
    uint8_t *rgba;              /* a .png: R, G, B, A bytes (then no rgb / pixels) */
    GfxTexture *tex;            /* ... its texture, made at its first present */
    char    *hdPath;            /* ... its HD copy (ModApi_SetMenuImageHD), NULL none */
    uint8_t *hdRgba;
    int32_t  hdW, hdH, hdFailed;
    GfxTexture *hdTex;          /* (filtered: drawn smaller than it is) */
    GfxTexture *fitTex;         /* the original Xbox: the HD copy made the size it is drawn at, once */
    int32_t  fitW, fitH;
#ifdef SWOS_OGXBOX_BUILD
    uint32_t *direct;           /* the original Xbox: the picture at its size in the frame, 0xAARRGGBB
                                 * (from the HD copy where there is one), blended in by the CPU */
#endif
} Extra;

/* The .png pictures the last menu frame drew: shown over the picture by MenuExtras_Present. */
enum { kMaxShown = 32 };
static struct { Extra *e; int32_t x, y, well; } s_shown[kMaxShown];
static int32_t s_shownCount;
static uintptr_t s_shownMenu;   /* (the menu they are its: none of them once another is up) */

static void free_picture(Extra *e)
{
    free(e->rgb);
    free(e->pixels);
    if (e->rgba)
        stbi_image_free(e->rgba);
    if (e->tex)
        Gfx_DestroyTexture(e->tex);
    if (e->hdRgba)
        stbi_image_free(e->hdRgba);
    if (e->hdTex)
        Gfx_DestroyTexture(e->hdTex);
    if (e->fitTex)
        Gfx_DestroyTexture(e->fitTex);
    e->hdRgba = NULL;
    e->hdTex = NULL;
    e->fitTex = NULL;
    e->fitW = e->fitH = 0;
#ifdef SWOS_OGXBOX_BUILD
    free(e->direct);
    e->direct = NULL;
#endif
    e->hdFailed = 0;
    free(e->iconIdx);
    e->iconIdx = NULL;
    free(e->wellRgba);
    if (e->wellTex)
        Gfx_DestroyTexture(e->wellTex);
    e->wellRgba = NULL;
    e->wellTex = NULL;
    e->wellKey = 0;
    for (int32_t i = 0; i < s_shownCount; i++)
        if (s_shown[i].e == e)
            s_shown[i].e = NULL;
    e->rgb = NULL;
    e->pixels = NULL;
    e->rgba = NULL;
    e->tex = NULL;
}

typedef struct {
    const uint8_t *menu;        /* the packed bytes (its key) */
    int32_t descEntry;
    int32_t tickerEntry;        /* the box a ticker mod scrolls its news in (-1 none) */
    Extra   entry[kMaxEntries];
} MenuExtras;

static MenuExtras s_menus[kMaxMenus];
static int32_t    s_count;
static MenuExtras s_pending;    /* the one being built */
static int32_t    s_pendingAny;

/* ---- from the loader ---- */

void MenuExtras_Begin(void)
{
    for (int32_t i = 0; i < kMaxEntries; i++) {
        free(s_pending.entry[i].description);
        free(s_pending.entry[i].imagePath);
    }
    memset(&s_pending, 0, sizeof s_pending);
    s_pending.descEntry = -1;
    s_pending.tickerEntry = -1;
    s_pendingAny = 0;
}

void MenuExtras_TickerEntryIs(int32_t entry)
{
    s_pending.tickerEntry = entry;
    s_pendingAny = 1;
}

void MenuExtras_DescriptionEntry(int32_t entry)
{
    s_pending.descEntry = entry;
    s_pendingAny = 1;
}

void MenuExtras_Entry(int32_t ordinal, const char *description, const char *image, int32_t imageX,
                      int32_t imageY)
{
    if (ordinal < 0 || ordinal >= kMaxEntries)
        return;
    s_pending.entry[ordinal].imageX = imageX;
    s_pending.entry[ordinal].imageY = imageY;
    if (description && description[0]) {
        s_pending.entry[ordinal].description = strdup(description);
        s_pendingAny = 1;
    }
    if (image && image[0]) {
        s_pending.entry[ordinal].imagePath = strdup(image);
        s_pendingAny = 1;
    }
}

/* "flat": true -- the entry's box without its frame, the colour alone: as the game's own FILENAME
 * field, which has none only because it is 8 px high (a box that high or lower gets no frame). */
void MenuExtras_EntryFlat(int32_t ordinal, int32_t on)
{
    if (ordinal < 0 || ordinal >= kMaxEntries || !on)
        return;
    s_pending.entry[ordinal].flat = 1;
    s_pendingAny = 1;
}

/* "state_colors": {"<state>": <colour>, ...} -- the colour the code gives the entry in that state
 * (the lobby's GO when ready, a row with nobody in it...): which states an entry has is the code's,
 * the colours the menu's (MenuExtras_StateColor). */
void MenuExtras_EntryStateColor(int32_t ordinal, const char *state, int32_t color)
{
    Extra *x;
    if (ordinal < 0 || ordinal >= kMaxEntries || !state || !state[0])
        return;
    x = &s_pending.entry[ordinal];
    if (x->nStates >= (int32_t)(sizeof x->state / sizeof x->state[0]))
        return;
    snprintf(x->state[x->nStates].key, sizeof x->state[0].key, "%s", state);
    x->state[x->nStates++].color = (int16_t)color;
    s_pendingAny = 1;
}

/* "state_flat": {"<state>": true|false, ...} -- whether the code draws the entry flat (no frame) or
 * as a button in that state (MenuExtras_StateFlat, MenuExtras_SetFlat). */
void MenuExtras_EntryStateFlat(int32_t ordinal, const char *state, int32_t on)
{
    Extra *x;
    if (ordinal < 0 || ordinal >= kMaxEntries || !state || !state[0])
        return;
    x = &s_pending.entry[ordinal];
    if (x->nFlatStates >= (int32_t)(sizeof x->flatState / sizeof x->flatState[0]))
        return;
    snprintf(x->flatState[x->nFlatStates].key, sizeof x->flatState[0].key, "%s", state);
    x->flatState[x->nFlatStates++].on = (int8_t)(on != 0);
    s_pendingAny = 1;
}

/* "pc_gradient_dx": <n> -- in the PC look (mod dosmenus) the entry's box is shaded as if it stood n
 * pixels further right (negative: further left, where the gradient is darker -- a green that turns
 * yellow at the screen's bright right stays green), its own gradient kept. */
/* "pc_gradient_center": true -- shaded as if it stood in the middle of the screen, across (dx then
 * kGradientCentre: dosmenus works out the move from the box). */
enum { kGradientCentre = -32768 };
void MenuExtras_EntryPcGradientCentre(int32_t ordinal, int32_t on)
{
    if (ordinal < 0 || ordinal >= kMaxEntries || !on)
        return;
    s_pending.entry[ordinal].pcGradientDx = kGradientCentre;
    s_pendingAny = 1;
}

void MenuExtras_EntryPcGradientDx(int32_t ordinal, int32_t dx)
{
    if (ordinal < 0 || ordinal >= kMaxEntries || !dx)
        return;
    s_pending.entry[ordinal].pcGradientDx = dx;
    s_pendingAny = 1;
}

/* "icon_well": true -- the entry's icon in a square of its own at the box's left: the box's
 * height less its frame each way (18x18 in a 20-high box), tinted with the frame's light colour
 * (its top and left edge), none at the top to half at the bottom; the text centred in the rest. */
void MenuExtras_EntryWell(int32_t ordinal, int32_t on)
{
    if (ordinal < 0 || ordinal >= kMaxEntries || !on)
        return;
    s_pending.entry[ordinal].well = 1;
    s_pendingAny = 1;
}

/* The menu was built into `menu` (its final place): what was pending is its. */
void MenuExtras_Commit(const uint8_t *menu)
{
    MenuExtras *m = NULL;
    if (!s_pendingAny)
        return;
    for (int32_t i = 0; i < s_count; i++)
        if (s_menus[i].menu == menu)
            m = &s_menus[i];
    if (!m) {
        if (s_count == kMaxMenus) {
            fprintf(stderr, "[menu-extras] more than %d menus with descriptions or images\n", kMaxMenus);
            return;
        }
        m = &s_menus[s_count++];
    } else {
        for (int32_t i = 0; i < kMaxEntries; i++) {
            free(m->entry[i].description);
            free(m->entry[i].imagePath);
            free(m->entry[i].hdPath);
            free_picture(&m->entry[i]);
        }
    }
    *m = s_pending;
    m->menu = menu;
    memset(&s_pending, 0, sizeof s_pending);    /* (its strings are m's now) */
    s_pending.descEntry = -1;
    s_pending.tickerEntry = -1;
    s_pendingAny = 0;
}

/* ---- at draw time ---- */

extern uintptr_t _currentMenuPtr;

static MenuExtras *current(void)
{
    for (int32_t i = 0; i < s_count; i++)
        if ((uintptr_t)s_menus[i].menu == _currentMenuPtr)
            return &s_menus[i];
    return NULL;
}

/* "font": "field" -- the entry's text in the field font, which has small letters (field_font.h),
 * "field_mono" in its fixed cells, "field_caps" in capitals (the text itself as it is: shown so,
 * typed so); any other name, or none, is the menu font. */
void MenuExtras_EntryFont(int32_t ordinal, const char *font)
{
    const int32_t which = !font ? 0 : strcmp(font, "field") == 0 ? 1 : strcmp(font, "field_mono") == 0 ? 2 :
                          strcmp(font, "field_caps") == 0 ? 3 : 0;
    if (ordinal < 0 || ordinal >= kMaxEntries || !which)
        return;
    s_pending.entry[ordinal].fieldFont = which;
    s_pendingAny = 1;
}

/* This entry's text is drawn in the field font (DrawMenuItem): 1, 2 in its fixed cells, 3 in capitals. */
int32_t MenuExtras_FieldFont(const MenuEntry *ent)
{
    const MenuExtras *m = current();
    return m && ent && ent->ordinal < kMaxEntries ? m->entry[ent->ordinal].fieldFont : 0;
}

/* The colour the current menu's JSON gives entry `ordinal` in `state` ("state_colors"), else `fallback`. */
int32_t MenuExtras_StateColor(int32_t ordinal, const char *state, int32_t fallback)
{
    const MenuExtras *m = current();
    int32_t i;
    if (!m || ordinal < 0 || ordinal >= kMaxEntries || !state)
        return fallback;
    for (i = 0; i < m->entry[ordinal].nStates; i++)
        if (!strcmp(m->entry[ordinal].state[i].key, state))
            return m->entry[ordinal].state[i].color;
    return fallback;
}

/* Whether the current menu's JSON draws entry `ordinal` flat in `state` ("state_flat"): 1, 0, else `fallback`. */
int32_t MenuExtras_StateFlat(int32_t ordinal, const char *state, int32_t fallback)
{
    const MenuExtras *m = current();
    int32_t i;
    if (!m || ordinal < 0 || ordinal >= kMaxEntries || !state)
        return fallback;
    for (i = 0; i < m->entry[ordinal].nFlatStates; i++)
        if (!strcmp(m->entry[ordinal].flatState[i].key, state))
            return m->entry[ordinal].flatState[i].on;
    return fallback;
}

static MenuExtras *current_or_new(void);

/* The code's say on whether entry `ordinal` of the current menu is drawn flat (a state's "state_flat"). */
void MenuExtras_SetFlat(int32_t ordinal, int32_t on)
{
    MenuExtras *m = current_or_new();
    if (m && ordinal >= 0 && ordinal < kMaxEntries)
        m->entry[ordinal].flat = on != 0;
}

/* The entry's "pc_gradient_dx" (0 none; -32768 "pc_gradient_center"). */
int32_t MenuExtras_PcGradientDx(const MenuEntry *ent)
{
    const MenuExtras *m = current();
    return m && ent && ent->ordinal < kMaxEntries ? m->entry[ent->ordinal].pcGradientDx : 0;
}

/* 1: this entry's box is drawn without its frame (DrawMenuItem). */
int32_t MenuExtras_Flat(const MenuEntry *ent)
{
    const MenuExtras *m = current();
    return m && ent && ent->ordinal < kMaxEntries && m->entry[ent->ordinal].flat;
}

/* The current menu's extras, made for it if it has none yet (a compiled menu, or a JSON one
 * without any): NULL when there is no room. */
static MenuExtras *current_or_new(void)
{
    MenuExtras *m = current();
    if (!m) {
        if (s_count == kMaxMenus)
            return NULL;
        m = &s_menus[s_count++];
        memset(m, 0, sizeof *m);
        m->menu = (const uint8_t *)_currentMenuPtr;
        m->descEntry = m->tickerEntry = -1;
        for (int32_t i = 0; i < kMaxEntries; i++)
            m->entry[i].imageX = m->entry[i].imageY = kCentred;
    }
    return m;
}

/* An entry's image, changed while its menu is up (ModApi_SetMenuImage): loaded at its next draw. */
void ModApi_SetMenuImage(int32_t entry, const char *path)
{
    MenuExtras *m;
    if (entry < 0 || entry >= kMaxEntries)
        return;
    m = current_or_new();
    if (!m)
        return;
    Extra *e = &m->entry[entry];
    if (e->imagePath && path && strcmp(e->imagePath, path) == 0)
        return;
    free(e->imagePath);
    free_picture(e);
    e->imagePath = path ? strdup(path) : NULL;
    e->failed = 0;
}

/* An entry's image's place in its box, changed while its menu is up: at its next draw. */
void ModApi_SetMenuImageAt(int32_t entry, int32_t x, int32_t y)
{
    MenuExtras *m = current();
    if (!m || entry < 0 || entry >= kMaxEntries)
        return;
    m->entry[entry].imageX = x;
    m->entry[entry].imageY = y;
}

/* An entry's icon well (MenuExtras_EntryWell), on or off while its menu is up: at its next draw. */
void ModApi_SetMenuIconWell(int32_t entry, int32_t on)
{
    MenuExtras *m = entry >= 0 && entry < kMaxEntries ? (on ? current_or_new() : current()) : NULL;
    if (!m)
        return;
    m->entry[entry].well = on ? 1 : 0;
}

/* An entry's icon as palette indices (w x h, 0xFF clear) -- one drawn by code, not a file (SWOS
 * 2020's gameplay style icons: united_ui.c): shown in its icon well, at "image_x" / "image_y"
 * (ModApi_SetMenuImageAt). NULL: none. Given again unchanged, nothing happens. */
void ModApi_SetMenuIconPixels(int32_t entry, const uint8_t *idx, int32_t w, int32_t h)
{
    MenuExtras *m = entry >= 0 && entry < kMaxEntries ? (idx ? current_or_new() : current()) : NULL;
    if (!m)
        return;
    Extra *e = &m->entry[entry];
    if (idx && e->iconIdx && e->w == w && e->h == h && memcmp(e->iconIdx, idx, (size_t)w * (size_t)h) == 0)
        return;
    free(e->imagePath);
    free_picture(e);
    e->imagePath = NULL;
    e->failed = 0;
    if (!idx || w <= 0 || h <= 0)
        return;
    e->iconIdx = (uint8_t *)malloc((size_t)w * (size_t)h);
    if (!e->iconIdx)
        return;
    memcpy(e->iconIdx, idx, (size_t)w * (size_t)h);
    e->w = w;
    e->h = h;
    e->imagePath = strdup("(pixels)");          /* (an image: shown, never loaded) */
}

/* An entry's image as true-colour pixels (R, G, B, A bytes, w x h; copied) -- one made by code,
 * not a file (the pitch selection's preview): shown as a .png is, over the finished picture with
 * its alpha, centred in the box or at "image_x" / "image_y". NULL: none. Given again unchanged,
 * nothing happens. */
void ModApi_SetMenuImageRgba(int32_t entry, const uint8_t *rgba, int32_t w, int32_t h)
{
    MenuExtras *m = entry >= 0 && entry < kMaxEntries ? (rgba ? current_or_new() : current()) : NULL;
    if (!m)
        return;
    Extra *e = &m->entry[entry];
    if (rgba && w > 0 && h > 0 && e->rgba && !e->hdPath && e->w == w && e->h == h &&
        memcmp(e->rgba, rgba, (size_t)w * (size_t)h * 4) == 0)
        return;
    free(e->imagePath);
    free_picture(e);
    e->imagePath = NULL;
    e->failed = 0;
    if (!rgba || w <= 0 || h <= 0)
        return;
    e->rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4);     /* (freed as a .png's: stbi_image_free is free) */
    if (!e->rgba)
        return;
    memcpy(e->rgba, rgba, (size_t)w * (size_t)h * 4);
    e->w = w;
    e->h = h;
    e->imagePath = strdup("(rgba)");            /* (an image: shown, never loaded) */
}

/* How far right an entry's centred text goes: half its icon well, so it is centred in the rest. */
int32_t MenuExtras_TextShift(const MenuEntry *ent)
{
    const MenuExtras *m = current();
    if (!m || !ent || ent->ordinal >= kMaxEntries || !m->entry[ent->ordinal].well)
        return 0;
    return (int32_t)ent->dwHeight / 2;
}

/* A .png image's HD copy, changed while its menu is up: loaded at its next draw. */
void ModApi_SetMenuImageHD(int32_t entry, const char *path)
{
    MenuExtras *m = current();
    if (!m || entry < 0 || entry >= kMaxEntries)
        return;
    Extra *e = &m->entry[entry];
    if ((!e->hdPath && !path) || (e->hdPath && path && strcmp(e->hdPath, path) == 0))
        return;
    free(e->hdPath);
    e->hdPath = path ? strdup(path) : NULL;
    if (e->hdRgba)
        stbi_image_free(e->hdRgba);
    if (e->hdTex)
        Gfx_DestroyTexture(e->hdTex);
    if (e->fitTex)
        Gfx_DestroyTexture(e->fitTex);
    e->hdRgba = NULL;
    e->hdTex = NULL;
    e->fitTex = NULL;
    e->fitW = e->fitH = 0;
#ifdef SWOS_OGXBOX_BUILD
    free(e->direct);
    e->direct = NULL;
#endif
    e->hdFailed = 0;
}

/* The current menu's ticker box, -1 none (ModApi_MenuTickerEntry). */
int32_t MenuExtras_TickerEntry(void)
{
    const MenuExtras *m = current();
    return m ? m->tickerEntry : -1;
}

/* DrawMenu, before the entries: the description line takes the selected entry's text. */
void MenuExtras_BeforeDraw(void)
{
    extern uint8_t _currentMenu[];
    MenuExtras *m = current();
    if (!m || m->descEntry < 0)
        return;
    const Menu *menu = (const Menu *)(void *)_currentMenu;
    const MenuEntry *sel = menu ? menu->selectedEntry : NULL;
    MenuEntry *line = CalcMenuEntryAddress((uint16_t)m->descEntry);
    static char empty[1];
    if (!line)
        return;
    const char *text = sel && sel->ordinal < kMaxEntries ? m->entry[sel->ordinal].description : NULL;
    line->fg = (uintptr_t)(text ? text : empty);
}

static void load_image(Extra *e)
{
    char path[1280];
    SDL_Surface *raw, *rgb;
    const size_t n = strlen(e->imagePath);
    e->failed = 1;
    if (n > 4 && SDL_strcasecmp(e->imagePath + n - 4, ".png") == 0) {
        int w = 0, h = 0, c = 0;
        e->rgba = stbi_load(swos_data_path(e->imagePath, path, sizeof path), &w, &h, &c, 4);
        if (!e->rgba) {
            fprintf(stderr, "[menu-extras] %s: %s\n", e->imagePath, stbi_failure_reason());
            return;
        }
        e->w = w;
        e->h = h;
        e->failed = 0;
        return;
    }
    raw = SDL_LoadBMP(swos_data_path(e->imagePath, path, sizeof path));
    if (!raw) {
        fprintf(stderr, "[menu-extras] %s: %s\n", e->imagePath, SDL_GetError());
        return;
    }
    rgb = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGB888, 0);
    SDL_FreeSurface(raw);
    if (!rgb)
        return;
    e->w = rgb->w;
    e->h = rgb->h;
    e->rgb = (uint32_t *)malloc((size_t)e->w * (size_t)e->h * sizeof *e->rgb);
    e->pixels = (uint8_t *)malloc((size_t)e->w * (size_t)e->h);
    if (e->rgb && e->pixels) {
        SDL_LockSurface(rgb);
        for (int32_t y = 0; y < e->h; y++) {
            const uint32_t *row = (const uint32_t *)((const uint8_t *)rgb->pixels + (size_t)y * (size_t)rgb->pitch);
            for (int32_t x = 0; x < e->w; x++) {
                const uint32_t c = row[x] & 0xFFFFFFu;
                e->rgb[y * e->w + x] = (c == 0xFF00FFu || c == 0) ? 0xFF000000u : c;
            }
        }
        SDL_UnlockSurface(rgb);
        e->paletteHash = 0;             /* (mapped at its first draw) */
        e->failed = 0;
    }
    SDL_FreeSurface(rgb);
}

/* The palette on screen, as a number: an image is mapped again when it changes (a menu fades
 * in from black, so its first frames' palette is not the menu's). */
static uint32_t palette_hash(void)
{
    uint32_t h = 2166136261u;
    for (int32_t i = 0; i < 256; i++) {
        uint8_t r, g, b;
        Platform_PaletteColour((uint8_t)i, &r, &g, &b);
        h = (h ^ r) * 16777619u;
        h = (h ^ g) * 16777619u;
        h = (h ^ b) * 16777619u;
    }
    return h | 1u;
}

static void map_image(Extra *e, uint32_t hash)
{
    for (int32_t i = 0; i < e->w * e->h; i++) {
        const uint32_t c = e->rgb[i];
        e->pixels[i] = c == 0xFF000000u ? 0xFF
                     : Platform_NearestColour((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c);
    }
    e->paletteHash = hash;
}

/* An entry's icon well (MenuExtras_EntryWell): inside its frame at the left, a square as high as
 * the box less the frame, the frame's light colour over the box at 45 degrees -- all of it at the
 * bottom right corner, less towards the top left, none from the square's middle on, with a round
 * gap about the middle -- and a .bmp
 * icon on it; in the PC look the frame's colour there (DosMenus_LineColour). A picture of its own, shown over the finished picture with
 * its alpha, as a .png (MenuExtras_Present): drawn into the 8bpp frame, the tint's colours would
 * be the palette's nearest -- bands, not a fade. Made again when its size, colour or icon change.
 * Only on a box with a frame and a colour; 0 when there is none to show. */
static int32_t make_well(Extra *e, const MenuEntry *ent)
{
    if (ent->background != ENTRY_FRAME_AND_BACK_COLOR || !(ent->bgColor & 0xF) || ent->dwHeight < 4)
        return 0;
    const int32_t n = (int32_t)ent->dwHeight - 2;
    const int32_t icon = (e->rgb || e->iconIdx) && e->imagePath ? 1 : 0;
    uint8_t lr, lg, lb;
    {   /* the frame's light colour as it is drawn: the PC look has its own numbers, and the PC menus' palette */
        extern uint8_t MenuFrame_LightColour(uint16_t color);
        const uint8_t light = MenuFrame_LightColour(ent->bgColor & 0xF);
#ifdef SWOS_SDL_BUILD
        extern int DosMenus_LineColour(int index, uint8_t *r, uint8_t *g, uint8_t *b);
        if (!DosMenus_LineColour(light, &lr, &lg, &lb))
#endif
            Platform_PaletteColour(light, &lr, &lg, &lb);
    }
    const uint32_t key = ((uint32_t)lr << 16 | (uint32_t)lg << 8 | lb) ^ ((uint32_t)n << 24) ^
                         (icon ? (uint32_t)(uintptr_t)(e->rgb ? (void *)e->rgb : (void *)e->iconIdx) * 2654435761u : 0) ^
                         (e->iconIdx ? palette_hash() : 0) ^      /* (its colours: the palette's) */
                         (uint32_t)(e->imageX * 31 + e->imageY) * 40503u;
    if (e->wellRgba && e->wellKey == key && e->wellN == n)
        return 1;
    uint8_t *rgba = (uint8_t *)realloc(e->wellRgba, (size_t)n * (size_t)n * 4);
    if (!rgba)
        return 0;
    e->wellRgba = rgba;
    for (int32_t y = 0; y < n; y++) {
        for (int32_t x = 0; x < n; x++) {
            /* at 45 degrees: all of it at the bottom right, less towards the top left, none from
             * the square's middle on -- and a round gap about the middle, where the icon stands:
             * none at the centre, all of it from the edges' middles out */
            const int32_t d = x + y - (n - 1);         /* 0 on the middle's diagonal, n - 1 at the corner */
            const float c = (float)(n - 1) / 2.0f;
            const float dist = sqrtf(((float)x - c) * ((float)x - c) + ((float)y - c) * ((float)y - c));
            const float gap = c > 0.0f && dist < c ? dist / c : 1.0f;
            /* ... in five steps, dithered between them (Bayer 4 x 4): a pattern, not a smooth fade */
            static const uint8_t k_bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
            const float v = d <= 0 || n < 2 ? 0.0f : (float)d / (float)(n - 1) * gap;
            const float q = v * 4.0f, t = ((float)k_bayer[y & 3][x & 3] + 0.5f) / 16.0f;
            const int32_t lo = (int32_t)q;
            const uint8_t a = (uint8_t)((lo + (q - (float)lo > t ? 1 : 0)) * 255 / 4);
            uint8_t *p = &rgba[((size_t)y * n + x) * 4];
            p[0] = lr; p[1] = lg; p[2] = lb; p[3] = a;
        }
    }
    if (icon) {                         /* (the icon's place in the box, less the frame: in the well) */
        const int32_t ox = (e->imageX != kCentred ? e->imageX : ((int32_t)ent->dwWidth - e->w) / 2) - 1;
        const int32_t oy = (e->imageY != kCentred ? e->imageY : ((int32_t)ent->dwHeight - e->h) / 2) - 1;
        for (int32_t y = 0; y < e->h; y++)
            for (int32_t x = 0; x < e->w; x++) {
                uint32_t c;
                if (e->iconIdx) {
                    const uint8_t i = e->iconIdx[y * e->w + x];
                    uint8_t r, g, b;
                    Platform_PaletteColour(i, &r, &g, &b);
                    c = i == 0xFF ? 0xFF000000u : (uint32_t)r << 16 | (uint32_t)g << 8 | b;
                } else
                    c = e->rgb[y * e->w + x];
                const int32_t wx = ox + x, wy = oy + y;
                if (c == 0xFF000000u || wx < 0 || wy < 0 || wx >= n || wy >= n)
                    continue;
                uint8_t *p = &rgba[((size_t)wy * n + wx) * 4];
                p[0] = (uint8_t)(c >> 16); p[1] = (uint8_t)(c >> 8); p[2] = (uint8_t)c; p[3] = 255;
            }
    }
    e->wellKey = key;
    e->wellN = n;
    e->wellDirty = 1;
    return 1;
}

/* DrawMenu, after the entries: each visible entry's image in its box. */
/* ---- pixels a menu's own code draws in their own colours (MenuExtras_OwnPixel) ----
 * A menu's code that draws a picture itself (the lobby's flags, from an entry's afterDraw) gives
 * each pixel here as it puts it in the frame. The true-colour layer is made again after the
 * entries each menu frame (MenuExtras_Drawn), so these are kept and given to it then: from one
 * drawing of the whole menu to the next (MenuExtras_DrawBegin), also through an entry redrawn
 * alone in between. More than the list holds are left in the palette's nearest. */
enum { kOwnMax = 16384 };
static struct { int16_t x, y; uint8_t index; uint32_t rgb; } s_own[kOwnMax];
static int32_t s_ownCount;

void MenuExtras_DrawBegin(void)
{
    s_ownCount = 0;
}

void MenuExtras_OwnPixel(int x, int y, uint8_t index, uint32_t rgb)
{
    if (s_ownCount < kOwnMax) {
        s_own[s_ownCount].x = (int16_t)x;
        s_own[s_ownCount].y = (int16_t)y;
        s_own[s_ownCount].index = index;
        s_own[s_ownCount].rgb = rgb;
        s_ownCount++;
    }
}

static void own_pixels(void)
{
    for (int32_t i = 0; i < s_ownCount; i++)
        Platform_TrueColourPixel(s_own[i].x, s_own[i].y, s_own[i].index, s_own[i].rgb);
}

void MenuExtras_Drawn(void)
{
    extern volatile uintptr_t _frontbufferBasePtr;
    MenuExtras *m = current();
    if (!m) {                           /* (a menu without pictures: none of the last one's left) */
        if (s_shownCount)
            s_shownCount = 0;
        Platform_TrueColourBegin();
        own_pixels();
        return;
    }
    uint8_t *frame = (uint8_t *)(uintptr_t)_frontbufferBasePtr;
    const int32_t sw = _screen_width, sh = _screen_height;
    uint32_t hash = 0;
    Platform_TrueColourBegin();         /* (each picture's own colours on screen, not only the nearest) */
    own_pixels();
    s_shownCount = 0;
    s_shownMenu = (uintptr_t)m->menu;
    for (int32_t i = 0; i < kMaxEntries && frame; i++) {
        Extra *e = &m->entry[i];
        if (!e->imagePath && !e->well)
            continue;
        const MenuEntry *ent = CalcMenuEntryAddress((uint16_t)i);
        if (!ent || ent->isInvisible)
            continue;
        if (e->imagePath && !e->rgb && !e->rgba && !e->iconIdx && !e->failed)
            load_image(e);
        if (e->well && make_well(e, ent) && s_shownCount < kMaxShown) {
            s_shown[s_shownCount].e = e;
            s_shown[s_shownCount].x = ent->x + _menu_draw_x_offset + 1;
            s_shown[s_shownCount].y = ent->y + 1;
            s_shown[s_shownCount].well = 1;
            s_shownCount++;
            if (e->rgb || e->iconIdx)   /* (a .bmp icon, or one in palette indices: in the well's picture) */
                continue;
        }
        if (!e->imagePath)
            continue;
        if (e->rgba) {                  /* (a .png: over the finished picture, MenuExtras_Present) */
            if (e->hdPath && !e->hdRgba && !e->hdFailed) {
                char path[1280];
                int w = 0, h = 0, c = 0;
                e->hdRgba = stbi_load(swos_data_path(e->hdPath, path, sizeof path), &w, &h, &c, 4);
                e->hdW = w;
                e->hdH = h;
                if (!e->hdRgba) {
                    e->hdFailed = 1;
                    fprintf(stderr, "[menu-extras] %s: %s\n", e->hdPath, stbi_failure_reason());
                }
            }
            if (s_shownCount < kMaxShown) {
                s_shown[s_shownCount].e = e;
                s_shown[s_shownCount].x = ent->x + _menu_draw_x_offset +
                                          (e->imageX != kCentred ? e->imageX : ((int32_t)ent->dwWidth - e->w) / 2);
                s_shown[s_shownCount].y = ent->y + (e->imageY != kCentred ? e->imageY : ((int32_t)ent->dwHeight - e->h) / 2);
                s_shown[s_shownCount].well = 0;
                s_shownCount++;
            }
            continue;
        }
        if (!e->rgb || !e->pixels)
            continue;
        if (!hash)
            hash = palette_hash();
        if (e->paletteHash != hash)
            map_image(e, hash);
        const int32_t x0 = ent->x + _menu_draw_x_offset +
                           (e->imageX != kCentred ? e->imageX : ((int32_t)ent->dwWidth - e->w) / 2);
        const int32_t y0 = ent->y + (e->imageY != kCentred ? e->imageY : ((int32_t)ent->dwHeight - e->h) / 2);
        /* The chosen entry's frame line (drawn before the pictures) stays: SWOS 2020's TV. */
        extern uint8_t _currentMenu[];
        const int32_t chosen = ent == ((const Menu *)(void *)_currentMenu)->selectedEntry && ent->dwWidth && ent->dwHeight;
        const int32_t bx0 = ent->x + _menu_draw_x_offset, bx1 = bx0 + ent->dwWidth - 1;
        const int32_t by0 = ent->y, by1 = by0 + ent->dwHeight - 1;
        for (int32_t y = 0; y < e->h; y++) {
            const int32_t fy = y0 + y;
            if (fy < 0 || fy >= sh)
                continue;
            for (int32_t x = 0; x < e->w; x++) {
                const int32_t fx = x0 + x;
                const uint8_t c = e->pixels[y * e->w + x];
                if (chosen && (((fx == bx0 || fx == bx1) && fy >= by0 && fy <= by1) ||
                               ((fy == by0 || fy == by1) && fx >= bx0 && fx <= bx1)))
                    continue;
                if (c != 0xFF && fx >= 0 && fx < sw) {
                    frame[(size_t)fy * FRONTBUFFER_ROW_STRIDE_BYTES + (size_t)fx] = c;
                    Platform_TrueColourPixel(fx, fy, c, e->rgb[y * e->w + x]);
                }
            }
        }
    }
}

/* Over the finished picture (ModHooks_FrameDrawn), each frame the window shows: the .png pictures
 * the menu's last frame drew, in the picture's pixels, blended by their alpha and darkened with
 * the menus' fade (over the backdrop picture: faded out by it, Platform_MenuFadeAlpha). Shown
 * while their menu is the one up, in the menus -- not by time: the window shows frames the menu
 * did not draw (moved or resized on Windows, the menu loop held: the timer's frames). */
/* SDL's software renderer (the original Xbox's, and a PC's without a GPU presenter) copies a
 * scaled picture with alpha a pixel at a time: the main menu's HD logo, scaled to the frame every
 * frame, took 4.4 ms of a 19 ms frame on the Xbox -- the menu ran at 52 fps where the others ran
 * at 60 (2026-12-04). So the HD copy is made the size it is drawn at, once (each pixel the average
 * of the picture's under it, weighted by their alpha), and copied as it is: SDL's fast alpha blit.
 * Wherever the picture is not drawn by the GPU presenter. */
static GfxTexture *fit_texture(Extra *e, int w, int h)
{
    if (e->fitTex && e->fitW == w && e->fitH == h)
        return e->fitTex;
    if (e->fitTex)
        Gfx_DestroyTexture(e->fitTex);
    e->fitTex = NULL;
    e->fitW = e->fitH = 0;
    if (w <= 0 || h <= 0 || w > e->hdW || h > e->hdH)
        return NULL;
    uint8_t *out = (uint8_t *)malloc((size_t)w * h * 4);
    if (!out)
        return NULL;
    for (int y = 0; y < h; y++) {
        const int sy0 = (int)((int64_t)y * e->hdH / h), sy1 = (int)((int64_t)(y + 1) * e->hdH / h);
        for (int x = 0; x < w; x++) {
            const int sx0 = (int)((int64_t)x * e->hdW / w), sx1 = (int)((int64_t)(x + 1) * e->hdW / w);
            uint32_t r = 0, g = 0, b = 0, a = 0, n = 0;
            for (int sy = sy0; sy < (sy1 > sy0 ? sy1 : sy0 + 1); sy++)
                for (int sx = sx0; sx < (sx1 > sx0 ? sx1 : sx0 + 1); sx++) {
                    const uint8_t *p = e->hdRgba + ((size_t)sy * e->hdW + sx) * 4;
                    r += (uint32_t)p[0] * p[3];
                    g += (uint32_t)p[1] * p[3];
                    b += (uint32_t)p[2] * p[3];
                    a += p[3];
                    n++;
                }
            uint8_t *o = out + ((size_t)y * w + x) * 4;
            o[0] = (uint8_t)(a ? r / a : 0);
            o[1] = (uint8_t)(a ? g / a : 0);
            o[2] = (uint8_t)(a ? b / a : 0);
            o[3] = (uint8_t)(n ? a / n : 0);
        }
    }
    e->fitTex = Gfx_CreateTexture(w, h, 0);
    if (e->fitTex) {
        Gfx_UpdateTexture(e->fitTex, out, w * 4);
        e->fitW = w;
        e->fitH = h;
    }
    free(out);
    return e->fitTex;
}

/* SDL's software renderer: the pictures that are the frame's size -- the icon wells, a picture
 * without an HD copy -- blended straight into the frame's pixels before they are shown
 * (Platform_DirectFrame, after the mods' shading there). Drawn over the picture they are two
 * triangles each, filled a pixel at a time: 2.5 ms of the main menu's frame (2026-12-07). The
 * same pixels, the same blend. An HD copy stays MenuExtras_Present's: it is the window's size. */
static int s_inPlace;           /* this frame's are in the frame: MenuExtras_Present draws the HD ones only */
static int goes_in_place(const Extra *e, int well)
{
    return well || !(e->hdPath && !e->hdFailed);
}

static void blend_in_place(uint32_t *fb, int pitch, const uint8_t *rgba, int32_t w, int32_t h,
                           int32_t px, int32_t py, uint32_t lit, uint32_t alpha)
{
    for (int32_t y = 0; y < h; y++) {
        const int32_t fy = py + y;
        if (fy < 0 || fy >= _screen_height)
            continue;
        const uint8_t *s = rgba + (size_t)y * w * 4;
        uint32_t *o = fb + (size_t)fy * pitch;
        for (int32_t x = 0; x < w; x++, s += 4) {
            const int32_t fx = px + x;
            uint32_t a = s[3];
            if (!a || fx < 0 || fx >= _screen_width)
                continue;
            uint32_t r = s[0], g = s[1], b = s[2];
            if (lit != 255) {
                r = r * lit / 255u;
                g = g * lit / 255u;
                b = b * lit / 255u;
            }
            if (alpha != 255)
                a = a * alpha / 255u;
            if (a < 255) {
                const uint32_t d = o[fx];
                r = (r * a + ((d >> 16) & 255) * (255 - a) + 127) / 255u;
                g = (g * a + ((d >> 8) & 255) * (255 - a) + 127) / 255u;
                b = (b * a + (d & 255) * (255 - a) + 127) / 255u;
            }
            o[fx] = 0xFF000000u | r << 16 | g << 8 | b;
        }
    }
}

static int s_framed;            /* the frame shown last has MenuExtras_InPlace's pictures in it */

/* ---- figures over everything a menu shows (MenuExtras_Figure) ----
 * The icon wells and the .png pictures go over the finished frame, so what is drawn into the 8bpp
 * frame passes under them and over the rest of the menu: the main menu's little men ran over the
 * buttons and under their icons. A figure is palette indices (0 clear), given anew each menu frame
 * (after MenuExtras_FiguresBegin), and shown after the pictures. A list of its own: the pictures'
 * is made again in the middle of a menu frame (MenuExtras_Drawn), and a present may come between. */
enum { kMaxFigures = 4, kFigureSize = 32 };
static struct {
    int32_t x, y, w, h, framed;     /* framed: MenuExtras_InPlace drew it, this frame */
    uint8_t rgba[kFigureSize * kFigureSize * 4];
    uint8_t shown[kFigureSize * kFigureSize * 4];   /* (what its texture holds) */
    GfxTexture *tex;
} s_figure[kMaxFigures];
static int32_t   s_figureCount;
static uintptr_t s_figureMenu;

void MenuExtras_FiguresBegin(void)
{
    s_figureCount = 0;
    s_figureMenu = _currentMenuPtr;
}

/* Its top left at (x, y) of the frame, `stride` indices a row. */
void MenuExtras_Figure(const uint8_t *idx, int32_t stride, int32_t w, int32_t h, int32_t x, int32_t y)
{
    if (!idx || s_figureCount == kMaxFigures || w <= 0 || h <= 0 || w > kFigureSize || h > kFigureSize)
        return;
    const int32_t n = s_figureCount;
    memset(s_figure[n].rgba, 0, sizeof s_figure[n].rgba);
    for (int32_t r = 0; r < h; r++)
        for (int32_t c = 0; c < w; c++) {
            const uint8_t i = idx[r * stride + c];
            uint8_t *p = &s_figure[n].rgba[(r * kFigureSize + c) * 4];
            if (!i)
                continue;
            Platform_PaletteColour(i, &p[0], &p[1], &p[2]);
            p[3] = 255;
        }
    s_figure[n].x = x;
    s_figure[n].y = y;
    s_figure[n].w = w;
    s_figure[n].h = h;
    s_figure[n].framed = 0;
    s_figureCount++;
}

static int32_t figures_up(void)
{
    extern int32_t ModApi_InMenus(void);
    return s_figureCount && s_figureMenu == _currentMenuPtr && ModApi_InMenus();
}

/* Into the frame's own pixels (the software renderer): not one a picture still goes over (the
 * logo's HD copy, MenuExtras_Present). */
static void figures_in_place(uint32_t *fb, int pitch, uint32_t lit, uint32_t alpha)
{
    for (int32_t k = 0; k < s_figureCount; k++) {
        int32_t under = 0;
        for (int32_t i = 0; i < s_shownCount && s_shownMenu == _currentMenuPtr; i++) {
            const Extra *e = s_shown[i].e;
            if (e && !goes_in_place(e, s_shown[i].well) &&
                s_figure[k].x < s_shown[i].x + e->w && s_figure[k].x + s_figure[k].w > s_shown[i].x &&
                s_figure[k].y < s_shown[i].y + e->h && s_figure[k].y + s_figure[k].h > s_shown[i].y)
                under = 1;
        }
        s_figure[k].framed = !under;
        if (!under)
            blend_in_place(fb, pitch, s_figure[k].rgba, kFigureSize, kFigureSize, s_figure[k].x, s_figure[k].y,
                           lit, alpha);
    }
}

/* Over the finished picture, the menu's pictures too. */
static void figures_present(void)
{
    extern int g_fadeLevel;
    const int fade = g_fadeLevel < 0 ? 0 : g_fadeLevel > 0x80 ? 0x80 : g_fadeLevel;
    const int overA = Platform_MenuFadeAlpha();
    const uint8_t lit = (uint8_t)(overA < 255 ? 255 : fade * 255 / 0x80);
    const uint8_t alpha = (uint8_t)(overA < 255 ? overA : 255);
    const GfxSpace space = Gfx_Space();
    const GfxBlend blend = Gfx_Blend();
    for (int32_t k = 0; k < s_figureCount; k++) {
        const int framed = s_figure[k].framed;
        s_figure[k].framed = 0;
        if (framed)
            continue;
#ifdef SWOS_OGXBOX_BUILD
        {   /* (into the frame, as direct_picture puts the logo there) */
            extern uint32_t *Platform_DirectFrame(int *pitch_px);
            int pitch = 0;
            uint32_t *fb = Platform_DirectFrame(&pitch);
            if (fb && !Gfx_IsGpu()) {
                Gfx_FlushSdl();
                blend_in_place(fb, pitch, s_figure[k].rgba, kFigureSize, kFigureSize, s_figure[k].x, s_figure[k].y,
                               lit, alpha);
                continue;
            }
        }
#endif
        if (!s_figure[k].tex || memcmp(s_figure[k].shown, s_figure[k].rgba, sizeof s_figure[k].rgba) != 0) {
            if (!s_figure[k].tex)
                s_figure[k].tex = Gfx_CreateTexture(kFigureSize, kFigureSize, 0);
            if (!s_figure[k].tex)
                continue;
            Gfx_UpdateTexture(s_figure[k].tex, s_figure[k].rgba, kFigureSize * 4);
            memcpy(s_figure[k].shown, s_figure[k].rgba, sizeof s_figure[k].rgba);
        }
        const float x0 = (float)s_figure[k].x, y0 = (float)s_figure[k].y;
        const float x1 = x0 + kFigureSize, y1 = y0 + kFigureSize;
        const float px[6] = { x0, x1, x0, x1, x1, x0 }, py[6] = { y0, y0, y1, y0, y1, y1 };
        const float tu[6] = { 0, 1, 0, 1, 1, 0 }, tv[6] = { 0, 0, 1, 0, 1, 1 };
        GfxVertex v[6];
        for (int i = 0; i < 6; i++) {
            memset(&v[i], 0, sizeof v[i]);
            v[i].position.x = px[i];
            v[i].position.y = py[i];
            v[i].color.r = v[i].color.g = v[i].color.b = lit;
            v[i].color.a = alpha;
            v[i].tex_coord.x = tu[i];
            v[i].tex_coord.y = tv[i];
        }
        Gfx_SetSpace(GFX_SPACE_PICTURE);
        Gfx_SetBlend(GFX_BLEND_ALPHA);
        Gfx_Geometry(s_figure[k].tex, v, 6, NULL, 0);
    }
    Gfx_SetBlend(blend);
    Gfx_SetSpace(space);
}

/* A screenshot in the game's own pixels (Ctrl+F12, platform_sdl.c write_screenshot) with the
 * menu's pictures in it -- the logo, the buttons' icons: they are drawn over the frame, so the
 * frame alone has none. Two passes. MenuExtras_IntoShot: into a COPY of the frame, each picture
 * as its frame-sized pixels; what MenuExtras_InPlace put into the frame itself is not drawn
 * twice, and with `hd` a picture shown as its HD copy is left for the second pass.
 * MenuExtras_IntoShotHD: into that copy made `scale` times its size, the HD copies at that size
 * -- so the logo is the one the window shows, not its pixel version blown up. */
static int shot_hd(const Extra *e, int well)
{
    return !well && e->hdPath && e->hdRgba && e->rgba;
}

void MenuExtras_IntoShot(uint32_t *fb, int pitch, int hd)
{
    extern int g_fadeLevel;
    extern int32_t ModApi_InMenus(void);
    if (!fb || !s_shownCount || s_shownMenu != _currentMenuPtr || !ModApi_InMenus())
        return;
    const int fade = g_fadeLevel < 0 ? 0 : g_fadeLevel > 0x80 ? 0x80 : g_fadeLevel;
    const int overA = Platform_MenuFadeAlpha();
    const uint32_t lit = (uint32_t)(overA < 255 ? 255 : fade * 255 / 0x80);
    const uint32_t alpha = (uint32_t)(overA < 255 ? overA : 255);
    for (int32_t i = 0; i < s_shownCount; i++) {
        const Extra *e = s_shown[i].e;
        if (!e || (s_framed && goes_in_place(e, s_shown[i].well)) || (hd && shot_hd(e, s_shown[i].well)))
            continue;
        if (s_shown[i].well) {
            if (e->wellRgba)
                blend_in_place(fb, pitch, e->wellRgba, e->wellN, e->wellN, s_shown[i].x, s_shown[i].y, lit, alpha);
        } else if (e->rgba)
            blend_in_place(fb, pitch, e->rgba, e->w, e->h, s_shown[i].x, s_shown[i].y, lit, alpha);
    }
}

/* `rgba`: w x h, R G B A bytes, the frame `scale` times its size. */
void MenuExtras_IntoShotHD(uint8_t *rgba, int w, int h, int scale)
{
    extern int g_fadeLevel;
    extern int32_t ModApi_InMenus(void);
    if (!rgba || scale < 1 || !s_shownCount || s_shownMenu != _currentMenuPtr || !ModApi_InMenus())
        return;
    const int fade = g_fadeLevel < 0 ? 0 : g_fadeLevel > 0x80 ? 0x80 : g_fadeLevel;
    const int overA = Platform_MenuFadeAlpha();
    const uint32_t lit = (uint32_t)(overA < 255 ? 255 : fade * 255 / 0x80);
    const uint32_t alpha = (uint32_t)(overA < 255 ? overA : 255);
    for (int32_t i = 0; i < s_shownCount; i++) {
        const Extra *e = s_shown[i].e;
        if (!e || !shot_hd(e, s_shown[i].well))
            continue;
        const int dw = e->w * scale, dh = e->h * scale;
        const int ox = s_shown[i].x * scale, oy = s_shown[i].y * scale;
        for (int y = 0; y < dh; y++) {
            const int fy = oy + y;
            if (fy < 0 || fy >= h)
                continue;
            /* (each pixel the average of the HD copy's under it, weighted by their alpha: fit_texture's) */
            const int sy0 = (int)((int64_t)y * e->hdH / dh), sy1 = (int)((int64_t)(y + 1) * e->hdH / dh);
            for (int x = 0; x < dw; x++) {
                const int fx = ox + x;
                if (fx < 0 || fx >= w)
                    continue;
                const int sx0 = (int)((int64_t)x * e->hdW / dw), sx1 = (int)((int64_t)(x + 1) * e->hdW / dw);
                uint32_t r = 0, g = 0, b = 0, a = 0, n = 0;
                for (int sy = sy0; sy < (sy1 > sy0 ? sy1 : sy0 + 1) && sy < e->hdH; sy++)
                    for (int sx = sx0; sx < (sx1 > sx0 ? sx1 : sx0 + 1) && sx < e->hdW; sx++) {
                        const uint8_t *p = e->hdRgba + ((size_t)sy * e->hdW + sx) * 4;
                        r += (uint32_t)p[0] * p[3];
                        g += (uint32_t)p[1] * p[3];
                        b += (uint32_t)p[2] * p[3];
                        a += p[3];
                        n++;
                    }
                if (!a || !n)
                    continue;
                uint32_t cr = r / a * lit / 255u, cg = g / a * lit / 255u, cb = b / a * lit / 255u;
                const uint32_t ca = a / n * alpha / 255u;
                uint8_t *o = rgba + ((size_t)fy * w + fx) * 4;
                o[0] = (uint8_t)((cr * ca + o[0] * (255 - ca) + 127) / 255u);
                o[1] = (uint8_t)((cg * ca + o[1] * (255 - ca) + 127) / 255u);
                o[2] = (uint8_t)((cb * ca + o[2] * (255 - ca) + 127) / 255u);
            }
        }
    }
    if (!figures_up())
        return;
    for (int32_t k = 0; k < s_figureCount; k++)
        for (int y = 0; y < s_figure[k].h * scale; y++)
            for (int x = 0; x < s_figure[k].w * scale; x++) {
                const uint8_t *p = &s_figure[k].rgba[(y / scale * kFigureSize + x / scale) * 4];
                const int fx = s_figure[k].x * scale + x, fy = s_figure[k].y * scale + y;
                if (!p[3] || fx < 0 || fy < 0 || fx >= w || fy >= h)
                    continue;
                uint8_t *o = rgba + ((size_t)fy * w + fx) * 4;
                for (int c = 0; c < 3; c++)
                    o[c] = (uint8_t)((p[c] * lit / 255u * alpha + o[c] * (255 - alpha) + 127) / 255u);
            }
}

void MenuExtras_InPlace(void)
{
    extern int g_fadeLevel;
    extern int32_t ModApi_InMenus(void);
    extern uint32_t *Platform_DirectFrame(int *pitch_px);
    int pitch = 0;
    uint32_t *fb = Platform_DirectFrame(&pitch);
    s_inPlace = 0;
    s_framed = 0;
    if (!fb || !s_shownCount || s_shownMenu != _currentMenuPtr || !ModApi_InMenus())
        return;
    const int fade = g_fadeLevel < 0 ? 0 : g_fadeLevel > 0x80 ? 0x80 : g_fadeLevel;
    const int overA = Platform_MenuFadeAlpha();
    const uint32_t lit = (uint32_t)(overA < 255 ? 255 : fade * 255 / 0x80);
    const uint32_t alpha = (uint32_t)(overA < 255 ? overA : 255);
    for (int32_t i = 0; i < s_shownCount; i++) {
        const Extra *e = s_shown[i].e;
        if (!e || !goes_in_place(e, s_shown[i].well))
            continue;
        if (s_shown[i].well) {
            if (e->wellRgba)
                blend_in_place(fb, pitch, e->wellRgba, e->wellN, e->wellN, s_shown[i].x, s_shown[i].y, lit, alpha);
        } else if (e->rgba)
            blend_in_place(fb, pitch, e->rgba, e->w, e->h, s_shown[i].x, s_shown[i].y, lit, alpha);
    }
    if (figures_up())
        figures_in_place(fb, pitch, lit, alpha);
    s_inPlace = 1;
    s_framed = 1;
}

#ifdef SWOS_OGXBOX_BUILD
/* The picture blended straight into the frame drawn in place (Platform_DirectFrame), as dosmenus
 * shades it: SDL's software renderer took 4.4 ms of the main menu's frame for the logo alone --
 * 52 fps there, 60 in the other menus (2026-12-04). Made once at the size it is drawn at (the HD
 * copy averaged down, each pixel by alpha), then a blend per pixel that shows. What SDL has queued
 * is done first, so the order of the drawing stays as it was. 0: not here (then SDL draws it). */
static int direct_picture(Extra *e, int32_t px, int32_t py, uint8_t lit, uint8_t alpha)
{
    extern uint32_t *Platform_DirectFrame(int *pitch_px);
    int pitch = 0;
    uint32_t *fb = Platform_DirectFrame(&pitch);
    const int32_t w = e->w, h = e->h;
    if (!fb || Gfx_IsGpu() || w <= 0 || h <= 0)
        return 0;
    if (!e->direct) {
        const int hd = e->hdRgba && e->hdW >= w && e->hdH >= h;
        const uint8_t *src = hd ? e->hdRgba : e->rgba;
        const int32_t sw = hd ? e->hdW : w, sh = hd ? e->hdH : h;
        if (!src || !(e->direct = (uint32_t *)malloc((size_t)w * h * 4)))
            return 0;
        for (int32_t y = 0; y < h; y++) {
            const int32_t sy0 = (int32_t)((int64_t)y * sh / h), sy1e = (int32_t)((int64_t)(y + 1) * sh / h);
            const int32_t sy1 = sy1e > sy0 ? sy1e : sy0 + 1;
            for (int32_t x = 0; x < w; x++) {
                const int32_t sx0 = (int32_t)((int64_t)x * sw / w), sx1e = (int32_t)((int64_t)(x + 1) * sw / w);
                const int32_t sx1 = sx1e > sx0 ? sx1e : sx0 + 1;
                uint32_t r = 0, g = 0, b = 0, a = 0, n = 0;
                for (int32_t sy = sy0; sy < sy1; sy++)
                    for (int32_t sx = sx0; sx < sx1; sx++) {
                        const uint8_t *p = src + ((size_t)sy * sw + sx) * 4;
                        r += (uint32_t)p[0] * p[3];
                        g += (uint32_t)p[1] * p[3];
                        b += (uint32_t)p[2] * p[3];
                        a += p[3];
                        n++;
                    }
                e->direct[(size_t)y * w + x] = a ? (a / n) << 24 | (r / a) << 16 | (g / a) << 8 | (b / a) : 0;
            }
        }
    }
    Gfx_FlushSdl();                     /* (what is under it first) */
    for (int32_t y = 0; y < h; y++) {
        const int32_t fy = py + y;
        if (fy < 0 || fy >= _screen_height)
            continue;
        const uint32_t *s = e->direct + (size_t)y * w;
        uint32_t *o = fb + (size_t)fy * pitch;
        for (int32_t x = 0; x < w; x++) {
            const int32_t fx = px + x;
            uint32_t c = s[x], a = c >> 24;
            if (!a || fx < 0 || fx >= _screen_width)
                continue;
            uint32_t r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
            if (lit != 255) {
                r = r * lit / 255u;
                g = g * lit / 255u;
                b = b * lit / 255u;
            }
            if (alpha != 255)
                a = a * alpha / 255u;
            if (a < 255) {
                const uint32_t d = o[fx];
                r = (r * a + ((d >> 16) & 255) * (255 - a) + 127) / 255u;
                g = (g * a + ((d >> 8) & 255) * (255 - a) + 127) / 255u;
                b = (b * a + (d & 255) * (255 - a) + 127) / 255u;
            }
            o[fx] = 0xFF000000u | r << 16 | g << 8 | b;
        }
    }
    return 1;
}
#endif

/* The menu code's own pictures (MenuExtras_OwnPixel) where the GPU draws the frame: its palette
 * look-up has only the palette's colours -- chunky_to_rgba, which puts the own ones in, makes the
 * frame only for a capture or the software renderer, so on the GPU a flag was the palette's
 * nearest after all. Here they go over the finished picture, as the .png pictures do: one
 * texture the size of the box around them, made again each frame, a pixel in it only where the
 * frame shown still holds the entry it was drawn with (what was drawn over it since stays). */
static void own_present(void)
{
    extern int g_fadeLevel;
    static GfxTexture *tex;
    static uint8_t *rgba;
    static int texW, texH;
    const uint8_t *frame = Platform_FrameShown();
    int x0 = 32767, y0 = 32767, x1 = -1, y1 = -1, any = 0;
    if (!s_ownCount || !frame || !Gfx_IsGpu())
        return;
    for (int32_t i = 0; i < s_ownCount; i++) {
        const int x = s_own[i].x, y = s_own[i].y;
        if (x < 0 || y < 0 || x >= _screen_width || y >= _screen_height)
            continue;
        if (x < x0) x0 = x;
        if (y < y0) y0 = y;
        if (x > x1) x1 = x;
        if (y > y1) y1 = y;
    }
    if (x1 < x0)
        return;
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (!tex || w != texW || h != texH) {
        if (tex)
            Gfx_DestroyTexture(tex);
        free(rgba);
        tex = Gfx_CreateTexture(w, h, 0);
        rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4);
        texW = tex && rgba ? w : 0;
        texH = tex && rgba ? h : 0;
        if (!tex || !rgba) {
            if (tex)
                Gfx_DestroyTexture(tex);
            free(rgba);
            tex = NULL;
            rgba = NULL;
            return;
        }
    }
    memset(rgba, 0, (size_t)w * (size_t)h * 4);
    for (int32_t i = 0; i < s_ownCount; i++) {
        const int x = s_own[i].x, y = s_own[i].y;
        if (x < x0 || y < y0 || x > x1 || y > y1 ||
            frame[(size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES + (size_t)x] != s_own[i].index)
            continue;
        uint8_t *p = rgba + ((size_t)(y - y0) * (size_t)w + (size_t)(x - x0)) * 4;
        p[0] = (uint8_t)(s_own[i].rgb >> 16);
        p[1] = (uint8_t)(s_own[i].rgb >> 8);
        p[2] = (uint8_t)s_own[i].rgb;
        p[3] = 255;
        any = 1;
    }
    if (!any)
        return;
    Gfx_UpdateTexture(tex, rgba, w * 4);
    {
        const int fade = g_fadeLevel < 0 ? 0 : g_fadeLevel > 0x80 ? 0x80 : g_fadeLevel;
        const int overA = Platform_MenuFadeAlpha();
        const uint8_t lit = (uint8_t)(overA < 255 ? 255 : fade * 255 / 0x80);
        const uint8_t alpha = (uint8_t)(overA < 255 ? overA : 255);
        const GfxSpace space = Gfx_Space();
        const GfxBlend blend = Gfx_Blend();
        const float fx0 = (float)x0, fy0 = (float)y0, fx1 = fx0 + (float)w, fy1 = fy0 + (float)h;
        const float px[6] = { fx0, fx1, fx0, fx1, fx1, fx0 }, py[6] = { fy0, fy0, fy1, fy0, fy1, fy1 };
        const float tu[6] = { 0, 1, 0, 1, 1, 0 }, tv[6] = { 0, 0, 1, 0, 1, 1 };
        GfxVertex v[6];
        for (int k = 0; k < 6; k++) {
            memset(&v[k], 0, sizeof v[k]);
            v[k].position.x = px[k];
            v[k].position.y = py[k];
            v[k].color.r = v[k].color.g = v[k].color.b = lit;
            v[k].color.a = alpha;
            v[k].tex_coord.x = tu[k];
            v[k].tex_coord.y = tv[k];
        }
        Gfx_SetSpace(GFX_SPACE_PICTURE);
        Gfx_SetBlend(GFX_BLEND_ALPHA);
        Gfx_Geometry(tex, v, 6, NULL, 0);
        Gfx_SetSpace(space);
        Gfx_SetBlend(blend);
    }
}

static void pictures_present(void);

void MenuExtras_Present(void)
{
    pictures_present();
    if (Gfx_InFrame() && figures_up())
        figures_present();
}

static void pictures_present(void)
{
    extern int g_fadeLevel;
    extern int32_t ModApi_InMenus(void);
    if (Gfx_InFrame() && ModApi_InMenus())
        own_present();
    if (!s_shownCount || !Gfx_InFrame() || s_shownMenu != _currentMenuPtr || !ModApi_InMenus())
        return;
    const int fade = g_fadeLevel < 0 ? 0 : g_fadeLevel > 0x80 ? 0x80 : g_fadeLevel;
    const int overA = Platform_MenuFadeAlpha();     /* (over the backdrop: the fade as alpha) */
    const uint8_t lit = (uint8_t)(overA < 255 ? 255 : fade * 255 / 0x80);
    const uint8_t alpha = (uint8_t)(overA < 255 ? overA : 255);
    const GfxSpace space = Gfx_Space();
    const GfxBlend blend = Gfx_Blend();
    const int inPlace = s_inPlace;      /* (MenuExtras_InPlace drew its part of them this frame) */
    s_inPlace = 0;
    Gfx_SetSpace(GFX_SPACE_PICTURE);
    Gfx_SetBlend(GFX_BLEND_ALPHA);
    for (int32_t i = 0; i < s_shownCount; i++) {
        Extra *e = s_shown[i].e;
        if (!e || (inPlace && goes_in_place(e, s_shown[i].well)))
            continue;
#ifdef SWOS_OGXBOX_BUILD
        {   /* (where the frame's time goes: each picture, SDL's queue done with it) */
            extern void Perf_Mark2(const char *label, const char *part);
            Gfx_FlushSdl();
            Perf_Mark2(s_shown[i].well ? "picture (well)" : "picture", e->imagePath ? e->imagePath : "?");
        }
#endif
        if (s_shown[i].well) {          /* (an icon well: its own picture, pixel for pixel) */
            if (!e->wellRgba)
                continue;
            if (!e->wellTex || e->wellDirty) {
                if (e->wellTex && e->wellDirty) {
                    Gfx_DestroyTexture(e->wellTex);
                    e->wellTex = NULL;
                }
                e->wellTex = Gfx_CreateTexture(e->wellN, e->wellN, 0);
                if (!e->wellTex)
                    continue;
                Gfx_UpdateTexture(e->wellTex, e->wellRgba, e->wellN * 4);
                e->wellDirty = 0;
            }
            const float x0 = (float)s_shown[i].x, y0 = (float)s_shown[i].y;
            const float x1 = x0 + (float)e->wellN, y1 = y0 + (float)e->wellN;
            const float px[6] = { x0, x1, x0, x1, x1, x0 }, py[6] = { y0, y0, y1, y0, y1, y1 };
            const float tu[6] = { 0, 1, 0, 1, 1, 0 }, tv[6] = { 0, 0, 1, 0, 1, 1 };
            GfxVertex v[6];
            for (int k = 0; k < 6; k++) {
                memset(&v[k], 0, sizeof v[k]);
                v[k].position.x = px[k];
                v[k].position.y = py[k];
                v[k].color.r = v[k].color.g = v[k].color.b = lit;
                v[k].color.a = alpha;
                v[k].tex_coord.x = tu[k];
                v[k].tex_coord.y = tv[k];
            }
            Gfx_SetSpace(GFX_SPACE_PICTURE);
            Gfx_Geometry(e->wellTex, v, 6, NULL, 0);
            continue;
        }
        if (!e->rgba)
            continue;
#ifdef SWOS_OGXBOX_BUILD
        if (direct_picture(e, s_shown[i].x, s_shown[i].y, lit, alpha))
            continue;
#endif
        GfxTexture *tex;
        /* (its HD copy, in its place: filtered -- in the window's pixels, so not while the picture
         *  goes through a shader: drawn there it ended the picture's space, and the logo, the
         *  pictures after it went over the television's glass, not through it. A pixel filter lets it
         *  past by itself, in the picture's space: Gfx_FinePast) */
        if (e->hdPath && e->hdRgba && (!Gfx_PictureShaded() || Gfx_FinePast())) {
            if (!e->hdTex) {
                e->hdTex = Gfx_CreateTexture(e->hdW, e->hdH, 1);
                if (!e->hdTex)
                    continue;
                Gfx_UpdateTexture(e->hdTex, e->hdRgba, e->hdW * 4);
            }
            tex = e->hdTex;
        } else {
            if (!e->tex) {
                e->tex = Gfx_CreateTexture(e->w, e->h, 0);
                if (!e->tex)
                    continue;
                Gfx_UpdateTexture(e->tex, e->rgba, e->w * 4);
            }
            tex = e->tex;
        }
        float x0 = (float)s_shown[i].x, y0 = (float)s_shown[i].y;
        float x1 = x0 + (float)e->w, y1 = y0 + (float)e->h;
        if (tex == e->hdTex && !Gfx_PictureShaded()) {     /* (in the window's pixels: SDL's renderer scales the picture's) */
            float px, py, pw, ph;
            Gfx_PictureRect(&px, &py, &pw, &ph);
            if (pw <= 0.0f || ph <= 0.0f)
                continue;
            const float sx = pw / (float)_screen_width, sy = ph / (float)_screen_height;
            x0 = px + x0 * sx; x1 = px + x1 * sx;
            y0 = py + y0 * sy; y1 = py + y1 * sy;
            Gfx_SetSpace(GFX_SPACE_OUTPUT);
            if (!Gfx_IsGpu()) {         /* (made its size once, then copied pixel for pixel: fit_texture) */
                x0 = floorf(x0 + 0.5f); y0 = floorf(y0 + 0.5f);
                x1 = floorf(x1 + 0.5f); y1 = floorf(y1 + 0.5f);
                GfxTexture *fit = fit_texture(e, (int)(x1 - x0), (int)(y1 - y0));
                if (fit) {              /* (a plain copy, SDL's fast one -- not two triangles) */
                    const SDL_FRect dst = { x0, y0, x1 - x0, y1 - y0 };
                    Gfx_DrawTextureTint(fit, NULL, &dst, (SDL_Color){ lit, lit, lit, alpha });
                    continue;
                }
            }
        } else
            Gfx_SetSpace(GFX_SPACE_PICTURE);
        const float px[6] = { x0, x1, x0, x1, x1, x0 }, py[6] = { y0, y0, y1, y0, y1, y1 };
        const float tu[6] = { 0, 1, 0, 1, 1, 0 }, tv[6] = { 0, 0, 1, 0, 1, 1 };
        GfxVertex v[6];
        for (int k = 0; k < 6; k++) {
            memset(&v[k], 0, sizeof v[k]);
            v[k].position.x = px[k];
            v[k].position.y = py[k];
            v[k].color.r = v[k].color.g = v[k].color.b = lit;
            v[k].color.a = alpha;
            v[k].tex_coord.x = tu[k];
            v[k].tex_coord.y = tv[k];
        }
        Gfx_Geometry(tex, v, 6, NULL, 0);
    }
#ifdef SWOS_OGXBOX_BUILD
    {
        extern void Perf_Mark(const char *label);
        Gfx_FlushSdl();
        Perf_Mark("frame: after the pictures");
    }
#endif
    Gfx_SetBlend(blend);
    Gfx_SetSpace(space);
}

#endif /* SWOS_SDL_BUILD */
