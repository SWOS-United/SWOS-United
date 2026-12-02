/*
 * perf_stats.c -- include/perf_stats.h: each step's time, with SWOS_PERF=1, into SWOS.log.
 */
#ifdef SWOS_SDL_BUILD

#include "perf_stats.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int g_perfOn;

/* ---- SWOS_INPUT_LATENCY=1: from a key or a pad to the match and to the picture ----
 * Every event of a key, a button or a stick is stamped as the pump takes it. A frame of
 * the match in which a human team's direction or fire changed closes the last stamp:
 * the time to the end of that frame's logic, and to the end of its present. Reported
 * into SWOS.log as a match ends, with the style -- to lay the styles side by side. */
static int s_latOn = -1;
static Uint32 s_latEvent, s_latPending;
static int s_latHave, s_latWait;
static int16_t s_latDir[2];
static int8_t s_latFire[2];
static struct { double logic, shown; Uint32 logicMax, shownMax; int n, m; unsigned hist[8]; } s_lat;

static int latOn(void)
{
    if (s_latOn < 0) s_latOn = getenv("SWOS_INPUT_LATENCY") != NULL;
    return s_latOn;
}

void InputLatency_Event(Uint32 stampMs)
{
    if (!latOn()) return;
    s_latEvent = stampMs;
    s_latHave = 1;
}

/* After a frame's logic: the two teams' direction and fire as the match has them. */
void InputLatency_Logic(int human0, int dir0, int fire0, int human1, int dir1, int fire1)
{
    int changed = 0;
    if (!latOn()) return;
    if (human0 && (dir0 != s_latDir[0] || (fire0 != 0) != (s_latFire[0] != 0))) changed = 1;
    if (human1 && (dir1 != s_latDir[1] || (fire1 != 0) != (s_latFire[1] != 0))) changed = 1;
    s_latDir[0] = (int16_t)dir0; s_latFire[0] = (int8_t)(fire0 != 0);
    s_latDir[1] = (int16_t)dir1; s_latFire[1] = (int8_t)(fire1 != 0);
    if (changed && s_latHave) {
        Uint32 d = SDL_GetTicks() - s_latEvent;
        s_latHave = 0;
        if (d < 500) {
            s_lat.logic += d; s_lat.n++;
            if (d > s_lat.logicMax) s_lat.logicMax = d;
            s_latPending = s_latEvent;
            s_latWait = 1;
        }
    }
}

void InputLatency_Presented(void)
{
    if (!latOn() || !s_latWait) return;
    s_latWait = 0;
    {
        Uint32 d = SDL_GetTicks() - s_latPending;
        if (d < 1000) {
            s_lat.shown += d; s_lat.m++;
            if (d > s_lat.shownMax) s_lat.shownMax = d;
            s_lat.hist[d / 10 > 7 ? 7 : d / 10]++;
        }
    }
}

void InputLatency_Report(const char *style, int fps)
{
    if (!latOn() || !s_lat.n) return;
    fprintf(stderr, "[latency] style %s (%d fps): %d inputs; to the match %.1f ms (longest %u), "
                    "to the picture %.1f ms (longest %u); by 10 ms: %u %u %u %u %u %u %u %u+\n",
            style, fps, s_lat.n, s_lat.logic / s_lat.n, s_lat.logicMax,
            s_lat.m ? s_lat.shown / s_lat.m : 0.0, s_lat.shownMax,
            s_lat.hist[0], s_lat.hist[1], s_lat.hist[2], s_lat.hist[3],
            s_lat.hist[4], s_lat.hist[5], s_lat.hist[6], s_lat.hist[7]);
    fflush(stderr);
    memset(&s_lat, 0, sizeof s_lat);
}

static const char *const k_names[PERF_STEPS] = { "game frame", "netplay frame", "menu draw", "present" };
static struct { Uint64 t0, sum, max; int n; } s_step[PERF_STEPS];
static double s_toMs;

void Perf_Init(void)
{
    g_perfOn = getenv("SWOS_PERF") != NULL;
#ifdef SWOS_OGXBOX_BUILD
    g_perfOn = 1;                   /* (no environment on the Xbox, and its speed is the question) */
#endif
    s_toMs = 1000.0 / (double)SDL_GetPerformanceFrequency();
    if (g_perfOn)
        fprintf(stderr, "[perf] on: each step's average and longest, every 250 of it\n");
}

void Perf_Begin(int step)
{
    if (g_perfOn && step >= 0 && step < PERF_STEPS)
        s_step[step].t0 = SDL_GetPerformanceCounter();
}

void Perf_End(int step)
{
    if (!g_perfOn || step < 0 || step >= PERF_STEPS || !s_step[step].t0)
        return;
    const Uint64 d = SDL_GetPerformanceCounter() - s_step[step].t0;
    s_step[step].t0 = 0;
    s_step[step].sum += d;
    if (d > s_step[step].max)
        s_step[step].max = d;
    if (++s_step[step].n >= 250) {
#ifdef SWOS_OGXBOX_BUILD
        {   /* (nxdk's printf has no %f) */
            const long avg = (long)((double)s_step[step].sum * s_toMs * 1000.0 / s_step[step].n);
            const long mx = (long)((double)s_step[step].max * s_toMs * 1000.0);
            fprintf(stderr, "[perf] %-13s avg %4ld.%03ld ms  max %4ld.%03ld ms  (%d)\n", k_names[step],
                    avg / 1000, avg % 1000, mx / 1000, mx % 1000, s_step[step].n);
        }
#else
        fprintf(stderr, "[perf] %-13s avg %7.3f ms  max %7.3f ms  (%d)\n", k_names[step],
                (double)s_step[step].sum * s_toMs / s_step[step].n, (double)s_step[step].max * s_toMs,
                s_step[step].n);
#endif
        s_step[step].sum = s_step[step].max = 0;
        s_step[step].n = 0;
    }
}

#endif /* SWOS_SDL_BUILD */
