/*
 * settings_menus.c -- SWOS 2020's OPTIONS screens, ported (SDL builds):
 *
 *   SETTINGS (openswos/settingsMenu)   SWOS 2020's OPTIONS buttons: CONTROLS, VIDEO, AUDIO,
 *                                      GAMEPLAY -- opened from OPTIONS' SETTINGS row
 *   a page (openswos/settingsPage)     one of those four screens, as rows of OUR settings
 *                                      (SWOS 2020's controlOptions.mnu, videoOptions.mnu,
 *                                      audioOptions.mnu, gameplayOptions in options.mnu):
 *                                      fire changes a value, a step on (held: on and on); the stick does nothing
 *   CONTROLLER SETUP                   SWOS 2020's joypadConfig.mnu, imported as it is
 *   (openswos/joypadConfigMenu)        (scripts/import_swos2020_menus.py): a pad's name, GUID,
 *                                      buttons, axes, power and raw stick, its FIRE and BENCH
 *                                      buttons and its four stick cut-offs with the box
 *
 * and F6, SWOS 2020's quick save from the menus (controls.cpp:2202), and the menu cursor's
 * flashing (SWOS 2020's --flashing-menu-cursor).
 *
 * Every row is a setting the game already has in SWOS.ini: it changes now where the game can
 * (the window, the volumes, the sounds, the controls), and says "from the next start" where it
 * cannot. The settings themselves are where they always were -- the controls in input_sdl.c,
 * the volumes in audio_sdl.c, the replay viewer in replay_v2.c -- this file only shows and
 * changes them and saves SWOS.ini at once, as every row of OPTIONS does. Nothing here changes
 * a match: online, each game's controls only decide what its own input words say.
 *
 * Menus JSON-only (docs/MENUS.md section 10), flagged dos_redraw so onDraw runs every frame.
 */
#ifdef SWOS_SDL_BUILD

#include "translations.h"
#include "menu_dialog.h"
#include "kit_variants.h"
#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "platform_sdl.h"
#include "swos_settings.h"
#include "dos_mode.h"
#include "dos_sound.h"
#include "dos_music.h"
#include "tweaks.h"            /* STRONGER KEEPERS: [tweaks] stronger_goalkeeper_ai */
#include "project_identity.h"  /* MENU LOOK: PROJECT_MENU_LOOK_AMIGA */
#include "pixel_filter.h"
#include "crt_effects.h"       /* CRT's masks: CrtEffects_Configure */      /* DISPLAY OPTIONS (launcher options, agent B) */
#include "mod_api.h"           /* ... its mods' settings */
#include "mods.h"
#include "team_colors.h"       /* (its self-test) */
#include "match_setup.h"
#include "dos_graphics.h"
#include "text_render.h"       /* GetTextWidth: a value cut to its field */

#include <ctype.h>
#include <SDL.h>
#include <stdio.h>
#include <string.h>
#include "swos_io.h"          /* swos_data_path: TITLE MUSIC's files */

#define SETTINGS_MENU_NAME   "openswos/settingsMenu"
#define SETTINGS_PAGE_NAME   "openswos/settingsPage"
#define JOYPAD_CONFIG_NAME   "openswos/joypadConfigMenu"

extern PlatformInitOptions *g_arcadeOpts;
extern const char *g_arcadeIniPath;

extern void      MenuCheckControls(void);
extern void      CallDrawMenuItem(MenuEntry *entry);
extern void      SetExitMenuFlag(void);
extern volatile uint16_t _shortFire;
extern volatile uint16_t _fire;
extern uint16_t  _controlMask;
extern uint8_t   _currentMenu[];

/* input_sdl.c */
extern void        InputSDL_CaptureKey(int on);
extern int32_t     InputSDL_CapturedKey(void);
extern void        InputSDL_ClearKeyState(void);
extern const char *InputSDL_PlayerPref(int p);
extern void        InputSDL_SetPlayerPref(int p, const char *pref);
extern int         InputSDL_PlayerDevice(int p);
extern int         InputSDL_DeviceOpen(int d);
extern int         InputSDL_MaxDevices(void);
extern void        InputSDL_DeviceLabel(int d, char *out, int cap);
extern void        InputSDL_DevicePref(int d, char *out, int cap);
extern void        InputSDL_DeviceInfo(int d, char guid[33], int *id, int *buttons, int *axes, const char **power,
                                       int *rawX, int *rawY, int dirs[4]);
extern int         InputSDL_PadButton(int d, int bench);
extern void        InputSDL_PadButtonName(int d, int bench, int b, char *out, int cap);
extern int         InputSDL_SetPadButton(int d, int bench, int b);
extern int         InputSDL_PadCut(int d, int k);
extern void        InputSDL_SetPadCut(int d, int k, int pct);
extern int         InputSDL_PadStick(int d);
extern void        InputSDL_SetPadStick(int d, int bits);
extern void        InputSDL_PadStickTurn(int d, int *x, int *y);
extern int         InputSDL_StickDeadzonePercent(void);
extern void        InputSDL_SetStickDeadzone(int percent);
extern void        InputSDL_PadPressBegin(void);
extern int         InputSDL_AnyPadButtonHeld(void);
extern void        InputSDL_PostFrame(void);
extern int         InputSDL_PadPressPoll(int only, int *dev, int *button);
extern int         InputSDL_PadButtonDown(int d, int b);
extern void        InputSDL_GivePlayerDevice(int p, int d);
extern int         InputSDL_AutoDetect(void);
extern void        InputSDL_SetAutoDetect(int on);
extern int         InputSDL_PadsInBackground(void);
extern void        InputSDL_SetPadsInBackground(int on);
extern int         InputSDL_ShouldersOff(void);
extern void        InputSDL_SetShouldersOff(int on);
extern int         InputSDL_CallBench(int player);
extern void        InputSDL_SetCallBench(int player, int mode);
extern void        InputSDL_StoreConfig(PlatformInitOptions *o);
extern int         InputSDL_TakeQuickSave(void);

static MenuEntry *entry_at(int32_t ordinal)
{
    return CalcMenuEntryAddress((uint16_t)ordinal);
}

/* The game's letters are capitals. */
static void upper(char *out, int32_t size, const char *in)
{
    int32_t i;
    for (i = 0; i < size - 1 && in[i]; i++)
        out[i] = (char)((in[i] >= 'a' && in[i] <= 'z') ? in[i] - 32 : in[i]);
    out[i] = '\0';
}

/* SWOS.ini at once, like every row of OPTIONS. */
static void save(void)
{
    if (!g_arcadeOpts)
        return;
    InputSDL_StoreConfig(g_arcadeOpts);
    if (g_arcadeIniPath)
        Settings_Save(g_arcadeOpts, g_arcadeIniPath);
}

static const char *on_off(int on) { return on ? "ON" : "OFF"; }

/* A choice stepped by `dir` (+1 / -1) through `n`, wrapping. */
static int32_t step(int32_t at, int32_t dir, int32_t n)
{
    return ((at + dir) % n + n) % n;
}

/* ===================================================================== the menu look */

/* SWOS 2020's flashing menu cursor (setFlashingMenuCursorVariables): its mode 1 is the frame in
 * one colour, not flashing. Ours: [video] menu_cursor flashing (the game's own) | steady. The
 * cursor's colours are _kColorTableShine (DrawSelectedMenuItemFrame), so steady is the table at
 * its first colour throughout. */
static uint16_t s_shineDefault[8];
static int32_t  s_shineSaved;
static int32_t  s_cursorSteady;

void MenuLook_SetCursor(int steady)
{
    extern uint16_t _kColorTableShine[8];
    int32_t i;
    if (!s_shineSaved) {
        memcpy(s_shineDefault, _kColorTableShine, sizeof s_shineDefault);
        s_shineSaved = 1;
    }
    s_cursorSteady = steady != 0;
    for (i = 0; i < 8; i++)
        _kColorTableShine[i] = s_cursorSteady ? s_shineDefault[0] : s_shineDefault[i];
}

/* ===================================================================== a page of rows */

typedef struct {
    const char *label;
    void (*show)(char *out, int32_t cap);
    void (*change)(int32_t dir);            /* +1: fire (the only press that changes a row; -1 is not asked for) */
    uint16_t    labelColor;                 /* its label's background, kLabel* (0: the page's grey) */
    int       (*off)(void);                 /* non-zero: greyed out, nothing to choose (NULL: never) */
    const char *(*offNote)(void);           /* why, shown when it is pressed all the same (NULL: a plain line) */
    const char *help;                       /* what it is, in the note line while the row is the selected one
                                             * (NULL: how the page is worked) */
    uint8_t     wide;                       /* many values (a volume): a - and a + button at the value's ends,
                                             * a step back and a step on, as the original game's own screens
                                             * have them; the value between them, shorter */
    int32_t   (*edge)(void);                /* a wide row's: -1 at its lowest value, 1 at its highest, else 0;
                                             * 2 with the value chosen by the game (AUTO), nothing to step.
                                             * It ends there, it does not come round: the - (the +) is greyed
                                             * and does nothing */
    void      (*field)(void);               /* a wide row's value itself, fired: AUTO or the player's own
                                             * (NULL: nothing, the buttons change it) */
    const char *(*name)(void);              /* its label when it is not always the same (NULL: label) */
    const char *(*helpNow)(void);           /* its help when that is not always the same (NULL: help) */
    void      (*sideShow)(char *out, int32_t cap);  /* a second value right of the first, a column between
                                             * them (NULL: none; one row of a page at most) */
    void      (*sideChange)(int32_t dir);
    int       (*sideOff)(void);             /* greyed, and not one the cursor stops at (NULL: never) */
    const char *sideHelp;
} Row;

/* A label's background (settingsPage.json's labels are grey, 7). CONTROLS' players are told apart
 * by name and by a gap between their blocks (Page.gaps), not by colour: no two colours that differ
 * in both button looks suited (Redhair, 2026-11-28). */
enum { kWaitColour = 15 };      /* a row waiting for a press: yellow (the Amiga look; PC: yellow-green) */
enum { kLabelGrey = 7, kLabelPlayer1 = kLabelGrey, kLabelPlayer2 = kLabelGrey };
enum { kValueOn = 13, kValueOff = 9 };  /* a value's background (settingsPage.json's 13), greyed (Row.off) */   /* (purple -- the Amiga look's blue -- and red) */

typedef struct {
    const char *title;
    const Row  *rows;
    int32_t     count;
    uint16_t    gaps;       /* bit i: a gap above row i (blocks, as OPTIONS has them); 0 none */
} Page;

enum { kRows = 12, kValueLen = 32 };
enum {                                      /* settingsPage.json's entries */
    Page_header,
    Page_label0,                            /* label<i> = label0 + 2i, value<i> = label0 + 2i + 1 */
    Page_note = Page_label0 + 2 * kRows,
    Page_exit,
    Page_minus0,                            /* minus<i> = minus0 + 2i, plus<i> = minus0 + 2i + 1 (Row.wide) */
    Page_side = Page_minus0 + 2 * kRows,    /* the second value (Row.sideShow) */
    Page_kNumEntries
};

static const Page *s_page;
static char s_values[kRows][kValueLen];
static char s_note[96];
static const char *tip_text(int32_t row);
static int32_t plain_value(int32_t i);
static int32_t row_stop(int32_t i);

static void note(const char *text)
{
    snprintf(s_note, sizeof s_note, "%s", text);
}

/* A change that takes hold only at the next start -- here, OPTIONS' LANGUAGE (menus.c), a mod
 * turned on or off (mods_menu.c): leaving the screen asks whether to start the game again now
 * (Options_AskRestart), the same question wherever it was made. */
static int32_t s_restartPending;        /* a change that cannot be told from what runs (a mod's setting) */
void Options_RestartNeeded(void) { s_restartPending = 1; }

/* The settings only a start takes, each by a name: the value the running game started with and
 * the one set now. Set back to what runs, nothing is left to start again for -- no question then.
 * `running` counts the first time a name is told (the value before its first change). */
enum { kRestartKeys = 24 };
static struct { char key[40], running[48], now[48]; } s_restart[kRestartKeys];
static int32_t s_restartKeys;
static char    s_restartAsked[kRestartKeys * 48];   /* what was pending when LATER was the answer */

void Options_RestartFor(const char *key, const char *running, const char *now)
{
    int32_t i;
    running = running ? running : "";
    now = now ? now : "";
    for (i = 0; i < s_restartKeys; i++)
        if (!strcmp(s_restart[i].key, key))
            break;
    if (i == s_restartKeys) {
        if (i == kRestartKeys) {        /* (no room: asked for as before) */
            s_restartPending = 1;
            return;
        }
        snprintf(s_restart[i].key, sizeof s_restart[i].key, "%s", key);
        snprintf(s_restart[i].running, sizeof s_restart[i].running, "%s", running);
        s_restartKeys++;
    }
    snprintf(s_restart[i].now, sizeof s_restart[i].now, "%s", now);
    fprintf(stderr, "[settings] %s: runs with %s, set to %s%s\n", key, s_restart[i].running, s_restart[i].now,
            strcmp(s_restart[i].running, s_restart[i].now) ? " (the next start's)" : " (as it runs)");
}

static void restart_for_int(const char *key, int running, int now)
{
    char a[16], b[16];
    snprintf(a, sizeof a, "%d", running);
    snprintf(b, sizeof b, "%d", now);
    Options_RestartFor(key, a, b);
}

/* What waits for a start, as one line ("" nothing). */
static void restart_waiting(char *out, size_t cap)
{
    size_t n = 0;
    out[0] = '\0';
    if (s_restartPending)
        n += (size_t)snprintf(out + n, cap - n, "*;");
    for (int32_t i = 0; i < s_restartKeys && n < cap; i++)
        if (strcmp(s_restart[i].running, s_restart[i].now))
            n += (size_t)snprintf(out + n, cap - n, "%s=%s;", s_restart[i].key, s_restart[i].now);
}

static void later(void)
{
    note("FROM THE NEXT START");
}

/* A value wider than its field (a controller's name): cut to the letters that fit, a full
 * stop after them -- the field's frame is not written over. */
static void value_fit(char *v, int32_t room)
{
    extern void *_charTables[];     /* [0]: the small font, the rows' */
    size_t n = strlen(v);
    if (room <= 0 || !_charTables[0] || (int32_t)GetTextWidth((uint8_t *)v, (uint8_t *)_charTables[0]) <= room)
        return;
    while (n > 1) {
        n--;
        while (n > 1 && v[n - 1] == ' ')
            n--;
        v[n] = '.';
        v[n + 1] = 0;
        if ((int32_t)GetTextWidth((uint8_t *)v, (uint8_t *)_charTables[0]) <= room)
            return;
    }
}

/* The page's row with a second value, -1 none. */
static int32_t side_row(void)
{
    for (int32_t i = 0; s_page && i < s_page->count; i++)
        if (s_page->rows[i].sideShow)
            return i;
    return -1;
}
static int32_t side_off(int32_t i) { return s_page->rows[i].sideOff && s_page->rows[i].sideOff(); }

static void page_refresh(void)
{
    static char s_side[kValueLen];
    int32_t i;
    if (!s_page)
        return;
    if ((i = side_row()) >= 0) {
        MenuEntry *side = entry_at(Page_side);
        s_page->rows[i].sideShow(s_side, kValueLen);
        value_fit(s_side, (int32_t)side->dwWidth - 4);
        side->fg = (uintptr_t)s_side;
        side->bgColor = (uint16_t)((side->bgColor & 0xFFF0) | (side_off(i) ? kValueOff : kValueOn));
        side->isDisabled = (uint16_t)side_off(i);
    }
    entry_at(Page_header)->fg = (uintptr_t)s_page->title;
    for (i = 0; i < kRows; i++) {
        MenuEntry *label = entry_at(Page_label0 + 2 * i), *value = entry_at(Page_label0 + 2 * i + 1);
        label->isInvisible = value->isInvisible = i >= s_page->count;
        if (i >= s_page->count)
            continue;
        s_page->rows[i].show(s_values[i], kValueLen);
        value_fit(s_values[i], (int32_t)value->dwWidth - 4);
        label->fg = (uintptr_t)(s_page->rows[i].name ? s_page->rows[i].name() : s_page->rows[i].label);
        label->bgColor = s_page->rows[i].labelColor ? s_page->rows[i].labelColor : kLabelGrey;
        value->fg = (uintptr_t)s_values[i];
        if (s_page->rows[i].off)        /* (only such rows: SELECT JOYPAD's wait colours its own) */
            value->bgColor = (uint16_t)((value->bgColor & 0xFFF0) | (s_page->rows[i].off() ? kValueOff : kValueOn));
        if (plain_value(i))             /* (not to be fired: greyed) */
            value->bgColor = (uint16_t)((value->bgColor & 0xFFF0) | kValueOff);
        else if (s_page->rows[i].wide && !s_page->rows[i].off)  /* (the template's again, after such a page) */
            value->bgColor = (uint16_t)((value->bgColor & 0xFFF0) | kValueOn);
        if (s_page->rows[i].wide) {     /* (its - and +: the value's colour, greyed at that end) */
            const int32_t edge = s_page->rows[i].edge ? s_page->rows[i].edge() : 0;
            const uint16_t grey = (uint16_t)((value->bgColor & 0xFFF0) | kValueOff);
            const uint16_t on = (uint16_t)((value->bgColor & 0xFFF0) | kValueOn);
            entry_at(Page_minus0 + 2 * i)->bgColor = edge < 0 || edge == 2 ? grey : on;
            entry_at(Page_minus0 + 2 * i + 1)->bgColor = edge > 0 ? grey : on;
        }
    }
    entry_at(Page_note)->fg = (uintptr_t)s_note;
}

static void nav(int32_t ordinal, int32_t up, int32_t down)
{
    MenuEntry *e = entry_at(ordinal);
    e->upEntry = (int8_t)up;
    e->downEntry = (int8_t)down;
    e->directionUp = e->directionDown = -1;
}

static int32_t plain_value(int32_t i)
{
    return s_page && i >= 0 && i < s_page->count && s_page->rows[i].wide && !s_page->rows[i].field;
}

static void nav_side(int32_t ordinal, int32_t left, int32_t right)
{
    MenuEntry *e = entry_at(ordinal);
    e->leftEntry = (int8_t)left;
    e->rightEntry = (int8_t)right;
    e->directionLeft = e->directionRight = -1;
}

/* The rows where settingsPage.json has them, or -- a page with gaps -- each gap kGapLines lower
 * from it on, the note and EXIT right below the last row (all of it inside the 4:3 picture's
 * 200 lines). The file's places are kept from the first time, the entries are changed after. */
static void page_layout(void)
{
    enum { kGapLines = 3, kStepLines = 12 };
    static int32_t s_known, s_row0, s_note, s_exit, s_valX, s_valW;
    int32_t i, shift = 0, n = s_page ? s_page->count : 0;
    if (!s_known) {
        s_valX = entry_at(Page_label0 + 1)->x;
        s_valW = entry_at(Page_label0 + 1)->dwWidth;
        s_row0 = entry_at(Page_label0)->y;
        s_note = entry_at(Page_note)->y;
        s_exit = entry_at(Page_exit)->y;
        s_known = 1;
    }
    for (i = 0; i < kRows; i++) {
        if (s_page && (s_page->gaps & (1u << i)))
            shift += kGapLines;
        entry_at(Page_label0 + 2 * i)->y = entry_at(Page_label0 + 2 * i + 1)->y =
            (uint16_t)(s_row0 + i * kStepLines + shift);
        {   /* a wide row: its - and + shown where the file has them, the value between them (as far
             * from each as a row is from the next); else the value whole, the buttons hidden */
            MenuEntry *value = entry_at(Page_label0 + 2 * i + 1);
            MenuEntry *minus = entry_at(Page_minus0 + 2 * i), *plus = entry_at(Page_minus0 + 2 * i + 1);
            const int32_t wide = s_page && i < n && s_page->rows[i].wide;
            const int32_t gap = kStepLines - value->dwHeight;   /* (as far apart as the rows are: a pixel) */
            minus->y = plus->y = value->y;
            minus->isInvisible = plus->isInvisible = !wide;
            value->x = (uint16_t)(wide ? minus->x + minus->dwWidth + gap : s_valX);
            value->dwWidth = (uint16_t)(wide ? plus->x - gap - value->x : s_valW);
            /* a value that takes no fire (the - and + change it, no AUTO): greyed as what cannot be
             * chosen is (page_refresh), and not one the cursor stops at (settingsPage_OnInit) */
            value->isDisabled = (uint16_t)plain_value(i);
        }
    }
    {   /* the row with two values: the first up to a column from the second, which is where the file has it */
        MenuEntry *side = entry_at(Page_side);
        const int32_t at = side_row();
        side->isInvisible = at < 0;
        if (at >= 0) {
            MenuEntry *value = entry_at(Page_label0 + 2 * at + 1);
            side->y = value->y;
            value->dwWidth = (uint16_t)(side->x - 1 - value->x);
        }
    }
    if (shift && n > 0) {
        const int32_t below = s_row0 + (n - 1) * kStepLines + shift + entry_at(Page_label0)->dwHeight;
        entry_at(Page_note)->y = (uint16_t)(below + 2);
        entry_at(Page_exit)->y = (uint16_t)(below + 2 + 12);
    } else {
        entry_at(Page_note)->y = (uint16_t)s_note;
        entry_at(Page_exit)->y = (uint16_t)s_exit;
    }
}

#ifdef SWOS_OGXBOX_BUILD
static int32_t s_screenAdjust = -1;     /* SCREEN POSITION's / SIZE's row while it is set (page_row), -1: none */
static void (*s_screenAdjustFn)(int dx, int dy);
static void screen_move(int dx, int dy), screen_size(int dx, int dy);    /* what the d-pad does meanwhile: screen_move, screen_size */
extern void Ogx_PresentCalib(int on);   /* (the calibration frame meanwhile: ogxbox_present.c) */
#endif

