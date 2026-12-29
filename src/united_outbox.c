/*
 * united_outbox.c -- online results kept in a file until the site has them (include/united_outbox.h).
 *
 * <user folder>/online_results.txt, a line each, fields parted by tabs:
 *   <unix time> <kind> <leg> <session> <ranking> <90' own> <other> <extra time own> <other>
 *   <penalties own> <other> <opponent> <player>
 * No password and no key: a result is sent with the key of the log-in there is then, and only for
 * the player who played it. The file is read again before each change, so two games sharing a
 * folder do not lose each other's lines.
 *
 * Sent on a thread of its own with the blocking request, not the menus' one slot
 * (Https_StartAsync). Sending twice is harmless: the site answers already_recorded, or the
 * second report replaces the player's first.
 *
 * A ranked match whose leg the site had not made: the host's is made here with create (it gives
 * an open session back and a leg nobody has reported on). The joiner's is the open leg against
 * that player on which the other one has reported the same score, seen from their side.
 */
#include "project_identity.h"

#if PROJECT_ACCOUNTS && defined(SWOS_SDL_BUILD) && defined(SWOS_HTTPS) && defined(SWOS_NETPLAY)

#include "united_outbox.h"
#include "united_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <SDL.h>

#include "https_client.h"
#include "menu_worker.h"
#include "netplay_lobby.h"
#include "swos_io.h"
#include "united_api.h"

enum { OB_MAX = 64, OB_DAYS = 14, OB_FIRST_MS = 3000, OB_WAIT_MS = 60000, OB_WAIT_MAX_MS = 1800000 };

typedef struct {
    OutboxResult r;
    long long    when;
    char         user[40];
    /* (not in the file) */
    int32_t      held;                  /* the lobby is sending it */
    uint32_t     due, wait;             /* when it is sent (again): 0 at once */
} Entry;

static Entry        s_entries[OB_MAX];
static int32_t      s_count, s_loaded;
static OutboxResult s_played[OB_MAX];   /* this run's results with a leg */
static int32_t      s_playedCount;

static struct {
    SDL_Thread  *thread;
    SDL_atomic_t done;
    int32_t      closing;               /* a session's close, not a result */
    Entry        e;
    char         key[96];
    int32_t      http;                  /* the last reply's HTTP status */
    char         status[40];            /* and the site's word */
} s_job;

static void path_of(char *path, uint32_t cap, const char *ext)
{
    snprintf(path, cap, "%s/online_results.%s", swos_user_dir(), ext);
}

static int32_t same_entry(const Entry *a, const Entry *b)
{
    return SDL_strcasecmp(a->user, b->user) == 0 && a->r.legId == b->r.legId && a->r.kind == b->r.kind &&
           (a->r.legId || (a->when == b->when && SDL_strcasecmp(a->r.opponent, b->r.opponent) == 0));
}

static int32_t mine(const Entry *e)
{
    return SDL_strcasecmp(e->user, United_UserName()) == 0;
}

/* The file into s_entries, what the lobby holds still held. */
static void load(void)
{
    static Entry old[OB_MAX];
    const int32_t oldCount = s_count;
    const long long now = (long long)time(NULL);
    char path[1024], line[256];
    FILE *f;
    int32_t i;
    memcpy(old, s_entries, sizeof old);
    s_count = 0;
    s_loaded = 1;
    path_of(path, sizeof path, "txt");
    f = fopen(path, "r");
    if (!f) {                           /* (stopped between taking the old one away and the rename) */
        path_of(path, sizeof path, "tmp");
        f = fopen(path, "r");
    }
    if (!f)
        return;
    while (s_count < OB_MAX && fgets(line, sizeof line, f)) {
        Entry e;
        unsigned leg = 0, session = 0;
        int kind = 0, ranking = 0, g[6];
        memset(&e, 0, sizeof e);
        if (sscanf(line, "%lld\t%d\t%u\t%u\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%39[^\t]\t%39[^\t\r\n]", &e.when, &kind, &leg,
                   &session, &ranking, &g[0], &g[1], &g[2], &g[3], &g[4], &g[5], e.r.opponent, e.user) != 13 ||
            kind < OUTBOX_LEG || kind > OUTBOX_TO_FIND || (kind == OUTBOX_LEG) != (leg != 0))
            continue;
        if (now - e.when > (long long)OB_DAYS * 86400) {
            fprintf(stderr, "[outbox] leg %u: older than %d days, given up\n", leg, (int)OB_DAYS);
            continue;
        }
        e.r.kind = kind;
        e.r.legId = leg;
        e.r.session = session;
        e.r.rankingId = ranking;
        for (i = 0; i < 3; i++) {
            e.r.mine[i] = g[i * 2];
            e.r.theirs[i] = g[i * 2 + 1];
        }
        for (i = 0; i < oldCount; i++)
            if (same_entry(&old[i], &e)) {
                e.held = old[i].held;
                e.due = old[i].due;
                e.wait = old[i].wait;
            }
        s_entries[s_count++] = e;
    }
    fclose(f);
}

