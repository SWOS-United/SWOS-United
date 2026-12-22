/*
 * united_opponents.c -- the open league and cup matches' opponents, for MATCH MAKING
 * (include/united_opponents.h). SWOS 2020's loadPendingMandatoryOpponents.
 *
 * The site's api/open-matches, the same list LEAGUE / CUP and the lobby read (united_matches.c),
 * read for itself: it is asked for while the menu is up, on a thread of its own with the
 * blocking request. The answer is shared with them (united_store.h): whoever asked last within
 * five minutes asked for all. A leg this player has reported, or played in this run, or whose
 * result still waits to be sent (united_outbox.c), does not count: there is nothing left to play in it.
 */
#include "project_identity.h"

#if defined(SWOS_SDL_BUILD)

#include "united_opponents.h"

#if PROJECT_ACCOUNTS && defined(SWOS_HTTPS) && defined(SWOS_NETPLAY)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "https_client.h"
#include "united_api.h"
#include "united_outbox.h"
#include "united_store.h"

enum {
    MAX_OPEN = 1024,                    /* (united_matches.c's MAX_LEGS) */
    AWAY_MS = 1000,                     /* not drawn for this long: the player was elsewhere */
    AGAIN_MS = 20000,                   /* never asked more often than this (the site counts requests) */
    REFRESH_MS = 300000                 /* while the menu stays up */
};

typedef struct { uint32_t legId; char name[40]; } Open;
typedef struct { Open open[MAX_OPEN]; int32_t count; } OpenList;

static OpenList s_list;
static char     s_user[40];             /* whose list it is */

static struct {
    SDL_Thread  *thread;
    SDL_atomic_t done;
    char         url[384], form[160], user[40];
    int32_t      ok;
    OpenList     list;
} s_job;

/* This player has reported the leg: the other player's report is still to come. */
static int32_t reported(UnitedJson m, const char *own)
{
    UnitedJson reports, rep;
    int32_t pos = 0;
    if (!own[0] || !United_JsonFind(m, "$.reports", &reports))
        return 0;
    while (United_JsonNext(reports, &pos, NULL, &rep)) {
        char side[8];
        United_JsonText(rep, "$.reported_side", side, sizeof side);
        if (strcmp(side, own) == 0)
            return 1;
    }
    return 0;
}

static int worker(void *unused)
{
    HttpsReply reply;
    (void)unused;
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
    memset(&reply, 0, sizeof reply);
    s_job.list.count = 0;
    /* (the list LEAGUE / CUP or the lobby has just read, when one of them has) */
    (void)UnitedStore_Request(s_job.url, s_job.form, UNITED_STORE_MS, &reply);
    s_job.ok = reply.status == 200 && reply.body && United_JsonOk(reply.body, reply.length);
    if (s_job.ok) {
        const UnitedJson all = { reply.body, (int32_t)reply.length };
        UnitedJson legs, m;
        int32_t pos = 0;
        if (United_JsonFind(all, "$.league_matches", &legs))
            while (s_job.list.count < MAX_OPEN && United_JsonNext(legs, &pos, NULL, &m)) {
                Open *o = &s_job.list.open[s_job.list.count];
                char own[8], home[40], away[40];
                United_JsonText(m, "$.own_side", own, sizeof own);
                if (reported(m, own))
                    continue;
                United_JsonText(m, "$.home_username", home, sizeof home);
                United_JsonText(m, "$.away_username", away, sizeof away);
                o->legId = (uint32_t)United_JsonInt(m, "$.leg_id");
                snprintf(o->name, sizeof o->name, "%s", SDL_strcasecmp(home, s_job.user) == 0 ? away : home);
                if (o->name[0])
                    s_job.list.count++;
            }
    }
    fprintf(stderr, "[opponents] open matches: %d, %d to play\n", (int)reply.status, (int)s_job.list.count);
    Https_Free(&reply);
    SDL_AtomicSet(&s_job.done, 1);
    return 0;
}

void Opponents_Frame(void)
{
    static uint32_t drawn, asked;
    static int32_t  want, everAsked;
    const uint32_t now = SDL_GetTicks();
    if (!drawn || now - drawn > AWAY_MS)
        want = 1;                       /* (just opened, or back from a lobby or another screen) */
    drawn = now | 1;
    if (s_job.thread) {
        if (!SDL_AtomicGet(&s_job.done))
            return;
        SDL_WaitThread(s_job.thread, NULL);
        s_job.thread = NULL;
        if (s_job.ok && SDL_strcasecmp(s_job.user, United_UserName()) == 0)
            s_list = s_job.list;        /* (no answer: what is known stays) */
    }
    if (!United_UserName()[0] || !United_ApiKey()[0]) {
        s_list.count = 0;
        s_user[0] = 0;
        return;
    }
    if (SDL_strcasecmp(s_user, United_UserName()) != 0) {       /* (another player logged in) */
        snprintf(s_user, sizeof s_user, "%s", United_UserName());
        s_list.count = 0;
        everAsked = 0;
        want = 1;
    }
    if (everAsked && now - asked < (want ? (uint32_t)AGAIN_MS : (uint32_t)REFRESH_MS))
        return;
    {
        char key[96];
        Outbox_JsonEscape(United_ApiKey(), key, sizeof key);
        snprintf(s_job.form, sizeof s_job.form, "{\"api_key\":\"%s\"}", key);
    }
    United_NewApiUrlTo(s_job.url, sizeof s_job.url, "open-matches", NULL);
    snprintf(s_job.user, sizeof s_job.user, "%s", United_UserName());
    want = 0;
    everAsked = 1;
    asked = now;
    SDL_AtomicSet(&s_job.done, 0);
    s_job.thread = SDL_CreateThread(worker, "opponents", NULL);
}

/* SWOS_MM_FAKE, the made-up lobby (mm_client.c): a match open against some of its players, for the
 * picture. */
static int32_t opponents_fake(const char *name)
{
    static const char *const kOpen[] = { "SENSIBLE", "AMIGA4EVER", "KEEPER" };
    static int32_t s_on = -1;
    if (s_on < 0) {
        const char *v = getenv("SWOS_MM_FAKE");
        s_on = v && v[0];
    }
    for (int32_t i = 0; s_on && i < (int32_t)(sizeof kOpen / sizeof kOpen[0]); i++)
        if (SDL_strcasecmp(kOpen[i], name) == 0)
            return 1;
    return 0;
}

int32_t Opponents_Open(const char *name)
{
    OutboxResult played;
    int32_t i;
    if (opponents_fake(name))
        return 1;
    for (i = 0; i < s_list.count; i++)
        if (SDL_strcasecmp(s_list.open[i].name, name) == 0 && !Outbox_Played(s_list.open[i].legId, &played))
            return 1;
    return 0;
}

#else

void    Opponents_Frame(void) {}
int32_t Opponents_Open(const char *name) { (void)name; return 0; }

#endif
#endif