/* Where the cursor stands on row i: its value, or -- a plain value -- its +. */
static int32_t row_stop(int32_t i)
{
    return plain_value(i) ? Page_minus0 + 2 * i + 1 : Page_label0 + 2 * i + 1;
}

static void settingsPage_OnInit(void)
{
    int32_t i, n = s_page ? s_page->count : 0;
#ifdef SWOS_OGXBOX_BUILD
    s_screenAdjust = -1;                /* (its entries are new) */
    Ogx_PresentCalib(0);
#endif
    page_layout();
    for (i = 0; i < n; i++) {
        const int32_t value = Page_label0 + 2 * i + 1, minus = Page_minus0 + 2 * i, plus = minus + 1;
        const int32_t up = i ? row_stop(i - 1) : -1, down = i + 1 < n ? row_stop(i + 1) : Page_exit;
        const int32_t wide = s_page->rows[i].wide, plain = plain_value(i);
        nav(value, up, down);
        nav(minus, up, down);
        nav(plus, up, down);
        nav_side(value, wide ? minus : -1, wide ? plus : -1);   /* (LEFT to its -, RIGHT to its +) */
        nav_side(minus, -1, plain ? plus : value);
        nav_side(plus, plain ? minus : value, -1);
    }
    nav(Page_exit, n ? row_stop(n - 1) : -1, -1);
    if ((i = side_row()) >= 0) {
        const int32_t value = Page_label0 + 2 * i + 1;
        nav(Page_side, i ? row_stop(i - 1) : -1, i + 1 < n ? row_stop(i + 1) : Page_exit);
        nav_side(value, -1, Page_side);
        nav_side(Page_side, value, -1);
    }
    page_refresh();
}

static int32_t s_fireHeld;              /* fire pressed on this page and held since (page_row) */
static void filter_tick(void);          /* (FILTER's LOADING..., below) */

/* The note line is the selected row's tooltip (Row.help) from when the cursor comes to it, until a
 * press says something else (a change's own note, why a greyed row stays). */
static int32_t s_tipRow = -2;
static const char *tip_text(int32_t row)
{
    return row >= 0 && row < s_page->count && s_page->rows[row].helpNow ? s_page->rows[row].helpNow()
         : row >= 0 && row < s_page->count && s_page->rows[row].help ? s_page->rows[row].help
         : row >= 0 && row < s_page->count && s_page->rows[row].wide ? "- LESS, + MORE"
         : "FIRE CHANGES A SETTING";
}
static void page_tip(void)
{
    const Menu *menu = (const Menu *)_currentMenu;
    const MenuEntry *sel = menu ? menu->selectedEntry : NULL;
    int32_t row = -1;
    if (sel && s_page && sel->ordinal > Page_label0 && sel->ordinal < Page_note)
        row = (sel->ordinal - Page_label0) / 2;
    else if (sel && s_page && sel->ordinal >= Page_minus0 && sel->ordinal < Page_side)
        row = (sel->ordinal - Page_minus0) / 2;
    else if (sel && s_page && sel->ordinal == Page_side && side_row() >= 0)
        row = kRows + side_row();
    if (row == s_tipRow)
        return;
    s_tipRow = row;
    note(row >= kRows ? s_page->rows[row - kRows].sideHelp : tip_text(row));
}

static void settingsPage_OnDraw(void)
{
    if (!_fire)
        s_fireHeld = 0;
    {   /* (the page opens on its first value: one the cursor does not stop at gives it to its +) */
        const Menu *menu = (const Menu *)_currentMenu;
        const MenuEntry *sel = menu ? menu->selectedEntry : NULL;
        if (sel && sel->ordinal > Page_label0 && sel->ordinal < Page_note && plain_value((sel->ordinal - Page_label0) / 2))
            SetCurrentEntry((uint16_t)row_stop((sel->ordinal - Page_label0) / 2));
    }
    page_tip();
    filter_tick();
    page_refresh();
}

static int32_t s_activeRow = -1;           /* the row whose change is running (page_row) */

/* As in the original game, only fire changes a value: a press one step on, held it runs on --
 * kHoldFirstMs after the press, then every kHoldEveryMs. The stick does nothing here (its rows'
 * mask: fire pressed, 0x20, and held, 0x01): a shaky stick changed values by itself (2026-11-25).
 * Rows that open a screen of their own or move the window are not run on (no_repeat). */
enum { kHoldFirstMs = 400, kHoldEveryMs = 150 };
static Uint32 s_holdNext;

static void p1_select(int32_t dir), p2_select(int32_t dir), p1_setup(int32_t dir), p2_setup(int32_t dir),
            keys_change(int32_t dir), winmode_change(int32_t dir), scale_change(int32_t dir),
            monitor_change(int32_t dir), shape_change(int32_t dir), renderer_change(int32_t dir);

