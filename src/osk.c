/*
 * osk.c -- the on-screen keyboard a pad types with (SDL builds; up on the original Xbox).
 *
 * A console has no keyboard: a name, a password, a chat line could only be typed with a USB
 * keyboard on an adapter. So while a text field is open (InputText) a keyboard stands on the
 * screen -- the picture REPLAY CONTROLS shows (scripts/make_osk_map.py -> osk_map.inc), twice its
 * size -- and the pad works it:
 *
 *      d-pad / stick   the key chosen          A       press it
 *      X               backspace               Y       space
 *      white / black   the cursor left, right  START   done        B   cancel
 *
 * SHIFT is for the next character, CAPS stays. The keys are a US keyboard's, and each shows what it
 * types now, in the field's own typeface (field_font.h: the Commodore 64's, small letters too): the
 * small letters, with SHIFT or CAPS the capitals, with SHIFT the symbols over the digits. A field
 * that takes capitals only (a team's name) shows capitals. TAB, CTRL, ALT and ALTGR do nothing and
 * are passed over.
 *
 * It is drawn into the menu's picture, away from the field (under it, or over it), each frame the
 * field draws; what was there is kept and put back when the field closes. While it is up the pads
 * are its own (InputSDL_OskOn: the menus see none of them), so a real keyboard beside it types and
 * ends the field as it always did.
 *
 * Elsewhere it is off; SWOS_OSK=1 in the environment brings it up for a pad on a desktop, and
 * takes F13..F23 as the pad's buttons (a test's key script: input_sdl.c).
 */
#include "swos_types.h"

#ifdef SWOS_SDL_BUILD

#include <SDL.h>
#include <stdlib.h>
#include <string.h>
#include "display.h"
#include "text_render.h"
#include "field_font.h"
#include "osk.h"

enum { OSK_CHAR, OSK_BACKSPACE, OSK_ENTER, OSK_CAPS, OSK_SHIFT, OSK_SPACE, OSK_TAB, OSK_CTRL, OSK_ALT, OSK_ALTGR };
typedef struct { uint8_t x, y, w, h; char plain, shifted; uint8_t what; } OskKey;
#include "osk_map.inc"

extern volatile uintptr_t _frontbufferBasePtr;
extern int _menu_draw_x_offset;
extern uint8_t _smallCharsTable[];     /* (a CharTable: as everywhere it is drawn with) */

extern unsigned InputSDL_OskPad(void);
extern void     InputSDL_OskOn(int on);
extern void     InputSDL_OskChar(int ch);
extern int      Platform_VBlank(void);

/* The menus' palette: 0 near black, 2 white, 7 grey, 8 dark purple, 9 dark grey. */
enum { kBack = 0, kWhite = 2, kGrey = 7, kFace = 8, kDark = 9 };
enum { kPad = 3, kHintH = 11, kFirstMs = 300, kNextMs = 90 };

static int      s_open, s_scale;
static int      s_x, s_y, s_w, s_h;             /* the panel in the frame */
static uint8_t *s_under;                        /* what the panel covers */
static int      s_key, s_row;                   /* the key chosen, and the row it was reached in */
static int      s_colX;                         /* where up and down look for a key: the last one chosen sideways */
static int      s_shift, s_caps;
static int      s_capitals;                     /* the field takes no small letters: the keys show capitals */
static unsigned s_was, s_dirHeld;
static Uint32   s_dirAt, s_delAt;

static int wanted(void)
{
#ifdef SWOS_OGXBOX_BUILD
    return 1;
#else
    static int s_env = -1;
    if (s_env < 0) {
        const char *e = getenv("SWOS_OSK");
        s_env = e && *e && *e != '0';
    }
    return s_env;
#endif
}

static int usable(int k)
{
    return kKey[k].what <= OSK_SPACE;
}

static int centre_x(int k)
{
    if (kKey[k].what == OSK_ENTER)
        return kEnterPart[1][0] + kEnterPart[1][2] / 2;
    return kKey[k].x + kKey[k].w / 2;
}

/* What the key types now, 0 for a key that does something else. */
static char types(int k)
{
    const OskKey *key = &kKey[k];
    if (key->what == OSK_SPACE)
        return ' ';
    if (key->what != OSK_CHAR)
        return 0;
    const int letter = key->plain >= 'a' && key->plain <= 'z';
    if (letter && s_capitals)
        return key->shifted;
    return (s_shift ^ (letter && s_caps)) ? key->shifted : key->plain;
}

/* ---- the picture ----------------------------------------------------------------------- */

static uint8_t *frame(void) { return (uint8_t *)(uintptr_t)_frontbufferBasePtr; }

static void fill(int x, int y, int w, int h, uint8_t c)
{
    uint8_t *fb = frame();
    for (int j = y < 0 ? 0 : y; fb && j < y + h && j < _screen_height; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < _screen_width; i++)
            fb[(size_t)j * _screen_width + i] = c;
}

/* A part of the keyboard's picture (x, y, w, h in it) at the panel's place and size: the outline
 * and the legend, the face, the shadow each in its colour, 0xFF not drawn. `blank`: without the
 * picture's legend (what is drawn inside the outline is face). */
