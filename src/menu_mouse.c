/*
 * menu_mouse.c -- the mouse in the menus (SDL builds).
 *
 * Moving the mouse over an entry selects it (only when the mouse moves, so the keyboard and the
 * pads keep the selection otherwise); a left click fires the entry under it, as player 1's fire
 * does; a right click fires the screen's EXIT (its menus back out through that: ESC does nothing
 * in them); the wheel steps up and down, as the arrow keys do. The cursor
 * shows when the mouse moves in a menu and goes after a few seconds still, and in a match.
 *
 * Nothing of it is match state: it runs in MenuProc (menu_system.c), after the controls are
 * read and before the selected entry is dispatched -- where the career autopilot works too --
 * and a match frame only hides the cursor and forgets the clicks (MenuMouse_InMatch).
 * Phones and handhelds: their touches make no mouse events (mobile.c), and a mouse that never
 * moves never selects anything.
 */
#include <SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "menu_system.h"

#include <string.h>
#include <ctype.h>

#define MOUSE_IDLE_MS   3000u       /* the cursor goes after this long still */
#define MOUSE_STALE_MS  250u        /* a click older than this (made outside a menu) is dropped */

extern volatile uint16_t _shortFire, _fire;
extern uint8_t  _pl1Fire;
extern int16_t  _menuControlsDirection, _menuControlsDirection2;
extern int      _menu_draw_x_offset;
extern uint8_t  _currentMenu[];           /* (the menu itself: menu_system.c) */

extern int  Platform_MouseToPicture(int wx, int wy, int *x, int *y);   /* platform_sdl.c */
extern void Platform_ShowMouseCursor(int on);
extern const char *tr(const char *symbol);                             /* translations.c */

static volatile int32_t s_left, s_right, s_wheel;     /* since the last menu frame */
static Uint32 s_eventAt;                              /* when the last of them came */
static int    s_lastX = -1, s_lastY = -1;             /* the picture's pixel the mouse was on */
static Uint32 s_movedAt;
static Uint32 s_lastFrame;

/* From the event pump (platform_sdl.c), on the main thread: kept for the next menu frame. */
void MenuMouse_Event(const SDL_Event *e)
{
    if (e->type == SDL_MOUSEBUTTONDOWN && e->button.which != SDL_TOUCH_MOUSEID) {
        if (e->button.button == SDL_BUTTON_LEFT)
            s_left++;
        else if (e->button.button == SDL_BUTTON_RIGHT)
            s_right++;
        s_eventAt = SDL_GetTicks();
    } else if (e->type == SDL_MOUSEWHEEL && e->wheel.which != SDL_TOUCH_MOUSEID) {
        s_wheel += e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e->wheel.y : e->wheel.y;
        s_eventAt = SDL_GetTicks();
    }
}

/* The entry under the picture's pixel x, y: one that can be selected (visible, enabled, with
 * something to do), the smallest when two overlap. -1 for none. */
static int32_t entry_at(int x, int y)
{
    const Menu *menu = (const Menu *)_currentMenu;
    int32_t best = -1;
    uint32_t bestArea = 0xFFFFFFFFu;
    x -= _menu_draw_x_offset;
    for (uint16_t i = 0; i < menu->numEntries; i++) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        if (e->isInvisible || e->isDisabled || !e->onSelect)
            continue;
        if (x < (int)e->x || x >= (int)e->x + (int)e->dwWidth || y < (int)e->y || y >= (int)e->y + (int)e->dwHeight)
            continue;
        const uint32_t area = (uint32_t)e->dwWidth * e->dwHeight;
        if (area < bestArea) {
            bestArea = area;
            best = i;
        }
    }
    return best;
}

/* `t` (spaces round it aside) is `word`, any case. */
static int32_t label_is(const char *t, const char *word)
{
    size_t n, w = strlen(word);
    while (*t == ' ')
        t++;
    n = strlen(t);
    while (n && t[n - 1] == ' ')
        n--;
    if (n != w)
        return 0;
    for (size_t k = 0; k < n; k++)
        if (toupper((unsigned char)t[k]) != toupper((unsigned char)word[k]))
            return 0;
    return 1;
}

/* The screen's way back: an entry labelled EXIT or ABORT (the menus' two: 49 and 4 screens),
 * in English or the language on screen. The menus back out through it; ESC does nothing in
 * them. -1 for none. */