static int32_t no_repeat(void (*change)(int32_t))
{
    static void (*const k[])(int32_t) = {
        p1_select, p2_select, p1_setup, p2_setup, keys_change,
        winmode_change, scale_change, monitor_change, shape_change, renderer_change,
    };
    for (uint32_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (k[i] == change)
            return 1;
    return 0;
}

static void page_row_dir(int32_t i, int32_t dir)   /* (dir -1: a wide row's - button; 0 its value itself) */
{
    const int32_t fire = (_controlMask & 0x20) != 0;    /* (0x20 fire pressed, 0x01 held) */
    char before[48], after[48];
    if (!s_page || i >= s_page->count)
        return;
#ifdef SWOS_OGXBOX_BUILD
    if (s_screenAdjust == i) {          /* (SCREEN POSITION being moved: the d-pad, held on too) */
        static Uint32 next;
        const uint16_t m = _controlMask;
        if (m & 0x3DE) {
            const int press = (m & 0x3C0) != 0;
            if (!press && !SDL_TICKS_PASSED(SDL_GetTicks(), next))
                return;
            next = SDL_GetTicks() + (press ? kHoldFirstMs : 40);    /* (held: quicker, a pixel a step) */
            s_screenAdjustFn((m & 0x42) ? -1 : (m & 0x84) ? 1 : 0, (m & 0x108) ? -1 : (m & 0x210) ? 1 : 0);
            page_refresh();
            return;
        }
        if (!fire)
            return;                     /* (fire held: no going on) */
    }
#endif
    if (fire) {
        s_fireHeld = 1;
        s_holdNext = SDL_GetTicks() + kHoldFirstMs;
    } else {                            /* (held: on, after a while, where it may) */
        if (!s_fireHeld || no_repeat(s_page->rows[i].change) || !SDL_TICKS_PASSED(SDL_GetTicks(), s_holdNext))
            return;
        s_holdNext = SDL_GetTicks() + kHoldEveryMs;
    }
    note("");
    if (s_page->rows[i].off && s_page->rows[i].off()) {     /* (greyed: nothing to choose, and why) */
        note(s_page->rows[i].offNote ? s_page->rows[i].offNote() : "NOT AVAILABLE HERE");
        return;
    }
    if (dir ? s_page->rows[i].edge && (s_page->rows[i].edge() == dir || s_page->rows[i].edge() == 2)
            : !s_page->rows[i].field) {     /* (at that end: no further, not round; a value without a choice) */
        note(tip_text(i));
        return;
    }
    s_page->rows[i].show(before, (int32_t)sizeof before);
    s_activeRow = i;
    if (dir)
        s_page->rows[i].change(dir);
    else
        s_page->rows[i].field();
    s_activeRow = -1;
    s_page->rows[i].show(after, (int32_t)sizeof after);
    if (!s_note[0])                     /* (the change had nothing to say: the row's tooltip stays) */
        note(tip_text(i));
    fprintf(stderr, "[settings] %s: %s %s -> %s (%s)\n", s_page->title, s_page->rows[i].label,
            before, after, dir < 0 ? (fire ? "-" : "- held") : fire ? "fire" : "fire held");
    page_refresh();
}

static void page_row(int32_t i) { page_row_dir(i, s_page && i < s_page->count && s_page->rows[i].wide ? 0 : 1); }
/* a wide row's - and +: the row by the button pressed */
static void page_button(int32_t dir)
{
    const Menu *menu = (const Menu *)_currentMenu;
    const MenuEntry *sel = menu ? menu->selectedEntry : NULL;
    if (sel && sel->ordinal >= Page_minus0 && sel->ordinal < Page_side)
        page_row_dir((sel->ordinal - Page_minus0) / 2, dir);
}
static void settingsPage_side_OnSelect(void)
{
    const int32_t i = side_row();
    char before[kValueLen], after[kValueLen];
    if (i < 0 || side_off(i) || !(_controlMask & 0x20))     /* (a press each, not held) */
        return;
    s_fireHeld = 1;
    note("");
    s_page->rows[i].sideShow(before, kValueLen);
    s_page->rows[i].sideChange(1);
    s_page->rows[i].sideShow(after, kValueLen);
    if (!s_note[0])
        note(s_page->rows[i].sideHelp);
    fprintf(stderr, "[settings] %s: %s (2) %s -> %s\n", s_page->title, s_page->rows[i].label, before, after);
    page_refresh();
}
static void settingsPage_minus_OnSelect(void) { page_button(-1); }
static void settingsPage_plus_OnSelect(void)  { page_button(1); }
static void settingsPage_row0_OnSelect(void)  { page_row(0); }
static void settingsPage_row1_OnSelect(void)  { page_row(1); }
static void settingsPage_row2_OnSelect(void)  { page_row(2); }
static void settingsPage_row3_OnSelect(void)  { page_row(3); }
static void settingsPage_row4_OnSelect(void)  { page_row(4); }
static void settingsPage_row5_OnSelect(void)  { page_row(5); }
static void settingsPage_row6_OnSelect(void)  { page_row(6); }
static void settingsPage_row7_OnSelect(void)  { page_row(7); }
static void settingsPage_row8_OnSelect(void)  { page_row(8); }
static void settingsPage_row9_OnSelect(void)  { page_row(9); }
static void settingsPage_row10_OnSelect(void) { page_row(10); }
static void settingsPage_row11_OnSelect(void) { page_row(11); }
static void settingsPage_exit_OnSelect(void)  { SetExitMenuFlag(); }

/* Draw the note now, over its own background: for the prompts that wait inside a row. */
static void note_now(const char *text)
{
    MenuEntry *n = entry_at(Page_note);
    note(text);
    n->fg = (uintptr_t)s_note;
    DrawMenuItemBackgroundMasked(n->x, n->y, n->dwWidth, n->dwHeight);
    CallDrawMenuItem(n);
}

/* After a prompt answered from a pad: the button let go, and its press no menu's. */
/* After a press a row took for itself (a button set, a pad chosen): wait until it is let go --
 * every button of every pad, not only what reads as fire now (a button just made BENCH no longer
 * does, but it was fire when it went down) -- then forget it, so its release is not a fire on the
 * same row that asks for a button again. At most ~3 s. */
static void release_wait(int dev, int button)
{
    /* Real time, with SDL's input brought up to date: a menu read alone runs no frame (the
     * pads' state and the registers stay what they were), so the loop used to end at once with
     * the button still down -- and the row asked again. The events stay queued for the menus.
     * `dev` / `button`: the press the row took (button -1: that pad's fire) -- only that one is
     * waited for, so a button held all along elsewhere (another pad, a contact an adapter reads as
     * pressed) no longer holds the row up for the full three seconds. dev -1: every pad's;
     * -2: none (the row was left from the keyboard). */
    const Uint32 until = SDL_GetTicks() + 3000;
    for (;;) {
        const Uint8 *keys;
        SDL_PumpEvents();
        keys = SDL_GetKeyboardState(NULL);
        if (!(dev >= 0 ? InputSDL_PadButtonDown(dev, button) : dev == -1 && InputSDL_AnyPadButtonHeld()) &&
            !keys[SDL_SCANCODE_RETURN] && !keys[SDL_SCANCODE_LCTRL] &&
            !keys[SDL_SCANCODE_RCTRL] && !keys[SDL_SCANCODE_SPACE])
            break;
        if (SDL_TICKS_PASSED(SDL_GetTicks(), until))
            break;
        SDL_Delay(10);
    }
    /* Everything up now: the registers the menus read made to say so too (the input step, as a
     * frame runs it), then read twice -- so the game's own press/release tracking sees no press,
     * and no release of the old one either, that would count as a tap. */
    InputSDL_ClearKeyState();
    InputSDL_PostFrame();
    MenuCheckControls();
    MenuCheckControls();
    _fire = 0;
    _shortFire = 0;
    _controlMask = 0;
}

/* ===================================================================== CONTROLS */

static int32_t s_setupDev = -1;     /* CONTROLLER SETUP's pad */

static void control_show(int32_t p, char *out, int32_t cap)
{
    const char *pref = InputSDL_PlayerPref(p);
    const int d = InputSDL_PlayerDevice(p);
    char name[64];
    if (d >= 0)
        InputSDL_DeviceLabel(d, name, sizeof name);
    if (!pref[0]) {                 /* (AUTO: said by the row's label, the field is the name's) */
        if (d >= 0)
            upper(out, cap, name);
        else
            snprintf(out, (size_t)cap, "%s", p ? "NO PAD" : "KEYBOARD");
    } else if (!SDL_strcasecmp(pref, "keyboard") || !SDL_strcasecmp(pref, "none"))
        upper(out, cap, pref);
    else if (d >= 0)
        upper(out, cap, name);
    else
        snprintf(out, (size_t)cap, "NOT CONNECTED");
}

/* PLAYER n: AUTO -> KEYBOARD (player 1) / NONE (player 2) -> each pad -> AUTO (SWOS 2020's list
 * of controls, pl1SelectControls / pl2SelectControls). */
static void control_change(int32_t p, int32_t dir)
{
    char opts[2 + 8][48];
    int32_t n = 0, at = 0, i, d;
    const char *cur = InputSDL_PlayerPref(p);

    snprintf(opts[n++], sizeof opts[0], "%s", "");
    snprintf(opts[n++], sizeof opts[0], "%s", p ? "none" : "keyboard");
    for (d = 0; d < InputSDL_MaxDevices() && n < (int32_t)(sizeof opts / sizeof opts[0]); d++)
        if (InputSDL_DeviceOpen(d))
            InputSDL_DevicePref(d, opts[n++], (int)sizeof opts[0]);
    for (i = 0; i < n; i++)
        if (!SDL_strcasecmp(opts[i], cur))
            at = i;
    at = step(at, dir, n);
    InputSDL_SetPlayerPref(p, opts[at]);
    save();
}

static void select_show(char *out, int32_t cap) { snprintf(out, (size_t)cap, "PRESS FIRE"); }

/* SELECT JOYPAD (SWOS 2020's selectJoypadWithButtonPress): the next pad a button is pressed on
 * is this player's. ESC leaves it as it was. */
static void select_joypad(int32_t p)
{
    int dev = -1, button = -1, found = 0, any = 0;
    char line[96];
    for (int d = 0; d < InputSDL_MaxDevices(); d++)
        any |= InputSDL_DeviceOpen(d);
    if (!any) {
        note("NO JOYPAD IS CONNECTED");
        return;
    }
    snprintf(line, sizeof line, "PRESS A BUTTON ON PLAYER %d'S PAD   ESC: LEAVE IT", (int)p + 1);
    note_now(line);
    /* The press that chose the row (a pad's fire or a key) only starts the wait -- it is held as
     * the wait begins, so it does not count: the NEXT press picks the pad, whichever pad it is on
     * (a row chosen with one pad can give player 1 another). */
    InputSDL_PadPressBegin();
    InputSDL_CaptureKey(1);
    /* Waiting: the row's value box in yellow (15) until a pad answers or ESC, so it shows that it
     * waits for a press (its own light blue, 13, back after). */
    MenuEntry *waitBox = !found && s_activeRow >= 0 ? entry_at(Page_label0 + 2 * s_activeRow + 1) : NULL;
    const uint16_t waitBoxWas = waitBox ? waitBox->bgColor : 0;
    if (waitBox) {
        waitBox->bgColor = kWaitColour;
        CallDrawMenuItem(waitBox);
    }
    for (; !found;) {
        MenuCheckControls();
        extern uint16_t _quitToDos;         /* (the window closed: no more waiting) */
        if (InputSDL_CapturedKey() == SDL_SCANCODE_ESCAPE || _quitToDos)
            break;
        if (InputSDL_CapturedKey() != SDL_SCANCODE_UNKNOWN)
            InputSDL_CaptureKey(1);         /* (another key: still waiting) */
        if (InputSDL_PadPressPoll(-1, &dev, &button)) {
            found = 1;
            break;
        }
        CallDrawMenuItem(entry_at(Page_note));
    }
    InputSDL_CaptureKey(0);
    if (waitBox) {
        waitBox->bgColor = waitBoxWas;
        CallDrawMenuItem(waitBox);
    }
    fprintf(stderr, "[settings] SELECT JOYPAD, player %d: %s\n", (int)p + 1, found ? "a pad chosen" : "left");
    if (found) {
        char name[64];
        InputSDL_GivePlayerDevice(p, dev);
        InputSDL_DeviceLabel(dev, name, sizeof name);
        snprintf(line, sizeof line, "%s SELECTED", name);
        upper(s_note, sizeof s_note, line);
        save();
        page_refresh();                 /* (shown now, not once the button is let go) */
        note_now(s_note);
    } else
        note("");
    release_wait(found ? dev : -2, found ? button : -1);
}

static void setup_show(int32_t p, char *out, int32_t cap)
{
    snprintf(out, (size_t)cap, "%s", InputSDL_PlayerDevice(p) >= 0 ? "BUTTONS, STICK" : "NO PAD");
}

static void joypad_setup(int32_t p)
{
    uint8_t *menu;
    s_setupDev = InputSDL_PlayerDevice(p);
    if (s_setupDev < 0) {
        note(p ? "PLAYER 2 HAS NO PAD" : "PLAYER 1 PLAYS WITH THE KEYBOARD ALONE");
        return;
    }
    menu = MenuJson_Load(JOYPAD_CONFIG_NAME);
    if (!menu) {
        fprintf(stderr, "[settings] cannot show %s\n", JOYPAD_CONFIG_NAME);
        return;
    }
    ShowMenu(menu);
}

static const char *p1_name(void)              { return InputSDL_PlayerPref(0)[0] ? "PLAYER 1" : "PLAYER 1 (AUTO)"; }
static const char *p2_name(void)              { return InputSDL_PlayerPref(1)[0] ? "PLAYER 2" : "PLAYER 2 (AUTO)"; }
static void p1_show(char *o, int32_t c)       { control_show(0, o, c); }
static void p2_show(char *o, int32_t c)       { control_show(1, o, c); }
static void p1_change(int32_t dir)            { control_change(0, dir); }
static void p2_change(int32_t dir)            { control_change(1, dir); }
static void p1_select(int32_t dir)            { (void)dir; select_joypad(0); }
static void p2_select(int32_t dir)            { (void)dir; select_joypad(1); }
static void p1_setup_show(char *o, int32_t c) { setup_show(0, o, c); }
static void p2_setup_show(char *o, int32_t c) { setup_show(1, o, c); }
static void p1_setup(int32_t dir)             { (void)dir; joypad_setup(0); }
static void p2_setup(int32_t dir)             { (void)dir; joypad_setup(1); }

static void keys_show(char *o, int32_t c)     { snprintf(o, (size_t)c, "REDEFINE"); }
static void keys_change(int32_t dir)
{
    extern void ControlsMenu_Show(void);    /* the keyboard's keys (src/controls_menu.c) */
    (void)dir;
    ControlsMenu_Show();
}

static void autodetect_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", on_off(InputSDL_AutoDetect())); }
static void autodetect_change(int32_t dir)
{
    (void)dir;
    InputSDL_SetAutoDetect(!InputSDL_AutoDetect());
    note(InputSDL_AutoDetect() ? "A PAD PLUGGED IN GOES TO A FREE PLAYER" : "A PAD PLUGGED IN WAITS FOR SELECT JOYPAD");
    save();
}

static void shoulders_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", on_off(InputSDL_ShouldersOff())); }
static void shoulders_change(int32_t dir)
{
    (void)dir;
    InputSDL_SetShouldersOff(!InputSDL_ShouldersOff());
    note(InputSDL_ShouldersOff() ? "SHOULDERS AND STICK CLICKS ARE NO FIRE OR BENCH"
                                 : "SHOULDERS CAN BE FIRE OR BENCH");
    save();
}

/* CALL BENCH, each player's own: how he calls his bench in every match he plays, offline and
 * online, in any gameplay style -- the second fire button and three taps (the PC's way), the taps
 * alone (the Amiga's) or the button alone. Online the lobby takes it to the match setup. */
static void bench_show_for(int player, char *o, int32_t c)
{
    static const char *const k[3] = { "BUTTON OR TAPS", "TAPS ONLY", "BUTTON ONLY" };
    snprintf(o, (size_t)c, "%s", k[InputSDL_CallBench(player)]);
}
static void bench_change_for(int player, int32_t dir)
{
    static const char *const k[3] = { "THE 2ND FIRE BUTTON OR THREE TAPS", "THREE TAPS, AS ON THE AMIGA",
                                      "THE 2ND FIRE BUTTON ALONE" };
    const int mode = (int)step(InputSDL_CallBench(player), dir, 3);
    InputSDL_SetCallBench(player, mode);
    note(k[mode]);
    save();
}
static void bench1_show(char *o, int32_t c) { bench_show_for(1, o, c); }
static void bench1_change(int32_t dir)      { bench_change_for(1, dir); }
static void bench2_show(char *o, int32_t c) { bench_show_for(2, o, c); }
static void bench2_change(int32_t dir)      { bench_change_for(2, dir); }

static void deadzone_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%d%%", InputSDL_StickDeadzonePercent()); }

/* The ends of the rows with a - and a + (Row.edge). */
static int32_t ends(int v, int lo, int hi) { return v <= lo ? -1 : v >= hi ? 1 : 0; }
static int32_t deadzone_edge(void) { return ends(InputSDL_StickDeadzonePercent(), 5, 90); }
static void deadzone_change(int32_t dir)
{
    int v = InputSDL_StickDeadzonePercent() + 5 * dir;
    v = v < 5 ? 90 : v > 90 ? 5 : v;
    InputSDL_SetStickDeadzone(v);
    if (g_arcadeOpts)
        g_arcadeOpts->stick_deadzone = v;
    note("HOW FAR A STICK MUST GO BEFORE IT COUNTS");
    save();
}

/* MOUSE POINTER: [input] mouse_cursor (src/mouse_cursors.c; launcher options, agent A). */
static void pointer_show(char *o, int32_t c)
{
    extern int32_t MouseCursors_Style(void);
    static const char *const k[3] = { "SYSTEM", "WORKBENCH 2.04", "WORKBENCH 1.X" };
#ifdef SWOS_OGXBOX_BUILD        /* (no system pointer there: the pad's is one of the two drawn ones) */
    snprintf(o, (size_t)c, "%s", k[MouseCursors_Style() == 2 ? 2 : 1]);
#else
    snprintf(o, (size_t)c, "%s", k[MouseCursors_Style()]);
#endif
}
static void pointer_change(int32_t dir)
{
    extern int32_t MouseCursors_Style(void);
    extern void MouseCursors_Apply(int32_t style);
#ifdef SWOS_OGXBOX_BUILD
    (void)dir;
    MouseCursors_Apply(MouseCursors_Style() == 2 ? 1 : 2);
#else
    MouseCursors_Apply(step(MouseCursors_Style(), dir, 3));
#endif
    if (g_arcadeOpts)
        g_arcadeOpts->mouse_cursor = MouseCursors_Style();
#ifdef SWOS_OGXBOX_BUILD
    note("THE POINTER THE RIGHT STICK MOVES IN THE MENUS");
#else
    note("THE MOUSE POINTER IN THE MENUS");
#endif
    save();
}

/* NEWS AND TIPS TICKER (SWOS 2020's name for it): ON / OFF, as SWOS 2020's -- [mod.ticker] speed = slow | off (normal and fast, the ini's
 * alone, show as ON). SWOS United's news line on the main menu (src/mod_united_ticker.c), a static
 * mod there (never in OPTIONS -> MODS): its switch is here. */
static int32_t ticker_on(void)
{
    extern const char *ModApi_Setting(const char *slug, const char *key, const char *fallback);
    return strcmp(ModApi_Setting("ticker", "speed", "slow"), "off") != 0;
}
static void ticker_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", on_off(ticker_on())); }
static void ticker_change(int32_t dir)
{
    extern int32_t ModApi_SetSetting(const char *slug, const char *key, const char *value);
    extern int32_t Mods_IsOn(const char *slug);
    const int32_t on = !ticker_on();
    (void)dir;
    ModApi_SetSetting("ticker", "speed", on ? "slow" : "off");
    note(!Mods_IsOn("ticker") ? "THIS GAME HAS NO NEWS TICKER"
         : on ? "THE NEWS LINE ON THE MAIN MENU" : "NO NEWS LINE ON THE MAIN MENU");
}

static const Row k_controlRows[] = {
    { "PLAYER 1",                 p1_show,         p1_change,     kLabelPlayer1, .name = p1_name },
    { "P1 SELECT JOYPAD",         select_show,     p1_select,     kLabelPlayer1 },
    { "P1 CONTROLLER SETUP",      p1_setup_show,   p1_setup,      kLabelPlayer1 },
    { "P1 CALL BENCH",            bench1_show,     bench1_change, kLabelPlayer1, .help = "WHICH PRESS CALLS THE BENCH IN A MATCH" },
    { "PLAYER 2",                 p2_show,         p2_change,     kLabelPlayer2, .name = p2_name },
    { "P2 SELECT JOYPAD",         select_show,     p2_select,     kLabelPlayer2 },
    { "P2 CONTROLLER SETUP",      p2_setup_show,   p2_setup,      kLabelPlayer2 },
    { "P2 CALL BENCH",            bench2_show,     bench2_change, kLabelPlayer2, .help = "WHICH PRESS CALLS THE BENCH IN A MATCH" },
    { "KEYBOARD KEYS",            keys_show,       keys_change },
    { "AUTO-DETECT JOYPADS",      autodetect_show, autodetect_change, .help = "A PAD PLUGGED IN GOES TO A FREE PLAYER" },
    { "DISABLE SHOULDER BUTTONS", shoulders_show,  shoulders_change, .help = "SHOULDERS AND STICK CLICKS DO NOTHING" },
    { "STICK DEAD ZONE",          deadzone_show,   deadzone_change, .help = "HOW FAR A STICK MUST GO BEFORE IT COUNTS", .wide = 1, .edge = deadzone_edge },
};
static const Page k_controlsPage = { "CONTROLS", k_controlRows, (int32_t)(sizeof k_controlRows / sizeof k_controlRows[0]),
                                     (1u << 4) | (1u << 8) };   /* player 1, player 2, the rest */
_Static_assert(sizeof k_controlRows / sizeof k_controlRows[0] <= kRows, "a settings page holds kRows rows at most");

/* ===================================================================== VIDEO */

static PlatformInitOptions s_none;      /* (no options published: nothing to show, nothing kept) */
static PlatformInitOptions *O(void) { return g_arcadeOpts ? g_arcadeOpts : &s_none; }

static void winmode_show(char *o, int32_t c)
{
    static const char *const k[3] = { "WINDOWED", "FULLSCREEN", "EXCLUSIVE FULLSCREEN" };
    snprintf(o, (size_t)c, "%s", k[Platform_GetFullscreenMode()]);
}
static void winmode_change(int32_t dir)
{
    PlatformFullscreenMode m = (PlatformFullscreenMode)step((int32_t)Platform_GetFullscreenMode(), dir, 3);
    /* EXCLUSIVE FULLSCREEN changes the monitor's own mode, and with more than one monitor the
     * desktop may rearrange them or turn the others off (two monitors, one left: 2026-12-19).
     * Asked first there; NO goes on to the mode after it. */
    if (m == PLATFORM_FULLSCREEN_EXCLUSIVE && Platform_DisplayCount() > 1) {
        static const char *const kButtons[2] = { "YES", "NO" };
        if (MenuDialog_Show("EXCLUSIVE FULLSCREEN", "THIS CHANGES THE MONITOR'S OWN MODE."
                            "|YOUR OTHER MONITORS MAY GO DARK OR BE REARRANGED."
                            "|SWITCH TO EXCLUSIVE FULLSCREEN?", kButtons, 2, 1) != 0) {
            m = (PlatformFullscreenMode)step((int32_t)m, dir, 3);
            note("EXCLUSIVE FULLSCREEN SKIPPED");
            if (m == Platform_GetFullscreenMode())
                return;
        }
    }
    Platform_SetFullscreenMode(m);
    O()->fullscreen = m;
    save();
}

/* WINDOW SCALE: AUTO (the most whole times the picture fits the monitor), then 1X up to that
 * most -- a bigger one would not fit (Platform_WindowScaleMax). */
static void scale_show(char *o, int32_t c)
{
    if (Platform_WindowScaleAuto())
        snprintf(o, (size_t)c, "AUTO (%dX)", Platform_GetWindowScale());
    else
        snprintf(o, (size_t)c, "%dX", Platform_GetWindowScale());
}
static int32_t scale_edge(void)
{
    return Platform_WindowScaleAuto() ? 2 : Platform_GetWindowScale() <= 1 ? -1
         : Platform_GetWindowScale() >= Platform_WindowScaleMax() ? 1 : 0;
}
static void scale_change(int32_t dir);
/* The value fired: AUTO, or the player's own -- which starts at the size AUTO made. */
static void scale_field(void)
{
    const int s = Platform_WindowScaleAuto() ? Platform_GetWindowScale() : 0;
    Platform_SetWindowScale(s);
    O()->win_scale = s;
    note(s ? "YOUR OWN SIZE: - AND + CHANGE IT" : "THE GAME CHOOSES THE SIZE");
    save();
}
static void scale_change(int32_t dir)
{
    const int most = Platform_WindowScaleMax();
    const int now = Platform_WindowScaleAuto() ? 0 : Platform_GetWindowScale();
    const int s = (int)step(now > most ? most : now, dir, most + 1);    /* (0 AUTO, 1..most) */
    Platform_SetWindowScale(s);
    O()->win_scale = s;
    if (Platform_GetFullscreenMode() != PLATFORM_FULLSCREEN_NONE)
        note("THE WINDOW'S SIZE, WHEN IT IS ONE");
    save();
}

static void vsync_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", on_off(O()->vsync)); }
/* Rows greyed while the renderer that draws now does nothing with them (Platform_RendererInUse:
 * SDL's software renderer has no VSYNC, no SCALING SMOOTH, no SMOOTH SCROLLING; the PIXEL FILTER
 * is the GPU presenter's). Pressed, they say why and stay as they are. */
/* By the renderer RENDERER now says, at once: the one that draws until it is changed here, then
 * the one chosen (the next start's) -- AUTO again: what it took at this start, the GPU if the run
 * began with a choice. */
static int s_rendererChanged;       /* RENDERER was changed in this run: what draws now is not what AUTO will take */
static int s_rendererAtStart = -1;  /* [video] renderer before the first change */
static int rows_renderer(void)
{
    const int now = Platform_RendererInUse();
    if (!s_rendererChanged)
        return now;
    if (O()->renderer != PLATFORM_RENDERER_AUTO)
        return (int)O()->renderer;
    return s_rendererAtStart == PLATFORM_RENDERER_AUTO ? now : PLATFORM_RENDERER_ACCEL;
}
static int sw_off(void)  { return rows_renderer() == PLATFORM_RENDERER_SOFTWARE; }
static int gpu_off(void) { return rows_renderer() != PLATFORM_RENDERER_ACCEL; }
/* SMOOTH MOTION ([video] smooth_motion): the GPU presenter's, with SMOOTH SCROLLING (the shift is its). */
/* OpenGL and Metal read the screen's clock from their presents, which only vsync makes refreshes
 * (GpuPresent_ClockNeedsVsync; Direct3D 11 has the clock itself): without VSYNC the row did
 * nothing there and said ON -- greyed since 2026-12-08. By the setting, as VSYNC's own change is
 * the next start's; a driver that gave none though asked is said as well. */
static int motion_vsync(void)       /* 0 fine, 1 VSYNC is off, 2 on but the driver gave none */
{
    extern int32_t GpuPresent_ClockNeedsVsync(void);
    if (!GpuPresent_ClockNeedsVsync())
        return 0;
    return !O()->vsync ? 1 : Platform_SmoothMotionNoVsync() ? 2 : 0;
}
/* A shader (a slang preset: Retro TV) takes the picture at the game's own size and filters it
 * itself: neither SMOOTH MOTION nor PIXEL FILTER does anything with one, and both said so little
 * -- the rows are greyed while one is on, with the reason. */
static int shader_on(void)
{
    extern int32_t GpuSlang_Active(void);
    return GpuSlang_Active() != 0;
}
static int motion_off(void) { return gpu_off() || !O()->subpixel_scroll || motion_vsync() || shader_on(); }
static const char *motion_why(void)
{
    return gpu_off() ? "THE GPU RENDERER ONLY" : !O()->subpixel_scroll ? "NEEDS SMOOTH SCROLLING ON" :
           motion_vsync() == 1 ? "NEEDS VSYNC ON" : motion_vsync() ? "NO VSYNC FROM THE DRIVER" :
           "NOT WITH A SHADER (RETRO TV)";
}
#ifndef SWOS_OGXBOX_BUILD          /* (the Xbox has its own, below) */
static void motion_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", on_off(O()->smooth_motion)); }
static void motion_change(int32_t dir)
{
    (void)dir;
    O()->smooth_motion = !O()->smooth_motion;
    Platform_SetSmoothMotion(O()->smooth_motion);
    save();
    /* Turned on with VSYNC off (Direct3D 11: the row is open there, the screen's clock is its own):
     * it works, but frames shown out of step with the screen can still jolt -- the hint, where the
     * player looks next. */
    note(O()->smooth_motion && !O()->vsync ? "NOT SMOOTH? TRY IT WITH VSYNC ON" : "");
}
#endif
static const char *sw_why(void)  { return "NOT WITH THE SOFTWARE RENDERER"; }
static const char *gpu_why(void) { return "THE GPU RENDERER ONLY"; }

/* (No question about a gameplay style faster than the monitor any more -- PC DOS's 70 on 60 Hz:
 * the game keeps its pace with VSYNC on, src/platform_sdl.c's frame_skip_on.) */
static void vsync_change(int32_t dir)
{
    (void)dir;
    O()->vsync = !O()->vsync;
    restart_for_int("vsync", !O()->vsync, O()->vsync);
    later();
    save();
}

static void scroll_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", on_off(O()->subpixel_scroll)); }
static void scroll_change(int32_t dir) { (void)dir; O()->subpixel_scroll = !O()->subpixel_scroll; Platform_SetSubpixelScroll(O()->subpixel_scroll); save(); }

#ifdef SWOS_OGXBOX_BUILD
/* SMOOTH MOTION: at every TV refresh the camera and the figures where they are between the game's
 * frames (ON) or not; it needs SMOOTH SCROLLING, and does something only with the game slower
 * than the TV (the Amiga's 50 on a 60 Hz TV). */
extern void Platform_SetSmoothMotion(int mode);
extern int Platform_SmoothMotion(void);
static void motion_show(char *o, int32_t c)
{
    const int m = Platform_SmoothMotion();
    snprintf(o, (size_t)c, "%s", on_off(m != 0));
}
static void motion_change(int32_t dir)
{
    const int next = Platform_SmoothMotion() ? 0 : 2;
    (void)dir;
    O()->ogx_smooth_motion = next;
    Platform_SetSmoothMotion(next);
    if (next && !O()->subpixel_scroll)
        note("SMOOTH MOTION NEEDS SMOOTH SCROLLING ON");
    save();
}
#endif

/* SCALING: SOFT PIXELS (SMOOTH until 2026-12-29: taken for SMOOTH MOTION), SHARP PIXELS, and
 * PIXEL PERFECT on a screen it does something for (platform_sdl.c
 * Platform_PixelPerfectOffer) -- set and shown on another, it is SHARP there, and said so. */
extern int  Platform_PixelPerfectOffer(int *w, int *h, int *n);
extern int  Platform_SharpPicture(int *w, int *h, int *n);
extern void Platform_SetPixelPerfect(int on);
static int32_t perfect_offered(void)
{
#ifdef SWOS_OGXBOX_BUILD        /* (the Xbox: its own row, PIXEL PERFECT, by the TV's mode) */
    return 0;
#else
    int w, h, n;
    return Platform_PixelPerfectOffer(&w, &h, &n);
#endif
}
static int32_t scaling_now(void) { return O()->scaling_smooth ? 0 : O()->pixel_perfect && perfect_offered() ? 2 : 1; }
static const char *in_language(const char *text) { const char *t = tr_text(text); return t ? t : text; }
/* What the value comes to on this screen; in a window only what it is. */
static const char *scaling_note(void)
{
    static char line[96];
    const int32_t at = scaling_now();
    int w = 0, h = 0, n = 0, border;
#ifdef SWOS_OGXBOX_BUILD        /* (the Xbox: the GPU sizes the picture for the TV, not SDL's window) */
    if (at >= 0)
        return "HOW THE PIXELS LOOK, NOT HOW THE GAME MOVES";
#endif
    if (at == 2) {
        (void)Platform_PixelPerfectOffer(&w, &h, &n);
        snprintf(line, sizeof line, "PIXEL PERFECT: %dX%d, %dX, %s", w, h, n, in_language("LESS PITCH"));
        return line;
    }
    if (at == 1 && (border = Platform_SharpPicture(&w, &h, &n)) >= 0) {
        snprintf(line, sizeof line, "%s: %dX%d, %dX, %s", in_language("SHARP PIXELS"), w, h, n,
                 in_language(border ? "WITH A BORDER" : "FILLS THE SCREEN"));
        return line;
    }
    return "HOW THE PIXELS LOOK, NOT HOW THE GAME MOVES";
}
static void scaling_show(char *o, int32_t c)
{
    static const char *const k[3] = { "SOFT PIXELS", "SHARP PIXELS", "PIXEL PERFECT" };
    snprintf(o, (size_t)c, "%s", k[scaling_now()]);
}
static void scaling_change(int32_t dir)
{
    const int32_t to = step(scaling_now(), dir, perfect_offered() ? 3 : 2);
    O()->scaling_smooth = to == 0;
    O()->pixel_perfect = to == 2;
    Platform_SetScalingSmooth(O()->scaling_smooth);
    Platform_SetPixelPerfect(O()->pixel_perfect);
    note(scaling_note());
    save();
}

/* MONITOR: the one the game is on and opens on ([video] screen), its size beside its number;
 * a change moves the window there at once (Platform_MoveToDisplay). One monitor: nothing to pick. */
static void monitor_show(char *o, int32_t c)
{
#ifdef SWOS_OGXBOX_BUILD
    {   /* (the Xbox: one TV -- its standard and mode instead, NTSC-M 720P 16:9) */
        extern void Ogx_TvDesc(char *out, int size);
        Ogx_TvDesc(o, (int)c);
        return;
    }
#endif
    const int n = Platform_DisplayCount();
    const int d = O()->screen >= 0 && O()->screen < n ? O()->screen : 0;
    char size[24];
    Platform_DisplayDesc(d, size, (int)sizeof size);
    snprintf(o, (size_t)c, "%d: %s", d + 1, size);
}
static void monitor_change(int32_t dir)
{
    const int n = Platform_DisplayCount();
    if (n < 2) {
        note("ONLY ONE MONITOR");
        return;
    }
    O()->screen = step(O()->screen >= 0 && O()->screen < n ? O()->screen : 0, dir, n);
    Platform_MoveToDisplay(O()->screen);
    note("THE GAME IS ON IT NOW, AND STARTS THERE");
    save();
}

static void renderer_show(char *o, int32_t c)
{
    /* AUTO names what it took (Platform_RendererInUse) -- until it is changed: then the next start's */
    static const char *const k[3] = { "SOFTWARE", "GPU", "SDL" };
    const int r = (int)O()->renderer, now = Platform_RendererInUse();
    if (r >= 0 && r <= 2)
        snprintf(o, (size_t)c, "%s", k[r]);
    else if ((s_rendererChanged && s_rendererAtStart != PLATFORM_RENDERER_AUTO) || now < 0 || now > 2)
        snprintf(o, (size_t)c, "AUTO");
    else
        snprintf(o, (size_t)c, "AUTO (%s)", k[now]);
}
static void renderer_change(int32_t dir)
{
    /* AUTO, GPU, SDL, SOFTWARE */
    static const PlatformRendererMode k[4] = { PLATFORM_RENDERER_AUTO, PLATFORM_RENDERER_ACCEL, PLATFORM_RENDERER_SDL, PLATFORM_RENDERER_SOFTWARE };
    int32_t at = 0;
    for (int32_t i = 0; i < 4; i++)
        if (k[i] == O()->renderer)
            at = i;
    if (!s_rendererChanged)
        s_rendererAtStart = (int)O()->renderer;
    O()->renderer = k[step(at, dir, 4)];
    s_rendererChanged = 1;
    restart_for_int("renderer", s_rendererAtStart, (int)O()->renderer);
    later();
    save();
}

static void cursor_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", s_cursorSteady ? "STEADY" : "FLASHING"); }
static void cursor_change(int32_t dir)
{
    (void)dir;
    MenuLook_SetCursor(!s_cursorSteady);
    O()->menu_cursor = s_cursorSteady;
    save();
}

/* ---- launcher options (agent A): the SWOS United Launcher's, in the game ---- */

/* RESOLUTION: [video] resolution -- the render's SHAPE (swos_settings.c), auto (the display's) or
 * one of the common shapes; a hand-written WxH shows as it is and steps to AUTO. */
static const struct { const char *name; int w, h; } k_shapes[] = {
    { "AUTO", 0, 0 }, { "4:3", 1440, 1080 }, { "16:10", 1920, 1200 }, { "16:9", 1920, 1080 },
    { "21:9", 2560, 1080 }, { "32:9", 3840, 1080 },
};
enum { kShapes = (int)(sizeof k_shapes / sizeof k_shapes[0]) };

static int32_t shape_index(void)
{
    for (int32_t i = 0; i < kShapes; i++)
        if (O()->res_w == k_shapes[i].w && O()->res_h == k_shapes[i].h)
            return i;
    if (O()->res_w <= 0 || O()->res_h <= 0)
        return 0;
    return -1;
}

/* The display the game's window is on: its desktop size (16:9 when it can't be had). */
static void display_size(int *dw, int *dh)
{
    SDL_DisplayMode dm;
    SDL_Window *w = SDL_GetKeyboardFocus();        /* (the game's window: it has the keys) */
    const int d = w ? SDL_GetWindowDisplayIndex(w) : O()->screen;
    *dw = 16;
    *dh = 9;
    if (SDL_GetDesktopDisplayMode(d >= 0 ? d : 0, &dm) == 0 && dm.w > 0 && dm.h > 0) {
        *dw = dm.w;
        *dh = dm.h;
    }
}

/* AUTO's shape, as WINDOW SCALE's AUTO shows its factor: the nearest of the shapes when it is
 * within 3 % of one (3440x1440 is 21:9, as sold), else the display's own, reduced. */
static void auto_shape(char *o, int32_t c)
{
    int dw, dh;
    display_size(&dw, &dh);
    const double r = (double)dw / dh;
    for (int32_t i = 1; i < kShapes; i++) {
        const double k = (double)k_shapes[i].w / k_shapes[i].h;
        if (r > k * 0.97 && r < k * 1.03) {
            snprintf(o, (size_t)c, "AUTO (%s)", k_shapes[i].name);
            return;
        }
    }
    int a = dw, b = dh;
    while (b) { const int t = a % b; a = b; b = t; }
    snprintf(o, (size_t)c, "AUTO (%d:%d)", dw / a, dh / a);
}

/* PICTURE SHAPE, then WIDE FILL (Playa, 2026-11-26; FILL until 2026-12-11: it only ever fills the sides): what WIDESCREEN and ASPECT RATIO were, the shape
 * chosen first. ASPECT RATIO said AUTO (16:9) with WIDESCREEN OFF, the picture its own shape all
 * the same. SWOS.ini keeps its keys: ORIGINAL is [video] widescreen=false; another shape is
 * [video] resolution (AUTO: the display's), filled with more pitch (widescreen=true) or the
 * original picture stretched over it (widescreen=stretch). All of it at once, the window
 * taking its shape (wide_live); between ORIGINAL and a shape it was the next start's until 2026-12-19. */
static int32_t s_runWide = -1;  /* the widescreen the picture is set up for (the page's first show, then wide_live) */
static int32_t s_fill;          /* WIDE FILL while the shape is ORIGINAL: 1 MORE PITCH, 2 STRETCH */

/* ORIGINAL, MORE PITCH or STRETCH: at once, the window taking its shape -- nothing waits for a
 * start (it did until 2026-12-19: the window kept the old shape until then). */
static void wide_live(int32_t now)
{
    extern void Platform_SetStretch(int on);
    extern void Video_WidescreenChanged(const PlatformInitOptions *o, int dw, int dh);
    int dw = O()->res_w, dh = O()->res_h;
    if (dw <= 0 || dh <= 0)
        display_size(&dw, &dh);
    s_runWide = now;
    Platform_SetStretchShape(O()->res_w, O()->res_h);
    Platform_SetStretch(now == 2);
    Video_WidescreenChanged(O(), dw, dh);
}

static void shape_start(void)
{
    if (s_runWide < 0)
        s_runWide = O()->widescreen;
    if (!s_fill)
        s_fill = O()->widescreen == 2 ? 2 : 1;
}

#ifdef SWOS_OGXBOX_BUILD
/* Original Xbox: a TV is 4:3 or 16:9 (the dashboard says which) and the match's picture is 240
 * lines of square pixels, as wide as the shape: 320 or 426 (Ogx_View240Width). So two shapes,
 * 4:3 and 16:9 -- [video] resolution 1440x1080 or 1920x1080, AUTO the TV's own; ORIGINAL
 * (widescreen=false) shows as 4:3, which it is here. 4:3 is the picture's width only (the
 * menus at once, a match from its kick-off), the menus' render as it was. */
static int32_t ogx_shape_43(void)
{
    if (O()->widescreen == 0)
        return 1;
    if (O()->res_w > 0 && O()->res_h > 0)
        return O()->res_w * 3 <= O()->res_h * 4;
    {
        extern void Ogx_DisplayAspect(int *w, int *h);
        int aw = 16, ah = 9;
        Ogx_DisplayAspect(&aw, &ah);
        return aw * 3 <= ah * 4;
    }
}
static void shape_show(char *o, int32_t c)
{
    shape_start();
    snprintf(o, (size_t)c, "%s", ogx_shape_43() ? "4:3" : "16:9");
}
static void shape_change(int32_t dir)
{
    extern void Ogx_SetOriginalShape(int on);
    const int32_t to43 = !ogx_shape_43();
    (void)dir;
    shape_start();
    if (O()->widescreen == 0)
        O()->widescreen = 1;
    O()->res_w = to43 ? 1440 : 1920;
    O()->res_h = 1080;
    Ogx_SetOriginalShape(to43);
    if (O()->widescreen != s_runWide)       /* (from ORIGINAL: the menus' width is the start's) */
        later();
    else
        note(to43 ? "4:3, 320X240 IN A MATCH" : "16:9, THE WHOLE TV");
    save();
}
#else
static void shape_show(char *o, int32_t c)
{
    shape_start();
    const int32_t i = shape_index();
    if (O()->widescreen == 0)
        snprintf(o, (size_t)c, "ORIGINAL");
    else if (i == 0)
        auto_shape(o, c);
    else if (i > 0)
        snprintf(o, (size_t)c, "%s", k_shapes[i].name);
    else
        snprintf(o, (size_t)c, "%dX%d", O()->res_w, O()->res_h);
}
static void shape_change(int32_t dir)
{
    extern int Video_ResolutionChanged(const PlatformInitOptions *o, int dw, int dh);
    shape_start();
    const int32_t now = O()->widescreen == 0 ? 0 : 1 + (shape_index() < 0 ? 0 : shape_index());
    const int32_t pos = step(now, dir, kShapes + 1);   /* (0 ORIGINAL, then k_shapes) */
    int dw = 16, dh = 9;
    if (pos == 0) {
        s_fill = O()->widescreen;
        O()->widescreen = 0;
    } else {
        if (O()->widescreen == 0)
            O()->widescreen = s_fill;
        O()->res_w = k_shapes[pos - 1].w;
        O()->res_h = k_shapes[pos - 1].h;
    }
    wide_live(O()->widescreen);
    if (O()->widescreen != 1) {             /* (ORIGINAL, or a shape stretched) */
        note(pos == 0 ? "THE PICTURE'S OWN SHAPE" : "THE WINDOW'S SHAPE, THE PICTURE STRETCHED OVER IT");
        save();
        return;
    }
    if (O()->res_w > 0) {
        dw = O()->res_w;
        dh = O()->res_h;
    } else {
        display_size(&dw, &dh);
    }
    Platform_SetStretchShape(O()->res_w, O()->res_h);  /* (STRETCH: the window takes it) */
    if (Video_ResolutionChanged(O(), dw, dh))
        note(pos > 1 ? "MORE PITCH WHEN WIDER" : "THE DISPLAY'S OWN SHAPE");
    else
        note(pos > 1 ? "THE WINDOW'S SHAPE, THE PICTURE STRETCHED OVER IT" : "THE DISPLAY'S OWN SHAPE");
    save();
}
#endif

/* WIDE FILL (MORE PITCH or STRETCH), and with the shape ORIGINAL the same row as GAME RESOLUTION
 * ([video] game_resolution, platform_sdl.h): the picture a match is drawn in -- AUTO the gameplay
 * style's own, or the Amiga's 336x272, the PC's 320x200, the Xbox 360 game's 320x256, the original
 * Xbox port's 320x240, whatever the style. With STRETCH the SCALING row is GAME RESOLUTION (below).
 * The picture only: the match is computed in its style's view. From the next match. */
/* (named by their size, not by AMIGA / PC DOS / XBLA: the XBLA gameplay style is drawn in the
 *  Amiga's picture, so an entry XBLA read as that style's and was not) */
enum { kGameRes = 5 };
static const char *const k_gameRes[kGameRes] = { "AUTO", "336X272", "320X200", "320X256", "320X240" };
/* ... and its size, said in the note line: the value's field has no room for it. */
static const char *res_note(void)
{
    extern int _gDosView;
    static const char *const whose[kGameRes] = {
        NULL, "336X272: AS ON THE AMIGA (ASWOS)", "320X200: AS IN THE DOS VERSION (PC SWOS)",
        "320X256: AS ON THE XBOX 360 IN CLASSIC MODE", "320X240: AS IN THE SWOSU ORIGINAL XBOX PORT" };
    const int32_t r = O()->game_res >= 0 && O()->game_res < kGameRes ? O()->game_res : 0;
    if (r)
        return whose[r];
    /* (the style's own: the PC's 320x200 in its view, the Amiga's otherwise) */
    return _gDosView ? "AUTO: THE GAMEPLAY STYLE'S OWN, 320X200" : "AUTO: THE GAMEPLAY STYLE'S OWN, 336X272";
}
static const char *fill_help(void)
{
    return O()->widescreen != 0 ? "THE SIDES OF A WIDER SCREEN: MORE PITCH OR STRETCH" : res_note();
}

static const char *fill_name(void)
{
    return O()->widescreen == 0 ? "GAME RESOLUTION" : "WIDE FILL";
}
static void res_set(int32_t r)
{
    extern void Video_SetGameResolution(int res);
    O()->game_res = r;
    /* (the picture of this run: one that shows more pitch has no other until the next start) */
    Video_SetGameResolution(s_runWide == 1 ? 0 : r);
    note(res_note());
    save();
}
static int32_t res_now(void) { return O()->game_res >= 0 && O()->game_res < kGameRes ? O()->game_res : 0; }

#ifdef SWOS_OGXBOX_BUILD
/* (the Xbox: no GAME RESOLUTION, PIXEL PERFECT is its picture; the frame's width is the start's) */
static void fill_show(char *o, int32_t c)
{
    shape_start();
    snprintf(o, (size_t)c, "%s", O()->widescreen == 0 ? "-" : O()->widescreen == 2 ? "STRETCH" : "MORE PITCH");
}
static void fill_change(int32_t dir)
{
    (void)dir;
    shape_start();
    if (O()->widescreen == 0) {
        note("A SHAPE FIRST: ORIGINAL FILLS NOTHING");
        return;
    }
    {
        const int was = O()->widescreen;
        O()->widescreen = O()->widescreen == 2 ? 1 : 2;
        restart_for_int("fill", was, O()->widescreen);
    }
    s_fill = O()->widescreen;
    later();
    save();
}
#else
static void fill_show(char *o, int32_t c)
{
    shape_start();
    if (O()->widescreen == 0)
        snprintf(o, (size_t)c, "%s", k_gameRes[res_now()]);
    else
        snprintf(o, (size_t)c, "%s", O()->widescreen == 2 ? "STRETCH" : "MORE PITCH");
}
static void fill_change(int32_t dir)
{
    shape_start();
    if (O()->widescreen == 0) {
        res_set(step(res_now(), dir, kGameRes));
        return;
    }
    O()->widescreen = O()->widescreen == 2 ? 1 : 2;
    s_fill = O()->widescreen;
    wide_live(O()->widescreen);
    note(O()->widescreen == 2 ? "STRETCHED, ALWAYS SMOOTH. GAME RESOLUTION BELOW" : "MORE PITCH AT THE SIDES");
    save();
}

/* SCALING, and with WIDE FILL on STRETCH the same row as GAME RESOLUTION: a stretched picture is no
 * whole multiple, so it is always drawn smooth (platform_sdl.c) and there is nothing to choose --
 * the row picks the picture that is stretched instead. */
static int scaling_is_res(void) { return O()->widescreen == 2; }
static const char *scaling_name(void) { return scaling_is_res() ? "GAME RESOLUTION" : "SCALING"; }
static const char *scaling_help(void)
{
    return scaling_is_res() ? res_note() : scaling_note();
}
static void scaling_res_show(char *o, int32_t c)
{
    if (scaling_is_res())
        snprintf(o, (size_t)c, "%s", k_gameRes[res_now()]);
    else
        scaling_show(o, c);
}
static void scaling_res_change(int32_t dir)
{
    shape_start();
    if (scaling_is_res())
        res_set(step(res_now(), dir, kGameRes));
    else
        scaling_change(dir);
}

#endif

/* AUTO CENTERING: [video] auto_centering (platform_sdl.c Platform_SetAutoCentering). */
static void centre_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", on_off(O()->auto_centering)); }
static void centre_change(int32_t dir)
{
    extern void Platform_SetAutoCentering(int on);
    (void)dir;
    O()->auto_centering = !O()->auto_centering;
    Platform_SetAutoCentering(O()->auto_centering);
    note("THE WINDOW KEPT IN THE MIDDLE OF ITS DISPLAY");
    save();
}

/* SHOW FPS: [video] show_fps (src/fps_overlay.c). */
static void fps_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", on_off(O()->show_fps)); }
static void fps_change(int32_t dir)
{
    extern void FpsOverlay_Set(int32_t on);
    (void)dir;
    O()->show_fps = !O()->show_fps;
    FpsOverlay_Set(O()->show_fps);
    note("THE FRAMES SHOWN A SECOND, TOP RIGHT");
    save();
}

#ifdef SWOS_OGXBOX_BUILD
/* RESOLUTION: [video] xbox_resolution, the TV mode (platform_ogxbox.c Ogx_SetVideoMode) -- from
 * the next start: the video mode, pbkit's buffers and the textures are made once. */
static void resolution_show(char *o, int32_t c)
{
    /* The choice, and in brackets the mode the TV is in now when that is another (a choice
     * the dashboard does not allow, or one for the next start). */
    extern int Ogx_VideoHeight(void);
    const int r = O()->ogx_resolution, now = Ogx_VideoHeight();
    const char *nowName = now >= 1080 ? "1080I" : now >= 720 ? "720P" : "480";
    const char *name = r == 480 ? "480" : r == 720 ? "720P" : r == 1080 ? "1080I" : "AUTO";
    if (r && r == (now >= 1080 ? 1080 : now >= 720 ? 720 : 480))
        snprintf(o, (size_t)c, "%s", name);
    else
        snprintf(o, (size_t)c, "%s (%s)", name, nowName);
}
static void resolution_change(int32_t dir)
{
    static const int k[] = { 0, 480, 720, 1080 };
    int i = 0;
    while (i < 3 && k[i] != O()->ogx_resolution)
        i++;
    i = (i + (dir < 0 ? 3 : 1)) % 4;
    O()->ogx_resolution = k[i];
    note(k[i] == 1080 ? "1080I, 480X270 4X, IF THE DASHBOARD ALLOWS IT"
       : k[i] == 720  ? "720P, 426X240 3X, IF THE DASHBOARD ALLOWS IT"
       : k[i] == 480  ? "640X480"
                      : "720P IF THE DASHBOARD ALLOWS IT, ELSE 640X480");
    save();
    {   /* (leaving the page asks RESTART NOW / LATER -- unless the TV is in that mode already) */
        extern int Ogx_VideoHeight(void);
        const int now = Ogx_VideoHeight() >= 1080 ? 1080 : Ogx_VideoHeight() >= 720 ? 720 : 480;
        if ((k[i] ? k[i] : 720) != now)
            s_restartPending = 1;
    }
}
#endif

#ifdef SWOS_OGXBOX_BUILD
/* SCREEN POSITION: where this TV shows the picture, in this mode ([video] xbox_screen_<mode>) -- a
 * TV that shows it too far left loses its left columns and leaves black at the right. Fire starts
 * moving it: the d-pad moves it a TV pixel a step, fire again is done. It moves into what the TV shows and PIXEL PERFECT's picture gets as many columns
 * (lines) smaller: never stretched. At once in the menus, a match from its kick-off. */
static int8_t   s_adjUp, s_adjDown;
static uint16_t s_adjMask;
static void screen_show(char *o, int32_t c)
{
    extern int Ogx_ScreenModeIndex(void);
    const int *v = O()->ogx_screen[Ogx_ScreenModeIndex()];
    const int x = v[0] - v[2], y = v[1] - v[3];
    if (s_screenAdjust >= 0 && s_screenAdjustFn == screen_move)
        snprintf(o, (size_t)c, "X %d Y %d: D-PAD", x, y);   /* (no '+': the menu font has none) */
    else if (x || y)
        snprintf(o, (size_t)c, "X %d Y %d", x, y);
    else
        snprintf(o, (size_t)c, "AS SENT");
}
/* The mode's cuts ([video] xbox_screen_<mode>: TV pixels the TV hides left, top, right, bottom) as
 * a move (left / top less right / bottom) and a margin all round (what both sides have at least):
 * SCREEN POSITION sets the one, SCREEN SIZE the other. */
static void screen_set(int *v, int x, int y, int mx, int my)
{
    extern void Ogx_SetScreenCuts(const int cut[3][4]);
    v[0] = mx + (x > 0 ? x : 0);        /* (moved right: the TV hides the left columns) */
    v[2] = mx + (x < 0 ? -x : 0);
    v[1] = my + (y > 0 ? y : 0);
    v[3] = my + (y < 0 ? -y : 0);
    Ogx_SetScreenCuts((const int (*)[4])O()->ogx_screen);
}
static void screen_move(int dx, int dy)
{
    extern int Ogx_ScreenModeIndex(void), Ogx_View240Multiple(void);
    int *v = O()->ogx_screen[Ogx_ScreenModeIndex()];
    const int k = Ogx_View240Multiple();
    const int mx = v[0] < v[2] ? v[0] : v[2], my = v[1] < v[3] ? v[1] : v[3];
    int x = v[0] - v[2] + dx, y = v[1] - v[3] + dy;    /* (a TV pixel a step) */
    if (x < -40 * k) x = -40 * k;
    if (x > 40 * k) x = 40 * k;
    if (y < -20 * k) y = -20 * k;
    if (y > 20 * k) y = 20 * k;
    screen_set(v, x, y, mx, my);
}
/* SCREEN SIZE: the margin -- right / down bigger (less margin), left / up smaller, a TV pixel each
 * side a step; for a screen that shows less than the picture (overscan). */
static void screen_size(int dx, int dy)
{
    extern int Ogx_ScreenModeIndex(void), Ogx_View240Multiple(void);
    int *v = O()->ogx_screen[Ogx_ScreenModeIndex()];
    const int k = Ogx_View240Multiple();
    int mx = (v[0] < v[2] ? v[0] : v[2]) - dx, my = (v[1] < v[3] ? v[1] : v[3]) - dy;
    if (mx < 0) mx = 0;
    if (mx > 40 * k) mx = 40 * k;
    if (my < 0) my = 0;
    if (my > 20 * k) my = 20 * k;
    screen_set(v, v[0] - v[2], v[1] - v[3], mx, my);
}
static void size_show(char *o, int32_t c)
{
    extern int Ogx_ScreenModeIndex(void);
    const int *v = O()->ogx_screen[Ogx_ScreenModeIndex()];
    const int mx = v[0] < v[2] ? v[0] : v[2], my = v[1] < v[3] ? v[1] : v[3];
    if (s_screenAdjust >= 0 && s_screenAdjustFn == screen_size)
        snprintf(o, (size_t)c, "X -%d Y -%d: D-PAD", mx, my);
    else if (mx || my)
        snprintf(o, (size_t)c, "X -%d Y -%d", mx, my);
    else
        snprintf(o, (size_t)c, "FULL");
}
static void screen_adjust(void (*fn)(int dx, int dy), const char *how)
{
    extern int Ogx_View240Width(void), Ogx_View240Height(void), Ogx_View240Multiple(void);
    MenuEntry *e = entry_at(Page_label0 + 2 * s_activeRow + 1);
    if (s_screenAdjust < 0) {           /* (the d-pad is the picture's: no row above or below) */
        s_adjMask = e->controlMask;
        s_adjUp = e->upEntry;
        s_adjDown = e->downEntry;
        e->controlMask = 0x21 | 0x1E | 0x3C0;
        e->upEntry = e->downEntry = -1;
        s_screenAdjust = s_activeRow;
        s_screenAdjustFn = fn;
        Ogx_PresentCalib(1);
        note(how);
    } else {
        static char msg[48];
        e->controlMask = s_adjMask;
        e->upEntry = s_adjUp;
        e->downEntry = s_adjDown;
        s_screenAdjust = -1;
        Ogx_PresentCalib(0);
        snprintf(msg, sizeof msg, "PIXEL PERFECT NOW %dX%d %dX", Ogx_View240Width(), Ogx_View240Height(),
                 Ogx_View240Multiple());
        note(msg);
        save();
    }
}
static void size_change(int32_t dir)
{
    (void)dir;
    screen_adjust(screen_size, "D-PAD SIZES THE PICTURE, FIRE WHEN DONE");
}
static void screen_change(int32_t dir)
{
    (void)dir;
    screen_adjust(screen_move, "D-PAD MOVES THE PICTURE, FIRE WHEN DONE");
}
#endif

/* 320X240 2X: [video] match_view (game_loop.c MatchViewEnter, from the next kick-off; on the Xbox the menus
 * at once, platform_sdl.c ogx_render_present). */
#ifdef SWOS_OGXBOX_BUILD
/* (PIXEL PERFECT on the Xbox: the picture this TV mode takes whole times -- 320X240 2X in 480,
 *  426X240 3X in 720p, 480X270 4X in 1080i, 4:3 with PICTURE SHAPE ORIGINAL) */
static void matchview_size(char *o, int32_t c)
{
    extern int Ogx_View240Width(void), Ogx_View240Height(void), Ogx_VideoHeight(void);
    const int h = Ogx_View240Height();
    snprintf(o, (size_t)c, "%dX%d %dX", Ogx_View240Width(), h, Ogx_VideoHeight() / h);
}
static void matchview_show(char *o, int32_t c)
{
    if (O()->match_view_240)
        matchview_size(o, c);
    else
        snprintf(o, (size_t)c, "OFF");
}
#else
static void matchview_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", O()->match_view_240 ? "ON" : "OFF"); }
#endif
static void matchview_change(int32_t dir)
{
    extern int _gMatchView240;
    (void)dir;
    O()->match_view_240 = !O()->match_view_240;
    _gMatchView240 = O()->match_view_240;
#ifdef SWOS_OGXBOX_BUILD
    note(O()->match_view_240 ? "EVERY PIXEL WHOLE TIMES: MENUS AT ONCE, MATCH AT KICK-OFF"
                             : "THE PICTURE AS THE GAME DRAWS IT, SCALED TO FIT");
#else
    note(O()->match_view_240 ? "ALL 320X240, 2X: MENUS AT ONCE, MATCH AT KICK-OFF" : "THE PICTURE AS THE GAME DRAWS IT");
#endif
    save();
}

static void filter_show(char *o, int32_t c);       /* (APPEARANCE OPTIONS' section, below) */
static void filter_change(int32_t dir);
static int32_t filter_loading(void);
static const char *filter_loading_note(void);
/* The browser: the page is the window -- its size, its place and its fullscreen are the page's
 * (wasm/shell.html), and the game draws at whatever size that is (platform_sdl.c web_fit_canvas).
 * The four window rows had nothing to do there and said AUTO (1X) (2026-12-11): greyed, BROWSER.
 * WIDE FILL is always MORE PITCH there (main.c): greyed too, showing it. */
#ifdef SWOS_WASM_BUILD
static int web_off(void) { return 1; }
#define WEB_SHOW(show) static void show##_web(char *o, int32_t c) { (void)show; snprintf(o, (size_t)c, "BROWSER"); }
#define WEB_WIDE 0                      /* (no - and + on a greyed row) */
#else
#define web_off NULL
#define WEB_SHOW(show) static void show##_web(char *o, int32_t c) { show(o, c); }
#define WEB_WIDE 1
#endif
static const char *web_why(void) { return "THE BROWSER DECIDES THE WINDOW HERE"; }
static const char *web_fill_why(void) { return "IN THE BROWSER ALWAYS MORE PITCH"; }
WEB_SHOW(monitor_show)
WEB_SHOW(winmode_show)
WEB_SHOW(scale_show)
WEB_SHOW(centre_show)

static int scaling_off(void) { return !scaling_is_res() && sw_off(); }

static const Row k_videoRows[] = {
#ifdef SWOS_OGXBOX_BUILD
    /* (no window: WINDOW SCALE's place is where the TV shows the picture; no FILTER, RENDERER or
     *  VSYNC: the frame goes to the GPU as it is, its presenter waits for the blank itself) */
    { "MONITOR",            monitor_show,  monitor_change, .help = "THE SCREEN THE GAME OPENS ON" },
    { "RESOLUTION",         resolution_show, resolution_change, .help = "THE TV'S PICTURE, FROM THE NEXT START" },
    { "SCREEN POSITION",    screen_show,   screen_change, .help = "FIRE, THEN THE D-PAD MOVES THE PICTURE" },
    { "SCREEN SIZE",        size_show,     size_change, .help = "FIRE, THEN THE D-PAD SIZES THE PICTURE" },   /* (inside a screen's overscan) */
    { "PIXEL PERFECT",      matchview_show, matchview_change, .help = "EVERY PIXEL THE SAME SIZE ON THE TV" },
    { "PICTURE SHAPE",      shape_show,    shape_change, .help = "THE PICTURE'S SHAPE: 4:3 AS THE ORIGINAL, OR WIDER" },
    { "WIDE FILL",          fill_show,     fill_change, .help = "THE SIDES OF A WIDER SCREEN: MORE PITCH OR STRETCH" },
    { "SCALING",            scaling_show,  scaling_change, .help = "HOW THE PIXELS LOOK, NOT HOW THE GAME MOVES" },
    { "SMOOTH SCROLLING",   scroll_show,   scroll_change, .help = "THE PITCH SCROLLS IN STEPS FINER THAN A PIXEL" },
    { "SMOOTH MOTION",      motion_show,   motion_change, .help = "FLUID MOTION WHEN GAME'S FPS AND SCREEN'S HZ DIFFER" },
#else
    { "MONITOR",            monitor_show_web, monitor_change, 0, web_off, web_why, "THE SCREEN THE GAME OPENS ON" },
    { "WINDOW MODE",        winmode_show_web, winmode_change, 0, web_off, web_why, "A WINDOW, OR THE WHOLE SCREEN" },
    { "WINDOW SCALE",       scale_show_web,   scale_change, 0, web_off, web_why, "THE WINDOW'S SIZE. FIRE: AUTO OR YOUR OWN", .wide = WEB_WIDE, .edge = scale_edge, .field = scale_field },
    { "AUTO CENTERING",     centre_show_web,  centre_change, 0, web_off, web_why, "A MOVED OR RESIZED WINDOW GOES BACK TO THE MIDDLE" },
    { "PICTURE SHAPE",      shape_show,    shape_change, .help = "THE PICTURE'S SHAPE: 4:3 AS THE ORIGINAL, OR WIDER" },   /* ([video] widescreen=false, or resolution) */
    { "WIDE FILL",          fill_show,     fill_change, 0, web_off, web_fill_why, "THE SIDES OF A WIDER SCREEN: MORE PITCH OR STRETCH", .name = fill_name, .helpNow = fill_help },    /* ([video] widescreen=true / stretch) */
    { "SCALING",            scaling_res_show, scaling_res_change, 0, scaling_off, sw_why, .name = scaling_name, .helpNow = scaling_help },   /* (STRETCH: GAME RESOLUTION) */
    { "FILTER",             filter_show,   filter_change, .help = "ROUNDED PIXELS OR AN OLD TV'S LOOK, ONE AT A TIME",
      .off = filter_loading, .offNote = filter_loading_note },   /* (PIXEL FILTER until 2026-12-12) */
    { "RENDERER",           renderer_show, renderer_change, .help = "AUTO TAKES WHAT RUNS BEST ON THIS COMPUTER" },
    { "VSYNC",              vsync_show,    vsync_change, 0, sw_off, sw_why, "FRAMES IN STEP WITH THE SCREEN: NO TEARING" },
    { "SMOOTH SCROLLING",   scroll_show,   scroll_change, 0, sw_off, sw_why, "THE PITCH SCROLLS IN STEPS FINER THAN A PIXEL" },
    { "SMOOTH MOTION",      motion_show,   motion_change, 0, motion_off, motion_why, "FLUID MOTION WHEN GAME'S FPS AND SCREEN'S HZ DIFFER" },
#endif
};
static const Page k_videoPage = { "VIDEO OPTIONS", k_videoRows, (int32_t)(sizeof k_videoRows / sizeof k_videoRows[0]),
#ifdef SWOS_OGXBOX_BUILD
                                  (1u << 5) | (1u << 8) };   /* (SCREEN SIZE; no PIXEL FILTER, RENDERER, VSYNC) */
#else
                                  (1u << 4) | (1u << 8) };   /* the window, the picture, the drawing */
