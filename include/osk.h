/*
 * osk.h -- the on-screen keyboard a pad types with (src/osk.c; SDL builds).
 */
#ifndef SWOS_OSK_H
#define SWOS_OSK_H

#include <stdint.h>
#include "menu_system.h"

/* What the pads hold (InputSDL_OskPad, input_sdl.c): every pad's, together. */
enum {
    OSK_PAD_UP = 1, OSK_PAD_DOWN = 2, OSK_PAD_LEFT = 4, OSK_PAD_RIGHT = 8,
    OSK_PAD_A = 16, OSK_PAD_B = 32, OSK_PAD_X = 64, OSK_PAD_Y = 128,
    OSK_PAD_START = 256, OSK_PAD_L = 512, OSK_PAD_R = 1024, OSK_PAD_LT = 2048,
    OSK_PAD_DIRS = OSK_PAD_UP | OSK_PAD_DOWN | OSK_PAD_LEFT | OSK_PAD_RIGHT,
    OSK_PAD_BUTTONS = OSK_PAD_A | OSK_PAD_B | OSK_PAD_X | OSK_PAD_Y | OSK_PAD_START | OSK_PAD_L | OSK_PAD_R
};

/* What the pad's buttons are called (InputSDL_OskNames), for the hints under the keys. UNKNOWN, the
 * handhelds and pads SDL has no maker for: its A and B both press, X and Y both delete, SELECT cancels.
 * RAW, a joystick SDL has no mapping for: FIRE presses, BENCH deletes, the keyboard's ENTER is done. */
enum {
    OSK_NAMES_UNKNOWN, OSK_NAMES_XBOX, OSK_NAMES_XBOXONE, OSK_NAMES_OGXBOX, OSK_NAMES_NINTENDO, OSK_NAMES_PS3,
    OSK_NAMES_PS, OSK_NAMES_RAW
};

/* A text field opens (InputText): the keyboard comes up, away from the entry, if a pad opened it.
 * From then the pads are the keyboard's, not the menus'. `capitals`: the field takes no small
 * letters, the keys show capitals. */
void    Osk_Open(const MenuEntry *entry, int32_t capitals);
/* 1 while it is up. */
int32_t Osk_Up(void);
/* Where it stands in the frame; 0 when it is not up. (dosmenus: the buttons under it are not to be
 * shaded through its keys, some of which have a button's colour.) */
int32_t Osk_Panel(int32_t *x, int32_t *y, int32_t *w, int32_t *h);
/* Each frame of the field, before its text is drawn: the pads read, the keyboard drawn. What was
 * typed goes the way a keyboard's characters do (InputSDL_OskChar); returned is the editor's key
 * for the rest -- 13 done, 27 cancel, 127 backspace, 19 / 18 the cursor left / right -- or 0. */
int32_t Osk_Frame(void);
/* The field closes: the menu's picture back where the keyboard was. */
void    Osk_Close(void);
/* After the field's last drawing: the pads back to the menus, once every button is let go. */
void    Osk_Release(void);

#endif
