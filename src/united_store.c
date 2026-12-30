/*
 * united_store.c -- the site's answers, kept for a while and shared (include/united_store.h).
 */
#include "project_identity.h"

#if defined(SWOS_SDL_BUILD)

#include "united_store.h"

#include <string.h>             /* memset (with or without HTTPS) */

#if PROJECT_ACCOUNTS && defined(SWOS_HTTPS)

#include <stdio.h>
#include <stdlib.h>
#include <SDL.h>

#include "united_api.h"
#include "united_ui.h"

enum { kKept = 32, kBytes = 6 * 1024 * 1024, kWaiting = 12 };

typedef struct { char *key, *body; uint32_t length, at; } Kept;
static Kept         s_kept[kKept];
static uint32_t     s_bytes;
static SDL_SpinLock s_lock;
static SDL_atomic_t s_forgets;          /* (how often UnitedStore_Forget was called: from any thread) */

/* (under s_lock) */
static void drop(Kept *k)
{
    if (k->key)
        s_bytes -= k->length;
    free(k->key);
    free(k->body);
    memset(k, 0, sizeof *k);
}

static char *key_of(const char *url, const char *form)
{
    const size_t n = strlen(url) + (form ? strlen(form) : 0) + 2;
    char *key = (char *)malloc(n);
    if (key)
        snprintf(key, n, "%s\n%s", url, form ? form : "");
    return key;
}

static int32_t take(const char *key, uint32_t maxAgeMs, HttpsReply *out)
{
    const uint32_t now = SDL_GetTicks();
    int32_t i, hit = 0;
    SDL_AtomicLock(&s_lock);
    for (i = 0; i < kKept && !hit; i++) {
        Kept *k = &s_kept[i];
        if (!k->key || strcmp(k->key, key) != 0)
            continue;
        if (now - k->at >= maxAgeMs) {
            drop(k);
            break;
        }
        out->body = (char *)malloc((size_t)k->length + 1);
        if (out->body) {
            memcpy(out->body, k->body, (size_t)k->length + 1);
            out->length = k->length;
            out->status = 200;
            hit = 1;
            fprintf(stderr, "[united] asked %u s ago, not again: %.*s\n", (unsigned)((now - k->at) / 1000),
                    (int)strcspn(k->key, "?\n"), k->key);
        }
    }
    SDL_AtomicUnlock(&s_lock);
    return hit;
}

static void keep(const char *key, const HttpsReply *r)
{
    Kept *to = NULL;
    char *k2, *body;
    int32_t i;
    if (r->status != 200 || !r->body || r->length > kBytes / 2 || !United_JsonOk(r->body, r->length))
        return;
    k2 = strdup(key);
    body = (char *)malloc((size_t)r->length + 1);
    if (!k2 || !body) {
        free(k2);
        free(body);
        return;
    }
    memcpy(body, r->body, r->length);
    body[r->length] = 0;
    SDL_AtomicLock(&s_lock);
    for (i = 0; i < kKept; i++)
        if (s_kept[i].key && strcmp(s_kept[i].key, key) == 0)
            drop(&s_kept[i]);
    /* a free place -- or the oldest one's, and the oldest go until this one fits */
    for (;;) {
        Kept *oldest = NULL;
        to = NULL;
        for (i = 0; i < kKept; i++) {
            if (!s_kept[i].key)
                to = &s_kept[i];
            else if (!oldest || (int32_t)(s_kept[i].at - oldest->at) < 0)
                oldest = &s_kept[i];
        }
        if ((to && s_bytes + r->length <= kBytes) || !oldest)
            break;
        drop(oldest);
    }
    if (to) {
        to->key = k2;
        to->body = body;
        to->length = r->length;
        to->at = SDL_GetTicks();
        s_bytes += r->length;
    }
    SDL_AtomicUnlock(&s_lock);
    if (!to) {
        free(k2);
        free(body);
    }
}

int32_t UnitedStore_Request(const char *url, const char *form, uint32_t maxAgeMs, HttpsReply *out)
{
    char *key = key_of(url, form);
    const int32_t forgets = SDL_AtomicGet(&s_forgets);
    memset(out, 0, sizeof *out);
    if (key && take(key, maxAgeMs, out)) {
        free(key);
        return 1;
    }
    (void)Https_Request(url, form, out);
    if (key && forgets == SDL_AtomicGet(&s_forgets))
        keep(key, out);
    free(key);
    return 0;
}

