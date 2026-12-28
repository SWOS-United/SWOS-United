/*
 * moon_world.h -- MOON, Sensible World of Moon Soccer, the 1994 demo, as a world (src/moon_world.c). SDL builds.
 */
#ifndef MOON_WORLD_H
#define MOON_WORLD_H

#include "swos_types.h"

#define MOON_PITCH_FILE "moon/SWCPITCH.MAP"
#define MOON_SLUG "orig-moon"           /* (its folder in originals/: OPTIONS -> WORLD's MOON) */

enum {                                  /* (the planets: 96/97's countries they took) */
    MOON_COUNTRY_MOON    = 8,           /* England */
    MOON_COUNTRY_MERCURY = 20,          /* Italy */
    MOON_COUNTRY_VENUS   = 33,          /* Scotland */
};

int32_t Moon_Active(void);              /* MOON is the world played */
const uint8_t *Moon_CountryCode(uint8_t country);  /* a planet's nationality code (3 letters), or NULL */
int32_t Moon_Opens(uint8_t entry);      /* a team list's country or continent opens (1), or not */
const char *Moon_PitchFile(void);       /* the crater pitch's map while the pitch shown is the moon's, else NULL */
int32_t Moon_OnPitch(void);             /* the pitch shown is the moon's: MOON played, or a moon match watched */
void    Moon_PlaybackBegin(void);       /* a recording is watched: on the pitch it was played on ... */
void    Moon_PlaybackEnd(void);         /* ... until here */
void    Moon_SetHighlights(int32_t moon);   /* the highlights in memory: from the moon 1, not 0, not known -1 */
int32_t Moon_Highlights(void);
void    Highlights_SetStyle(int32_t style); /* their gameplay style, GAMEPLAY_*; not known -1 */
int32_t Highlights_Style(void);
const char *Moon_MenuMusic(void);       /* the demo's menu music while MOON is played, else NULL */
void    Moon_ApplyStyle(void);          /* the moon's physics while MOON is played, else the player's */

#endif