#endif
_Static_assert(sizeof k_videoRows / sizeof k_videoRows[0] <= kRows, "a settings page holds kRows rows at most");

/* ===================================================================== AUDIO */

extern uint16_t _menuMusic;
extern int _gNoAmigaSound;

static void volumes_apply(void)
{
    extern void AudioSDL_SetKindVolumes(int music, int chants, int commentary, int effects);
    PlatformInitOptions *o = O();
    AudioSDL_SetKindVolumes(o->vol_music, o->vol_chants, o->vol_commentary, o->vol_effects);
    save();
}

static void vol_show(int v, char *o, int32_t c) { snprintf(o, (size_t)c, "%d%%", v); }
static void vol_change(int *v, int32_t dir)
{
    *v += 10 * dir;
    *v = *v < 0 ? 100 : *v > 100 ? 0 : *v;
    volumes_apply();
}
static void volm_show(char *o, int32_t c) { vol_show(O()->vol_music, o, c); }
static void volc_show(char *o, int32_t c) { vol_show(O()->vol_chants, o, c); }
static void volt_show(char *o, int32_t c) { vol_show(O()->vol_commentary, o, c); }
static void vole_show(char *o, int32_t c) { vol_show(O()->vol_effects, o, c); }
static int32_t volm_edge(void) { return ends(O()->vol_music, 0, 100); }
static int32_t volc_edge(void) { return ends(O()->vol_chants, 0, 100); }
static int32_t volt_edge(void) { return ends(O()->vol_commentary, 0, 100); }
static int32_t vole_edge(void) { return ends(O()->vol_effects, 0, 100); }
static void volm_change(int32_t d) { vol_change(&O()->vol_music, d); }
static void volc_change(int32_t d) { vol_change(&O()->vol_chants, d); }
static void volt_change(int32_t d) { vol_change(&O()->vol_commentary, d); }
static void vole_change(int32_t d) { vol_change(&O()->vol_effects, d); }