static int32_t exit_entry(void)
{
    static const char *const kBack[] = { "_aExit", "_aAbort" };
    static const char *const kBackEn[] = { "EXIT", "ABORT" };
    const Menu *menu = (const Menu *)_currentMenu;
    for (uint16_t i = 0; i < menu->numEntries; i++) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        const char *t = (const char *)e->fg;
        if (e->isInvisible || e->isDisabled || !e->onSelect || e->content != ENTRY_STRING || !t)
            continue;
        for (int k = 0; k < 2; k++) {
            const char *local = tr(kBack[k]);
            if (label_is(t, kBackEn[k]) || (local && label_is(t, local)))
                return i;
        }
    }
    return -1;
}

static void select_entry(int32_t i)
{
    Menu *menu = (Menu *)_currentMenu;
    MenuEntry *old = menu->selectedEntry;
    MenuEntry *e = CalcMenuEntryAddress((uint16_t)i);
    if (old == e)
        return;
    SetCurrentEntry((uint16_t)i);
    /* As the arrow keys move it (menu_system.c): the entry left is drawn again, which takes its
     * highlight away -- the whole menu for one with no background (its cursor a frame around
     * it), else the entry itself. */
    if (old) {
        if (old->background == NO_BACKGROUND)
            DrawMenu();
        else
            CallDrawMenuItem(old);
    }
}

/* SWOS_MOUSE_TEST=1 (with SWOS_SKIP_INTRO, SWOS_HARNESS_TURBO): at the main menu, the mouse is
 * moved over OPTIONS (it must be selected), clicks PRESET COMPETITION (its screen must open) and
 * right-clicks (its EXIT: the main menu again) -- through the same hit test and firing as a mouse, the
 * window's own point aside. Logs each step, PASS or FAIL, and quits. */
static int32_t exit_entry(void);
static int32_t s_test = -1, s_testStep, s_testWait;
static int32_t s_testX = -1, s_testY = -1, s_testLeft, s_testRight;
static uint8_t s_testMain[2];                   /* (which screen: the main menu's first bytes) */

static int32_t entry_with(void (*fn)(void), int *cx, int *cy)
{
    const Menu *menu = (const Menu *)_currentMenu;
    for (uint16_t i = 0; i < menu->numEntries; i++) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        if ((void (*)(void))(uintptr_t)e->onSelect == fn && !e->isInvisible) {
            *cx = _menu_draw_x_offset + e->x + e->dwWidth / 2;
            *cy = e->y + e->dwHeight / 2;
            return i;
        }
    }
    return -1;
}

static void test_step(void)
{
    extern void OptionsMenuSelected(void), PresetCompetitionMenu(void);
    extern int32_t Menu_IsMainMenu(void);
    const Menu *menu = (const Menu *)_currentMenu;
    int cx, cy;
    int32_t i;
    if (s_testWait > 0) {
        s_testWait--;
        return;
    }
    switch (s_testStep) {
    case 0:                                     /* the main menu up: over OPTIONS */
        if (!Menu_IsMainMenu())
            return;
        if ((i = entry_with(OptionsMenuSelected, &cx, &cy)) < 0) {
            fprintf(stdout, "MOUSE TEST FAIL: no OPTIONS entry\n");
            exit(1);
        }
        s_testX = cx; s_testY = cy;
        s_testStep = 1; s_testWait = 3;
        return;
    case 1:
        i = entry_with(OptionsMenuSelected, &cx, &cy);
        fprintf(stdout, "MOUSE TEST: hover over OPTIONS (%d,%d): %s\n", cx, cy,
                menu->selectedEntry == CalcMenuEntryAddress((uint16_t)i) ? "selected" : "NOT selected");
        if (menu->selectedEntry != CalcMenuEntryAddress((uint16_t)i))
            exit(1);
        {   /* on to another: it is selected (and OPTIONS drawn again, its highlight gone) */
            extern void EditTacticsMenu(void);
            if (entry_with(EditTacticsMenu, &cx, &cy) >= 0) {
                s_testX = cx; s_testY = cy;
                s_testStep = 10; s_testWait = 3;
                return;
            }
        }
        /* fall through */
    case 10:
        if (s_testStep == 10) {
            extern void EditTacticsMenu(void);
            i = entry_with(EditTacticsMenu, &cx, &cy);
            fprintf(stdout, "MOUSE TEST: then over EDIT TACTICS: %s\n",
                    menu->selectedEntry == CalcMenuEntryAddress((uint16_t)i) ? "selected" : "NOT selected");
            if (menu->selectedEntry != CalcMenuEntryAddress((uint16_t)i))
                exit(1);
        }
        if ((i = entry_with(PresetCompetitionMenu, &cx, &cy)) < 0) {
            fprintf(stdout, "MOUSE TEST FAIL: no PRESET COMPETITION entry\n");
            exit(1);
        }
        s_testX = cx; s_testY = cy; s_testLeft = 1;
        s_testStep = 2; s_testWait = 20;
        return;
    case 2:
        fprintf(stdout, "MOUSE TEST: click on PRESET COMPETITION: %s\n",
                !Menu_IsMainMenu() ? "its screen opened" : "NOTHING opened");
        if (Menu_IsMainMenu())
            exit(1);
        s_testRight = 1;
        s_testStep = 3; s_testWait = 20;
        return;
    case 3:
        fprintf(stdout, "MOUSE TEST: right click: %s\n", Menu_IsMainMenu() ? "back on the main menu" : "NOT back");
        fprintf(stdout, "MOUSE TEST %s\n", Menu_IsMainMenu() ? "PASS" : "FAIL");
        exit(Menu_IsMainMenu() ? 0 : 1);
    }
}

