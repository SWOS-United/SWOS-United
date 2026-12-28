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

static SDL_threadID s_markThread;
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
    s_markThread = SDL_ThreadID();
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


/* ---- the frame's marks ---- */
enum { MARKS = 96 };
static struct { const char *label, *part; Uint64 sum, max; } s_mark[MARKS];
static int s_marks, s_markFrames;
static const char *s_curLabel = "(before the first mark)", *s_curPart;
static Uint64 s_markT;

/* ---- a match's stalls (Perf_StallWatch) ---- */
enum { STALL_MS = 250, STALL_LINES = 40 };
static int s_stallOn, s_stalls;
static Uint64 s_stallStart, s_frameT, s_longest;        /* the match's start; this frame's, its longest span */
static const char *s_longestLabel, *s_longestPart;

void Perf_StallWatch(int on)
{
    if (s_stallOn && s_stalls)
        fprintf(stderr, "[perf] stalls of %d ms or more in the match: %d\n", STALL_MS, s_stalls);
    s_stallOn = on;
    s_stalls = 0;
    s_stallStart = s_frameT = SDL_GetPerformanceCounter();
    s_longest = 0;
}

static void stall_check(void)
{
    extern uint8_t _gameTime[4];                        /* (a digit each: hundreds, tens, ones) */
    const Uint64 now = SDL_GetPerformanceCounter();
    const long ms = (long)((double)(now - s_frameT) * s_toMs);
    if (s_stallOn && ms >= STALL_MS && ++s_stalls <= STALL_LINES) {
        fprintf(stderr, "[perf] stall: a frame of %ld ms, %ld s into the match, minute %d; the most of it %ld ms: %s%s%s\n",
                ms, (long)((double)(s_frameT - s_stallStart) * s_toMs / 1000.0),
                _gameTime[1] * 100 + _gameTime[2] * 10 + _gameTime[3], (long)((double)s_longest * s_toMs),
                s_longest ? s_longestLabel : "?", s_longest && s_longestPart ? " " : "",
                s_longest && s_longestPart ? s_longestPart : "");
        fflush(stderr);
    }
    s_frameT = now;
    s_longest = 0;
}

static void mark_close(Uint64 now)
{
    int i;
    if (!s_markT) {
        s_markT = now;
        return;
    }
    {   /* (a span begun before the frame, or before the match, counts from there on) */
        const Uint64 from = s_markT > s_frameT ? s_markT : s_frameT;
        if (now > from && now - from > s_longest) {
            s_longest = now - from;
            s_longestLabel = s_curLabel;
            s_longestPart = s_curPart;
        }
    }
    for (i = 0; i < s_marks; i++)
        if (s_mark[i].label == s_curLabel && s_mark[i].part == s_curPart)
            break;
    if (i == s_marks) {
        if (s_marks >= MARKS)
            return;
        s_mark[i].label = s_curLabel;
        s_mark[i].part = s_curPart;
        s_mark[i].sum = s_mark[i].max = 0;
        s_marks++;
    }
    {
        const Uint64 d = now - s_markT;
        s_mark[i].sum += d;
        if (d > s_mark[i].max)
            s_mark[i].max = d;
    }
}

static void (*s_markFlush)(void);
void Perf_SetMarkFlush(void (*flush)(void)) { s_markFlush = flush; }

void Perf_Mark2(const char *label, const char *part)
{
    if (!s_toMs || SDL_ThreadID() != s_markThread)      /* (always: perf_stats.h) */
        return;
    if (g_perfOn && s_markFlush)
        s_markFlush();
    {
        const Uint64 now = SDL_GetPerformanceCounter();
        mark_close(now);
        s_markT = now;
        s_curLabel = label;
        s_curPart = part;
    }
}

void Perf_Mark(const char *label) { Perf_Mark2(label, NULL); }

static void mark_report(const char *what)
{
    {
        Uint64 total = 0;
        char line[1024];
        int len, used[MARKS] = { 0 };
        for (int i = 0; i < s_marks; i++)
            total += s_mark[i].sum;
        len = snprintf(line, sizeof line, "[perf] frame %ld us (%d frames%s%s):",
                       (long)((double)total * s_toMs * 1000.0 / s_markFrames), s_markFrames,
                       what ? ", " : "", what ? what : "");
        for (;;) {      /* the most first */
            int best = -1;
            for (int i = 0; i < s_marks; i++)
                if (!used[i] && (best < 0 || s_mark[i].sum > s_mark[best].sum))
                    best = i;
            if (best < 0)
                break;
            used[best] = 1;
            {
                const long us = (long)((double)s_mark[best].sum * s_toMs * 1000.0 / s_markFrames);
                const long mx = (long)((double)s_mark[best].max * s_toMs * 1000.0);
                if (us < 100)
                    break;
                if (len > (int)sizeof line - 160) {
                    fprintf(stderr, "%s\n", line);
                    len = snprintf(line, sizeof line, "[perf]   ...");
                }
                len += snprintf(line + len, sizeof line - (size_t)len, " %s%s%s %ld (max %ld);",
                                s_mark[best].label, s_mark[best].part ? " " : "",
                                s_mark[best].part ? s_mark[best].part : "", us, mx);
            }
        }
        fprintf(stderr, "%s\n", line);
        s_marks = 0;
        s_markFrames = 0;
    }
}

void Perf_MarkFrame(void)
{
    if (!s_toMs || SDL_ThreadID() != s_markThread)
        return;
    stall_check();
    if (++s_markFrames >= (g_perfOn ? 250 : 3000))
        mark_report(NULL);
}

/* What was measured since the last line, now: a match's end, so its frames are not mixed with
 * the menus' after it. Nothing for a handful of frames. */
void Perf_MarkReport(const char *what)
{
    if (!s_toMs || SDL_ThreadID() != s_markThread)
        return;
    if (s_markFrames >= 100)
        mark_report(what);
    else
        s_marks = s_markFrames = 0;
}


#endif /* SWOS_SDL_BUILD */
