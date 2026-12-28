/*
 * perf_stats.h -- what a step costs, measured where it runs (SDL builds; 2026-11-25).
 *
 * With SWOS_PERF=1 in the environment each named step is timed between Perf_Begin and Perf_End,
 * and every 250 of it SWOS.log gets "[perf] <step> avg <ms> max <ms>". Without it the two calls
 * are a test of one flag. For comparing a change before and after (~/swos_united_perf_plan.md):
 *
 *   PERF_GAME      a match frame (GameLoop_Frame: the simulation and the drawing of it)
 *   PERF_NETPLAY   an online match's simulated frame, the rollbacks' again included (each
 *                  GameLoop_Frame the netplay step runs)
 *   PERF_MENU      a menu's drawing (DrawMenu, its pictures and the mods' with it)
 *   PERF_PRESENT   the presenter's own CPU work for a frame, up to the GPU's or SDL's present
 *                  (not the wait for the screen)
 */
#ifndef PERF_STATS_H
#define PERF_STATS_H

#include <stdint.h>

enum { PERF_GAME, PERF_NETPLAY, PERF_MENU, PERF_PRESENT, PERF_STEPS };

#ifdef SWOS_SDL_BUILD
extern int g_perfOn;
void Perf_Init(void);
void Perf_Begin(int step);
void Perf_End(int step);
/* Where a frame's time goes, all of it (always measured: a clock's reading a mark): each mark
 * closes the span since the one before, booked to that one's label (a string that lives for good,
 * with an optional second part: a mod's slug and its hook). Perf_MarkFrame once a frame: the
 * labels that took 0.1 ms or more a frame, the most first, "[perf] frame ..." -- every 250 frames
 * on the original Xbox and with SWOS_PERF, else once a minute or so (3000 frames) and at a
 * match's end (Perf_MarkReport), so that any player's SWOS.log says where a slow machine's time
 * goes. Main thread only. */
void Perf_Mark(const char *label);
void Perf_Mark2(const char *label, const char *part);
void Perf_MarkFrame(void);
void Perf_MarkReport(const char *what);
/* A match's stalls, always on: a frame that took 250 ms or more gets a line of its own in SWOS.log, when
 * it was and which span took the most of it. On from the match's start (what came before does not
 * count) to its end. */
void Perf_StallWatch(int on);
/* With SWOS_PERF, called at every mark before the span is closed: SDL's software renderer only
 * queues what is drawn and does it at the present, where every mod's and picture's cost would be
 * booked -- the platform has the queue done here, so each span holds its own drawing. */
void Perf_SetMarkFlush(void (*flush)(void));
#else
#define Perf_Init()      ((void)0)
#define Perf_Begin(s)    ((void)0)
#define Perf_End(s)      ((void)0)
#define Perf_Mark(l)     ((void)0)
#define Perf_Mark2(l, p) ((void)0)
#define Perf_MarkFrame() ((void)0)
#define Perf_MarkReport(w) ((void)0)
#define Perf_StallWatch(on) ((void)0)
#endif

#endif