static void save(void)
{
    char path[1024], tmp[1024];
    FILE *f;
    int32_t i, ok;
    path_of(path, sizeof path, "txt");
    path_of(tmp, sizeof tmp, "tmp");
    if (!s_count) {
        remove(tmp);
        remove(path);
        return;
    }
    f = fopen(tmp, "w");
    if (!f) {
        fprintf(stderr, "[outbox] cannot write %s\n", tmp);
        return;
    }
    for (i = 0; i < s_count; i++) {
        const Entry *e = &s_entries[i];
        fprintf(f, "%lld\t%d\t%u\t%u\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%s\t%s\n", e->when, (int)e->r.kind,
                (unsigned)e->r.legId, (unsigned)e->r.session, (int)e->r.rankingId, (int)e->r.mine[0],
                (int)e->r.theirs[0], (int)e->r.mine[1], (int)e->r.theirs[1], (int)e->r.mine[2], (int)e->r.theirs[2],
                e->r.opponent[0] ? e->r.opponent : "-", e->user);
    }
    ok = fflush(f) == 0;
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        fprintf(stderr, "[outbox] %s: not written\n", tmp);
        return;                         /* (the old file stays) */
    }
    remove(path);                       /* (Windows renames onto no existing file) */
    if (rename(tmp, path) != 0)
        fprintf(stderr, "[outbox] cannot rename %s\n", tmp);
}

static void take_out(int32_t i)
{
    memmove(&s_entries[i], &s_entries[i + 1], (size_t)(s_count - i - 1) * sizeof s_entries[0]);
    s_count--;
}

static void let_go(Entry *e)
{
    if (!e->held)
        return;
    e->held = 0;
    e->wait = 0;
    e->due = (SDL_GetTicks() + OB_FIRST_MS) | 1;
    fprintf(stderr, "[outbox] leg %u: not confirmed, kept to be sent again\n", (unsigned)e->r.legId);
}

static void add_played(const OutboxResult *r)
{
    int32_t i;
    if (!r->legId)
        return;
    for (i = 0; i < s_playedCount && s_played[i].legId != r->legId; i++)
        ;
    if (i == OB_MAX) {
        memmove(&s_played[0], &s_played[1], (OB_MAX - 1) * sizeof s_played[0]);
        i = OB_MAX - 1;
    } else if (i == s_playedCount) {
        s_playedCount++;
    }
    s_played[i] = *r;
}

void Outbox_Add(const OutboxResult *r)
{
    Entry e;
    int32_t i;
    if (!United_UserName()[0])
        return;
    add_played(r);
    load();
    memset(&e, 0, sizeof e);
    e.r = *r;
    e.when = (long long)time(NULL);
    e.held = 1;
    snprintf(e.user, sizeof e.user, "%s", United_UserName());
    for (i = 0; i < s_count && !same_entry(&s_entries[i], &e); i++)
        if (!r->legId && !s_entries[i].r.legId && mine(&s_entries[i]))
            let_go(&s_entries[i]);      /* (the lobby has one match without a leg at a time) */
    if (i == OB_MAX) {                  /* (the oldest makes room) */
        take_out(0);
        i--;
    }
    if (i == s_count)
        s_count++;
    s_entries[i] = e;
    save();
}

void Outbox_Remove(uint32_t legId)
{
    int32_t i;
    load();
    for (i = 0; i < s_count; i++)
        if (s_entries[i].r.legId == legId && mine(&s_entries[i]) && (legId || s_entries[i].held)) {
            take_out(i);
            save();
            return;
        }
}

void Outbox_Release(uint32_t legId)
{
    int32_t i;
    for (i = 0; i < s_count; i++)
        if (s_entries[i].r.legId == legId)
            let_go(&s_entries[i]);
}