/* The menus' music again, in the style chosen: StopMusic, then the menu's song. */
static void music_restart(void)
{
    extern void StopMusic(void);
    extern void TryPlayMusic(void);
    if (!_menuMusic)
        return;
    StopMusic();
    TryPlayMusic();
}

/* MATCH SOUNDS: AUTO (the PC's for a PC DOS or XBLA match, offline or the lobby's online; the Amiga's for
 * every other style), AMIGA or PC. */
static void sound_show(char *o, int32_t c)
{
    const int32_t s = DosSound_Style();
    snprintf(o, (size_t)c, "%s", s == DOS_SOUND_AUTO ? "AUTO" : s == DOS_SOUND_PC ? "PC" : "AMIGA");
}
static void sound_change(int32_t dir)
{
    static const int32_t k_order[3] = { DOS_SOUND_AUTO, DOS_SOUND_AMIGA, DOS_SOUND_PC };
    int32_t i, now = 0;
    if (_gNoAmigaSound) {
        note("NO AMIGA SOUND: THE SETUP MADE NONE");
        return;
    }
    for (i = 0; i < 3; i++)
        if (k_order[i] == DosSound_Style())
            now = i;
    DosSound_SetStyle(k_order[(now + (dir < 0 ? 2 : 1)) % 3]);
    O()->sound_style = DosSound_Style();
    save();
}

/* MENU MUSIC: UNITED, AMIGA, PC MIDI or OFF -- the menus' music in one row, in TITLE MUSIC's words
 * (they were two rows, MENU MUSIC amiga/pc/off and PC MENU MUSIC midi/mp3, and three before that:
 * Redhair). UNITED is SWOS United's menu track (src/audio.c menu_mp3_start: united_menu.mp3, a
 * music mod's or the player's own menu.mp3), PC MIDI the PC game's menu.xmi on the emulated card.
 * In SWOS.ini still [audio] music and menu_music: pc + mp3, amiga, pc + midi. Only what is there is
 * offered. OFF keeps what it had. */
enum { MENUMUSIC_UNITED, MENUMUSIC_AMIGA, MENUMUSIC_MIDI, MENUMUSIC_OFF, MENUMUSIC_COUNT };
static int32_t data_there(const char *rel)
{
    char path[1024];
    FILE *f = fopen(swos_data_path(rel, path, (uint32_t)sizeof path), "rb");
    if (f)
        fclose(f);
    return f != NULL;
}
static int32_t menumusic_now(void)
{
    return !_menuMusic ? MENUMUSIC_OFF : !DosMusic_Style() ? MENUMUSIC_AMIGA :
           DosMusic_MenuRecording() ? MENUMUSIC_UNITED : MENUMUSIC_MIDI;
}
static int32_t menumusic_there(int32_t which)
{
    extern int32_t MusicStream_Exists(const char *name);
    switch (which) {
    case MENUMUSIC_UNITED: return MusicStream_Exists("united_menu") || MusicStream_Exists("menu");
    case MENUMUSIC_AMIGA:  return !_gNoAmigaSound;
    case MENUMUSIC_MIDI:   return data_there("sound_dos/menu.xmi") && data_there("sound_dos/sample.ad");
    default:               return 1;
    }
}
static void music_show(char *o, int32_t c)
{
    static const char *const k_names[MENUMUSIC_COUNT] = { "UNITED", "AMIGA", "PC MIDI", "OFF" };
    snprintf(o, (size_t)c, "%s", k_names[menumusic_now()]);
}
static void music_change(int32_t dir)
{
    extern void ChangeMenuMusic(MenuEntry *entry);      /* OPTIONS' row: the music, and [options] */
    int32_t next = menumusic_now();
    for (int32_t i = 0; i < MENUMUSIC_COUNT; i++) {
        next = (next + (dir < 0 ? MENUMUSIC_COUNT - 1 : 1)) % MENUMUSIC_COUNT;
        if (menumusic_there(next))
            break;
    }
    if (next == MENUMUSIC_OFF) {
        if (_menuMusic)
            ChangeMenuMusic(entry_at(Page_note));
        return;
    }
    DosMusic_SetStyle(next != MENUMUSIC_AMIGA);
    if (next != MENUMUSIC_AMIGA)
        DosMusic_SetMenuRecording(next == MENUMUSIC_UNITED);
    O()->music_style = DosMusic_Style();
    O()->menu_recording = DosMusic_MenuRecording();
    save();
    if (!_menuMusic)
        ChangeMenuMusic(entry_at(Page_note));          /* on, with what was just set */
    else
        music_restart();
}

/* TITLE MUSIC: the intro's music, its own row (it hung on MUSIC: PC and PC TITLE MUSIC; the Amiga's
 * style played SWOS United's MP3 all the same -- Redhair). Only what is there is offered: UNITED
 * with united_title.mp3, AMIGA with the Amiga's sound, MIDI with title.xmi, CD with title.mp3. */
static int32_t title_there(int32_t which)
{
    extern int32_t MusicStream_Exists(const char *name);
    switch (which) {
    case DOSMUSIC_TITLE_UNITED: return MusicStream_Exists("united_title");
    case DOSMUSIC_TITLE_AMIGA:  return !_gNoAmigaSound;
    case DOSMUSIC_TITLE_MIDI: {
        char path[1024];
        FILE *f = fopen(swos_data_path("sound_dos/title.xmi", path, (uint32_t)sizeof path), "rb");
        if (f)
            fclose(f);
        return f != NULL;
    }
    case DOSMUSIC_TITLE_CD:     return MusicStream_Exists("title");
    default:                    return 1;
    }
}
static void title_show(char *o, int32_t c)
{
    static const char *const k_names[DOSMUSIC_TITLE_COUNT] = { "UNITED", "AMIGA", "PC MIDI", "PC CD", "OFF" };
    snprintf(o, (size_t)c, "%s", k_names[DosMusic_TitleMusic()]);
}
static void title_change(int32_t dir)
{
    int32_t at = DosMusic_TitleMusic();
    for (int32_t i = 0; i < DOSMUSIC_TITLE_COUNT; i++) {
        at = (at + (dir < 0 ? DOSMUSIC_TITLE_COUNT - 1 : 1)) % DOSMUSIC_TITLE_COUNT;
        if (title_there(at))
            break;
    }
    DosMusic_SetTitleMusic(at);
    O()->title_music = at;
    note("FROM THE NEXT START");
    save();
}

static void commentary_show(char *o, int32_t c)
{
    static const char *const k[3] = { "OFF", "ON", "AUTO" };
    snprintf(o, (size_t)c, "%s", k[O()->commentary >= 0 && O()->commentary <= 2 ? O()->commentary : 2]);
}
static void commentary_change(int32_t dir)
{
    O()->commentary = step(O()->commentary, dir, 3);
    DosSound_SetCommentary(O()->commentary);
    note(O()->commentary == 2 ? "AUTO: WITH THE PC SOUND" : "THE PC GAME'S COMMENTARY");
    save();
}

static void mono_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", O()->audio_mono == 1 ? "MONO" : O()->audio_mono == 2 ? "MIXED" : "STEREO"); }
static void mono_change(int32_t dir)
{
    extern void AudioSDL_SetMono(int mono);
    /* MONO, MIXED, STEREO (audio_mono 1, 2, 0) */
    static const int8_t order[] = { 1, 2, 0 };
    int32_t at = O()->audio_mono == 1 ? 0 : O()->audio_mono == 2 ? 1 : 2;
    at = (at + (dir < 0 ? 2 : 1)) % 3;
    O()->audio_mono = order[at];
    AudioSDL_SetMono(O()->audio_mono);
    save();
}

static const Row k_audioRows[] = {
    /* the four volumes together, then the music, the match's sounds, the commentary; the Amiga
     * output last (it is the Amiga music's and the Amiga match sounds' both) */
    { "MUSIC VOLUME",           volm_show,       volm_change, .wide = 1, .edge = volm_edge },
    { "CROWD CHANTS VOLUME",    volc_show,       volc_change, .wide = 1, .edge = volc_edge, .help = "ALL OF THE CROWD: ITS NOISE, CHEERS AND CHANTS" },
    { "COMMENTARY VOLUME",      volt_show,       volt_change, .wide = 1, .edge = volt_edge },
    { "BALL AND WHISTLE",       vole_show,       vole_change, .wide = 1, .edge = vole_edge },
    { "MENU MUSIC",             music_show,      music_change },
    { "TITLE MUSIC",            title_show,      title_change },
    { "MATCH SOUNDS",           sound_show,      sound_change, .help = "AUTO: THE SOUNDS OF THE GAME STYLE PLAYED" },
    { "COMMENTARY",             commentary_show, commentary_change, .help = "THE PC GAME'S COMMENTARY; AUTO: WITH THE PC SOUNDS" },
    { "AMIGA SOUND OUTPUT",     mono_show,       mono_change, .help = "THE AMIGA'S HARD STEREO, MIXED, OR MONO" },
};
static const Page k_audioPage = { "AUDIO OPTIONS", k_audioRows, (int32_t)(sizeof k_audioRows / sizeof k_audioRows[0]),
                                  1u << 4 };   /* the four volumes, then the rest */
_Static_assert(sizeof k_audioRows / sizeof k_audioRows[0] <= kRows, "a settings page holds kRows rows at most");

/* ===================================================================== GAMEPLAY */

static void style_show(char *o, int32_t c)
{
    static const char *const k[GAMEPLAY_STYLES] = { "AMIGA", "PC DOS", "XBLA", "AMIGA 60", "MOON" };
    snprintf(o, (size_t)c, "%s", k[_gGameplayStyle >= 0 && _gGameplayStyle < GAMEPLAY_STYLES ? _gGameplayStyle : 0]);
}
static void style_change(int32_t dir)
{
    extern void GameplayStyle_Set(int style, int persist);  /* OPTIONS' GAMEPLAY row (menus.c) */
    extern int32_t Moon_Active(void);
    if (Moon_Active())                  /* (MOON's physics while MOON is played: moon_world.c) */
        return;
    int32_t next = step(_gGameplayStyle, dir, GAMEPLAY_STYLES);
    while (!Gameplay_Offered(next))     /* (AMIGA 60 is not offered: dos_mode.h) */
        next = step(next, dir, GAMEPLAY_STYLES);
    GameplayStyle_Set(next, 1);
}

static void viewer_apply(void)
{
    extern void ReplayV2_ViewerConfigure(int32_t overlay, int32_t halfSpeed);
    ReplayV2_ViewerConfigure(O()->replay_frame_overlay, O()->replay_half_speed);
    save();
}

static void autosave_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", on_off(O()->replay_auto_save)); }
static void autosave_change(int32_t dir)
{
    (void)dir;
    extern void ReplayRec_SetAutoSave(int32_t on);
    O()->replay_auto_save = !O()->replay_auto_save;
    ReplayRec_SetAutoSave(O()->replay_auto_save);
    note(O()->replay_auto_save ? "A DATED COPY OF EVERY MATCH" : "LATEST.SRP ONLY");
    save();
}

static void hlspeed_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", O()->replay_half_speed ? "HALF" : "NORMAL"); }
static void hlspeed_change(int32_t dir) { (void)dir; O()->replay_half_speed = !O()->replay_half_speed; viewer_apply(); }

static void rlength_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", O()->replay_long ? "LONG" : "ORIGINAL"); }
static void rlength_change(int32_t dir)
{
    extern void Highlight_SetLongReplays(int32_t on);
    (void)dir;
    O()->replay_long = !O()->replay_long;
    Highlight_SetLongReplays(O()->replay_long);
    note(O()->replay_long ? "UP TO 10 SECONDS, AS IN SWOS 2020" : "SHORT, AS THE ORIGINAL. TRAINING: ALWAYS LONG");
    save();
}

static void overlay_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", on_off(O()->replay_frame_overlay)); }
static void overlay_change(int32_t dir) { (void)dir; O()->replay_frame_overlay = !O()->replay_frame_overlay; viewer_apply(); }

/* ---- launcher options (agent A): the SWOS United Launcher's, in the game ---- */

#if SWOS_TWEAK_STRONGER_GK
/* SWOS 2020's --stronger-goalkeeper-ai: [tweaks] stronger_goalkeeper_ai (include/tweaks.h). Off
 * line only: online and in the rigs the original's keepers play whatever this says. */
static void keepers_show(char *o, int32_t c)
{
    snprintf(o, (size_t)c, "%s", (O()->tweaks & TWEAK_STRONGER_GOALKEEPER_AI) ? "STRONGER" : "ORIGINAL");
}
static void keepers_change(int32_t dir)
{
    (void)dir;
    O()->tweaks ^= TWEAK_STRONGER_GOALKEEPER_AI;
    Tweaks_Set(O()->tweaks);
    note(_gDosKeepers
         ? "THE AMIGA STYLES' KEEPERS; OFF LINE ONLY" : "THEY REACH A STEP FURTHER; OFF LINE ONLY");
    save();
}
#endif

/* MATCH GRAPHICS (GAME GRAPHICS till 2026-11-28): [graphics] style -- the pitch and the match's
 * sprites (players, keepers, goals, flags, the bench) and its palette; the HUD, the fonts and the
 * menus stay as they are (main.c reads it before anything is loaded: from the next start). Three
 * tiers, by where the art comes from (Redhair, 2026-11-27): OCS/ECS, the Amiga 500's (ocs:
 * grafs/, swos_io.c ocs_remap -- only with the Amiga version's files); PC/AGA, the A1200's, whose
 * pitches are the PC's (amiga; a SWOS.ini's dos, the PC game's own sprites, shows as this too: the
 * two look the same); 2020/DLC, SWOS 2020's pitches and a pitch DLC's (2020). */
