/*
 * dos_mode.h — runtime flags for the optional DOS-version graphics/gameplay.
 *
 * The Amiga version is the definitive SWOS; these are PC-only extras. Set from
 * the [dos] section of SWOS.ini and the --dos-graphics / --dos-gameplay launch
 * options (see main.c / swos_settings.c). Game code reads these globals to pick
 * the DOS asset path; default 0 = the normal Amiga graphics/gameplay.
 *
 * gDosGraphics: load + render the DOS graphics from bin/grafs_dos.
 * gDosGameplay: use the DOS gameplay tuning instead of the Amiga one — 70 Hz
 *               game tick (DosGameplay_TargetFps) plus the DOS goalkeeper /
 *               ball-physics constants written by ApplyGameStyle (dos_gameplay.c).
 * gDosView:     render the match at the DOS release's 320x200 instead of the
 *               Amiga's 336x272 (game_loop.c MatchViewEnter). It is the SCREEN
 *               SHAPE, not the assets or the tuning, so HUD placement keys off
 *               this one: the two releases put the clock and the player-name
 *               indicator in measurably different places.
 */
#ifndef SWOS_DOS_MODE_H
#define SWOS_DOS_MODE_H

/* The gameplay style ([gameplay] style, OPTIONS -> GAMEPLAY): the tuning a match is played
 * by. AMIGA and DOS are the two releases; XBOX is SWOS 2020's (its style 4, docs/
 * DOS_GAMEPLAY.md section 9): 60 fps, the Amiga's ball physics, the DOS goalkeepers.
 * _gDosGameplay is (style == DOS) -- the DOS release's code paths, most of them nothing
 * to do with keepers; _gDosKeepers is the DOS goalkeeper's code (DOS and XBLA). All
 * three are set together by Gameplay_SetStyle (dos_gameplay.c). AMIGA60 and MOON are SWOS
 * 2020's styles 3 and 2 (DOS_GAMEPLAY.md section 10): the Amiga's game at 60 fps, and the
 * Amiga's with a moon's gravity. XBLA is the Xbox 360 game itself (Sensible World of
 * Soccer, Xbox Live Arcade 2007), value for value as its binary has them and frame for
 * frame as recordings of it play (DOS_GAMEPLAY.md section 11). It has the value 2, which was
 * XBOX's -- SWOS 2020's approximation of that game, which it replaced on 2026-11-30: a
 * recording or a peer that says 2 with the old rules is told apart by its state layout
 * (and NETPLAY_COMPAT 24), a recording's header by its XBLA bit (replay_v2.c). "xbox" is
 * still read from SWOS.ini and the command line, as XBLA. The values travel online and in
 * recordings: never renumber.
 * The Amiga build plays AMIGA, DOS and MOON: it has no 60 Hz tick. */
enum { GAMEPLAY_AMIGA = 0, GAMEPLAY_DOS = 1, GAMEPLAY_XBLA = 2, GAMEPLAY_AMIGA60 = 3,
       GAMEPLAY_MOON = 4, GAMEPLAY_STYLES = 5 };
/* The styles played at 60 frames a second (SDL only). */
static inline int Gameplay_At60(int style)
{
    return style == GAMEPLAY_XBLA || style == GAMEPLAY_AMIGA60;
}
/* AMIGA 60 is not offered (2026-11-28): neither OPTIONS' GAMEPLAY row nor HOST MATCH shows
 * it. It still plays when asked for -- [gameplay] style / --gameplay, a host's style, a
 * recording's. 1 offers it again. MOON is not offered either (2026-12-10): it is MOON's, the
 * world's physics while MOON is played (src/moon_world.c), and a recording's or a host's. */
#define GAMEPLAY_OFFER_60FPS 0
static inline int Gameplay_Offered(int style)
{
    return (GAMEPLAY_OFFER_60FPS || style != GAMEPLAY_AMIGA60) && style != GAMEPLAY_MOON;
}
/* The 60 fps style HOST MATCH's third button asks for. */
static inline int Gameplay_Hosted60(void)
{
    return GAMEPLAY_XBLA;
}
extern int _gGameplayStyle;
extern int _gDosKeepers;
void Gameplay_SetStyle(int style);
const char *Gameplay_StyleName(int style);    /* "AMIGA", "DOS", "XBLA", "AMIGA60", "MOON" */

extern int _gDosGraphics;
/* 1 = MATCH GRAPHICS OCS/ECS: the Amiga 500's pitches and player banks (grafs/) in place of the
 * AGA ones (grafs_aga/, which are the PC's pitches) -- swos_io.c swos_data_path. SDL only. */
extern int _gOcsGraphics;
extern int _gDosGameplay;
extern int _gDosView;      /* 1 = 320x200 DOS-shaped match view; 0 on Amiga */
extern int _gWidescreen;   /* 1 = wider 16:9 pitch view (SDL); 0 on Amiga */

/* Directory the DOS assets are loaded from, relative to the working dir (bin/).
 * Default "grafs_dos"; override via [dos] directory=... or --dos-dir=... to test
 * alternate sets (e.g. a SWOS-2020 graphics folder). No trailing slash. */
extern char _gDosGraphicsDir[256];

#include <stdint.h>
/* The XBLA style's sound state that the match depends on, in the match's state
 * (sim_state.c): the waiting commentary lines' timers, whose lines draw from the
 * match's generator (src/audio.c), and the chants' own generator (src/sfx_crowd.c). */
enum {
    XBLA_SOUND_YELLOW, XBLA_SOUND_RED, XBLA_SOUND_GOOD_PASS, XBLA_SOUND_DELETED,
    XBLA_SOUND_THROW_IN, XBLA_SOUND_CORNER, XBLA_SOUND_SUBSTITUTE, XBLA_SOUND_TACTICS,
    XBLA_SOUND_PASS_COUNT, XBLA_SOUND_CHANT_HI, XBLA_SOUND_CHANT_LO,
    XBLA_SOUND_WORDS
};
extern uint16_t _xblaSoundState[XBLA_SOUND_WORDS];

/* The Xbox 360 game's own key repeat in the bench's two lists (the line-up 0x82194368,
 * the tactics 0x82191C78): the direction last seen, the frames a held one waits (25,
 * then 4) and the count of them -- per list. Part of the match's state. */
enum { XBLA_BENCH_PREV, XBLA_BENCH_DELAY, XBLA_BENCH_COUNT, XBLA_BENCH_LIST_WORDS,
       XBLA_BENCH_WORDS = 2 * XBLA_BENCH_LIST_WORDS };
extern uint16_t _xblaBenchRepeat[XBLA_BENCH_WORDS];

/* The picture of the Xbox 360 game's own camera (move_camera.c): what `onScreen`
 * is measured against in that style. Match state. */
extern int32_t _xblaView[6];
extern int32_t _xblaPicture[5];     /* the picture's own camera in that style (move_camera.c) */
void XblaView_Reset(void);
void XblaView_Snap(int whole);
void XblaView_Step(void);
int  XblaView_OnScreen(int16_t x, int16_t y, int16_t w, int16_t h);
void XblaBenchRepeatReset(void);

#endif /* SWOS_DOS_MODE_H */