void Outbox_ReleaseAll(void)
{
    int32_t i;
    for (i = 0; i < s_count; i++)
        let_go(&s_entries[i]);
}

int32_t Outbox_Has(uint32_t legId)
{
    int32_t i;
    if (!s_loaded)
        load();
    for (i = 0; i < s_count; i++)
        if (legId && s_entries[i].r.legId == legId && mine(&s_entries[i]))
            return 1;
    return 0;
}

int32_t Outbox_HasSession(uint32_t session)
{
    int32_t i;
    if (!s_loaded)
        load();
    for (i = 0; i < s_count; i++)
        if (session && s_entries[i].r.session == session && mine(&s_entries[i]))
            return 1;
    return 0;
}

int32_t Outbox_Played(uint32_t legId, OutboxResult *r)
{
    int32_t i;
    for (i = 0; legId && i < s_playedCount; i++)
        if (s_played[i].legId == legId) {
            *r = s_played[i];
            return 1;
        }
    if (!Outbox_Has(legId))
        return 0;
    for (i = 0; s_entries[i].r.legId != legId || !mine(&s_entries[i]); i++)
        ;
    *r = s_entries[i].r;
    return 1;
}

/* A JSON string's contents, as united_matches.c escapes them. */
void Outbox_JsonEscape(const char *in, char *out, uint32_t cap)
{
    uint32_t n = 0;
    for (; *in && n + 2 < cap; in++) {
        if ((uint8_t)*in < 0x20)
            continue;
        if (*in == '"' || *in == '\\')
            out[n++] = '\\';
        out[n++] = *in;
    }
    out[n] = 0;
}

/* This player's goals and the other's; extra time and penalties only when there were any, by the
 * same rule on both machines (an omitted field and a 0 differ there). */
static void report_form(const OutboxResult *r, const char *key, char *form, uint32_t cap)
{
    int32_t n = snprintf(form, cap, "{\"api_key\":\"%s\",\"leg_id\":%u,\"score_own\":%d,\"score_opponent\":%d", key,
                         (unsigned)r->legId, (int)r->mine[0], (int)r->theirs[0]);
    if (r->mine[1] || r->theirs[1] || r->mine[2] || r->theirs[2])
        n += snprintf(form + n, cap - (uint32_t)n, ",\"extra_time_own\":%d,\"extra_time_opponent\":%d",
                      (int)r->mine[1], (int)r->theirs[1]);
    if (r->mine[2] || r->theirs[2])
        n += snprintf(form + n, cap - (uint32_t)n, ",\"penalties_own\":%d,\"penalties_opponent\":%d",
                      (int)r->mine[2], (int)r->theirs[2]);
    snprintf(form + n, cap - (uint32_t)n, "}");
}

void Outbox_Form(const OutboxResult *r, char *form, uint32_t cap)
{
    char key[96];
    Outbox_JsonEscape(United_ApiKey(), key, sizeof key);
    report_form(r, key, form, cap);
}

/* ---- the sending thread: it works on s_job alone ---- */

/* A request and the site's "status" word (s_job.http, s_job.status). SWOS_UNITED_DRY_RUN: nothing
 * goes to the site; the reply is SWOS_UNITED_DRY_OUTBOX's ("" no answer), or a good one. */
static void request(const char *path, const char *form, HttpsReply *reply)
{
    char url[384];
    memset(reply, 0, sizeof *reply);
    United_NewApiUrlTo(url, sizeof url, path, NULL);
    if (getenv("SWOS_UNITED_DRY_RUN")) {
        const char *say = getenv("SWOS_UNITED_DRY_OUTBOX"), *body = strchr(form, ',');
        fprintf(stderr, "[outbox] dry run: %s {%s\n", path, body ? body + 1 : "}");
        if (!say)
            say = strstr(path, "create") ? "{\"status\":\"ok\",\"match_id\":900001,\"open_leg_ids\":[900002]}"
                                         : "{\"status\":\"applied\"}";
        if (say[0]) {
            reply->status = 200;
            reply->body = strdup(say);
            reply->length = (uint32_t)strlen(say);
        }
    } else {
        (void)Https_Request(url, form, reply);
    }
    s_job.http = reply->status;
    s_job.status[0] = 0;
    if (reply->status == 200)           /* (this account's open matches are others now) */
        UnitedStore_Forget();
    if (reply->body) {
        const UnitedJson all = { reply->body, (int32_t)reply->length };
        United_JsonText(all, "$.status", s_job.status, sizeof s_job.status);
    }
}

