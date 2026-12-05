/*
 * esc_confirm.c -- ESC in a match asks first: QUIT THE MATCH? RESUME / QUIT (SDL only).
 *
 * The question stands in white on a dark panel, the picture under it
 * shaded as under the scoreboard; the two buttons sit on it.
 *
 * The original ends the match on ESC at once. On a handheld ESC is a shoulder trigger (the
 * PortMaster port's L2), easily pressed by accident, and a friendly then drops to its
 * REPLAY / EXIT screen with the match gone. So the match holds, as for P, and two boxes are
 * drawn over it: RESUME (the default: fire, or P) carries on, QUIT (down and fire, or ESC
 * again) ends it as before.
 *
 * Drawn into the HUD layer (platform_sdl.c), which is cleared and redrawn every frame, so
 * nothing is left on the pitch; without that layer ([video] subpixel_scroll = false) ESC
 * quits at once, as the original did. Never online or under a rig: a loop that waits for
 * input inside a frame would hang a peer, and a recorded ESC has nobody to answer it.
 */
#include "swos_types.h"

#ifdef SWOS_SDL_BUILD

#include "display.h"
#include "blitter.h"        /* FillRectangle */
#include "text_render.h"    /* DrawMenuTextCentered */
#include "replay_menu.h"    /* DrawMenuBack150x20 */
#include "replay_test.h"    /* ReplayTest_Running */
#include "srp_resim.h"      /* SrpResim_Armed */
#include "rollback_rig.h"   /* Rollback_Enabled */
#include "mod_hudbox.h"     /* the panel: shaded as the scoreboard */

extern volatile uintptr_t _frontbufferBasePtr;
extern int _menu_draw_x_offset;
extern volatile uint16_t _fire;          /* (uint16_t[1] where defined, as everywhere) */
extern int16_t _menuControlsDirection;
extern volatile uint16_t _currentKey;
extern uint8_t _bigCharsTable[];
extern int _gArcadeMode;

extern uint8_t *Platform_HudLayerBuffer(void);
extern void     Platform_HudLayerMark(int x, int y, int w, int h);
extern void     Platform_KeepFrameFresh(void);
extern int      Platform_VBlank(void);
extern void     MenuCheckControls(void);
extern int32_t  NetplayMatch_Enabled(void);
extern int32_t  CareerAutopilot_Active(void);
extern void     ModHooks_MenuDrawBegin(void);

static int s_showing;
static HudBox s_panel;      /* the dark panel and the question, over the picture (mod_hudbox.h) */

/* The layout: a panel, the question in white on it, the buttons under it (RESUME and QUIT; a
 * challenge's four). Each set is centred on kMidY, as the two always were. */
enum { kPanelPad = 10, kTitleH = 20, kButtonH = 20, kButtonGap = 30, kMidY = 115, kMaxButtons = 4 };

typedef struct { const char *label; uint8_t color; } EscButton;   /* (the match's palette) */
/* The match's palette (gamePalette), not the menus': 14 green, 10 red, 2 white -- each box keeps its
 * colour, the frame shows the choice (Playa, 2026-11-11). */
static const EscButton kQuitButtons[2] = { { "RESUME", 14 }, { "QUIT", 10 } };
/* A challenge (SWOS 2020's retryExitEx, over the match): CONTINUE carries on, the others end it and
 * mod_challenges.c does what was chosen (ModMatch_EscChoice). */
static const EscButton kChallengeButtons[4] = {
    { "CONTINUE", 14 }, { "QUICK RETRY", 14 }, { "CHANGE TACTICS", 14 }, { "EXIT", 10 } };

static const EscButton *s_buttons = kQuitButtons;
static int32_t s_count = 2;
static const char *s_title = "QUIT THE MATCH?";