static int32_t art_index(void)
{
    if (!O()->dos_graphics)
        return O()->ocs_graphics ? 0 : 1;
    return strcmp(O()->dos_dir, "grafs_2020") == 0 ? 2 : 1;
}
/* MOON played: the Amiga 500's, for the run (moon_world.c graphics_follows) -- grey, nothing to choose */
static int art_off(void)
{
    extern int32_t Moon_Active(void);
    return Moon_Active();
}
static const char *art_why(void) { return "MOON IS PLAYED WITH THE AMIGA'S GRAPHICS"; }
static void art_show(char *o, int32_t c)
{
    static const char *const k[3] = { "OCS/ECS", "PC/AGA", "2020/DLC" };
    extern int _gOcsGraphics;
    snprintf(o, (size_t)c, "%s", art_off() ? k[_gOcsGraphics ? 0 : 1] : k[art_index()]);
}
static void art_change(int32_t dir)
{
    extern int swos_data_exists(const char *rel);
    const int32_t was = art_index();
    int32_t i = step(art_index(), dir, 3);
    if (i == 0 && !swos_data_exists("grafs/swcpich1.map"))     /* (no Amiga version's files: not offered) */
        i = step(i, dir, 3);
    O()->ocs_graphics = i == 0;
    O()->dos_graphics = i == 2;
    if (i == 2)
        snprintf(O()->dos_dir, sizeof O()->dos_dir, "%s", "grafs_2020");
    restart_for_int("match graphics", was, i);
    if (i == 2 && !swos_data_exists("grafs_2020/pitch1.dat")) {
        note("NO SWOS 2020 PITCHES: THE PC GAME'S; NEXT START");
    } else
        later();
    save();
}

/* MENU BUTTON LOOK: [mod.dosmenus] look amiga | pc -- the PC menu shading mod's (src/mod_dosmenus.c, which
 * follows it at once; F5 still flips it for the run). */
static void look_show(char *o, int32_t c)
{
    extern const char *ModApi_Setting(const char *slug, const char *key, const char *fallback);
    const char *v = ModApi_Setting("dosmenus", "look", PROJECT_MENU_LOOK_AMIGA ? "amiga" : "pc");
    snprintf(o, (size_t)c, "%s", strcmp(v, "pc") == 0 ? "PC DOS" : "AMIGA");
}
static void look_change(int32_t dir)
{
    extern const char *ModApi_Setting(const char *slug, const char *key, const char *fallback);
    extern int32_t ModApi_SetSetting(const char *slug, const char *key, const char *value);
    extern int32_t Mods_IsOn(const char *slug);
    extern int swos_data_exists(const char *rel);
    const char *v = ModApi_Setting("dosmenus", "look", PROJECT_MENU_LOOK_AMIGA ? "amiga" : "pc");
    (void)dir;
    ModApi_SetSetting("dosmenus", "look", strcmp(v, "pc") == 0 ? "amiga" : "pc");
    if (!Mods_IsOn("dosmenus"))         /* (part of SWOS United: never off there; an OpenSWOS player's may be) */
        note("THE PC MENU SHADING MOD IS OFF: OPTIONS, MODS");
    else if (!swos_data_exists("grafs_dos/FILL.256"))
        note("PC DOS NEEDS THE PC GAME'S DATA");
    else
        note("F5 SWITCHES IT TOO, FOR THIS RUN");
}

/* CPU TACTICS: [gameplay] cpu_tactics (src/tactics_expert.c). Off line only. */
static void tactics_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", O()->cpu_tactics ? "EXPERT" : "NORMAL"); }
static void tactics_change(int32_t dir)
{
    extern void TacticsExpert_Set(int32_t expert);
    (void)dir;
    O()->cpu_tactics = !O()->cpu_tactics;
    TacticsExpert_Set(O()->cpu_tactics);
    note(O()->cpu_tactics ? "SWOS 2020'S IMPROVED FORMATIONS; OFF LINE ONLY" : "THE GAME'S OWN FORMATIONS");
    save();
}

/* START-UP: [general] no_load_pause (SWOS 2020's --no-load-pause). SKIP INTRO had a row here until
 * 2026-12-07: the intro is POWERED BY and the title, too short for a setting on the page. The
 * setting went with it ([general] skip_intro is read past): the intro always plays, and --no-intro
 * skips it for one run. Its --no-image-reels (INTRO PICTURES
 * until 2026-12-07) is gone: no pictures a setting could leave out. */

static void loadpause_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", O()->no_load_pause ? "OFF" : "ON"); }
static void loadpause_change(int32_t dir)
{
    extern int _gNoLoadPause;
    (void)dir;
    O()->no_load_pause = !O()->no_load_pause;
    _gNoLoadPause = O()->no_load_pause;
    note(O()->no_load_pause ? "THE STADIUM SCREEN GOES AT ONCE; OFF LINE ONLY" : "THE STADIUM SCREEN'S 3 SECONDS");
    save();
}


/* ===================================================================== DISPLAY OPTIONS
 * (launcher options, agent B; docs/RENDERING.md "DISPLAY OPTIONS") The SWOS United Launcher's look
 * options -- SWOS 2020's command-line flags -- in the game: the menus' opacity, the pixel filter,
 * the improved pitch palette ([video] in SWOS.ini, Platform_SetDisplayOptions:
 * at once), and the HUD display's settings, which are its mod's ([mod.display2020]: OPTIONS ->
 * MODS turns the mod on). All drawing only. */

static void display_apply(void)
{
    Platform_SetDisplayOptions(O());
    save();
}

static void opacity_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%d%%", O()->menu_opacity); }
static int32_t opacity_edge(void) { return ends(O()->menu_opacity, 0, 100); }
static void opacity_change(int32_t dir)
{
    O()->menu_opacity = (int)step(O()->menu_opacity / 10, dir, 11) * 10;
    note("THE MENUS' BUTTONS OVER THE BACKDROP");
    display_apply();
}

/* FILTER: one of the shaders the game brings (include/pixel_filter.h) -- the pixels' steps
 * rounded ([video] pixel_filter: XBRZ, SUPER-XBR, SCALEFX, LQ2X ... HQ3X) or a CRT ([video] crt_shader: EASYMODE, LOTTES,
 * LOTTES FLAT) -- or a CRT mask over the picture ([video] crt_mask: SCANLINES, APERTURE,
 * the ones that also work on SDL's renderer). One at a time: choosing one sets the others off. A mask
 * SWOS.ini has as slot shows as SLOT. */
static const struct { int32_t mask; const char *label; } k_filterMasks[] = {
    { CRT_MASK_SCANLINES, "SCANLINES" }, { CRT_MASK_APERTURE, "APERTURE" },
};
enum { kFilterMasks = sizeof k_filterMasks / sizeof k_filterMasks[0], kFilterValues = PIXEL_FILTER_COUNT + kFilterMasks + CRT_SHADER_COUNT - 1 };
static int32_t filter_at(void)          /* 0 NONE, then the filters, the masks, the CRT shaders */
{
    if (O()->pixel_filter > 0 && O()->pixel_filter < PIXEL_FILTER_COUNT)
        return O()->pixel_filter;
    if (O()->crt_shader > 0 && O()->crt_shader < CRT_SHADER_COUNT)
        return PIXEL_FILTER_COUNT + kFilterMasks - 1 + O()->crt_shader;
    for (int32_t i = 0; i < kFilterMasks; i++)
        if (O()->crt_mask == k_filterMasks[i].mask)
            return PIXEL_FILTER_COUNT + i;
    return 0;
}
static int filter_mod(void)             /* a mod's shader draws the picture: FILTER offers none */
{
    extern int32_t GpuPresent_ModShader(void);
    return !gpu_off() && GpuPresent_ModShader();
}
/* A shader's first compile takes a second or so (on a thread: gpu_slang.c; most are ready ahead
 * from the cache, gpu_present.c). Meanwhile the row is greyed, says LOADING..., and the note line
 * asks to wait -- from kLoadingShowMs on, so that one from the cache does not flicker. */
enum { kLoadingShowMs = 150 };
static const char k_loadingNote[] = "LOADING THE FILTER, ONE MOMENT";
static uint32_t s_filterAsked;          /* when FILTER was changed last */
static int32_t  s_filterWait;           /* the note may say k_loadingNote */
static int32_t filter_loading(void)
{
    extern int32_t GpuPresent_ShaderLoading(void);
    return !gpu_off() && GpuPresent_ShaderLoading() && SDL_GetTicks() - s_filterAsked >= kLoadingShowMs;
}
static const char *filter_loading_note(void) { return k_loadingNote; }
static void filter_tick(void)
{
    extern int32_t GpuPresent_ShaderLoading(void);
    if (!s_filterWait)
        return;
    if (filter_loading()) {
        if (strcmp(s_note, k_loadingNote) != 0)
            note(k_loadingNote);
    } else if (gpu_off() || !GpuPresent_ShaderLoading()) {
        s_filterWait = 0;
        if (strcmp(s_note, k_loadingNote) == 0)
            note(tip_text(s_tipRow));
    }
}
static void filter_show(char *o, int32_t c)
{
    const int32_t at = filter_at();
    if (filter_loading()) {
        snprintf(o, (size_t)c, "LOADING...");
        return;
    }
    if (filter_mod() && at > 0 && !(at >= PIXEL_FILTER_COUNT && at < PIXEL_FILTER_COUNT + kFilterMasks)) {
        snprintf(o, (size_t)c, "RETRO TV");     /* (the setting kept: on again once the mod is off) */
        return;
    }
    snprintf(o, (size_t)c, "%s", at > 0 && at < PIXEL_FILTER_COUNT ? PixelFilter_Label(at) :
                                 at >= PIXEL_FILTER_COUNT && at < PIXEL_FILTER_COUNT + kFilterMasks ?
                                     k_filterMasks[at - PIXEL_FILTER_COUNT].label :
                                 at > 0 ? CrtShader_Label(at - (PIXEL_FILTER_COUNT + kFilterMasks - 1)) :
                                 O()->crt_mask == 2 ? "SLOT" : "NONE");
}
static int filter_mask(int32_t at) { return at == 0 || (at >= PIXEL_FILTER_COUNT && at < PIXEL_FILTER_COUNT + kFilterMasks); }
static int filter_there(int32_t at)     /* (its preset in data/shaders) */
{
    return filter_mask(at) || PixelFilter_Installed(at < PIXEL_FILTER_COUNT ? at : 0,
                                                    at < PIXEL_FILTER_COUNT ? 0 : at - (PIXEL_FILTER_COUNT + kFilterMasks - 1));
}
static void filter_change(int32_t dir)
{
    int32_t at = filter_at(), missing = 0;
    const int none = gpu_off() || filter_mod();
    do {                                /* (the shaders: the GPU renderer's, no mod's on, their files there) */
        at = step(at, dir, kFilterValues);
        if (!none && !filter_there(at))
            missing = 1;
    } while (!filter_mask(at) && (none || !filter_there(at)));
    O()->pixel_filter = at > 0 && at < PIXEL_FILTER_COUNT ? at : PIXEL_FILTER_NONE;
    O()->crt_mask = at >= PIXEL_FILTER_COUNT && at < PIXEL_FILTER_COUNT + kFilterMasks
                  ? k_filterMasks[at - PIXEL_FILTER_COUNT].mask : CRT_MASK_OFF;
    O()->crt_shader = at >= PIXEL_FILTER_COUNT + kFilterMasks ? at - (PIXEL_FILTER_COUNT + kFilterMasks - 1) : CRT_SHADER_OFF;
    {   /* (the mask, at once: as the game's start gives it, platform_sdl.c) */
        const CrtEffectsConfig cfx = { (CrtMaskKind)O()->crt_mask, O()->crt_mask_strength,
                                       O()->crt_vignette, O()->crt_corners };
        CrtEffects_Configure(&cfx);
    }
    if (gpu_off())
        note("THE SHADERS: THE GPU RENDERER ONLY");
    else if (filter_mod())
        note("THE RETRO TV MOD DRAWS THE PICTURE");
    else if (missing)
        note("A SHADER IS MISSING FROM DATA/SHADERS");
    display_apply();
    s_filterAsked = SDL_GetTicks();
    s_filterWait = 1;
}

/* SWOS 2020's GK/REF CLASH KITS ([graphics] clash_kits, clash_kits.c): the keepers and the referee
 * in a colour that stands out against a dark kit. Taken at the next match's sprites. */
static void clashkits_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", O()->clash_kits ? "ON" : "OFF"); }
/* KICK-OFF ([gameplay] kickoff, match_setup.c): offline, FORWARDS the originals' kick-off -- the rule
 * of 96/97 -- or ANY WAY, backwards too, as the Laws of the Game since 2016 and SWOS 2020. Online the
 * lobby's KICK-OFF decides: today's rule, ANY WAY, unless the host or the competition says. */
static void kickoff_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", O()->kickoff_any_way ? "ANY WAY" : "FORWARDS"); }
static void kickoff_change(int32_t dir)
{
    extern int32_t g_kickoffAnyWay;
    (void)dir;
    O()->kickoff_any_way = !O()->kickoff_any_way;
    g_kickoffAnyWay = O()->kickoff_any_way;
    save();
}
/* Which kits are too alike ([graphics] kit_colours, kit_variants.h): EXTENDED judges by how alike the
 * colours look (CIEDE2000), ORIGINAL by the original's tables. */
static void kitcols_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", O()->kit_colours ? "EXTENDED" : "ORIGINAL"); }
/* MENU BACKGROUND: SWOS United's own picture behind the menus (menu_backgrounds.c), AMIGA (black
 * and purple, the default) or PC (blue and black), at once. Greyed with the Menu backgrounds mod
 * on: its picture is shown then. */
static int menubg_off(void)
{
    extern int32_t Mods_IsOn(const char *slug);
    return Mods_IsOn("backgrounds");
}
static int logo_hd(void)
{
    extern const char *ModApi_Setting(const char *slug, const char *key, const char *fallback);
    return strcmp(ModApi_Setting("menus2020", "logo", "hd"), "hd") == 0;
}
static void menubg_show(char *o, int32_t c)
{
    snprintf(o, (size_t)c, "%s", menubg_off() ? "MOD" : O()->menu_background == 1 ? "PC BLUE" : "AMIGA PURPLE");
}
/* MENU LOGO: the main menu's logo as its pixels (PIXEL) or drawn smooth at the window's resolution
 * (HD) -- [mod.menus2020] logo, mod_menus2020.c (the mod is part of the game, never listed under
 * MODS, so its settings are here: this and MENU BUTTON ICONS). Seen as the main menu is come back to. */
static void logo_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", logo_hd() ? "HD" : "PIXEL"); }
static void logo_change(int32_t dir)
{
    extern int32_t ModApi_SetSetting(const char *slug, const char *key, const char *value);
    (void)dir;
    ModApi_SetSetting("menus2020", "logo", logo_hd() ? "pixel" : "hd");
}
/* MENU BUTTON ICONS: the buttons' icons, each in its well at the button's left (menu_extras.c), or none
 * -- [mod.menus2020] icons: the main menu's (mod_menus2020.c) and the online gameplay style
 * buttons' (united_ui.c United_ButtonIcons). Seen as a menu with them is shown again. */
static int icons_on(void)
{
    extern const char *ModApi_Setting(const char *slug, const char *key, const char *fallback);
    return strcmp(ModApi_Setting("menus2020", "icons", "off"), "off") != 0;
}
static void icons_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", icons_on() ? "ON" : "OFF"); }
static void icons_change(int32_t dir)
{
    extern int32_t ModApi_SetSetting(const char *slug, const char *key, const char *value);
    (void)dir;
    ModApi_SetSetting("menus2020", "icons", icons_on() ? "off" : "on");
}
static const char *menubg_why(void) { return "THE MENU BACKGROUNDS MOD IS ON: ITS PICTURE"; }
static void menubg_change(int32_t dir)
{
    extern void MenuBackgrounds_Choose(int which);
    extern uint8_t _aGrafsMenubgRaw[];
    extern void LoadOverlayToFrontbuffer(const uint8_t *path);
    extern void DrawMenu(void);
    (void)dir;
    if (menubg_off()) {
        note("THE MENU BACKGROUNDS MOD IS ON: ITS PICTURE");
        return;
    }
    O()->menu_background = !O()->menu_background;
    MenuBackgrounds_Choose(O()->menu_background);
    save();
    LoadOverlayToFrontbuffer(_aGrafsMenubgRaw);   /* (the menus' backdrop again, the new one) */
    DrawMenu();
}

static void kitcols_change(int32_t dir)
{
    (void)dir;
    O()->kit_colours = !O()->kit_colours;
    KitVariants_SetRule(O()->kit_colours ? KIT_RULE_EXTENDED : KIT_RULE_ORIGINAL);
    note("WHICH KITS CLASH, FROM THE NEXT MATCH");
    save();
}

static void clashkits_change(int32_t dir)
{
    extern int32_t g_clashKits;
    (void)dir;
    O()->clash_kits = !O()->clash_kits;
    g_clashKits = O()->clash_kits;
    note("KEEPERS AND REFEREE, FROM THE NEXT MATCH");
    save();
}

/* CROWD COLOURS ([graphics] crowd_colours, pitch.c): HOME KITS (ORIGINAL), each side's fans in its first kit
 * as in both originals; KIT WORN, the same rule with the kit it plays in; KIT WORN, SHIRTS ONLY, that
 * kit's shirt colours alone. Taken at the next match's pitch. */
static void crowd_show(char *o, int32_t c)
{
    static const char *const k[] = { "HOME KITS (ORIGINAL)", "KIT WORN", "KIT WORN, SHIRTS ONLY" };
    snprintf(o, (size_t)c, "%s", k[O()->crowd_kit_worn >= 0 && O()->crowd_kit_worn <= 2 ? O()->crowd_kit_worn : 0]);
}
static void crowd_change(int32_t dir)
{
    extern int32_t g_crowdKitWorn;
    O()->crowd_kit_worn = step(O()->crowd_kit_worn, dir, 3);
    g_crowdKitWorn = O()->crowd_kit_worn;
    note(O()->crowd_kit_worn == 0 ? "THE FANS IN THEIR FIRST KIT, FROM THE NEXT MATCH"
       : O()->crowd_kit_worn == 1 ? "THE FANS IN THE KIT WORN, FROM THE NEXT MATCH"
                                  : "THE KIT WORN'S SHIRT COLOURS, FROM THE NEXT MATCH");
    save();
}

static void pitchpal_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", O()->improved_pitch_palette ? "IMPROVED" : "ORIGINAL"); }
static void pitchpal_change(int32_t dir)
{
    (void)dir;
    O()->improved_pitch_palette = !O()->improved_pitch_palette;
    note("WET AND SOFT PITCHES, FROM THE NEXT MATCH");
    display_apply();
}

/* A mod's setting, cycled through its choices (`choices` NULL: off / on). */
static void mod_setting_show(const char *slug, const char *key, const char *fallback, char *o, int32_t c)
{
    if (!Mods_IsOn(slug)) {
        snprintf(o, (size_t)c, "MOD OFF");
        return;
    }
    upper(o, c, ModApi_Setting(slug, key, fallback));
}
static void mod_setting_change(const char *slug, const char *key, const char *fallback,
                               const char *const *choices, int32_t n, int32_t dir)
{
    static const char *const k_onOff[2] = { "off", "on" };
    const char *now = ModApi_Setting(slug, key, fallback);
    int32_t at = 0;
    if (!choices) {
        choices = k_onOff;
        n = 2;
    }
    for (int32_t i = 0; i < n; i++)
        if (SDL_strcasecmp(now, choices[i]) == 0)
            at = i;
    ModApi_SetSetting(slug, key, choices[step(at, dir, n)]);
    note(Mods_IsOn(slug) ? "" : "TURN THE MOD ON IN OPTIONS, MODS");
}

static const char *const k_bands[3] = { "smooth", "game", "off" };
static const char *const k_corners[4] = { "top-left", "top-right", "bottom-left", "bottom-right" };
static const char *const k_clocks[3] = { "original", "compact", "full" };
static const char *const k_clockNames[2] = { "players", "teams" };
static void reskits_show(char *o, int32_t c)  { mod_setting_show("display2020", "kits", "off", o, c); }
static void reskits_change(int32_t d)         { mod_setting_change("display2020", "kits", "off", NULL, 0, d); }
/* (HUD BANDS: SMOOTH, GAME, OFF until 2026-12-29; SWOS.ini keeps its values) */
static void resband_show(char *o, int32_t c)
{
    const char *v = ModApi_Setting("display2020", "band", "smooth");
    snprintf(o, (size_t)c, "%s", !Mods_IsOn("display2020") ? "MOD OFF" : !strcmp(v, "off") ? "OFF" :
             !strcmp(v, "game") ? "DITHERED" : "SHADED");
}
static void resband_change(int32_t d)         { mod_setting_change("display2020", "band", "smooth", k_bands, 3, d); }
static void clock_show(char *o, int32_t c)    { mod_setting_show("display2020", "clock", "compact", o, c); }
static void clock_change(int32_t d)           { mod_setting_change("display2020", "clock", "compact", k_clocks, 3, d); }
static void board_show(char *o, int32_t c)    { mod_setting_show("display2020", "scoreboard", "top-left", o, c); }
static void board_change(int32_t d)           { mod_setting_change("display2020", "scoreboard", "top-left", k_corners, 4, d); }
static int  board_off(void)                   { return !Mods_IsOn("display2020") || !strcmp(ModApi_Setting("display2020", "clock", "compact"), "original"); }
static void names_show(char *o, int32_t c)    { mod_setting_show("display2020", "names", "players", o, c); }
static void names_change(int32_t d)           { mod_setting_change("display2020", "names", "players", k_clockNames, 2, d); }
static int  names_off(void)                   { return !Mods_IsOn("display2020") || strcmp(ModApi_Setting("display2020", "clock", "compact"), "full") != 0; }
static const char *names_why(void)            { return "ONLY THE FULL SCORE CLOCK HAS NAMES"; }
static void resstyle_show(char *o, int32_t c) { mod_setting_show("display2020", "style", "off", o, c); }
static void resstyle_change(int32_t d)        { mod_setting_change("display2020", "style", "off", NULL, 0, d); }


/* ===================================================================== RULES
 * The tweaks that change the original's rules (include/tweaks.h): the contest fix and SWOS 2020's
 * league rules, ON by default; the stronger keepers and the CPU's tactics (launcher options).
 * Every one is OFF LINE ONLY: an online match, and the test rigs, play the original. */