/* The joiner's leg in an open-matches reply: against that player in that ranking, no report of
 * this player's on it and one of the other's with the same goals. */
static int32_t find_leg(UnitedJson all, OutboxResult *r)
{
    UnitedJson list, m, reports, rep;
    int32_t pos = 0;
    uint32_t best = 0, session = 0;
    if (!United_JsonFind(all, "$.ooo_matches", &list))
        return 0;
    while (United_JsonNext(list, &pos, NULL, &m)) {
        const uint32_t leg = (uint32_t)United_JsonInt(m, "$.leg_id");
        char text[40], side[8];
        int32_t p = 0, home, fits = 0, own = 0;
        United_JsonText(m, "$.opponent_username", text, sizeof text);
        if (!leg || (best && leg > best) || SDL_strcasecmp(text, r->opponent) != 0 ||
            United_JsonInt(m, "$.duel_ranking_id") != r->rankingId || !United_JsonFind(m, "$.reports", &reports))
            continue;
        United_JsonText(m, "$.own_side", text, sizeof text);
        home = strcmp(text, "home") == 0;
        while (United_JsonNext(reports, &p, NULL, &rep)) {
            static const char *const kGoals[3][2] = { { "$.homegoals", "$.awaygoals" }, { "$.extra_home", "$.extra_away" },
                                                      { "$.penalty_home", "$.penalty_away" } };
            int32_t k, same = 1;
            United_JsonText(rep, "$.reported_side", side, sizeof side);
            if (strcmp(side, text) == 0) {
                own = 1;
                continue;
            }
            for (k = 0; k < 3; k++)
                same &= United_JsonInt(rep, kGoals[k][!home]) == r->mine[k] &&
                        United_JsonInt(rep, kGoals[k][home]) == r->theirs[k];
            fits |= same;
        }
        if (fits && !own) {
            best = leg;
            session = (uint32_t)United_JsonInt(m, "$.match_id");
        }
    }
    if (!best)
        return 0;
    r->legId = best;
    r->session = session;
    r->kind = OUTBOX_LEG;
    return 1;
}

static int worker(void *unused)
{
    OutboxResult *r = &s_job.e.r;
    HttpsReply reply;
    char form[512], opp[96];
    (void)unused;
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
    if (s_job.closing) {
        snprintf(form, sizeof form, "{\"api_key\":\"%s\",\"match_id\":%u}", s_job.key, (unsigned)r->session);
        request("swos-matches/close", form, &reply);
        Https_Free(&reply);
    } else {
        if (r->kind == OUTBOX_TO_MAKE) {
            Outbox_JsonEscape(r->opponent, opp, sizeof opp);
            snprintf(form, sizeof form, "{\"api_key\":\"%s\",\"ranking_id\":%d,\"opponent_username\":\"%s\",\"leg_count\":1}",
                     s_job.key, (int)r->rankingId, opp);
            request("swos-matches/create", form, &reply);
            if (reply.body) {
                const UnitedJson all = { reply.body, (int32_t)reply.length };
                UnitedJson legs, first;
                int32_t pos = 0;
                if (United_JsonFind(all, "$.open_leg_ids", &legs) && United_JsonNext(legs, &pos, NULL, &first) &&
                    (r->legId = (uint32_t)atol(first.p)) != 0) {
                    r->session = (uint32_t)United_JsonInt(all, "$.match_id");
                    r->kind = OUTBOX_LEG;
                }
            }
            Https_Free(&reply);
        } else if (r->kind == OUTBOX_TO_FIND) {
            snprintf(form, sizeof form, "{\"api_key\":\"%s\"}", s_job.key);
            request("open-matches", form, &reply);
            if (reply.body) {
                const UnitedJson all = { reply.body, (int32_t)reply.length };
                find_leg(all, r);
            }
            Https_Free(&reply);
        }
        if (r->kind == OUTBOX_LEG) {
            report_form(r, s_job.key, form, sizeof form);
            request("swos-matches/report", form, &reply);
            Https_Free(&reply);
        }
    }
    SDL_AtomicSet(&s_job.done, 1);
    return 0;
}

static void start(void)
{
    Outbox_JsonEscape(United_ApiKey(), s_job.key, sizeof s_job.key);
    s_job.http = 0;
    s_job.status[0] = 0;
    SDL_AtomicSet(&s_job.done, 0);
    s_job.thread = MenuWorker_Start(worker, "outbox", NULL);
}

