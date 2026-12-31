/*
 * goal_ring.h -- the match's replay ring (goalBase): every frame's camera and drawn sprites, the
 * instant replay (R) and the goal a highlights scene is copied from.
 *
 * The original's ring is 19000 bytes, a highlights scene's size, and filled by every sprite drawn:
 * a wider screen draws more of them a frame, so the same bytes hold fewer frames -- at 484 or 672
 * wide 14% fewer than at 4:3 (measured on the corpus).
 *
 * The SDL build keeps SWOS 2020's long highlights (its HIGHLIGHT DEFAULT LENGTH "APPROX. 7
 * SECONDS", which it always played: options.cpp setHighlightVariables): a scene is 61000 bytes,
 * the newest 61000 of a ring big enough to hold them, and a .HIL's scenes are that long. An
 * instant replay still goes back as far as a 4:3 screen's 19000 bytes would have
 * (highlight.c HandleInstantReplayStateSwitch): the same length at every width, as before. In TEAM
 * TRAINING, and with [replays] match_length = long, it is as long as SWOS 2020's: that one records
 * every player, on the screen or not, so its 61000 bytes are some 500 frames (its options screen:
 * 10 seconds in the Amiga's style, 7 in the PC's); ours, of the drawn ones only, hold more.
 * The Amiga's ring and scenes are the original's 19000.
 */
#ifndef SWOS_GOAL_RING_H
#define SWOS_GOAL_RING_H

#define GOAL_REPLAY_BYTES 19000u           /* an instant replay's bytes at 4:3; the original's scene */
#define GOAL_LONG_FRAMES  500u             /* a long instant replay */
#ifdef SWOS_SDL_BUILD
#define GOAL_SCENE_BYTES  61000u           /* a highlights scene: SWOS 2020's ~7 seconds */
#define GOAL_RING_BYTES   (GOAL_SCENE_BYTES + 20000u)   /* a scene, and room past it */
#elif defined(SWOS_AMIGA_NETPLAY)          /* one state layout: an online match's two games compare it */
#define GOAL_SCENE_BYTES  GOAL_REPLAY_BYTES
#define GOAL_RING_BYTES   81000u           /* the SDL build's (its scenes stay the Amiga's) */
#else
#define GOAL_SCENE_BYTES  GOAL_REPLAY_BYTES
#define GOAL_RING_BYTES   GOAL_SCENE_BYTES
#endif

/* A .HIL in memory and on disk: the header, then up to HIL_MAX_SCENES scenes of GOAL_SCENE_BYTES
 * (swos_globals.c _hilFileBuffer). An older .HIL's scenes are 19000 bytes (GOAL_REPLAY_BYTES): the
 * loaders put each in its slot, where it plays to its own end marker. */
#define HIL_HEADER_BYTES  2254u
#define HIL_MAX_SCENES    10
#define HIL_FILE_BYTES    (HIL_HEADER_BYTES + HIL_MAX_SCENES * GOAL_SCENE_BYTES)

#endif
