/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
#ifndef PITCH_H
#define PITCH_H

#include "game_types.h"

void LoadPitchMap(uint16_t mapIndex);
void FixupAndColorPitchFile(void);
void AdjustFanColor(uint8_t *destPattern, const uint16_t *convTable);

/* THE CROWD AS THE MATCH PLAYS IT. The crowd animation (animated_patterns.c) picks cells
 * of the two fan rows and flips each between a still and a waving tile -- and which tile
 * a cell holds decides whether it flips, and with it how many random numbers that frame
 * draws. So the cells' tiles are match state; but they come from the pitch file each
 * player's own graphics load, and those differ (the SWOS 2020 pitches entirely, a
 * different release of the data here and there): a live match went out of step from
 * frame 1 (Elsheimy / Lauchlan, 2026-11-01). The host's game sends its crowd for every
 * pitch file in the match setup (netplay_setup.c), and both games put it in place over
 * their own once the pitch is loaded; a cell whose own tile differs is drawn still, in
 * this player's own artwork (AnimatedPatterns_SetOwnCell).
 *
 * A cell is its tile's identity as the match state hashes it (sim_state.c): 0 none, else
 * the chunky tile index + 1. PITCH_CROWD_KEEP: not known, keep this game's own. */
#define PITCH_CROWD_TOP_SLOT     42      /* rows 1-3 of the 42-column pitch table */
#define PITCH_CROWD_BOTTOM_SLOT  2142    /* rows 51-53 */
#define PITCH_CROWD_ROW_CELLS    126
#define PITCH_CROWD_CELLS        (2 * PITCH_CROWD_ROW_CELLS)
#define PITCH_CROWD_FILES        6       /* LoadPitchMap's indices */
#define PITCH_CROWD_KEEP         0xFFFFu
#if defined(SWOS_SDL_BUILD) || defined(SWOS_AMIGA_NETPLAY)
/* Pitch file `mapIndex`'s crowd as this game would load it, without loading it: 0 if its
 * file cannot be read. */
int32_t Pitch_CrowdLayout(uint16_t mapIndex, uint16_t out[PITCH_CROWD_CELLS]);
/* After LoadPitchMap + FixupAndColorPitchFile: the match's crowd over this pitch's own. */
void    Pitch_ApplyCrowdLayout(const uint16_t in[PITCH_CROWD_CELLS]);
/* Pitch `number`'s (1..6) picture as this game would load it, without loading it -- the match's
 * buffers, the frame and the mods' pitch hooks untouched (a menu's preview): its 42 x 55 cells as
 * palette indices in `idx` (PITCH_PICTURE_W x PITCH_PICTURE_H bytes), and the palette they are
 * shown in, R G B, with the pitch condition "normal". The files' own picture: the fans in the
 * palette's own two colours (no teams yet), no pitch map (the pitchmaps mod), no decals. 0 if its
 * files cannot be read. */
#define PITCH_PICTURE_W  672
#define PITCH_PICTURE_H  880
/* What a match ever shows of it: the camera stays between y 16 and 864 (move_camera.c), so the
 * first and the last row of cells are never on screen -- row 0 is the fan pointer table
 * (docs/PITCH_FORMAT_V2.md 8.1), the last holds the crowd's other tiles. */
#define PITCH_PICTURE_SEEN_Y  16
#define PITCH_PICTURE_SEEN_H  848
/* `fan` (as large as idx, or NULL): 0, or for a pixel the fans' recolour gives a kit colour
 * (FixupAndColorPitchFile Steps 3-6) which of the map's two groups its tile is in -- 1 the first
 * row's slots 0-20, 2 its slots 21-41, 3 both -- plus 4 when it is kit slot 11 (the shirt), not 10. */
int32_t Pitch_Picture(int32_t number, uint8_t *idx, uint8_t rgb[768], uint8_t *fan);
#endif

#if defined(AGA) && !defined(SWOS_SDL_BUILD)
/* OPTIONS -> PITCHES = OCS/ECS (pitch.c): the Amiga's 16-colour pitches, in the 336px match window. */
int32_t Pitch_OcsEcs(void);
void    Pitch_FirstSixteenColours(void);   /* the match's colours 0-15: the Amiga's for OCS/ECS, else AGA's */
#endif

#endif