static void finished(const Entry *was)
{
    const OutboxResult *r = &s_job.e.r;
    const LobbyRules *rules = NetplayLobby_Rules();
    /* An answer for good: the site's word, unless it is to log in again or to wait, or the open
     * matches do not have the joiner's leg (yet). */
    const int32_t final = s_job.status[0] && s_job.http < 500 && s_job.http != 401 && s_job.http != 408 &&
                          s_job.http != 429 && r->kind != OUTBOX_TO_FIND;
    int32_t i;
    fprintf(stderr, "[outbox] leg %u: %d %s%s\n", (unsigned)r->legId, (int)s_job.http, s_job.status,
            final ? "" : ", again later");
    load();
    for (i = 0; i < s_count && !same_entry(&s_entries[i], was); i++)
        ;
    if (i == s_count)
        return;
    if (final) {
        take_out(i);
        save();
        add_played(r);
        if (NetplayLobby_State() == LOBBY_OPEN)
            NetplayLobby_ChatNotice(s_job.status[0] == 'a' ? "AN EARLIER MATCH SCORE IS CONFIRMED" :
                                    s_job.status[0] == 'w' ? "AN EARLIER MATCH SCORE IS SENT" :
                                                             "AN EARLIER MATCH SCORE WAS NOT TAKEN");
        /* A ranked session is closed -- its Elo counted -- by the player whose report applied its
         * leg (or may have: already_recorded), as the lobby does on leaving; not while another of
         * its results waits here, nor the one the lobby plays in. Closing twice is harmless. */
        if (s_job.status[0] == 'a' && r->session && !Outbox_HasSession(r->session) &&
            !(NetplayLobby_State() != LOBBY_CLOSED && rules->matchId == r->session)) {
            s_job.closing = 1;
            start();
        }
        return;
    }
    if (r->kind != was->r.kind) {       /* (its leg is known now) */
        s_entries[i].r = *r;
        save();
    }
    s_entries[i].wait = !s_entries[i].wait ? OB_WAIT_MS : s_entries[i].wait * 2;
    if (s_entries[i].wait > OB_WAIT_MAX_MS)
        s_entries[i].wait = OB_WAIT_MAX_MS;
    s_entries[i].due = (SDL_GetTicks() + s_entries[i].wait) | 1;
}

/* Every menu frame (menu_system.c). */
void Outbox_MenuFrame(void);
void Outbox_MenuFrame(void)
{
    static Entry was;
    static int32_t loggedIn;
    const uint32_t now = SDL_GetTicks();
    int32_t i, pick = -1;
    if (s_job.thread) {
        if (!SDL_AtomicGet(&s_job.done))
            return;
        MenuWorker_Wait(s_job.thread);
        s_job.thread = NULL;
        if (!s_job.closing)
            finished(&was);
        return;
    }
    if (!s_loaded)
        load();
    if (!United_UserName()[0] || !United_ApiKey()[0]) {
        loggedIn = 0;
        return;
    }
    if (!loggedIn) {                    /* (a log-in: at once, with its key) */
        loggedIn = 1;
        for (i = 0; i < s_count; i++)
            s_entries[i].due = s_entries[i].wait = 0;
    }
    for (i = 0; i < s_count; i++) {
        const Entry *e = &s_entries[i];
        if (e->held || !mine(e) || (e->due && (int32_t)(now - e->due) < 0))
            continue;
        if (e->r.legId) {
            pick = i;
            break;
        }
        /* a leg is made or looked for outside a lobby (which makes legs of its own), and after
         * the results that have theirs: create gives a leg nobody has reported on */
        if (pick < 0 && (NetplayLobby_State() == LOBBY_CLOSED || NetplayLobby_State() == LOBBY_FAILED))
            pick = i;
    }
    if (pick < 0)
        return;
    if (!s_entries[pick].r.legId)
        for (i = 0; i < s_count; i++)
            if (s_entries[i].r.legId && mine(&s_entries[i]))
                return;
    was = s_job.e = s_entries[pick];
    s_job.closing = 0;
    start();
    if (!s_job.thread)
        s_entries[pick].due = (now + OB_WAIT_MS) | 1;
}

#elif defined(SWOS_SDL_BUILD)

void Outbox_MenuFrame(void);
void Outbox_MenuFrame(void) {}

#endif