static int16_t first_y(void) { return (int16_t)(kMidY - (s_count * kButtonGap - (kButtonGap - kButtonH)) / 2); }
static int16_t button_y(int32_t i) { return (int16_t)(first_y() + i * kButtonGap); }
static int16_t panel_y(void) { return (int16_t)(first_y() - kTitleH - kPanelPad); }
static int16_t buttons_h(void) { return (int16_t)(button_y(s_count - 1) + kButtonH + 2 - (first_y() - 2)); }

/* The boxes are up (the PC menu shading mod shades them on the HUD layer: mod_dosmenus.c). */
int EscConfirm_Showing(void) { return s_showing; }

int EscConfirm_Wanted(void)
{
    extern int32_t ModMatch_IsChallenge(void);
    if (Platform_HudLayerBuffer() != NULL && ModMatch_IsChallenge())
        return 1;                   /* (a challenge's four: never online, never under a rig) */
    return Platform_HudLayerBuffer() != NULL && !NetplayMatch_Enabled() && !ReplayTest_Running() &&
           !CareerAutopilot_Active() && !SrpResim_Armed() && !Rollback_Enabled() && !_gArcadeMode;
}

/* The question, at the panel's own (0, 0): the font's white with its drop shadow (drawn black). */
static void panel_contents(void *ctx)
{
    const int32_t w = *(const int32_t *)ctx;
    DrawMenuTextCentered((uint16_t)(w / 2), (uint16_t)kPanelPad, 2, (uint8_t *)s_title, _bigCharsTable);
}

static void draw(int32_t chosen, int blink)
{
    uint8_t *hud = Platform_HudLayerBuffer();
    const uintptr_t saved = _frontbufferBasePtr;
    const int savedX = _menu_draw_x_offset;
    const int16_t cx = (int16_t)(_screen_width / 2), bx = (int16_t)(cx - 75);
    const int16_t top = (int16_t)(first_y() - 2), h = buttons_h();
    static int32_t panelW;
    /* The panel: the picture under it shaded as the scoreboard (SWOS 2020's index + 128),
     * square; the buttons on the HUD layer show through it (they keep the menu look). */
    panelW = 150 + 2 * kPanelPad;
    HudBox_Draw(&s_panel, bx - kPanelPad, panel_y(), panelW,
                button_y(s_count - 1) + kButtonH + kPanelPad - panel_y(), HUDBOX_SHADE, 0, 0, 0,
                panel_contents, &panelW);
    s_panel.black = 8;                  /* (the font's shadow colour: black, not the match's 8) */
    s_panel.cut = hud;
    s_panel.cutStride = _screen_width;
    s_panel.radius = 0;                 /* (square, as the scoreboard) */
    _frontbufferBasePtr = (uintptr_t)hud;
    _menu_draw_x_offset = 0;
    Platform_HudLayerMark(bx - 4, top, 158, h);
    FillRectangle((uint16_t)(bx - 4), (uint16_t)top, 158, (uint16_t)h, 0);
    for (int32_t i = 0; i < s_count; i++) {
        const int16_t y = button_y(i);
        DrawMenuBack150x20(s_buttons[i].color, (uint16_t)bx, (uint16_t)y);
        DrawMenuTextCentered((uint16_t)cx, (uint16_t)(y + 6), 2, (uint8_t *)s_buttons[i].label, _bigCharsTable);
    }
    if (blink) {                                               /* the chosen one framed, white as
                                                                * the menus' cursor */
        const uint16_t y = (uint16_t)button_y(chosen), c = 2;
        FillRectangle((uint16_t)bx, y, 150, 1, c);
        FillRectangle((uint16_t)bx, (uint16_t)(y + 19), 150, 1, c);
        FillRectangle((uint16_t)bx, y, 1, 20, c);
        FillRectangle((uint16_t)(bx + 149), y, 1, 20, c);
    }
    _frontbufferBasePtr = saved;
    _menu_draw_x_offset = savedX;
}

/* At the present (mod_hooks.c, before the mods' drawing): the panel while it is up. */
void EscConfirm_Present(void)
{
    if (s_showing)
        HudBox_Present(&s_panel);
}