#if SWOS_TWEAK_FIXES
static void tweak_flip(uint32_t bit)
{
    O()->tweaks ^= bit;
    Tweaks_Set(O()->tweaks);
    save();
}
static void contest_show(char *o, int32_t c)
{
    snprintf(o, (size_t)c, "%s", (O()->tweaks & TWEAK_CONTEST_OWN_RATINGS) ? "FIXED" : "ORIGINAL");
}
static void contest_change(int32_t dir)
{
    (void)dir;
    tweak_flip(TWEAK_CONTEST_OWN_RATINGS);
    note((O()->tweaks & TWEAK_CONTEST_OWN_RATINGS) ? "EACH SIDE RATED BY ITS MAN AT THE BALL; OFF LINE ONLY"
                                                    : "THE ORIGINAL RATES ONE SIDE BY A TEAM-MATE");
}
static void league_tweak(uint32_t bit, const char *on, const char *off)
{
    extern void TeamDb_ApplyLeagueTweaks(void);
    tweak_flip(bit);
    TeamDb_ApplyLeagueTweaks();
    note((O()->tweaks & bit) ? on : off);
}
static void lfix_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", (O()->tweaks & TWEAK_LEAGUE_CRASH_FIXES) ? "ON" : "OFF"); }
static void lfix_change(int32_t dir)
{
    (void)dir;
    league_tweak(TWEAK_LEAGUE_CRASH_FIXES, "LEAGUES FITTED TO THEIR TEAMS: NEW CAREERS", "THE ORIGINAL'S: NEW CAREERS");
}
static void lrules_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", (O()->tweaks & TWEAK_LEAGUE_RULES_2020) ? "SWOS 2020" : "ORIGINAL"); }
static void lrules_change(int32_t dir)
{
    (void)dir;
    league_tweak(TWEAK_LEAGUE_RULES_2020, "GREECE, ISRAEL, ITALY, SCOTLAND: NEW CAREERS", "THE ORIGINAL'S: NEW CAREERS");
}
static void points_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", (O()->tweaks & TWEAK_THREE_POINTS) ? "3" : "ORIGINAL"); }
static void points_change(int32_t dir)
{
    (void)dir;
    league_tweak(TWEAK_THREE_POINTS, "3 POINTS FOR A WIN: NEW CAREERS", "THE ORIGINAL'S: NEW CAREERS");
}
static void subs_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", (O()->tweaks & TWEAK_FIVE_SUBSTITUTES) ? "5 FROM 5" : "ORIGINAL"); }
static void subs_change(int32_t dir)
{
    (void)dir;
    league_tweak(TWEAK_FIVE_SUBSTITUTES, "5 SUBSTITUTES FROM 5: NEW CAREERS", "THE ORIGINAL'S: NEW CAREERS");
}
#endif

static void exact_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", O()->career_exact_continuation ? "ON" : "OFF"); }
static void exact_change(int32_t dir)
{
    extern void SaveJson_SetExactContinuation(int32_t on);
    (void)dir;
    O()->career_exact_continuation = !O()->career_exact_continuation;
    SaveJson_SetExactContinuation(O()->career_exact_continuation);
    save();
    note(O()->career_exact_continuation ? "A LOADED CAREER PLAYS ON EXACTLY AS IT WOULD HAVE"
                                        : "THE ORIGINAL'S: A LOADED CAREER PLAYS ON DIFFERENTLY");
}


/* ===================================================================== the pages, by topic
 * (2026-11-24: sorted by what a setting is about -- GAMEPLAY how a match plays, APPEARANCE how the
 * game and its menus look, RULES what competitions count and which kits clash, GENERAL the
 * replays, the start-up and the way into a match. KIT COLOURS is on both APPEARANCE and RULES, the
 * same setting; PIXEL FILTER is VIDEO's, beside SCALING. SWOS.ini's keys are as they were.) */

/* JOYPADS IN BACKGROUND: here and not on CONTROLS, which is full (12 rows). */
static void bgpads_show(char *o, int32_t c) { snprintf(o, (size_t)c, "%s", on_off(InputSDL_PadsInBackground())); }
static void bgpads_change(int32_t dir)
{
    (void)dir;
    InputSDL_SetPadsInBackground(!InputSDL_PadsInBackground());
    save();
}

static const Row k_gameplayRows[] = {
    { "GAME STYLE",              style_show,    style_change, .help = "PLAYS AS THE AMIGA, THE PC OR THE XBOX GAME DID" },
#if SWOS_TWEAK_FIXES
    { "BALL CONTEST",            contest_show,  contest_change, .help = "FIXED: A CONTESTED BALL GOES BY THE MAN AT IT" },
#endif
#if SWOS_TWEAK_STRONGER_GK
    { "STRONGER KEEPERS",        keepers_show,  keepers_change, .help = "KEEPERS REACH A STEP FURTHER, OFFLINE ONLY" },
#endif
    { "CPU TACTICS",             tactics_show,  tactics_change, .help = "EXPERT: SWOS 2020'S FORMATIONS, OFFLINE ONLY" },
    { "PRE-MATCH PAUSE",         loadpause_show, loadpause_change, .help = "THE STADIUM SCREEN'S 3 SECONDS BEFORE A MATCH" },
#ifndef SWOS_OGXBOX_BUILD          /* (the Xbox: there is no other window) */
    { "JOYPADS IN BACKGROUND",   bgpads_show,   bgpads_change, .help = "JOYPADS STILL WORK WHILE YOU USE ANOTHER WINDOW" },
#endif
};
static const Page k_gameplayPage = { "GAMEPLAY OPTIONS", k_gameplayRows, (int32_t)(sizeof k_gameplayRows / sizeof k_gameplayRows[0]) };
_Static_assert(sizeof k_gameplayRows / sizeof k_gameplayRows[0] <= kRows, "a settings page holds kRows rows at most");


static const Row k_rulesRows[] = {
#if SWOS_TWEAK_FIXES
    { "LEAGUE RULES",            lrules_show,   lrules_change, .help = "SWOS 2020'S LEAGUE CORRECTIONS, FOR NEW CAREERS" },
    { "POINTS FOR A WIN",        points_show,   points_change },
    { "SUBSTITUTES",             subs_show,     subs_change },
#endif
    { "KICK-OFF",                kickoff_show,  kickoff_change, .help = "FORWARDS AS IN 96/97, ANY WAY AS SINCE 2016" },
    { "KIT COLOURS",             kitcols_show,  kitcols_change, .help = "HOW THE GAME JUDGES THAT TWO KITS CLASH" },   /* (which kits clash: online, both players') */
    { "GK/REF CLASH KITS",       clashkits_show, clashkits_change, .help = "KEEPERS AND REFEREE STAND OUT FROM DARK KITS" }, /* (DISPLAY's till 2026-12-04: the HUD display's rows) */
#if SWOS_TWEAK_FIXES
    { "LEAGUE CRASH FIXES",      lfix_show,     lfix_change, .help = "LEAGUES FITTED TO THEIR TEAMS, FOR NEW CAREERS" },
#endif
    { "CAREER EXACT LOADS",      exact_show,    exact_change, .help = "A LOADED CAREER PLAYS ON EXACTLY AS IT WOULD HAVE" },
};
static const Page k_rulesPage = { "RULES OPTIONS", k_rulesRows, (int32_t)(sizeof k_rulesRows / sizeof k_rulesRows[0]) };
_Static_assert(sizeof k_rulesRows / sizeof k_rulesRows[0] <= kRows, "a settings page holds kRows rows at most");

/* A setting of a mod that is part of the game (static: never on the MODS screen, so its setting
 * is here, as display2020's and menus2020's are on APPEARANCE): the practice mod's radar in TEAM
 * TRAINING. (The discord2020 mod's "post" has no row: it posts, always -- the owner, 2026-12-08.) */
static void radar_show(char *o, int32_t c)  { mod_setting_show("practice", "radar", "on", o, c); }
static void radar_change(int32_t d)         { mod_setting_change("practice", "radar", "on", NULL, 0, d); }

static const Row k_generalRows[] = {
    { "AUTO SAVE REPLAYS",       autosave_show, autosave_change, .help = "KEEPS A DATED COPY OF EVERY MATCH'S REPLAY" },
    { "REPLAY LENGTH",           rlength_show,  rlength_change, .help = "THE REPLAY AFTER A GOAL, AND WITH THE R KEY" },
    { "HIGHLIGHT DEFAULT SPEED", hlspeed_show,  hlspeed_change, .help = "THE SPEED HIGHLIGHTS START AT" },
    { "FRAME INFO OVERLAY",      overlay_show,  overlay_change, .help = "A REPLAY'S FRAME BOX SHOWN FROM THE START (I)" },
};
/* (REPLAY OPTIONS since 2026-12-08, GENERAL before: only the recordings' rows are left on it) */
static const Page k_generalPage = { "REPLAY OPTIONS", k_generalRows, (int32_t)(sizeof k_generalRows / sizeof k_generalRows[0]) };

/* APPEARANCE is two pages since 2026-12-08 (it was full at 12 rows): MATCH APPEARANCE, how a match
 * looks, and MENU APPEARANCE, how the menus do -- with it GENERAL's MOUSE POINTER, MENU CURSOR and
 * NEWS AND TIPS TICKER, and the practice mod's radar with the match's. (Here, below GENERAL's
 * rows: their functions are above.) */
static const Row k_displayRows[] = {
    { "MATCH GRAPHICS",     art_show,      art_change, 0, art_off, art_why, .help = "THE MATCH'S PICTURES: AMIGA, PC, OR SWOS 2020'S" },
    { "PITCH PALETTE",      pitchpal_show, pitchpal_change, .help = "IMPROVED: TRUER WET AND SOFT PITCH COLOURS" },
    { "CROWD COLOURS",      crowd_show,    crowd_change, .help = "WHICH KIT'S COLOURS THE FANS WEAR" },      /* (KIT COLOURS is RULES': which kits clash) */
    { "SCORE CLOCK",        clock_show,    clock_change, .help = "SCORE AND CLOCK: THE GAME'S, A SMALL BOX, OR WITH NAMES",
      .sideShow = board_show, .sideChange = board_change, .sideOff = board_off, .sideHelp = "THE CORNER THE SCORE AND THE CLOCK ARE IN" },
    { "NAMES ONLINE",       names_show,    names_change, 0, names_off, names_why, .help = "ON THE FULL SCORE CLOCK: THE PLAYERS OR THE TEAMS" },
    { "HUD BACKGROUND",     resband_show,  resband_change, .help = "BEHIND THE SCORE, RESULT AND STATISTICS" },
    { "KITS ON THE RESULT", reskits_show,  reskits_change, .help = "THE TEAMS' KITS WITH THE RESULT" },
    { "STYLE ON THE RESULT", resstyle_show, resstyle_change, .help = "THE GAME STYLE PLAYED, WITH THE RESULT" },
    { "TRAINING RADAR",          radar_show,    radar_change, .help = "THE SMALL PITCH MAP IN TEAM TRAINING" },     /* (2026-12-08) */
    { "SHOW FPS",                fps_show,      fps_change, .help = "THE FRAMES SHOWN A SECOND, TOP RIGHT" },       /* (VIDEO's till 2026-12-07: its page is full) */
};
static const Page k_displayPage = { "MATCH APPEARANCE", k_displayRows, (int32_t)(sizeof k_displayRows / sizeof k_displayRows[0]) };
_Static_assert(sizeof k_displayRows / sizeof k_displayRows[0] <= kRows, "a settings page holds kRows rows at most");

static const Row k_menuLookRows[] = {
    { "MENU BUTTON LOOK",   look_show,     look_change, .help = "BUTTONS PLAIN AS THE AMIGA'S OR SHADED AS THE PC'S" },
    { "MENU BUTTON ICONS",  icons_show,    icons_change, .help = "SMALL PICTURES ON THE MAIN MENU'S BUTTONS" },
    { "MENU BACKGROUND",    menubg_show,   menubg_change, 0, menubg_off, menubg_why },
    { "MENU OPACITY",       opacity_show,  opacity_change, .help = "HOW MUCH THE BACKDROP SHOWS THROUGH THE BUTTONS", .wide = 1, .edge = opacity_edge },
#ifndef SWOS_OGXBOX_BUILD          /* (the Xbox: always the logo's pixels, mod_menus2020.c) */
    { "MENU LOGO",          logo_show,     logo_change, .help = "THE LOGO AS PIXELS, OR SMOOTH AT THE WINDOW'S SIZE" },
#endif
    { "MENU CURSOR",             cursor_show,   cursor_change, .help = "THE SELECTED BUTTON'S FRAME: FLASHING OR STEADY" },    /* (APPEARANCE's till 2026-11-27: MENU BUTTON ICONS took its row) */
    { "MOUSE POINTER",           pointer_show,  pointer_change },   /* (APPEARANCE's till 2026-11-25: MENU LOGO took its row) */
    { "NEWS AND TIPS TICKER",    ticker_show,   ticker_change, .help = "THE NEWS LINE ON THE MAIN MENU" },    /* (2026-11-28) */
};
static const Page k_menuLookPage = { "MENU APPEARANCE", k_menuLookRows, (int32_t)(sizeof k_menuLookRows / sizeof k_menuLookRows[0]) };
_Static_assert(sizeof k_menuLookRows / sizeof k_menuLookRows[0] <= kRows, "a settings page holds kRows rows at most");

_Static_assert(sizeof k_generalRows / sizeof k_generalRows[0] <= kRows, "a settings page holds kRows rows at most");

/* ===================================================================== SETTINGS (the hub) */

static void page_show(const Page *page)
{
    uint8_t *menu = MenuJson_Load(SETTINGS_PAGE_NAME);
    if (!menu) {
        fprintf(stderr, "[settings] cannot show %s\n", SETTINGS_PAGE_NAME);
        return;
    }
    s_page = page;
    s_tipRow = -2;
    note("FIRE CHANGES A SETTING");
    ShowMenu(menu);
}

enum { Hub_header, Hub_subTitle, Hub_controls, Hub_video, Hub_audio, Hub_gameplay, Hub_note, Hub_exit,
       Hub_display, Hub_rules, Hub_general, Hub_menulook, Hub_kNumEntries };
static char s_hubNote[64];

/* The line above EXIT, as a page has it: what the selected screen is for. */
static void hub_tip(void)
{
    static const char *const kTips[Hub_kNumEntries] = {
        [Hub_gameplay] = "HOW THE GAME PLAYS: AMIGA, PC OR XBLA STYLE, CPU",
        [Hub_rules]    = "LEAGUE RULES, SUBSTITUTES, KITS, FIXES",
        [Hub_display]  = "THE MATCH'S LOOK: GRAPHICS, PITCH, SCORE CLOCK",
        [Hub_general]  = "SAVED REPLAYS AND HIGHLIGHTS",
        [Hub_video]    = "WINDOW, SCREEN SHAPE, SCALING, VSYNC",
        [Hub_audio]    = "VOLUMES, MUSIC, MATCH SOUNDS, COMMENTARY",
        [Hub_controls] = "KEYBOARD, JOYPADS AND WHO PLAYS WITH WHAT",
        [Hub_menulook] = "THE MENUS' LOOK: BUTTONS, BACKGROUND, CURSOR",
        [Hub_exit]     = "BACK TO THE MAIN MENU",
    };
    const Menu *menu = (const Menu *)_currentMenu;
    const MenuEntry *sel = menu ? menu->selectedEntry : NULL;
    const char *tip = sel && sel->ordinal < Hub_kNumEntries ? kTips[sel->ordinal] : NULL;
    snprintf(s_hubNote, sizeof s_hubNote, "%s", tip ? tip : "");
    entry_at(Hub_note)->fg = (uintptr_t)s_hubNote;
}
static void settingsMenu_OnInit(void) { hub_tip(); }
static void settingsMenu_OnDraw(void) { hub_tip(); }
static void settingsMenu_controls_OnSelect(void) { page_show(&k_controlsPage); }
static void settingsMenu_video_OnSelect(void)    { page_show(&k_videoPage); }
static void settingsMenu_audio_OnSelect(void)    { page_show(&k_audioPage); }
static void settingsMenu_gameplay_OnSelect(void) { page_show(&k_gameplayPage); }
static void settingsMenu_display_OnSelect(void)  { page_show(&k_displayPage); }   /* (MATCH APPEARANCE) */
static void settingsMenu_menulook_OnSelect(void) { page_show(&k_menuLookPage); }  /* (MENU APPEARANCE) */
static void settingsMenu_rules_OnSelect(void)    { page_show(&k_rulesPage); }     /* (the tweaks on by default) */
static void settingsMenu_general_OnSelect(void)  { page_show(&k_generalPage); }   /* (replays, start-up) */
/* A change made that needs the game started again: RESTART NOW / LATER, once per such change. 1
 * when the game is starting again (the caller leaves it at that), 0 to go on. */
int32_t Options_AskRestart(void)
{
    extern int32_t Main_CanRelaunch(void);
    extern int32_t Main_Relaunch(void);
    char waiting[sizeof s_restartAsked];
    restart_waiting(waiting, sizeof waiting);
    /* (nothing waits -- or what waits was asked about and LATER was the answer) */
    if (!waiting[0] || !strcmp(waiting, s_restartAsked) || !Main_CanRelaunch())
        return 0;
    static const char *const kButtons[2] = { "RESTART NOW", "LATER" };
    s_restartPending = 0;
    restart_waiting(s_restartAsked, sizeof s_restartAsked);   /* (asked once; a later change asks again) */
    fprintf(stderr, "[settings] a change needs a restart: asking\n");
    return MenuDialog_Show("RESTART", "SOME OF YOUR CHANGES TAKE EFFECT ONLY WHEN THE GAME STARTS AGAIN."
                           "|RESTART THE GAME NOW?", kButtons, 2, 0) == 0 && Main_Relaunch();
}

static void settingsMenu_exit_OnSelect(void)
{
    if (Options_AskRestart())
        return;                         /* (the game closes; the new one is starting) */
    SetExitMenuFlag();
}

/* ===================================================================== CONTROLLER SETUP */

enum {                                      /* joypadConfigMenu.json's entries */
    Jpc_header = 0,
    Jpc_name = 15, Jpc_guid, Jpc_id, Jpc_numButtons, Jpc_numAxes, Jpc_powerLevel, Jpc_rawX, Jpc_rawY,
    Jpc_fireButton, Jpc_benchButton, Jpc_deadZoneXPos, Jpc_deadZoneYPos, Jpc_deadZoneXNeg, Jpc_deadZoneYNeg,
    Jpc_decYNeg, Jpc_yNegPercentage, Jpc_incYNeg,
    Jpc_decYPos, Jpc_yPosPercentage, Jpc_incYPos,
    Jpc_incXNeg, Jpc_xNegPercentage, Jpc_decXNeg,
    Jpc_incXPos, Jpc_xPosPercentage, Jpc_decXPos,
    Jpc_exit,
    Jpc_stickAxesLabel, Jpc_stickAxes,      /* OpenSWOS's: STICK (GitHub issue 28) */
    Jpc_kNumEntries
};
/* InputSDL_PadCut's k: x+, x-, y+, y- */
enum { CUT_XP, CUT_XN, CUT_YP, CUT_YN };

static char s_jpcName[64], s_jpcGuid[40], s_jpcHeader[48];
static char s_jpcNum[5][16];            /* id, buttons, axes, raw x, raw y */
static const char *s_jpcPower = "";
static char s_jpcButtons[2][24], s_jpcCut[4][12], s_jpcPct[4][8];
static const char *s_jpcStick = "";
/* STICK's values, by InputSDL_PadStick's bits (1 flip X, 2 flip Y, 4 swap -- the swap first). */
static const char *const k_stickNames[8] = {
    "NORMAL", "FLIP L/R", "FLIP U/D", "FLIP ALL", "SWAP", "SWAP+L/R", "SWAP+U/D", "SWAP+ALL",
};
static int  s_jpcDirs[4];               /* up, down, left, right: what the stick reads */

static int cut_pct(int k)
{
    const int c = InputSDL_PadCut(s_setupDev, k);
    return c ? c : InputSDL_StickDeadzonePercent();
}

static void jpc_values(void)
{
    char guid[33];
    int id, buttons, axes, rawX, rawY, k;
    if (!InputSDL_DeviceOpen(s_setupDev))
        return;
    InputSDL_DeviceInfo(s_setupDev, guid, &id, &buttons, &axes, &s_jpcPower, &rawX, &rawY, s_jpcDirs);
    {
        char label[64];
        InputSDL_DeviceLabel(s_setupDev, label, sizeof label);
        upper(s_jpcName, sizeof s_jpcName, label);
    }
    upper(s_jpcGuid, sizeof s_jpcGuid, guid);
    snprintf(s_jpcNum[0], sizeof s_jpcNum[0], "%d", id);
    snprintf(s_jpcNum[1], sizeof s_jpcNum[1], "%d", buttons);
    snprintf(s_jpcNum[2], sizeof s_jpcNum[2], "%d", axes);
    snprintf(s_jpcNum[3], sizeof s_jpcNum[3], "%d", rawX);
    snprintf(s_jpcNum[4], sizeof s_jpcNum[4], "%d", rawY);
    for (k = 0; k < 2; k++) {
        char nm[24];
        InputSDL_PadButtonName(s_setupDev, k, InputSDL_PadButton(s_setupDev, k), nm, sizeof nm);
        upper(s_jpcButtons[k], sizeof s_jpcButtons[k], nm);
    }
    s_jpcStick = k_stickNames[InputSDL_PadStick(s_setupDev) & 7];
    for (k = 0; k < 4; k++) {
        const int pct = cut_pct(k);
        /* SWOS 2020 shows each cut-off as the axis value it is, and its percent in the box. */
        snprintf(s_jpcCut[k], sizeof s_jpcCut[k], "%d", (k == CUT_XN || k == CUT_YN ? -1 : 1) * 32767 * pct / 100);
        snprintf(s_jpcPct[k], sizeof s_jpcPct[k], "%d%%", pct);
    }
}