static void part(int x, int y, int w, int h, uint8_t line, uint8_t face, uint8_t shadow, int blank)
{
    const uint8_t col[3] = { line, face, shadow };
    const int ox = s_x + kPad, oy = s_y + kPad;
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) {
            char v = kMap[j][i];
            if (blank && v == '1' && i > x && i < x + w - 1 && j > y && j < y + h - 2)
                v = '2';
            if (v == ' ' || col[v - '1'] == 0xFF)
                continue;
            fill(ox + i * s_scale, oy + j * s_scale, s_scale, s_scale, col[v - '1']);
        }
}

static void draw_key(int k)
{
    const OskKey *key = &kKey[k];
    const int on = (key->what == OSK_SHIFT && s_shift) || (key->what == OSK_CAPS && s_caps);
    uint8_t line = kGrey, face = kFace, shadow = kDark;
    if (!usable(k))
        line = kDark, shadow = 0xFF;                /* (a key that does nothing: faint, flat) */
    else if (k == s_key)
        line = kWhite, shadow = kGrey;              /* (as the picture's own lit keys) */
    if (on)
        face = kGrey, line = kWhite;                /* (SHIFT or CAPS on: a lit face) */
    if (key->what == OSK_ENTER) {
        for (int p = 0; p < 2; p++)
            part(kEnterPart[p][0], kEnterPart[p][1], kEnterPart[p][2], kEnterPart[p][3], line, face, shadow, 0);
        return;
    }
    /* A key that types a character shows that character, in the field's typeface at its own size
     * (8 rows in the face's 14): the picture's legend is capitals and digits only. At the small
     * size the face has no room for it, and the picture's legend stays. */
    const int own = key->what == OSK_CHAR && s_scale > 1;
    part(key->x, key->y, key->w, key->h, line, face, shadow, own);
    if (own) {
        const uint8_t text[2] = { (uint8_t)types(k), 0 };
        const int fw = (key->w - 2) * s_scale, fh = (key->h - 3) * s_scale;
        const int fx = s_x + kPad + (key->x + 1) * s_scale, fy = s_y + kPad + (key->y + 1) * s_scale;
        FieldFont_Draw(fx + (fw - FieldFont_Width(text, 0) + 1) / 2 - _menu_draw_x_offset, fy + (fh - 7) / 2,
                       text, line, 0);
    }
}

static void draw(void)
{
    static const char kHint[] = "A PRESS  X DELETE  Y SPACE  START DONE  B CANCEL";
    fill(s_x, s_y, s_w, s_h, kBack);
    fill(s_x, s_y, s_w, 1, kDark);
    fill(s_x, s_y + s_h - 1, s_w, 1, kDark);
    fill(s_x, s_y, 1, s_h, kDark);
    fill(s_x + s_w - 1, s_y, 1, s_h, kDark);
    for (int k = 0; k < kKeys; k++)
        draw_key(k);
    /* the hints under the keys (the menu's small font, which draws from the menu's left edge) */
    const int hy = s_y + kPad + kMapH * s_scale + 2;
    if (s_scale > 1)
        DrawMenuText((uint16_t)(s_x + kPad + 2 - _menu_draw_x_offset), (uint16_t)hy, kGrey,
                     (uint8_t *)kHint, _smallCharsTable);
    if (s_scale == 1) {                 /* (the small size: what the chosen key types, beside the keys) */
        const char c = types(s_key);
        const uint8_t text[2] = { (uint8_t)c, 0 };
        if (c && c != ' ')
            FieldFont_Draw(s_x + s_w - kPad - 10 - _menu_draw_x_offset, hy - 1, text, kWhite, 1);
    }
}

/* ---- choosing a key --------------------------------------------------------------------- */

static int place_in_row(int row, int k)
{
    for (int i = 0; kRow[row][i] >= 0; i++)
        if (kRow[row][i] == k)
            return i;
    return -1;
}

static void move_sideways(int step)
{
    int n = 0, at = place_in_row(s_row, s_key);
    while (kRow[s_row][n] >= 0)
        n++;
    if (at < 0)
        return;
    for (int tries = 0; tries < n; tries++) {
        at = (at + step + n) % n;
        if (usable(kRow[s_row][at])) {
            s_key = kRow[s_row][at];
            s_colX = centre_x(s_key);
            return;
        }
    }
}

static void move_rows(int step)
{
    for (int tries = 0; tries < kRows; tries++) {
        s_row = (s_row + step + kRows) % kRows;
        int best = -1, bestD = 0;
        for (int i = 0; kRow[s_row][i] >= 0; i++) {
            const int k = kRow[s_row][i];
            const int d = abs(centre_x(k) - s_colX);
            if (usable(k) && k != s_key && (best < 0 || d < bestD))
                best = k, bestD = d;
        }
        if (best >= 0) {
            s_key = best;
            return;
        }
    }
}

