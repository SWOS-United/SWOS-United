#ifndef SEASON_LOOP_H
#define SEASON_LOOP_H
/* season_loop.c -- the season loop's control (the owner, 2026-11-30): the screens a season's end
 * runs through (_seasonUpdateInProgress) start at normal speed; a tap of FIRE speeds them up (as
 * SPACE did), another slows them down again; FIRE held pauses them where they are (the original's,
 * Amiga and PC: each screen waits while fire is held). At the bottom a glowing line -- the intro's
 * PRESS FIRE TO START glow and fire button -- says what FIRE does next: PRESS (fire) TO SPEED UP /
 * TO SLOW DOWN. Both targets. */
#include <stdint.h>

/* Every frame of the loop (MenuProc, and the screens' wait for fire to be released): FIRE and
 * SPACE read, the caption drawn and glowing. Nothing outside the loop; at its end the palette
 * entries it took are given back and the speed is normal again. */
void    SeasonLoop_Frame(void);
/* The caption drawn (DrawMenu's end, so a screen up for one frame has it too; and each frame). */
void    SeasonLoop_Draw(void);
/* A new screen of the loop (ActivateMenu): the caption's strip taken afresh. */
void    SeasonLoop_NewScreen(void);
/* Sped up (each screen at once), paused (fire held). */
int32_t SeasonLoop_Fast(void);
int32_t SeasonLoop_Paused(void);
/* Fast until the loop ends (the career autopilot's SPACE: MenuSystem_LatchSeasonSkip). */
void    SeasonLoop_SetFast(void);
#endif
