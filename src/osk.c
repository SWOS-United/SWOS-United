/*
 * osk.c -- the on-screen keyboard a pad types with (SDL builds).
 *
 * A console or a handheld has no keyboard: a name, a password, a chat line could only be typed with
 * one plugged in. So while a text field opened with a pad is up (InputText; on the original Xbox
 * every field) a keyboard stands on the screen -- Redhair's picture of one (scripts/osk_keyboard.png;
 * scripts/make_osk_map.py makes osk_map.inc of its main block) -- and the pad works it:
 *
 *      d-pad / stick   the key chosen          A       press it
 *      X               backspace               Y       space
 *      left trigger    SHIFT while it is held  START   done        B   cancel
 *      white / black   the cursor left, right  (the shoulder buttons elsewhere)
 *
 * Those are an Xbox controller's names; the hints under the keys show the pad's own (OSK_NAMES_*). On
 * a pad whose names are not known A and B both press, X and Y both delete and SELECT cancels, so a
 * handheld with A and B the other way round does not cancel by mistake; the hints count its buttons
 * (BTN1/2). A joystick SDL has no mapping for has FIRE and BENCH: press and delete.
 *
 * The SHIFT key is for the next character, CAPS stays. The keys are a US keyboard's, and each shows what it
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
 * A field opened with a key or the mouse is typed in with the keyboard there is, as before. Phones
 * and the web have keyboards of their own. SWOS_OSK=1 in the environment brings it up for every
 * field and takes F13..F24 as the pad's buttons (a test's key script: input_sdl.c); 0 keeps it off.
 */
#include "swos_types.h"

#ifdef SWOS_SDL_BUILD

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "display.h"
#include "text_render.h"
#include "field_font.h"
#include "osk.h"

enum { OSK_CHAR, OSK_BACKSPACE, OSK_ENTER, OSK_CAPS, OSK_SHIFT, OSK_SPACE, OSK_TAB, OSK_CTRL, OSK_ALT, OSK_ALTGR };
typedef struct { uint16_t x, y, w, h; char plain, shifted; uint8_t what; } OskKey;
#include "osk_map.inc"

extern volatile uintptr_t _frontbufferBasePtr;
extern int _menu_draw_x_offset;
extern uint16_t _kColorTableShine[8];   /* the menu cursor's colours */
extern uint8_t _smallCharsTable[];     /* (a CharTable: as everywhere it is drawn with) */

extern unsigned InputSDL_OskPad(void);
extern void     InputSDL_OskOn(int on);
extern int      InputSDL_PadPressed(void);
extern int      InputSDL_OskNames(int number[4]);
extern void     InputSDL_OskChar(int ch);
extern int      Platform_VBlank(void);

/* The menus' palette: 0 near black, 1 light grey, 2 white, 3 darkest purple, 7 grey, 8 dark purple,
 * 9 dark grey. */
enum { kBack = 0, kLight = 1, kWhite = 2, kDeep = 3, kGrey = 7, kFace = 8, kDark = 9 };
enum { kPad = 3, kHintH = 11, kFirstMs = 300, kNextMs = 90 };

static int      s_open;
static int      s_x, s_y, s_w, s_h;             /* the panel in the frame */
static uint8_t *s_under;                        /* what the panel covers */
static int      s_key, s_row;                   /* the key chosen, and the row it was reached in */
static int      s_colX;                         /* where up and down look for a key: the last one chosen sideways */
static int      s_shift, s_caps;
static int      s_shiftHeld;                    /* the left trigger is held: SHIFT as long as it is */
static int      s_capitals;                     /* the field takes no small letters: the keys show capitals */
static unsigned s_was, s_dirHeld;
static unsigned s_frames;                       /* frames it has been up: the chosen key's frame flashes by them */
static Uint32   s_dirAt, s_delAt;

static int wanted(void)
{
#if defined(SWOS_OGXBOX_BUILD)
    return 1;
#elif defined(SWOS_MOBILE_BUILD) || defined(SWOS_WASM_BUILD)
    return 0;
#else
    const char *e = getenv("SWOS_OSK");
    return e && *e ? *e != '0' : InputSDL_PadPressed();
#endif
}

