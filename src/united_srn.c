/*
 * united_srn.c -- the SRN rule of ranked matches, and the rankings it is checked with before a
 * player joins (include/united_srn.h).
 *
 * MATCH MAKING shows a ranked game this player is too far from as SRN instead of JOIN, and a
 * ranked game's host refuses a player who is -- also one whose older build still shows JOIN. The
 * lobby's own check (united_matches.c srn_lines) stays, for when the rankings did not come.
 *
 * Only the players in question are asked about -- this one, the hosts of the ranked games listed
 * and whoever asks to join this one's (api/rankings/users names=, fields=) -- and what the site
 * says of each is kept for KEEP_MS. A site that does not know names= sends its whole ranking (the
 * Amiga's some 820 KB): that is kept whole instead, and nobody is asked about until it is old.
 * On a thread of its own with the blocking request, read there too: the menu never waits for it.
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
#include "menu_worker.h"
#include "united_api.h"

#define LIMITS_URL "https://swos.swosunited.com/swos2020/login_check.php"

enum { KEEP_MS = 300000, RETRY_MS = 30000, UNRANKED_SRN = 1000, ASK_MAX = 50, ASK_CHARS = 700 };

/* A player's SRN as the site last said (1000: not in the ranking), and until when it is fresh. */
typedef struct { char name[40]; int32_t srn; uint32_t until; } Rated;
typedef struct {
    Rated   *list;
    int32_t  count;
    int32_t  whole;                     /* the site sent its whole ranking (one without names=) */
    uint32_t wholeUntil;                /* ... fresh until then: who is not in it is unranked */
    uint32_t due;                       /* not asked again before (0: at once) */
    char     want[ASK_MAX][40];         /* the players asked about since the last request */
    int32_t  wantCount;
} Ranking;

static Ranking s_rankings[GAMEPLAY_STYLES];
static int32_t s_apart = 750, s_free = 1200, s_haveLimits;