#ifdef SWOS_OGXBOX_BUILD
/* ---- The original Xbox: no mouse, the pad does its work ----
 * The right stick (and the left one where it is analog: input_sdl.c) moves a pointer of our own,
 * drawn over the picture (MenuMouse_PadPointer); hovering selects as the mouse does, A fires.
 * The triggers step up (left) and down (right) as the dashboard's do, faster the further they
 * are pressed; on a list's last row (first, going up) they press its scroll arrow instead -- the
 * list moves under the selection -- and go on past the list once it no longer moves. */
extern int  InputSDL_MenuPadAxes(int slot, int *lx, int *ly, int *rx, int *ry, int *lt, int *rt);
extern int  InputSDL_MenuPadBack(int slot);
extern void InputSDL_MenuPointerFrame(void);
extern void InputSDL_MenuPointerOff(void);
extern uint16_t _controlMask;
extern int _screen_width, _screen_height;

enum { kStickDead = 7000, kTriggerDead = 3000 };
#define POINTER_SPEED   220.0f          /* picture pixels a second, the stick at its end */

static float  s_padX = -1.0f, s_padY = -1.0f;     /* the pointer, in the picture's pixels */
static Uint32 s_padMovedAt, s_padFrameAt;
static int    s_trigDir;                          /* -1 up, 1 down, 0 none */
static Uint32 s_trigNext;                         /* when the held trigger steps again */

/* One axis past its dead zone, -1..1, curved for slow aiming near the middle. */
static float stick_axis(int v)
{
    const float a = (float)(v < 0 ? -v : v);
    if (a <= kStickDead)
        return 0.0f;
    float m = (a - kStickDead) / (32767.0f - kStickDead);
    if (m > 1.0f)
        m = 1.0f;
    m *= m;
    return v < 0 ? -m : m;
}