static int usable(int k)
{
    return kKey[k].what <= OSK_SPACE;
}

static int centre_x(int k)
{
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
    return ((s_shift || s_shiftHeld) ^ (letter && s_caps)) ? key->shifted : key->plain;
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

/* A part of the keyboard's picture (x, y, w, h in it) at the panel's place: a legend, a face, the
 * shadow under a key, a legend's shadow, each in its colour. `blank`: without the legend (it and its
 * shadow drawn as face). */
static void part(int x, int y, int w, int h, const uint8_t col[4], int blank)
{
    uint8_t *fb = frame();
    const int ox = s_x + kPad, oy = s_y + kPad;
    for (int j = y; fb && j < y + h; j++) {
        uint8_t *row = fb + (size_t)(oy + j) * _screen_width + ox;
        for (int i = x; i < x + w; i++) {
            char v = kMap[j][i];
            if (v == ' ')
                continue;
            if (blank && (v == '1' || v == '4'))
                v = '2';
            row[i] = col[v - '1'];
        }
    }
}

static void draw_key(int k)
{
    const OskKey *key = &kKey[k];
    const int on = (key->what == OSK_SHIFT && (s_shift || s_shiftHeld)) || (key->what == OSK_CAPS && s_caps);
    /*                  legend  face   under  legend's shadow */
    uint8_t col[4] = { kLight, kFace, kDark, kDeep };
    if (!usable(k))
        col[0] = kDark;                             /* (a key that does nothing: faint) */
    else if (k == s_key)
        col[0] = kWhite, col[2] = kGrey;
    if (on)
        col[0] = kWhite, col[1] = kGrey, col[3] = kDark;    /* (SHIFT or CAPS on: a lit face) */
    /* A key that types a character shows that character, in the field's typeface: the picture's
     * legend is capitals, with both of a key's symbols. */
    const int own = key->what == OSK_CHAR;
    part(key->x, key->y, key->w, key->h, col, own);
    if (own) {
        const uint8_t text[2] = { (uint8_t)types(k), 0 };
        const int fx = s_x + kPad + key->x, fy = s_y + kPad + key->y;
        FieldFont_Draw(fx + (key->w - FieldFont_Width(text, 0) + 1) / 2 - _menu_draw_x_offset,
                       fy + (key->h - 1 - 7) / 2, text, col[0], 0);
    }
    if (k == s_key) {
        /* the chosen key framed as the menus' cursor is: its colours in their turn, two frames
         * each (DrawSelectedMenuItemFrame) -- one colour throughout where MENU CURSOR is STEADY,
         * which makes the table so (settings_menus.c) */
        const uint8_t c = (uint8_t)_kColorTableShine[(s_frames & 14) >> 1];
        const int fx = s_x + kPad + key->x, fy = s_y + kPad + key->y;
        fill(fx, fy, key->w, 1, c);
        fill(fx, fy + key->h - 1, key->w, 1, c);
        fill(fx, fy, 1, key->h, c);
        fill(fx + key->w - 1, fy, 1, key->h, c);
    }
}

/* A PlayStation pad's signs, 5 x 5, a row to a byte (the font has none). */
enum { kSignW = 5, kGapIn = 3, kGapOut = 8, kGapLeast = 4 };
typedef struct { const char *button, *does; uint8_t colour; } Hint;
static const uint8_t kSigns[4][5] = {
    { 0x11, 0x0A, 0x04, 0x0A, 0x11 },   /* \001 cross */
    { 0x0E, 0x11, 0x11, 0x11, 0x0E },   /* \002 circle */
    { 0x1F, 0x11, 0x11, 0x11, 0x1F },   /* \003 square */
    { 0x04, 0x0A, 0x0A, 0x11, 0x1F },   /* \004 triangle */
};

static int name_width(const char *s)
{
    return *s < 5 ? kSignW : GetTextWidth((uint8_t *)s, _smallCharsTable);
}

static void draw_name(int x, int y, uint8_t colour, const char *s)
{
    if (*s >= 5) {
        DrawMenuText((uint16_t)x, (uint16_t)y, colour, (uint8_t *)s, _smallCharsTable);
        return;
    }
    for (int under = 1; under >= 0; under--)        /* (its shadow first, as the font's) */
        for (int j = 0; j < kSignW; j++)
            for (int i = 0; i < kSignW; i++)
                if (kSigns[*s - 1][j] & (0x10 >> i))
                    fill(x + _menu_draw_x_offset + i + under, y + j + under, 1, 1, under ? kDeep : colour);
}

/* "BTN1/2", or "" for neither. */
static void button_numbers(char *out, size_t cap, int a, int b)
{
    if (b && (!a || b < a)) {
        const int t = a;
        a = b, b = t;
    }
    if (a && b)
        snprintf(out, cap, "BTN%d/%d", a, b);
    else
        snprintf(out, cap, a ? "BTN%d" : "", a);
}

static int hints_width(const Hint *hint, int *n)
{
    int w = 0;
    for (*n = 0; hint[*n].button; ++*n)
        w += name_width(hint[*n].button) + kGapIn + name_width(hint[*n].does);
    return w;
}

/* The hints under the keys, centred: each button as it looks on the pad. An Xbox's A is green, B
 * red, X blue, Y yellow; a PlayStation's cross light blue, circle red, square pink, triangle green. */
static void draw_hints(void)
{
    enum { kRed = 10, kBlue = 13, kGreen = 14, kYellow = 15, kPink = 124 };     /* (_menuPalette) */
    static const Hint kXbox[] = {
        { "A", "PRESS", kGreen }, { "X", "DELETE", kBlue }, { "Y", "SPACE", kYellow },
        { "LT", "SHIFT", kWhite }, { "START", "DONE", kWhite }, { "B", "CANCEL", kRed }, { NULL, NULL, 0 },
    };
    static const Hint kXboxOne[] = {
        { "A", "PRESS", kGreen }, { "X", "DELETE", kBlue }, { "Y", "SPACE", kYellow },
        { "LT", "SHIFT", kWhite }, { "MENU", "DONE", kWhite }, { "B", "CANCEL", kRed }, { NULL, NULL, 0 },
    };
    static const Hint kOgXbox[] = {
        { "A", "PRESS", kGreen }, { "X", "DELETE", kBlue }, { "Y", "SPACE", kYellow },
        { "L", "SHIFT", kWhite }, { "START", "DONE", kWhite }, { "B", "CANCEL", kRed }, { NULL, NULL, 0 },
    };
    static const Hint kNintendo[] = {
        { "A", "PRESS", kWhite }, { "X", "DELETE", kWhite }, { "Y", "SPACE", kWhite },
        { "ZL", "SHIFT", kWhite }, { "PLUS", "DONE", kWhite }, { "B", "CANCEL", kWhite }, { NULL, NULL, 0 },
    };
    static const Hint kPs3[] = {
        { "\001", "PRESS", kBlue }, { "\003", "DELETE", kPink }, { "\004", "SPACE", kGreen },
        { "L2", "SHIFT", kWhite }, { "START", "DONE", kWhite }, { "\002", "CANCEL", kRed }, { NULL, NULL, 0 },
    };
    static const Hint kPs[] = {
        { "\001", "PRESS", kBlue }, { "\003", "DELETE", kPink }, { "\004", "SPACE", kGreen },
        { "L2", "SHIFT", kWhite }, { "OPTIONS", "DONE", kWhite }, { "\002", "CANCEL", kRed }, { NULL, NULL, 0 },
    };
    static const Hint kUnknown[] = {
        { "L2", "SHIFT", kWhite }, { "START", "DONE", kWhite }, { "SELECT", "CANCEL", kWhite }, { NULL, NULL, 0 },
    };
    const Hint *hint = kUnknown;
    const int room = s_w - 2 * kPad;
    int number[4], n, words, gap = kGapOut;
    char press[16], del[16];
    Hint numbered[5];
    const int names = InputSDL_OskNames(number);
    switch (names) {
    case OSK_NAMES_XBOX:     hint = kXbox; break;
    case OSK_NAMES_XBOXONE:  hint = kXboxOne; break;
    case OSK_NAMES_OGXBOX:   hint = kOgXbox; break;
    case OSK_NAMES_NINTENDO: hint = kNintendo; break;
    case OSK_NAMES_PS3:      hint = kPs3; break;
    case OSK_NAMES_PS:       hint = kPs; break;
    default: break;
    }
    button_numbers(press, sizeof press, number[0], number[1]);
    button_numbers(del, sizeof del, number[2], number[3]);
    if (press[0]) {                     /* (no names: the numbers, and no room for L2 beside them) */
        n = 0;
        numbered[n++] = (Hint){ press, "PRESS", kWhite };
        if (del[0])
            numbered[n++] = (Hint){ del, "DELETE", kWhite };
        if (names == OSK_NAMES_UNKNOWN) {
            numbered[n++] = (Hint){ "START", "DONE", kWhite };
            numbered[n++] = (Hint){ "SELECT", "CANCEL", kWhite };
        }
        numbered[n] = (Hint){ NULL, NULL, 0 };
        words = hints_width(numbered, &n);
        if (words + (n - 1) * kGapLeast <= room)
            hint = numbered;
    }
    words = hints_width(hint, &n);
    while (gap > kGapLeast && words + (n - 1) * gap > room)     /* (a long name: closer together) */
        gap--;
    /* (the menu's small font draws from the menu's left edge) */
    int x = s_x + (s_w - words - (n - 1) * gap) / 2 - _menu_draw_x_offset;
    const int y = s_y + kPad + kMapH + 3;
    for (int i = 0; i < n; i++) {
        draw_name(x, y, hint[i].colour, hint[i].button);
        x += name_width(hint[i].button) + kGapIn;
        draw_name(x, y, kGrey, hint[i].does);
        x += name_width(hint[i].does) + gap;
    }
}

static void draw(void)
{
    static const uint8_t kPlain[4] = { kLight, kFace, kDark, kDeep };
    fill(s_x, s_y, s_w, s_h, kBack);
    fill(s_x, s_y, s_w, 1, kDark);
    fill(s_x, s_y + s_h - 1, s_w, 1, kDark);
    fill(s_x, s_y, 1, s_h, kDark);
    fill(s_x + s_w - 1, s_y, 1, s_h, kDark);
    part(0, 0, kMapW, kMapH, kPlain, 0);        /* (what stands between the keys: the step beside CAPS LOCK) */
    for (int k = 0; k < kKeys; k++)
        draw_key(k);
    draw_hints();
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

int32_t Osk_Panel(int32_t *x, int32_t *y, int32_t *w, int32_t *h)
{
    *x = s_x, *y = s_y, *w = s_w, *h = s_h;
    return s_open;
}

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
    s_w = kMapW + 2 * kPad;
    s_h = kMapH + 2 * kPad + kHintH;
    s_x = vx + (vw - s_w) / 2;
    /* under the field if it stands in the upper half of what is seen, else over it */
    s_y = entry->y + entry->dwHeight / 2 < vy + vh / 2 ? vy + vh - s_h - 2 : vy + 2;
    if (s_h > vh || s_w > vw)
        return;                         /* (no room for it: the field without) */
    s_under = (uint8_t *)malloc((size_t)s_w * s_h);
    if (!s_under)
        return;
    for (int j = 0; j < s_h; j++)
        memcpy(s_under + (size_t)j * s_w, frame() + (size_t)(s_y + j) * _screen_width + s_x, (size_t)s_w);
    for (s_key = 0; s_key < kKeys - 1 && kKey[s_key].plain != 'g'; s_key++)
        ;
    s_row = 2;
    s_colX = centre_x(s_key);
    s_shift = s_caps = s_shiftHeld = 0;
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
    s_shiftHeld = (pad & OSK_PAD_LT) != 0;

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

    s_frames++;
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
