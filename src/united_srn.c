/*
 * united_srn.c -- the SRN rule of ranked matches, and the rankings it is checked with before a
 * player joins (include/united_srn.h).
 *
 * MATCH MAKING shows a ranked game this player is too far from as SRN instead of JOIN, and a
 * ranked game's host refuses a player who is -- also one whose older build still shows JOIN. The
 * lobby's own check (united_matches.c srn_lines) stays, for when the rankings did not come.
 *
 * A ranking is the site's whole list (the Amiga's some 750 KB), so one is asked for only while a
 * ranked game of its style is listed or hosted, and kept for KEEP_MS. On a thread of its own with
 * the blocking request, read there too: the menu never waits for it.
 */
#include "project_identity.h"

#if defined(SWOS_SDL_BUILD)

#include "dos_mode.h"
#include "united_srn.h"

int32_t Srn_RankingForStyle(int32_t style)
{
    return style == GAMEPLAY_DOS ? SRN_PC : style == GAMEPLAY_XBLA ? SRN_XBLA : SRN_AMIGA;
}

#if PROJECT_ACCOUNTS && defined(SWOS_HTTPS) && defined(SWOS_NETPLAY)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "https_client.h"
#include "united_api.h"

#define LIMITS_URL "https://swos.swosunited.com/swos2020/login_check.php"

enum { KEEP_MS = 300000, RETRY_MS = 30000, UNRANKED_SRN = 1000 };

typedef struct { char name[40]; int32_t srn; } Rated;
typedef struct {
    Rated   *list;
    int32_t  count, have;
    uint32_t due;                       /* due: not asked again before (0: at once) */
} Ranking;

static Ranking s_rankings[GAMEPLAY_STYLES];
static int32_t s_apart = 750, s_free = 1200, s_haveLimits;

static struct {
    SDL_Thread  *thread;
    SDL_atomic_t done;
    int32_t      style, wantLimits, ok;
    char         url[384], limits[64];
    Rated       *list;
    int32_t      count;
} s_job;

/* ---- the rule ---- */

void    Srn_Limits(int32_t *apart, int32_t *free) { *apart = s_apart; *free = s_free; }
int32_t Srn_HaveLimits(void)                      { return s_haveLimits; }

void Srn_ReadLimits(const char *body)
{
    const char *p = body ? strstr(body, "[SRN_DIFF_LIMIT]") : NULL;
    int apart, free;
    if (p && sscanf(p + 16, "%d %d", &apart, &free) == 2) {
        s_apart = apart;
        s_free = free;
        s_haveLimits = 1;
    }
}

int32_t Srn_RankedAllowed(int32_t a, int32_t b, int32_t ranking)
{
    int32_t ok = (a >= s_free && b >= s_free) || abs(a - b) <= s_apart;
    if (ranking == SRN_AMIGA && (a >= 2100 || b >= 2100))       /* (SWOS 2020's Amiga rule at the top) */
        ok = (a >= 2100 && b >= 1500) || (b >= 2100 && a >= 1500);
    return ok;
}

/* ---- the rankings ---- */

static int worker(void *unused)
{
    HttpsReply reply;
    (void)unused;
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
    if (s_job.wantLimits) {
        memset(&reply, 0, sizeof reply);
        (void)Https_Request(LIMITS_URL, NULL, &reply);
        if (reply.status == 200 && reply.body) {
            const char *p = strstr(reply.body, "[SRN_DIFF_LIMIT]");     /* (read on the menu's thread) */
            if (p)
                snprintf(s_job.limits, sizeof s_job.limits, "%s", p);
        }
        Https_Free(&reply);
    }
    memset(&reply, 0, sizeof reply);
    (void)Https_Request(s_job.url, NULL, &reply);
    if (reply.status == 200 && reply.body && United_JsonOk(reply.body, reply.length)) {
        const UnitedJson all = { reply.body, (int32_t)reply.length };
        UnitedJson users, u;
        int32_t pos = 0, cap = 0;
        if (United_JsonFind(all, "$.users", &users)) {
            s_job.ok = 1;
            while (United_JsonNext(users, &pos, NULL, &u)) {
                if (s_job.count == cap) {
                    Rated *more = (Rated *)realloc(s_job.list, (size_t)(cap + 1024) * sizeof *more);
                    if (!more) {
                        s_job.ok = 0;   /* (half a ranking would call the rest unranked) */
                        break;
                    }
                    s_job.list = more;
                    cap += 1024;
                }
                United_JsonText(u, "$.name", s_job.list[s_job.count].name, sizeof s_job.list[0].name);
                s_job.list[s_job.count].srn = United_JsonInt(u, "$.rating");
                s_job.count++;
            }
        }
    }
    fprintf(stderr, "[srn] ranking %d: %d, %d players\n", (int)Srn_RankingForStyle(s_job.style), (int)reply.status,
            (int)s_job.count);
    Https_Free(&reply);
    SDL_AtomicSet(&s_job.done, 1);
    return 0;
}

void Srn_Frame(uint32_t styles)
{
    const uint32_t now = SDL_GetTicks();
    char query[48];
    int32_t i;
    if (s_job.thread) {
        if (!SDL_AtomicGet(&s_job.done))
            return;
        SDL_WaitThread(s_job.thread, NULL);
        s_job.thread = NULL;
        Srn_ReadLimits(s_job.limits);
        if (s_job.ok) {
            Ranking *r = &s_rankings[s_job.style];
            free(r->list);
            r->list = s_job.list;
            r->count = s_job.count;
            r->have = 1;
            r->due = (now + KEEP_MS) | 1;
        } else {
            free(s_job.list);           /* (no answer: what is known stays) */
        }
        s_job.list = NULL;
    }
    if (!United_NewSite() || !United_UserName()[0])
        return;
    for (i = 0; i < GAMEPLAY_STYLES; i++)
        if ((styles >> i & 1) && (!s_rankings[i].due || (int32_t)(now - s_rankings[i].due) >= 0))
            break;
    if (i == GAMEPLAY_STYLES)
        return;
    s_rankings[i].due = (now + RETRY_MS) | 1;
    s_job.style = i;
    s_job.wantLimits = !s_haveLimits;
    s_job.limits[0] = 0;
    s_job.ok = s_job.count = 0;
    s_job.list = NULL;
    snprintf(query, sizeof query, "ranking_id=%d", (int)Srn_RankingForStyle(i));
    United_NewApiUrlTo(s_job.url, sizeof s_job.url, "rankings/users", query);
    SDL_AtomicSet(&s_job.done, 0);
    s_job.thread = SDL_CreateThread(worker, "srn", NULL);
}

/* A player who is not in the ranking counts as 1000, as in the lobby. */
static int32_t srn_of(const Ranking *r, const char *name)
{
    int32_t i;
    for (i = 0; i < r->count; i++)
        if (SDL_strcasecmp(r->list[i].name, name) == 0)
            return r->list[i].srn;
    return UNRANKED_SRN;
}

int32_t Srn_MayPlay(const char *name, int32_t style)
{
    const Ranking *r;
    if (style < 0 || style >= GAMEPLAY_STYLES || !name || !s_rankings[style].have || !United_UserName()[0])
        return 1;
    r = &s_rankings[style];
    return Srn_RankedAllowed(srn_of(r, United_UserName()), srn_of(r, name), Srn_RankingForStyle(style));
}

#else

void    Srn_Frame(uint32_t styles) { (void)styles; }
int32_t Srn_MayPlay(const char *name, int32_t style) { (void)name; (void)style; return 1; }

#endif
#endif