static void jpc_texts(void)
{
    static const int32_t cutEntry[4] = { Jpc_deadZoneXPos, Jpc_deadZoneXNeg, Jpc_deadZoneYPos, Jpc_deadZoneYNeg };
    static const int32_t pctEntry[4] = { Jpc_xPosPercentage, Jpc_xNegPercentage, Jpc_yPosPercentage, Jpc_yNegPercentage };
    int32_t k;
    entry_at(Jpc_header)->fg = (uintptr_t)(s_jpcHeader[0] ? s_jpcHeader : "CONTROLLER SETUP");
    entry_at(Jpc_name)->fg = (uintptr_t)s_jpcName;
    entry_at(Jpc_guid)->fg = (uintptr_t)s_jpcGuid;
    entry_at(Jpc_id)->fg = (uintptr_t)s_jpcNum[0];
    entry_at(Jpc_numButtons)->fg = (uintptr_t)s_jpcNum[1];
    entry_at(Jpc_numAxes)->fg = (uintptr_t)s_jpcNum[2];
    entry_at(Jpc_powerLevel)->fg = (uintptr_t)s_jpcPower;
    entry_at(Jpc_rawX)->fg = (uintptr_t)s_jpcNum[3];
    entry_at(Jpc_rawY)->fg = (uintptr_t)s_jpcNum[4];
    entry_at(Jpc_fireButton)->fg = (uintptr_t)s_jpcButtons[0];
    entry_at(Jpc_benchButton)->fg = (uintptr_t)s_jpcButtons[1];
    entry_at(Jpc_stickAxes)->fg = (uintptr_t)s_jpcStick;
    for (k = 0; k < 4; k++) {
        entry_at(cutEntry[k])->fg = (uintptr_t)s_jpcCut[k];
        entry_at(pctEntry[k])->fg = (uintptr_t)s_jpcPct[k];
    }
}

/* The box (SWOS 2020's drawDeadZoneBox): the stick's whole travel, its cut-offs as the inner
 * rectangle, and each quarter lit while the stick is in it -- outside the cut-offs (it counts)
 * or inside (it does not). In the menu's own colours: 14 green, 10 red, 13 / 3 blue, 1 the frame. */
static void fill(int x1, int y1, int x2, int y2, int colour)
{
    if (x2 > x1 && y2 > y1)
        DrawMenuItemBackground((uint16_t)colour, (uint16_t)x1, (uint16_t)y1, (uint16_t)(x2 - x1), (uint16_t)(y2 - y1));
}

static void jpc_box(void)
{
    /* Between its four cut-off fields, where the menu has them now (a wide screen or a centred
     * menu moves the entries: joypadConfig.mnu's own 160,60 - 280,166 are the plain screen's). */
    const MenuEntry *eL = entry_at(Jpc_xNegPercentage), *eR = entry_at(Jpc_xPosPercentage);
    const MenuEntry *eT = entry_at(Jpc_yNegPercentage), *eB = entry_at(Jpc_yPosPercentage);
    const int kBoxX1 = (int)eL->x + (int)eL->dwWidth + 1, kBoxX2 = (int)eR->x - 2;
    const int kBoxY1 = (int)eT->y + (int)eT->dwHeight + 1, kBoxY2 = (int)eB->y - 2;
    const int cx = kBoxX1 + (kBoxX2 - kBoxX1 + 1) / 2, cy = kBoxY1 + (kBoxY2 - kBoxY1 + 1) / 2;
    const int up = s_jpcDirs[0], down = s_jpcDirs[1], left = s_jpcDirs[2], right = s_jpcDirs[3];
    const int any = up || down || left || right;
    const int x1 = cx - (cx - kBoxX1) * cut_pct(CUT_XN) / 100, x2 = cx + (kBoxX2 - cx) * cut_pct(CUT_XP) / 100;
    const int y1 = cy - (cy - kBoxY1) * cut_pct(CUT_YN) / 100, y2 = cy + (kBoxY2 - cy) * cut_pct(CUT_YP) / 100;
    int rawX = 0, rawY = 0;
    sscanf(s_jpcNum[3], "%d", &rawX);
    sscanf(s_jpcNum[4], "%d", &rawY);
    InputSDL_PadStickTurn(s_setupDev, &rawX, &rawY);     /* (where the game has it: STICK applied) */
    /* the quarters: lit green where the stick reads a direction, red where it sits in the cut-off */
    fill(kBoxX1, kBoxY1, cx, cy, (up || left) ? 14 : 13);
    fill(cx, kBoxY1, kBoxX2, cy, (up || right) ? 14 : 13);
    fill(kBoxX1, cy, cx, kBoxY2, (down || left) ? 14 : 13);
    fill(cx, cy, kBoxX2, kBoxY2, (down || right) ? 14 : 13);
    fill(x1, y1, x2, y2, !any && (rawX || rawY) ? 10 : 3);
    /* the frame and the cross */
    fill(kBoxX1, kBoxY1, kBoxX2 + 1, kBoxY1 + 1, 1);
    fill(kBoxX1, kBoxY2, kBoxX2 + 1, kBoxY2 + 1, 1);
    fill(kBoxX1, kBoxY1, kBoxX1 + 1, kBoxY2 + 1, 1);
    fill(kBoxX2, kBoxY1, kBoxX2 + 1, kBoxY2 + 1, 1);
    fill(cx, kBoxY1, cx + 1, kBoxY2, 1);
    fill(kBoxX1, cy, kBoxX2, cy + 1, 1);
    /* where the stick is */
    {
        const int px = cx + (int)((int64_t)rawX * (kBoxX2 - cx) / 32768);
        const int py = cy + (int)((int64_t)rawY * (kBoxY2 - cy) / 32768);
        fill(px - 1, py - 1, px + 2, py + 2, 2);
    }
}

static void joypadConfig_joypadConfigMenuOnInit(void)
{
    jpc_values();
    jpc_texts();
}

static void joypadConfig_joypadConfigMenuOnDraw(void)
{
    if (!InputSDL_DeviceOpen(s_setupDev)) {     /* (unplugged: SWOS 2020 leaves too) */
        SetExitMenuFlag();
        return;
    }
    jpc_values();
    jpc_texts();
    jpc_box();
}

/* FIRE / BENCH (SWOS 2020's selectButton): the next button pressed on this pad. ESC leaves it,
 * BACKSPACE gives back the default. */
static void jpc_select(int bench)
{
    int dev = -1, button = -1, done = 0;
    MenuEntry *h = entry_at(Jpc_header);
    snprintf(s_jpcHeader, sizeof s_jpcHeader, "PRESS THE %s BUTTON", bench ? "BENCH" : "FIRE");
    h->fg = (uintptr_t)s_jpcHeader;
    CallDrawMenuItem(h);
    InputSDL_PadPressBegin();
    InputSDL_CaptureKey(1);
    /* Waiting: the FIRE / BENCH value box yellow until a button is pressed, as SELECT JOYPAD's. */
    MenuEntry *waitBox = entry_at(bench ? Jpc_benchButton : Jpc_fireButton);
    const uint16_t waitBoxWas = waitBox->bgColor;
    waitBox->bgColor = kWaitColour;
    CallDrawMenuItem(waitBox);
    while (!done) {
        const int32_t key = InputSDL_CapturedKey();
        MenuCheckControls();
        extern uint16_t _quitToDos;
        if (!InputSDL_DeviceOpen(s_setupDev) || _quitToDos)     /* (_quitToDos: the window closed) */
            break;
        if (key == SDL_SCANCODE_ESCAPE)
            break;
        if (key == SDL_SCANCODE_BACKSPACE || key == SDL_SCANCODE_DELETE) {
            InputSDL_SetPadButton(s_setupDev, bench, -1);
            done = 1;
        } else if (key != SDL_SCANCODE_UNKNOWN)
            InputSDL_CaptureKey(1);
        if (!done && InputSDL_PadPressPoll(s_setupDev, &dev, &button)) {
            if (InputSDL_SetPadButton(s_setupDev, bench, button) != 0) {
                snprintf(s_jpcHeader, sizeof s_jpcHeader, "NOT THAT ONE: AGAIN");
                CallDrawMenuItem(h);
                continue;
            }
            done = 1;
        }
        CallDrawMenuItem(h);
    }
    InputSDL_CaptureKey(0);
    waitBox->bgColor = waitBoxWas;
    jpc_values();                       /* (the button just set, shown in the box now) */
    CallDrawMenuItem(waitBox);
    fprintf(stderr, "[settings] CONTROLLER SETUP, the %s button: %s\n", bench ? "BENCH" : "FIRE",
            done ? (button >= 0 ? "taken" : "the default") : "left");
    s_jpcHeader[0] = '\0';
    CallDrawMenuItem(h);                /* (the prompt gone now, not once the button is let go) */
    release_wait(done && button >= 0 ? s_setupDev : -2, button);
    save();
}

static void joypadConfig_selectFireButton(void)  { jpc_select(0); }
static void joypadConfig_selectBenchButton(void) { jpc_select(1); }

/* A cut-off by `by` percent (the +/- boxes: 1; fire on the value: 5, round from 95 to 5). */
static void jpc_cut(int k, int by)
{
    int v = cut_pct(k) + by;
    if (by == 5 && v > 95)
        v = 5;
    v = v < 5 ? 5 : v > 95 ? 95 : v;
    InputSDL_SetPadCut(s_setupDev, k, v);
    save();
}

/* STICK: fire steps through the eight (NORMAL, the flips, then the same swapped). */
static void joypadConfig_selectStickAxes(void)
{
    InputSDL_SetPadStick(s_setupDev, (InputSDL_PadStick(s_setupDev) + 1) & 7);
    save();
}

static void joypadConfig_enterDeadZoneXPos(void) { jpc_cut(CUT_XP, 5); }
static void joypadConfig_enterDeadZoneXNeg(void) { jpc_cut(CUT_XN, 5); }
static void joypadConfig_enterDeadZoneYPos(void) { jpc_cut(CUT_YP, 5); }
static void joypadConfig_enterDeadZoneYNeg(void) { jpc_cut(CUT_YN, 5); }
static void joypadConfig_increaseXPos(void)      { jpc_cut(CUT_XP, 1); }
static void joypadConfig_decreaseXPos(void)      { jpc_cut(CUT_XP, -1); }
static void joypadConfig_increaseXNeg(void)      { jpc_cut(CUT_XN, 1); }
static void joypadConfig_decreaseXNeg(void)      { jpc_cut(CUT_XN, -1); }
static void joypadConfig_increaseYPos(void)      { jpc_cut(CUT_YP, 1); }
static void joypadConfig_decreaseYPos(void)      { jpc_cut(CUT_YP, -1); }
static void joypadConfig_increaseYNeg(void)      { jpc_cut(CUT_YN, 1); }
static void joypadConfig_decreaseYNeg(void)      { jpc_cut(CUT_YN, -1); }

/* ===================================================================== F6: quick save */

/* SWOS 2020's F6 (controls.cpp:2202): in a menu, with a game in progress, the SAVE of the main
 * menu without going back to it. SWOS 2020 does not offer it on the main menu (which has SAVE),
 * in a continue/abort question, or on PLAY MATCH once the match is played; here, neither on
 * PLAY MATCH at all (a fixture half set up), nor during the season's turn, a text field, a
 * dialog, or --career-golden's run. */
void SettingsMenus_MenuFrame(void)
{
    extern uint16_t _gameType;
    extern uint16_t _seasonUpdateInProgress;
    extern volatile uint16_t _gTextInputActive;
    extern uint8_t _saveFileTitle[];
    extern int32_t Menu_IsMainMenu(void);
    extern void PlayMatchMenuInit(void);
    extern void QuickSave_FromMenu(void);
    extern int32_t CareerAutopilot_Active(void);
    static int32_t s_busy;
    const Menu *menu = (const Menu *)_currentMenu;

    if (!InputSDL_TakeQuickSave() || s_busy)
        return;
    if (_gameType == 0 || !_saveFileTitle[0] || Menu_IsMainMenu() || _seasonUpdateInProgress ||
        _gTextInputActive || (menu && menu->onInit == (MenuVoidFn)PlayMatchMenuInit) || CareerAutopilot_Active()) {
        fprintf(stderr, "[quicksave] F6: not here\n");
        return;
    }
    fprintf(stderr, "[quicksave] F6: %s\n", (const char *)_saveFileTitle);
    s_busy = 1;
    QuickSave_FromMenu();
    s_busy = 0;
    _shortFire = 0;                 /* (the dialog's last press is not this menu's) */
    InputSDL_ClearKeyState();
}

/* ===================================================================== registration */

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }

static const MenuSymbol k_handlers[] = {
    HANDLER(settingsMenu_OnInit),
    HANDLER(settingsMenu_OnDraw),
    HANDLER(settingsMenu_controls_OnSelect),
    HANDLER(settingsMenu_video_OnSelect),
    HANDLER(settingsMenu_audio_OnSelect),
    HANDLER(settingsMenu_gameplay_OnSelect),
    HANDLER(settingsMenu_display_OnSelect),
    HANDLER(settingsMenu_menulook_OnSelect),
    HANDLER(settingsMenu_rules_OnSelect),
    HANDLER(settingsMenu_general_OnSelect),
    HANDLER(settingsMenu_exit_OnSelect),
    HANDLER(settingsPage_OnInit),
    HANDLER(settingsPage_OnDraw),
    HANDLER(settingsPage_row0_OnSelect),
    HANDLER(settingsPage_row1_OnSelect),
    HANDLER(settingsPage_row2_OnSelect),
    HANDLER(settingsPage_row3_OnSelect),
    HANDLER(settingsPage_row4_OnSelect),
    HANDLER(settingsPage_row5_OnSelect),
    HANDLER(settingsPage_row6_OnSelect),
    HANDLER(settingsPage_row7_OnSelect),
    HANDLER(settingsPage_row8_OnSelect),
    HANDLER(settingsPage_row9_OnSelect),
    HANDLER(settingsPage_row10_OnSelect),
    HANDLER(settingsPage_row11_OnSelect),
    HANDLER(settingsPage_exit_OnSelect),
    HANDLER(settingsPage_minus_OnSelect),
    HANDLER(settingsPage_plus_OnSelect),
    HANDLER(settingsPage_side_OnSelect),
    HANDLER(joypadConfig_joypadConfigMenuOnInit),
    HANDLER(joypadConfig_joypadConfigMenuOnDraw),
    HANDLER(joypadConfig_selectFireButton),
    HANDLER(joypadConfig_selectBenchButton),
    HANDLER(joypadConfig_selectStickAxes),
    HANDLER(joypadConfig_enterDeadZoneXPos),
    HANDLER(joypadConfig_enterDeadZoneXNeg),
    HANDLER(joypadConfig_enterDeadZoneYPos),
    HANDLER(joypadConfig_enterDeadZoneYNeg),
    HANDLER(joypadConfig_increaseXPos),
    HANDLER(joypadConfig_decreaseXPos),
    HANDLER(joypadConfig_increaseXNeg),
    HANDLER(joypadConfig_decreaseXNeg),
    HANDLER(joypadConfig_increaseYPos),
    HANDLER(joypadConfig_decreaseYPos),
    HANDLER(joypadConfig_increaseYNeg),
    HANDLER(joypadConfig_decreaseYNeg),
};

#undef HANDLER

void SettingsMenus_Init(void)
{
    static int32_t registered;
    if (registered)
        return;
    registered = 1;
    MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
}

/* OPTIONS -> SETTINGS. */
void SettingsMenus_Show(void)
{
    uint8_t *menu;
    SettingsMenus_Init();
    menu = MenuJson_Load(SETTINGS_MENU_NAME);
    if (!menu) {
        fprintf(stderr, "[settings] cannot show %s\n", SETTINGS_MENU_NAME);
        return;
    }
    s_hubNote[0] = '\0';
    ShowMenu(menu);
}

/* DISPLAY OPTIONS, checked without a window (launcher options, agent B): the pixel filters' and
 * CRT shaders' names and presets, and the improved pitch palette's green, each set and back. */
static int DisplayOptions_SelfTest(void)
{
    int fails = 0;
    if (PixelFilter_Parse("scale3x") != PIXEL_FILTER_XBRZ || PixelFilter_Parse("scalefx") != PIXEL_FILTER_SCALEFX ||
        PixelFilter_Parse("hq3x") != PIXEL_FILTER_HQ3X || !strstr(PixelFilter_Preset(PIXEL_FILTER_LQ2X, 0), "lq2x.slangp") ||
        CrtShader_Parse("lottes-flat") != CRT_SHADER_LOTTES_FLAT || PixelFilter_Preset(0, 0)[0] ||
        !strstr(PixelFilter_Preset(PIXEL_FILTER_XBRZ, CRT_SHADER_LOTTES), "xbrz.slangp") ||
        !strstr(PixelFilter_Preset(0, CRT_SHADER_EASYMODE), "data/shaders/crt-easymode.slangp")) {
        fprintf(stdout, "DISPLAY OPTIONS FAIL: the pixel filters' or CRT shaders' names or presets\n");
        fails++;
    }
    {
        uint8_t was[768], now[768];
        for (int type = 0; type < 7; type++) {
            _gImprovedPitchPalette = 0;
            DosGfx_BuildPalette(type, was);
            _gImprovedPitchPalette = 1;
            DosGfx_BuildPalette(type, now);
            _gImprovedPitchPalette = 0;
            const int differ = memcmp(was, now, sizeof was) != 0;
            const int want = type == 2 || type == 3;            /* wet, soft */
            if (differ != want || (want && !(now[9 * 3 + 1] > was[9 * 3 + 1]))) {
                fails++;
                fprintf(stderr, "[settings-selftest] FAIL: improved pitch palette, pitch type %d (entry 9 green %d -> %d)\n",
                        type, was[9 * 3 + 1], now[9 * 3 + 1]);
            }
        }
    }
    return fails;
}

/* --menu=openswos/settingsPage: the page as one of the settings screens, for the menu editor --
 * SWOS_SETTINGS_FAKE=controls|video|audio|gameplay|match|menu|rules|replay (the title's first
 * word; VIDEO without it). On its own the page is a frame without rows. */
void SettingsMenus_ShowPageFor(const char *which)
{
    static const Page *const pages[] = { &k_videoPage, &k_controlsPage, &k_audioPage, &k_gameplayPage,
                                         &k_displayPage, &k_menuLookPage, &k_rulesPage, &k_generalPage };
    const Page *page = pages[0];
    for (size_t p = 0; which && which[0] && p < sizeof pages / sizeof pages[0]; p++) {
        size_t n = 0;
        while (which[n] && pages[p]->title[n] && toupper((unsigned char)which[n]) == pages[p]->title[n])
            n++;
        if (!which[n] && (pages[p]->title[n] == ' ' || !pages[p]->title[n]))
            page = pages[p];
    }
    page_show(page);
}

/* --settings-menus-selftest: every page's rows shown and changed both ways and back, with no
 * window or device, and the three menus loaded. Returns the number of failures. */
int SettingsMenus_SelfTest(void)
{
    static const Page *const pages[] = { &k_controlsPage, &k_videoPage, &k_audioPage, &k_gameplayPage,
                                         &k_displayPage, &k_menuLookPage, &k_rulesPage, &k_generalPage };
    int fails = 0;
    SettingsMenus_Init();
    for (size_t p = 0; p < sizeof pages / sizeof pages[0]; p++) {
        if (pages[p]->count > kRows) {
            fprintf(stderr, "[settings-selftest] FAIL: %s has %d rows, the page %d\n",
                    pages[p]->title, (int)pages[p]->count, kRows);
            fails++;
        }
        for (int32_t i = 0; i < pages[p]->count; i++) {
            char v[kValueLen];
            {   /* (its label as the page draws it: a row's own, or its function's) */
                const Row *r = &pages[p]->rows[i];
                const char *l = r->name ? r->name() : r->label;
                if (!l || !l[0] || strncmp(l, r->label, strlen(r->label))) {
                    fprintf(stderr, "[settings-selftest] FAIL: %s / %s has no such label\n", pages[p]->title, r->label);
                    fails++;
                }
            }
            pages[p]->rows[i].show(v, kValueLen);
            if (!v[0] || strlen(v) > 21) {
                fprintf(stderr, "[settings-selftest] FAIL: %s / %s shows \"%s\"\n", pages[p]->title, pages[p]->rows[i].label, v);
                fails++;
            }
        }
    }
    {   /* the menu cursor: steady is one colour, flashing the table as it was */
        extern uint16_t _kColorTableShine[8];
        uint16_t was[8];
        memcpy(was, _kColorTableShine, sizeof was);
        MenuLook_SetCursor(1);
        for (int i = 1; i < 8; i++)
            if (_kColorTableShine[i] != _kColorTableShine[0]) { fails++; fprintf(stderr, "[settings-selftest] FAIL: steady cursor flashes\n"); break; }
        MenuLook_SetCursor(0);
        if (memcmp(was, _kColorTableShine, sizeof was)) { fails++; fprintf(stderr, "[settings-selftest] FAIL: flashing cursor not restored\n"); }
    }
    fails += DisplayOptions_SelfTest();     /* (launcher options, agent B) */
    {   /* the three menus load (their entry count is checked by --menu-selftest) */
        static const char *const names[] = { SETTINGS_MENU_NAME, SETTINGS_PAGE_NAME, JOYPAD_CONFIG_NAME };
        for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
            if (!MenuJson_Load(names[i])) { fails++; fprintf(stderr, "[settings-selftest] FAIL: %s does not load\n", names[i]); }
    }
    fprintf(stderr, "[settings-selftest] %s\n", fails ? "FAILED" : "ok");
    return fails;
}

#endif /* SWOS_SDL_BUILD */

#ifndef SWOS_SDL_BUILD
typedef int settings_menus_amiga_has_none;     /* (ISO C: a translation unit is not empty) */
#endif