/* One frame of the hold: the frame on screen shown again, the pad and keys read. */
static void hold(void)
{
    Platform_KeepFrameFresh();
    Platform_VBlank();
    MenuCheckControls();
}

/* The buttons up until one is chosen: its index (0 the first, carry on). `escChoice`: ESC again
 * chooses that one. */
static int32_t choose(int32_t escChoice)
{
    int32_t chosen = 0, frames = 0;
    do                      /* the ESC (or the trigger) that brought it up, let go */
        hold();
    while (_currentKey == 0x1B);
    ModHooks_MenuDrawBegin();   /* (the menu boxes a mod shades: these, from now) */
    s_showing = 1;
    for (;; frames++) {
        draw(chosen, (frames / 8) & 1);
        hold();
        if (_currentKey == 0x1B) { chosen = escChoice; break; }
        if (_currentKey == 0x50) { chosen = 0; break; }        /* P */
        {   /* up / down, one step a press */
            static int16_t lastDir = -1;
            if (_menuControlsDirection != lastDir) {
                if (_menuControlsDirection == 0 && chosen > 0) chosen--;
                else if (_menuControlsDirection == 4 && chosen < s_count - 1) chosen++;
            }
            lastDir = _menuControlsDirection;
        }
        if (_fire) break;
        {   /* The mouse, here only (never over the pitch): shown when it moves, gone when it rests, as
             * in the menus; onto a box chooses it, a click takes it (src/menu_mouse.c). */
            extern int32_t MenuMouse_Boxes(const int16_t (*box)[4], int32_t count, int32_t *clicked);
            const int16_t bx = (int16_t)(_screen_width / 2 - 75);
            int16_t boxes[kMaxButtons][4];
            for (int32_t i = 0; i < s_count; i++) {
                boxes[i][0] = bx; boxes[i][1] = button_y(i); boxes[i][2] = 150; boxes[i][3] = kButtonH;
            }
            int32_t clicked = 0;
            const int32_t hit = MenuMouse_Boxes((const int16_t (*)[4])boxes, s_count, &clicked);
            if (hit >= 0)
                chosen = hit;
            if (clicked) break;
        }
    }
    if (chosen == 0)
        do hold(); while (_fire);   /* (the fire that chose it let go first, so it is no kick) */
    {   /* the boxes off the layer (the next frame's HUD reset clears only what it drew) */
        uint8_t *hud = Platform_HudLayerBuffer();
        const uintptr_t saved = _frontbufferBasePtr;
        const int savedX = _menu_draw_x_offset;
        _frontbufferBasePtr = (uintptr_t)hud;
        _menu_draw_x_offset = 0;
        FillRectangle((uint16_t)(_screen_width / 2 - 79), (uint16_t)(first_y() - 2), 158, (uint16_t)buttons_h(), 0);
        _frontbufferBasePtr = saved;
        _menu_draw_x_offset = savedX;
    }
    s_showing = 0;
    HudBox_Off(&s_panel);
    ModHooks_MenuDrawBegin();   /* (and none of them after) */
    return chosen;
}

/* 1: quit the match. 0: carry on. A challenge's: CONTINUE / QUICK RETRY / CHANGE TACTICS / EXIT, the
 * choice kept for mod_challenges.c (ESC again: CONTINUE). */
int EscConfirm_Ask(void)
{
    extern int32_t ModMatch_IsChallenge(void);
    extern void ModMatch_SetEscChoice(int32_t choice);
    if (ModMatch_IsChallenge()) {
        s_buttons = kChallengeButtons, s_count = 4, s_title = "CHALLENGE";
        const int32_t chosen = choose(0);
        s_buttons = kQuitButtons, s_count = 2, s_title = "QUIT THE MATCH?";
        if (chosen)
            ModMatch_SetEscChoice(chosen);
        return chosen != 0;
    }
    return choose(1) != 0;              /* (ESC twice: QUIT) */
}

#endif /* SWOS_SDL_BUILD */