static struct {
    SDL_Thread  *thread;
    SDL_atomic_t done;
    int32_t      style, wantLimits, ok;
    char         url[1024], limits[64];
    char         asked[ASK_MAX][40];    /* the names this request is for */
    int32_t      askedCount;
    Rated       *list;                  /* what came: those, or everyone */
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
    /* The site's two numbers and nothing else: both at the free mark play whatever lies between
     * them. (SWOS 2020's Amiga rule at the top -- 2100 or more only against 1500 or more -- was
     * here too until 2026-12-21: it barred pairs the rule on the screen allows.) */
    (void)ranking;
    return (a >= s_free && b >= s_free) || abs(a - b) <= s_apart;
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

static int32_t fresh(uint32_t until, uint32_t now) { return until && (int32_t)(until - now) > 0; }

static Rated *entry_of(Ranking *r, const char *name)
{
    int32_t i;
    for (i = 0; i < r->count; i++)
        if (SDL_strcasecmp(r->list[i].name, name) == 0)
            return &r->list[i];
    return NULL;
}

static int32_t was_asked(const char *name)
{
    int32_t i;
    for (i = 0; i < s_job.askedCount; i++)
        if (SDL_strcasecmp(s_job.asked[i], name) == 0)
            return 1;
    return 0;
}

/* The request's answer into the ranking. */
static void take_answer(Ranking *r, uint32_t now)
{
    const uint32_t until = (now + KEEP_MS) | 1;
    int32_t i, whole = 0;
    for (i = 0; i < s_job.count && !whole; i++)
        whole = !was_asked(s_job.list[i].name);
    r->due = (now + 3000) | 1;          /* (answered: who is in question next is asked about soon, several at once) */
    if (whole) {                        /* (everyone: a site without names=) */
        for (i = 0; i < s_job.count; i++)
            s_job.list[i].until = until;
        free(r->list);
        r->list = s_job.list;
        r->count = s_job.count;
        r->whole = 1;
        r->wholeUntil = until;
        s_job.list = NULL;
        return;
    }
    r->whole = 0;                       /* (the site knows names= now: each player by his own entry) */
    for (i = 0; i < s_job.askedCount; i++) {    /* (one the site left out is not in the ranking) */
        Rated *e = entry_of(r, s_job.asked[i]);
        int32_t k, srn = UNRANKED_SRN;
        for (k = 0; k < s_job.count; k++)
            if (SDL_strcasecmp(s_job.list[k].name, s_job.asked[i]) == 0)
                srn = s_job.list[k].srn;
        if (!e) {
            Rated *more = (Rated *)realloc(r->list, (size_t)(r->count + 1) * sizeof *more);
            if (!more)
                continue;
            r->list = more;
            e = &r->list[r->count++];
            snprintf(e->name, sizeof e->name, "%s", s_job.asked[i]);
        }
        e->srn = srn;
        e->until = until;
    }
}

void Srn_Frame(uint32_t styles)
{
    const uint32_t now = SDL_GetTicks();
    char names[ASK_CHARS + 128];
    Ranking *r;
    int32_t i, k, n = 0;
    if (s_job.thread) {
        if (!SDL_AtomicGet(&s_job.done))
            return;
        MenuWorker_Wait(s_job.thread);
        s_job.thread = NULL;
        Srn_ReadLimits(s_job.limits);
        if (s_job.ok)
            take_answer(&s_rankings[s_job.style], now);
        free(s_job.list);               /* (no answer: what is known stays) */
        s_job.list = NULL;
    }
    if (!United_UserName()[0])
        return;
    for (i = 0; i < GAMEPLAY_STYLES; i++) {     /* (whoever the last answer was about is in question no more) */
        r = &s_rankings[i];
        for (k = n = 0; k < r->wantCount; k++) {
            const Rated *e = entry_of(r, r->want[k]);
            if (r->whole ? fresh(r->wholeUntil, now) : e && fresh(e->until, now))
                continue;
            if (n != k)
                memcpy(r->want[n], r->want[k], sizeof r->want[0]);
            n++;
        }
        r->wantCount = n;
    }
    n = 0;
    for (i = 0; i < GAMEPLAY_STYLES; i++)
        if ((styles >> i & 1) && s_rankings[i].wantCount &&
            (!s_rankings[i].due || (int32_t)(now - s_rankings[i].due) >= 0))
            break;
    if (i == GAMEPLAY_STYLES)
        return;
    r = &s_rankings[i];
    r->due = (now + RETRY_MS) | 1;      /* (the next not before: a site that fails is not asked each frame) */
    s_job.style = i;
    s_job.wantLimits = !s_haveLimits;
    s_job.limits[0] = 0;
    s_job.ok = s_job.count = 0;
    s_job.list = NULL;
    s_job.askedCount = 0;
    for (k = 0; k < r->wantCount && n < ASK_CHARS; k++) {
        char esc[128];
        Https_Escape(r->want[k], esc, sizeof esc);
        n += snprintf(names + n, sizeof names - (size_t)n, "%s%s", k ? "," : "", esc);
        snprintf(s_job.asked[s_job.askedCount++], sizeof s_job.asked[0], "%s", r->want[k]);
    }
    r->wantCount = 0;                   /* (whoever is still in question asks again: Srn_MayPlay) */
    {
        char query[ASK_CHARS + 192];
        snprintf(query, sizeof query, "ranking_id=%d&names=%s&fields=name,rating", (int)Srn_RankingForStyle(i), names);
        United_NewApiUrlTo(s_job.url, sizeof s_job.url, "rankings/users", query);
    }
    SDL_AtomicSet(&s_job.done, 0);
    s_job.thread = MenuWorker_Start(worker, "srn", NULL);
}

/* A player's SRN in this ranking, 1: it is known. Not known, or known for too long: asked about
 * with the next request (an old one counts until the new one is there). */
static int32_t srn_of(Ranking *r, const char *name, int32_t *srn)
{
    const uint32_t now = SDL_GetTicks();
    const Rated *e = entry_of(r, name);
    const int32_t known = e || r->whole;        /* (a whole ranking: who is not in it is unranked) */
    int32_t i;
    *srn = e ? e->srn : UNRANKED_SRN;
    if (r->whole ? fresh(r->wholeUntil, now) : e && fresh(e->until, now))
        return 1;
    for (i = 0; i < r->wantCount; i++)
        if (SDL_strcasecmp(r->want[i], name) == 0)
            return known;
    if (r->wantCount < ASK_MAX)
        snprintf(r->want[r->wantCount++], sizeof r->want[0], "%s", name);
    return known;
}

int32_t Srn_MayPlay(const char *name, int32_t style)
{
    Ranking *r;
    int32_t mine, theirs, known;
    {   /* (SWOS_INVITE_FAKE=amiga|both: too far apart in that style, for the menu editor's scenes) */
        const char *fake = getenv("SWOS_INVITE_FAKE");
        if (fake && (style == GAMEPLAY_AMIGA || (style == GAMEPLAY_DOS && strcmp(fake, "both") == 0)))
            return 0;
    }
    if (style < 0 || style >= GAMEPLAY_STYLES || !name || !name[0] || !United_UserName()[0])
        return 1;
    r = &s_rankings[style];
    known = srn_of(r, United_UserName(), &mine);
    known = srn_of(r, name, &theirs) && known;  /* (both asked about, whichever is missing) */
    return !known || Srn_RankedAllowed(mine, theirs, Srn_RankingForStyle(style));
}

#else

void    Srn_Frame(uint32_t styles) { (void)styles; }
int32_t Srn_MayPlay(const char *name, int32_t style) { (void)name; (void)style; return 1; }

#endif
#endif