/* The chosen key pressed: the editor's key for it, or 0 (a character goes its own way). */
static int32_t press(void)
{
    const char c = types(s_key);
    if (c) {
        InputSDL_OskChar(c);
        s_shift = 0;
        return 0;
    }
    switch (kKey[s_key].what) {
    case OSK_BACKSPACE: return 127;
    case OSK_ENTER:     return 13;
    case OSK_CAPS:      s_caps = !s_caps; break;
    case OSK_SHIFT:     s_shift = !s_shift; break;
    default: break;
    }
    return 0;
}

/* ---- the field's calls ------------------------------------------------------------------ */

int32_t Osk_Up(void) { return s_open; }

void Osk_Open(const MenuEntry *entry, int32_t capitals)
{
    int vx = 0, vy = 0, vw = _screen_width, vh = _screen_height;
    if (s_open || !wanted() || !frame())
        return;
#ifdef SWOS_OGXBOX_BUILD
    {   /* (the part of the frame the TV shows: the menus are cropped at 240 lines) */
        extern void Ogx_VisibleRect(int fw, int fh, int *x, int *y, int *w, int *h);
        Ogx_VisibleRect(_screen_width, _screen_height, &vx, &vy, &vw, &vh);
    }
#endif
    s_scale = vw >= kMapW * 2 + 2 * kPad ? 2 : 1;
    s_w = kMapW * s_scale + 2 * kPad;
    s_h = kMapH * s_scale + 2 * kPad + (s_scale > 1 ? kHintH : 0);
    s_x = vx + (vw - s_w) / 2;
    /* under the field if it stands in the upper half of what is seen, else over it */
    s_y = entry->y + entry->dwHeight / 2 < vy + vh / 2 ? vy + vh - s_h - 2 : vy + 2;
    if (s_h > vh)
        return;
    s_under = (uint8_t *)malloc((size_t)s_w * s_h);
    if (!s_under)
        return;
    for (int j = 0; j < s_h; j++)
        memcpy(s_under + (size_t)j * s_w, frame() + (size_t)(s_y + j) * _screen_width + s_x, (size_t)s_w);
    for (s_key = 0; s_key < kKeys - 1 && kKey[s_key].plain != 'g'; s_key++)
        ;
    s_row = 2;
    s_colX = centre_x(s_key);
    s_shift = s_caps = 0;
    s_capitals = capitals;
    InputSDL_OskOn(1);
    s_was = InputSDL_OskPad();          /* (the fire that opened the field is no key press) */
    s_dirHeld = s_was & OSK_PAD_DIRS;
    s_dirAt = s_delAt = SDL_GetTicks() + kFirstMs;
    s_open = 1;
}

int32_t Osk_Frame(void)
{
    if (!s_open)
        return 0;
    const unsigned pad = InputSDL_OskPad(), pressed = pad & ~s_was;
    const Uint32 now = SDL_GetTicks();
    int32_t key = 0;
    s_was = pad;

    /* a direction: a step at once, held on it goes on */
    const unsigned dir = pad & OSK_PAD_DIRS;
    unsigned step = 0;
    if (dir != s_dirHeld) {
        s_dirHeld = step = dir;
        s_dirAt = now + kFirstMs;
    } else if (dir && (Sint32)(now - s_dirAt) >= 0) {
        step = dir;
        s_dirAt = now + kNextMs;
    }
    if (step & OSK_PAD_UP)         move_rows(-1);
    else if (step & OSK_PAD_DOWN)  move_rows(1);
    if (step & OSK_PAD_LEFT)       move_sideways(-1);
    else if (step & OSK_PAD_RIGHT) move_sideways(1);

    if (pressed & OSK_PAD_START)
        key = 13;
    else if (pressed & OSK_PAD_B)
        key = 27;
    else if (pressed & OSK_PAD_A)
        key = press();
    else if (pressed & OSK_PAD_X) {
        key = 127;
        s_delAt = now + kFirstMs;
    } else if ((pad & OSK_PAD_X) && (Sint32)(now - s_delAt) >= 0) {     /* (held: through a name) */
        key = 127;
        s_delAt = now + kNextMs;
    } else if (pressed & OSK_PAD_Y)
        InputSDL_OskChar(' ');
    else if (pressed & OSK_PAD_L)
        key = 19;
    else if (pressed & OSK_PAD_R)
        key = 18;

    draw();
    return key;
}

void Osk_Close(void)
{
    if (!s_open)
        return;
    for (int j = 0; j < s_h && frame(); j++)
        memcpy(frame() + (size_t)(s_y + j) * _screen_width + s_x, s_under + (size_t)j * s_w, (size_t)s_w);
    free(s_under);
    s_under = NULL;
    s_open = 0;
    s_was = ~0u;                        /* (Osk_Release: the pads are still the keyboard's) */
}

void Osk_Release(void)
{
    if (s_was != ~0u)
        return;
    /* The button that ended the field let go first: held on, START or A would press the entry
     * again, B leave the menu (menu_mouse.c takes a B press as the screen's EXIT). */
    for (int frames = 0; frames < 180 && (InputSDL_OskPad() & OSK_PAD_BUTTONS); frames++)
        Platform_VBlank();
    s_was = 0;
    InputSDL_OskOn(0);
}

#endif /* SWOS_SDL_BUILD */