/* Whether the pointer moved this frame; *x, *y where it is. */
static int pad_pointer(int *x, int *y, int *lt, int *rt)
{
    const Uint32 now = SDL_GetTicks();
    float dt = s_padFrameAt ? (float)(now - s_padFrameAt) / 1000.0f : 0.0f;
    float vx = 0.0f, vy = 0.0f;
    s_padFrameAt = now;
    if (dt > 0.1f)
        dt = 0.1f;
    *lt = *rt = 0;
    for (int slot = 0; slot < 2; slot++) {
        int lx, ly, rx, ry, l, r;
        if (!InputSDL_MenuPadAxes(slot, &lx, &ly, &rx, &ry, &l, &r))
            continue;
        vx += stick_axis(rx) + stick_axis(lx);
        vy += stick_axis(ry) + stick_axis(ly);
        if (l > *lt) *lt = l;
        if (r > *rt) *rt = r;
    }
    if (s_padX < 0.0f) {
        s_padX = _screen_width / 2.0f;
        s_padY = _screen_height / 2.0f;
    }
    const int ox = (int)s_padX, oy = (int)s_padY;
    s_padX += vx * POINTER_SPEED * dt;
    s_padY += vy * POINTER_SPEED * dt;
    if (s_padX < 0.0f) s_padX = 0.0f;
    if (s_padY < 0.0f) s_padY = 0.0f;
    if (s_padX > _screen_width - 1) s_padX = (float)(_screen_width - 1);
    if (s_padY > _screen_height - 1) s_padY = (float)(_screen_height - 1);
    *x = (int)s_padX;
    *y = (int)s_padY;
    if ((vx != 0.0f || vy != 0.0f) && (*x != ox || *y != oy)) {    /* (a stick moved it: not the edge, a new size) */
        s_padMovedAt = now ? now : 1;
        return 1;
    }
    return 0;
}

/* B pressed on either pad since the last menu frame (a press, not a hold): the screen's EXIT,
 * as the mouse's right button. One already held when the menus came (from a match, a screen
 * that is not a menu) waits to be let go. */
static int pad_back_pressed(int fresh)
{
    static int s_held = 1;
    const int now = InputSDL_MenuPadBack(0) || InputSDL_MenuPadBack(1);
    const int press = now && !s_held && !fresh;
    s_held = now;
    return press;
}

/* The pointer to draw (platform_sdl.c's overlays): 1 while the pad moved it lately, in a menu. */
int MenuMouse_PadPointer(int *x, int *y)
{
    const Uint32 now = SDL_GetTicks();
    if (!s_padMovedAt || now - s_padMovedAt >= MOUSE_IDLE_MS || now - s_padFrameAt > 200u)
        return 0;
    *x = (int)s_padX;
    *y = (int)s_padY;
    return 1;
}

/* What the screen shows, as a number: whether pressing a scroll arrow moved its list. */
static uint32_t menu_shown_hash(void)
{
    const Menu *menu = (const Menu *)_currentMenu;
    uint32_t h = 2166136261u;
#define MIX(v) (h = (h ^ (uint32_t)(v)) * 16777619u)
    for (uint16_t i = 0; i < menu->numEntries; i++) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        MIX(e->isInvisible);
        MIX(e->isDisabled);
        MIX(e->content);
        if ((e->content == ENTRY_STRING || e->content == ENTRY_MULTI_LINE_TEXT) && e->fg) {
            for (const char *t = (const char *)e->fg; *t; t++)
                MIX((uint8_t)*t);
        } else {
            MIX(e->fg);
        }
    }
#undef MIX
    return h;
}

/* The screen's visible scroll arrow, up (sprite 183) or down (184): NULL for none. */
static MenuEntry *scroll_arrow(int down)
{
    for (uint16_t i = 0; i < ((const Menu *)_currentMenu)->numEntries; i++) {
        MenuEntry *e = CalcMenuEntryAddress(i);
        if (!e->isInvisible && !e->isDisabled && e->onSelect && e->content == ENTRY_SPRITE2 &&
            e->fgSpriteIdx == (down ? 184 : 183))
            return e;
    }
    return NULL;
}

/* A trigger's step: up or down, as the d-pad -- or, on the row beside the scroll arrow (the
 * list's last or first), the arrow pressed, while it still moves the list. */
extern volatile const char *g_ogxGameStage;
static void trigger_step(int down)
{
    g_ogxGameStage = "menu: a trigger's step";
    const Menu *menu = (const Menu *)_currentMenu;
    const MenuEntry *cur = menu->selectedEntry;
    MenuEntry *a = scroll_arrow(down);
    if (a && cur && (cur == a || ((int)cur->x < (int)a->x && (int)cur->y < (int)a->y + (int)a->dwHeight &&
                                  (int)a->y < (int)cur->y + (int)cur->dwHeight))) {
        const uint32_t before = menu_shown_hash();
        const uint16_t mask = _controlMask;
        _controlMask = (1u << 5) | 1u;          /* (a fire on it, as a press) */
        g_ogxGameStage = "menu: a trigger pressing a scroll arrow";
        CallMenuOnSelect((void *)a->onSelect, (void *)a);
        g_ogxGameStage = "menu: a trigger's step, after the arrow";
        _controlMask = mask;
        if (menu_shown_hash() != before) {
            DrawMenu();
            return;
        }
    }
    _menuControlsDirection = down ? 4 : 0;
    _menuControlsDirection2 = _menuControlsDirection;
}