void UnitedStore_OpenMatchesForm(const char *apiKey, char *out, uint32_t cap)
{
    char key[160];
    uint32_t n = 0;
    for (; *apiKey && n + 2 < sizeof key; apiKey++) {
        if (*apiKey == '"' || *apiKey == '\\')
            key[n++] = '\\';
        if ((unsigned char)*apiKey >= 0x20)
            key[n++] = *apiKey;
    }
    key[n] = 0;
    snprintf(out, cap, "{\"api_key\":\"%s\",\"include\":\"tournaments\",\"fields\":\"match_id,leg_id,duel_ranking_id,"
             "tournaments_id,rounds_id,groups_id,context_name,home_username,away_username,own_side,"
             "opponent_username,homegoals,awaygoals,reports,tiebreak\"}", key);
}

/* ---- the menus' requests ---- */

typedef struct { uint32_t ticket; char *key; HttpsReply here; int32_t on, isHere, forgets; } Waiting;
static Waiting  s_waiting[kWaiting];
static uint32_t s_hereSeq;

int32_t UnitedStore_StartAsync(const char *url, const char *form, uint32_t maxAgeMs, uint32_t *ticket)
{
    char *key = key_of(url, form);
    Waiting *w = NULL;
    int32_t i, rc;
    for (i = 0; i < kWaiting && !w; i++)
        if (!s_waiting[i].on)
            w = &s_waiting[i];
    if (w && key && take(key, maxAgeMs, &w->here)) {
        free(key);
        w->key = NULL;
        w->ticket = *ticket = 0x80000000u | ++s_hereSeq;    /* (not a ticket of Https_StartAsync's) */
        w->on = w->isHere = 1;
        return 0;
    }
    rc = Https_StartAsync(url, form, ticket);
    if (rc == 0 && w && key) {
        w->key = key;
        w->ticket = *ticket;
        w->on = 1;
        w->isHere = 0;
        w->forgets = SDL_AtomicGet(&s_forgets);
    } else {
        free(key);                      /* (not started, or nowhere to note it: it is not kept) */
    }
    return rc;
}

int32_t UnitedStore_TakeAsync(uint32_t ticket, HttpsReply *out)
{
    Waiting *w = NULL;
    int32_t i;
    for (i = 0; i < kWaiting && !w; i++)
        if (s_waiting[i].on && s_waiting[i].ticket == ticket)
            w = &s_waiting[i];
    if (w && w->isHere) {
        *out = w->here;
        memset(w, 0, sizeof *w);
        return 1;
    }
    if (ticket & 0x80000000u)
        return 0;                       /* (taken already) */
    if (!Https_TakeAsync(ticket, out))
        return 0;
    if (w) {
        if (w->forgets == SDL_AtomicGet(&s_forgets))    /* (asked before a change: taken, not kept) */
            keep(w->key, out);
        free(w->key);
        memset(w, 0, sizeof *w);
    }
    return 1;
}

void UnitedStore_Forget(void)
{
    int32_t i;
    SDL_AtomicLock(&s_lock);
    for (i = 0; i < kKept; i++)
        drop(&s_kept[i]);
    SDL_AtomicUnlock(&s_lock);
    SDL_AtomicAdd(&s_forgets, 1);
    UnitedMatchInfo_Forget();
}

#else

int32_t UnitedStore_Request(const char *url, const char *form, uint32_t maxAgeMs, HttpsReply *out)
{
    (void)url; (void)form; (void)maxAgeMs;
    memset(out, 0, sizeof *out);
    return 0;
}
int32_t UnitedStore_StartAsync(const char *url, const char *form, uint32_t maxAgeMs, uint32_t *ticket)
{
    (void)url; (void)form; (void)maxAgeMs; (void)ticket;
    return -1;
}
int32_t UnitedStore_TakeAsync(uint32_t ticket, HttpsReply *out) { (void)ticket; (void)out; return 0; }
void    UnitedStore_Forget(void) {}
void    UnitedStore_OpenMatchesForm(const char *apiKey, char *out, uint32_t cap) { (void)apiKey; if (cap) out[0] = 0; }

#endif
#endif