/* The triggers, each menu frame: the first step at once, then again the sooner the further the
 * trigger is pressed (350 ms barely past its dead zone, 45 ms right in). */
static void triggers(int lt, int rt)
{
    const Uint32 now = SDL_GetTicks();
    const int v = rt > lt ? rt : lt;
    const int dir = v <= kTriggerDead ? 0 : rt > lt ? 1 : -1;
    if (!dir) {
        s_trigDir = 0;
        return;
    }
    if (dir == s_trigDir && (int32_t)(now - s_trigNext) < 0)
        return;
    float m = (float)(v - kTriggerDead) / (32767.0f - kTriggerDead);
    if (m > 1.0f)
        m = 1.0f;
    s_trigNext = now + (Uint32)(350.0f - 305.0f * m);
    s_trigDir = dir;
    trigger_step(dir > 0);
}
#endif

/* A menu frame, after its controls were read. */
void MenuMouse_Frame(void)
{
    const Uint32 now = SDL_GetTicks();
    int32_t left = s_left, right = s_right, wheel = s_wheel;
    int wx, wy, x = -1, y = -1;

    s_left = s_right = s_wheel = 0;
    /* (clicks made while no menu was up -- a match, a loading screen -- are not this menu's) */
    if (now - s_lastFrame > MOUSE_STALE_MS || now - s_eventAt > MOUSE_STALE_MS)
        left = right = wheel = 0;
    s_lastFrame = now;

    if (s_test < 0)
        s_test = getenv("SWOS_MOUSE_TEST") != NULL;
    int onPicture;
    if (s_test) {
        test_step();
        x = s_testX; y = s_testY;
        onPicture = x >= 0;
        left = s_testLeft; right = s_testRight;
        s_testLeft = s_testRight = 0;
    } else {
#ifdef SWOS_OGXBOX_BUILD
        int lt, rt;
        (void)wx; (void)wy;
        const int fresh = !s_padFrameAt || now - s_padFrameAt > 200u;   /* (the first menu frame in a while) */
        InputSDL_MenuPointerFrame();
        g_ogxGameStage = "menu: the pad's B";
        if (pad_back_pressed(fresh))
            right++;
        g_ogxGameStage = "menu: the pad's pointer";
        const int padMoved = pad_pointer(&x, &y, &lt, &rt);
        onPicture = 1;
        if (!padMoved)                  /* (only a move selects: the d-pad's selection stays) */
            s_lastX = x, s_lastY = y;
        g_ogxGameStage = "menu: the triggers";
        triggers(lt, rt);
        g_ogxGameStage = "menu: the mouse's hover and clicks";
#else
        SDL_GetMouseState(&wx, &wy);
        onPicture = Platform_MouseToPicture(wx, wy, &x, &y) == 0;
#endif
    }
    const int moved = onPicture && (x != s_lastX || y != s_lastY) && (s_lastX >= 0 || s_test);
    if (onPicture) {
        s_lastX = x;
        s_lastY = y;
    }
    if (moved || left || right || wheel)
        s_movedAt = now;
    Platform_ShowMouseCursor(s_movedAt != 0 && now - s_movedAt < MOUSE_IDLE_MS);

    /* A view waiting for fire on an entry with no size, whose fire returns -- the squad's GOALS/CLUBS
     * view (SelectGoals selects entry 11, 0x0) and PLAY MATCH's view of the opponent (entry 11,
     * ReturnFromViewOpponent): the joystick cannot leave it, so the mouse keeps it selected and a
     * click, left or right, is that fire. Hovering used to move the selection to GOALS/CLUBS or EXIT
     * and a click there never returned (the owner, 2026-12-02). */
    {
        extern void SquadOnSelect11(void);
        extern void ReturnFromViewOpponent(void);
        const Menu *menu = (const Menu *)_currentMenu;
        const MenuEntry *cur = menu->selectedEntry;
        const uintptr_t fn = cur ? (uintptr_t)cur->onSelect : 0;
        if (cur && cur->dwWidth == 0 && cur->dwHeight == 0 && !cur->isDisabled &&
            (fn == (uintptr_t)SquadOnSelect11 || fn == (uintptr_t)ReturnFromViewOpponent)) {
            if ((left && onPicture) || right) {
                _shortFire = 1;
                _fire = 1;
                _pl1Fire = 1;
            }
            if (wheel) {
                _menuControlsDirection = wheel > 0 ? 0 : 4;
                _menuControlsDirection2 = _menuControlsDirection;
            }
            return;
        }
    }

    if (moved) {
        const int32_t i = entry_at(x, y);
        if (i >= 0)
            select_entry(i);
    }
    if (left && onPicture) {
        const int32_t i = entry_at(x, y);
        if (i >= 0) {
            select_entry(i);
            _shortFire = 1;     /* the press */
            _fire = 1;
            _pl1Fire = 1;       /* (player 1's: some handlers go on only for a player's fire) */
        }
    }
    if (right) {                    /* back: the screen's EXIT, fired as a click on it */
        const int32_t i = exit_entry();
        if (i >= 0) {
            select_entry(i);
            _shortFire = 1;
            _fire = 1;
            _pl1Fire = 1;
        }
    }
    if (wheel) {
        _menuControlsDirection = wheel > 0 ? 0 : 4;     /* up / down, as the arrow keys */
        _menuControlsDirection2 = _menuControlsDirection;
    }
}

/* A left click since the last call (or the last menu frame), taken: the intro's pictures skip on
 * it as on fire (src/loader_intro.c) -- and, taken, it does not press a button of the first menu
 * too. 1 when there was one. Any button counts; a touch is not a click here. */
int32_t MenuMouse_TakeClick(void)
{
    const int32_t any = s_left > 0 || s_right > 0;
    if (any)
        s_left = s_right = s_wheel = 0;
    return any;
}

/* A frame of a screen that draws its own boxes and reads its own controls (REPLAY / EXIT after a
 * match, src/replay_menu.c): the cursor as in a menu; the box (x, y, w, h in the menu's pixels) the
 * mouse moved onto or was clicked on, -1 for none; *clicked 1 for a left click on it. */
int32_t MenuMouse_Boxes(const int16_t (*box)[4], int32_t count, int32_t *clicked)
{
    const Uint32 now = SDL_GetTicks();
    int32_t left = s_left;
    int wx, wy, x = -1, y = -1, hit = -1;

    s_left = s_right = s_wheel = 0;
    if (now - s_lastFrame > MOUSE_STALE_MS || now - s_eventAt > MOUSE_STALE_MS)
        left = 0;                   /* (a click made in the match is not this screen's) */
    s_lastFrame = now;
    SDL_GetMouseState(&wx, &wy);
    const int onPicture = Platform_MouseToPicture(wx, wy, &x, &y) == 0;
    const int moved = onPicture && (x != s_lastX || y != s_lastY) && s_lastX >= 0;
    if (onPicture) {
        s_lastX = x;
        s_lastY = y;
    }
    if (moved || left)
        s_movedAt = now;
    Platform_ShowMouseCursor(s_movedAt != 0 && now - s_movedAt < MOUSE_IDLE_MS);
    *clicked = 0;
    if (!onPicture || (!moved && !left))
        return -1;
    x -= _menu_draw_x_offset;
    for (int32_t i = 0; i < count; i++)
        if (x >= box[i][0] && x < box[i][0] + box[i][2] && y >= box[i][1] && y < box[i][1] + box[i][3])
            hit = i;
    *clicked = hit >= 0 && left;
    return hit;
}

/* A match frame: no cursor over the pitch, and no click kept for the next menu. */
void MenuMouse_InMatch(void)
{
    extern int ReplayV2_MouseShown(void);
    s_left = s_right = s_wheel = 0;
    s_movedAt = 0;
#ifdef SWOS_OGXBOX_BUILD
    InputSDL_MenuPointerOff();          /* (the left stick plays again; no pointer over the pitch) */
    g_ogxGameStage = "a match frame";
    s_padMovedAt = 0;
#endif
    /* (a recording being viewed: its frame box takes the mouse, and shows the cursor: replay_v2.c) */
    Platform_ShowMouseCursor(ReplayV2_MouseShown());
}
