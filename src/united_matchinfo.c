/*
 * united_matchinfo.c -- MATCH INFO: a click on a player's name (the online list, the lobby,
 * RANKINGS). SWOS 2020's menus and its getPlayerAndMatchInfo (src/mpgame.cpp): matchInfoMenu --
 * here the player's screen at once (id, country, online rankings with their SRN and stars: SWOS
 * 2020's playerInfoMenu, behind a PLAYER button there) with LEAGUE / TOURNAMENT and INVITE
 * under it -- and tournaInfoMenu (open league and cup
 * matches, shown by src/united_matches.c, which picks from the same menu).
 *
 * swos.swosunited.com: the id from api/rankings/users (its profile_user_id), api/user-details for
 * the rankings and the tournaments running, api/tournament's matches for each one's open legs.
 * Open ranked matches only exist in api/open-matches, which takes the player's own key, so
 * another player's are not known.
 *
 * SWOS 2020 stops the game while it asks. Here the asking runs on a thread of its own, so the
 * matchmaker and the lobby's link stay alive: MATCH INFO opens at once, says LOADING, and its
 * buttons turn green when the answer is in. A second request makes the first's answer stale
 * (s_gen): it is thrown away when it comes, and what it had still to ask is not asked.
 *
 * How many requests a click costs (each about 0.3 s at the site, whatever its size): the three
 * rankings are searched for the id at once, not one after the other; the tournaments' matches are
 * asked at once; a name's id is kept for the run (it never changes), and a player's whole answer
 * for five minutes, so a second click on the same name asks nothing. A result of this account
 * reported or a match made (UnitedMatchInfo_Forget) lets the kept answers go.
 */
#include "online_account.h"
#include "project_identity.h"

#if PROJECT_ACCOUNTS && defined(SWOS_SDL_BUILD) && defined(SWOS_HTTPS) && defined(SWOS_NETPLAY)
#include "united_api.h"
#include "united_store.h"
#include "united_ui.h"            /* OpenLeg, the screens */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "https_client.h"
#include "menu_worker.h"
#include "menu_load_json.h"
#include "menu_system.h"
#include "mm_client.h"
#include "online_menus.h"
#include "swos2020_menus.h"
#include "text_render.h"

enum { MI_RANKS = 3, MI_LEGS = 1024, MI_TOURNAS = 32 };   /* (MI_LEGS, MI_TOURNAS: as united_matches.c's MAX_LEGS) */
enum { kGreen = 14, kGray = 7 };

typedef struct {
    int32_t ok, uid;
    char    country[32];                /* (the site's flag_code: their first nationality) */
    int32_t split;                      /* the site gives nationalities and residence apart */
    char    nation[2][12], residence[12];
    int32_t rankCount;
    struct { char label[8]; int32_t srn, games, away; } rank[MI_RANKS];   /* (games: -1 not told; away: inactive there) */
    OpenLeg legs[MI_LEGS];
    int32_t legCount;
} Info;

typedef struct {
    uint32_t gen;
    int32_t  own, ownId;
    char     name[40], esc[96], key[96];
} Request;

static SDL_mutex *s_lock;
static uint32_t   s_gen;

/* What is kept (under s_lock): a name's account id for the run, a player's answer for kKeepMs. */
enum { kIds = 64, kKeptInfos = 6, kKeepMs = 5 * 60 * 1000 };
static struct { char name[40]; int32_t uid; } s_ids[kIds];
static int32_t s_idNext;
static struct { char name[40]; uint32_t at; Info *info; } s_keptInfo[kKeptInfos];

static int32_t kept_id(const char *name)
{
    int32_t i, uid = 0;
    SDL_LockMutex(s_lock);
    for (i = 0; i < kIds && !uid; i++)
        if (s_ids[i].uid && SDL_strcasecmp(s_ids[i].name, name) == 0)
            uid = s_ids[i].uid;
    SDL_UnlockMutex(s_lock);
    return uid;
}

static void keep_id(const char *name, int32_t uid)
{
    SDL_LockMutex(s_lock);
    snprintf(s_ids[s_idNext].name, sizeof s_ids[0].name, "%s", name);
    s_ids[s_idNext].uid = uid;
    s_idNext = (s_idNext + 1) % kIds;
    SDL_UnlockMutex(s_lock);
}

/* A copy of the answer kept for `name`, if it is not too old (the caller's to free); 0 none. */
static Info *kept_info(const char *name)
{
    Info *copy = NULL;
    int32_t i;
    for (i = 0; i < kKeptInfos; i++)
        if (s_keptInfo[i].info && SDL_strcasecmp(s_keptInfo[i].name, name) == 0 &&
            SDL_GetTicks() - s_keptInfo[i].at <= kKeepMs) {
            copy = (Info *)malloc(sizeof *copy);
            if (copy)
                memcpy(copy, s_keptInfo[i].info, sizeof *copy);
            break;
        }
    return copy;
}

/* (under s_lock) */
static void keep_info(const char *name, const Info *in)
{
    int32_t i, at = 0;
    Info *copy = (Info *)malloc(sizeof *copy);
    if (!copy)
        return;
    memcpy(copy, in, sizeof *copy);
    for (i = 0; i < kKeptInfos; i++) {
        if (s_keptInfo[i].info && SDL_strcasecmp(s_keptInfo[i].name, name) == 0) { at = i; break; }
        if (!s_keptInfo[i].info) { at = i; continue; }
        if (s_keptInfo[at].info && s_keptInfo[i].at < s_keptInfo[at].at)
            at = i;
    }
    free(s_keptInfo[at].info);
    s_keptInfo[at].info = copy;
    s_keptInfo[at].at = SDL_GetTicks();
    snprintf(s_keptInfo[at].name, sizeof s_keptInfo[0].name, "%s", name);
}

void UnitedMatchInfo_Forget(void)
{
    int32_t i;
    if (!s_lock)
        return;
    SDL_LockMutex(s_lock);
    for (i = 0; i < kKeptInfos; i++) {
        free(s_keptInfo[i].info);
        s_keptInfo[i].info = NULL;
    }
    SDL_UnlockMutex(s_lock);
}

/* Has another player been asked for since this request was made? */
static int32_t overtaken(const Request *q)
{
    int32_t yes;
    SDL_LockMutex(s_lock);
    yes = q->gen != s_gen;
    SDL_UnlockMutex(s_lock);
    return yes;
}
static int32_t    s_state;              /* 0 asking, 1 s_info is in, -1 failed */
static Info      *s_info;
static char       s_name[40];           /* the player, in capitals */

/* ---- the answer ---- */

/* The rankings played online: the only ones SWOS 2020 shows. */
static const char *online_label(const char *ranking)
{
    if (strcmp(ranking, "AMIGA SWOS WORLD ONLINE") == 0)
        return "AMIGA";
    if (strcmp(ranking, "PC SWOS WORLD ONLINE") == 0)
        return "DOS";
    if (strcmp(ranking, "XBOX SWOS WORLD ONLINE") == 0)
        return "XBLA";
    return NULL;
}

static void add_rank(Info *in, const char *ranking, int32_t srn, int32_t games, int32_t away)
{
    const char *label = online_label(ranking);
    if (!label || in->rankCount == MI_RANKS)
        return;
    snprintf(in->rank[in->rankCount].label, sizeof in->rank[0].label, "%s", label);
    in->rank[in->rankCount].games = games;
    in->rank[in->rankCount].away = away;
    in->rank[in->rankCount++].srn = srn;
}

static void set_tourna(OpenLeg *l, const char *name)
{
    char copy[48], *hash;
    uint32_t i;
    snprintf(copy, sizeof copy, "%s", name);
    if ((hash = strstr(copy, " (#")) != NULL)
        *hash = 0;
    for (i = 0; copy[i] && i < sizeof l->tournament - 1; i++)
        l->tournament[i] = (char)(copy[i] >= 'a' && copy[i] <= 'z' ? copy[i] - 'a' + 'A' : copy[i]);
    l->tournament[i] = 0;
}

static int32_t fetch(const char *url, const char *form, HttpsReply *r)
{
    memset(r, 0, sizeof *r);
    if (Https_Request(url, form, r) == 0 && r->status == 200 && r->body)
        return 1;
    Https_Free(r);
    return 0;
}

/* The account id of a name: it is in the rankings the player is in. All three asked at once. */
static int32_t new_site_id(const Request *q)
{
    static const int32_t ids[3] = { 5, 13, 8 };
    char url[3][512], name[100];
    const char *urls[3];
    HttpsReply r[3];
    int32_t i, found = 0;
    if (q->own)
        return q->ownId;
    if ((found = kept_id(q->name)) != 0)
        return found;
    /* (their entry alone and the two values read: a site without names= / fields= sends the
     * whole ranking, searched below as before) */
    Https_Escape(q->name, name, sizeof name);
    for (i = 0; i < 3; i++) {
        char query[192];
        snprintf(query, sizeof query, "ranking_id=%d&names=%s&fields=name,profile_user_id", (int)ids[i], name);
        United_NewApiUrlTo(url[i], sizeof url[i], "rankings/users", query);
        urls[i] = url[i];
    }
    Https_RequestMany(urls, 3, r);
    for (i = 0; i < 3; i++) {
        if (!found && r[i].status == 200 && r[i].body) {
            UnitedJson all = { r[i].body, (int32_t)r[i].length }, users, u;
            int32_t pos = 0;
            if (United_JsonFind(all, "$.users", &users))
                while (!found && United_JsonNext(users, &pos, NULL, &u)) {
                    char entry[40];
                    United_JsonText(u, "$.name", entry, sizeof entry);
                    if (SDL_strcasecmp(entry, q->name) == 0)
                        found = United_JsonInt(u, "$.profile_user_id");
                }
        }
        Https_Free(&r[i]);
    }
    if (found)
        keep_id(q->name, found);
    return found;
}

/* A tournament's unplayed matches of the player, out of the site's answer. */
static void new_tournament(Info *in, const Request *q, const HttpsReply *r, const char *name, int32_t rankingId)
{
    UnitedJson all = { r->body, (int32_t)r->length }, list, m;
    int32_t pos = 0;
    if (r->status != 200 || !r->body)
        return;
    if (United_JsonFind(all, "$.matches", &list))
        while (in->legCount < MI_LEGS && United_JsonNext(list, &pos, NULL, &m)) {
            char home[24], away[24], played[8];
            OpenLeg *l;
            United_JsonText(m, "$.home_name", home, sizeof home);
            United_JsonText(m, "$.away_name", away, sizeof away);
            United_JsonText(m, "$.is_played", played, sizeof played);
            if (strcmp(played, "true") == 0 || strcmp(played, "1") == 0 ||
                (SDL_strcasecmp(home, q->name) != 0 && SDL_strcasecmp(away, q->name) != 0))
                continue;
            l = &in->legs[in->legCount++];
            l->matchId = (uint32_t)United_JsonInt(m, "$.match_id");
            l->legId = (uint32_t)United_JsonInt(m, "$.leg_id");
            l->rankingId = rankingId;
            snprintf(l->home, sizeof l->home, "%s", home);
            snprintf(l->away, sizeof l->away, "%s", away);
            set_tourna(l, name);
        }
}

static void load_new(Info *in, const Request *q)
{
    /* One request for all of it: the account by its name (name=) and its open league and cup
     * matches of every tournament (open_matches). A site that knows neither answers a name with
     * 400 -- then the id is looked up in the rankings, as before, for the rest of the run -- and
     * leaves the open matches out: then each tournament is asked for its own, as before.
     * (fields=: a ranking's name and rating, without its history of a hundred ratings; of an
     * open match what is read below.) */
    static const char kWhat[] = "include=rankings,tournaments,open_matches"
                                "&fields=ranking_name,rating,games,is_inactive,match_id,leg_id,tournaments_id,home_name,away_name";
    static SDL_atomic_t s_noNames;
    char url[512], query[320];
    HttpsReply r;
    int32_t haveOpen = 0;

    in->uid = q->own ? q->ownId : kept_id(q->name);
    if (in->uid <= 0 && SDL_AtomicGet(&s_noNames))
        in->uid = new_site_id(q);
    if (in->uid <= 0 && !SDL_AtomicGet(&s_noNames)) {
        char name[100];
        Https_Escape(q->name, name, sizeof name);
        snprintf(query, sizeof query, "name=%s&%s", name, kWhat);
        United_NewApiUrlTo(url, sizeof url, "user-details", query);
        memset(&r, 0, sizeof r);
        (void)Https_Request(url, NULL, &r);
        if (r.status != 200 || !r.body) {
            const int32_t status = (int32_t)r.status;
            Https_Free(&r);
            if (status != 400 && status != 404)
                return;                 /* (no answer to go by) */
            if (status == 400) {
                SDL_AtomicSet(&s_noNames, 1);
                fprintf(stderr, "[united] the site does not find a player by name: by the rankings, as before\n");
            }
            /* (404: no account of that name -- the rankings know a player by the name shown) */
            in->uid = new_site_id(q);
        }
    } else if (in->uid <= 0) {
        return;
    }
    if (overtaken(q))
        return;
    if (in->uid > 0) {
        snprintf(query, sizeof query, "user_id=%d&%s", (int)in->uid, kWhat);
        United_NewApiUrlTo(url, sizeof url, "user-details", query);
        if (!fetch(url, NULL, &r))
            return;
    } else if (!r.body) {
        return;                         /* (not in the rankings either) */
    }
    in->ok = 1;
    {
        UnitedJson all = { r.body, (int32_t)r.length }, list, e;
        int32_t pos = 0, n = 0;
        if (in->uid <= 0 && (in->uid = United_JsonInt(all, "$.user.id")) > 0)
            keep_id(q->name, in->uid);
        static const int32_t kUrl = 512;
        struct { int32_t id, ranking; char name[48]; } t[MI_TOURNAS];
        United_JsonText(all, "$.user.flag_code", in->country, sizeof in->country);
        if (United_JsonFind(all, "$.user.nationality_codes", &list)) {      /* (a site that has them) */
            in->split = 1;
            United_JsonText(all, "$.user.nationality_codes[0]", in->nation[0], sizeof in->nation[0]);
            United_JsonText(all, "$.user.nationality_codes[1]", in->nation[1], sizeof in->nation[1]);
            United_JsonText(all, "$.user.residence_code", in->residence, sizeof in->residence);
        }
        if (United_JsonFind(all, "$.rankings", &list))
            while (United_JsonNext(list, &pos, NULL, &e)) {
                char name[48];
                United_JsonText(e, "$.ranking_name", name, sizeof name);
                {
                    UnitedJson g;
                    char away[8];
                    United_JsonText(e, "$.is_inactive", away, sizeof away);   /* (true/false as written) */
                    add_rank(in, name, United_JsonInt(e, "$.rating"),
                             United_JsonFind(e, "$.games", &g) ? United_JsonInt(e, "$.games") : -1,
                             strcmp(away, "true") == 0 || strcmp(away, "1") == 0);
                }
            }
        pos = 0;
        if (United_JsonFind(all, "$.current_tournaments", &list))
            while (n < MI_TOURNAS && United_JsonNext(list, &pos, NULL, &e)) {
                char ranking[48];
                United_JsonText(e, "$.ranking_name", ranking, sizeof ranking);
                if (!online_label(ranking))
                    continue;
                t[n].id = United_JsonInt(e, "$.id");
                t[n].ranking = United_JsonInt(e, "$.ranking_id");
                United_JsonText(e, "$.name", t[n].name, sizeof t[n].name);
                n++;
            }
        /* the open matches of those tournaments, when the site sent them with it */
        pos = 0;
        if (United_JsonFind(all, "$.open_matches", &list)) {
            haveOpen = 1;
            while (in->legCount < MI_LEGS && United_JsonNext(list, &pos, NULL, &e)) {
                const int32_t tid = United_JsonInt(e, "$.tournaments_id");
                OpenLeg *l;
                int32_t k;
                for (k = 0; k < n && t[k].id != tid; k++)
                    ;
                if (k == n)
                    continue;           /* (not a running tournament of an online ranking) */
                l = &in->legs[in->legCount++];
                l->matchId = (uint32_t)United_JsonInt(e, "$.match_id");
                l->legId = (uint32_t)United_JsonInt(e, "$.leg_id");
                l->rankingId = t[k].ranking;
                United_JsonText(e, "$.home_name", l->home, sizeof l->home);
                United_JsonText(e, "$.away_name", l->away, sizeof l->away);
                set_tourna(l, t[k].name);
            }
        }
        Https_Free(&r);
        if (!haveOpen && n > 0 && !overtaken(q)) {
            /* Every tournament's matches at once. (Their unplayed matches and the values read:
             * without user_id= / played= / fields= the site sends every match of the tournament,
             * which new_tournament still sorts out by name.) */
            char *text = (char *)malloc((size_t)n * (size_t)kUrl);
            const char **urls = (const char **)malloc((size_t)n * sizeof *urls);
            HttpsReply *replies = (HttpsReply *)calloc((size_t)n, sizeof *replies);
            if (text && urls && replies) {
                for (pos = 0; pos < n; pos++) {
                    snprintf(query, sizeof query, "id=%d&include=matches&user_id=%d&played=0"
                             "&fields=match_id,leg_id,home_name,away_name,is_played", (int)t[pos].id, (int)in->uid);
                    United_NewApiUrlTo(text + pos * kUrl, (uint32_t)kUrl, "tournament", query);
                    urls[pos] = text + pos * kUrl;
                }
                Https_RequestMany(urls, n, replies);
                for (pos = 0; pos < n; pos++) {
                    new_tournament(in, q, &replies[pos], t[pos].name, t[pos].ranking);
                    Https_Free(&replies[pos]);
                }
            }
            free(text);
            free((void *)urls);
            free(replies);
        }
    }
}

static int worker(void *arg)
{
    Request *q = (Request *)arg;
    Info *in = (Info *)calloc(1, sizeof *in);
    const uint32_t began = SDL_GetTicks();

    if (in) {
        load_new(in, q);
    }
    SDL_LockMutex(s_lock);
    if (q->gen == s_gen) {
        if (in && in->ok)
            keep_info(q->name, in);
        s_info = in;
        s_state = in && in->ok ? 1 : -1;
        in = NULL;
        fprintf(stderr, "[united] match info for '%s' is in (%u ms)\n", q->name, (unsigned)(SDL_GetTicks() - began));
    }
    SDL_UnlockMutex(s_lock);
    free(in);
    free(q);
    return 0;
}

static void ask(const char *name)
{
    Request *q = (Request *)calloc(1, sizeof *q);
    SDL_Thread *t;
    char up[40];
    uint32_t i;

    if (!s_lock)
        s_lock = SDL_CreateMutex();
    for (i = 0; name[i] && i < sizeof up - 1; i++)
        up[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 'a' + 'A' : name[i]);
    up[i] = 0;
    SDL_LockMutex(s_lock);
    s_gen++;
    s_state = 0;
    free(s_info);
    s_info = kept_info(name);           /* (asked for in the last minutes: nothing to ask) */
    if (s_info)
        s_state = 1;
    SDL_UnlockMutex(s_lock);
    snprintf(s_name, sizeof s_name, "%s", up);
    if (s_state == 1) {
        free(q);
        return;
    }
    if (!q) {
        s_state = -1;
        return;
    }
    q->gen = s_gen;
    q->own = SDL_strcasecmp(name, United_UserName()) == 0;
    q->ownId = United_UserId();
    snprintf(q->name, sizeof q->name, "%s", name);
    snprintf(q->key, sizeof q->key, "%s", United_ApiKey());
    Https_Escape(up, q->esc, sizeof q->esc);      /* (SWOS 2020 asks in capitals) */
    t = MenuWorker_Start(worker, "matchinfo", q);
    if (t) {
        MenuWorker_Detach(t);
    } else {
        free(q);
        s_state = -1;
    }
}

void Account_ShowPlayer(const char *name)
{
    if (!name || !name[0])
        return;
    ask(name);
    OnlineMenus_Show("swos2020/matchInfoMenu");
}

/* ---- the screens ---- */

static MenuEntry *entry_at(int32_t ordinal) { return CalcMenuEntryAddress((uint16_t)ordinal); }

static MenuEntry *selected(void)
{
    extern uint8_t _currentMenu[];
    return ((Menu *)_currentMenu)->selectedEntry;
}

/* The matchmaker's connection, while these are up (the lobby's link has its frame hook). */
static void keep_alive(void)
{
    if (MmClient_State() == MM_CONNECTED)
        MmClient_Poll();
}

/* SWOS_UNITED_TEST_INFO=<name>[:t], with --menu=swos2020/matchInfoMenu: asks, and goes on to
 * that screen when the answer is in. */
static const char *s_testInfo;
static char s_testScreen;

/* INVITE: a game opened for this player alone -- what it is for (friendly, ranked) and its style
 * asked as for any game. Where a game can be opened (the matchmaking list), for another player
 * and while they are online; else grey, and nothing. */
static int32_t invite_open(void)
{
    int32_t i, n = 0;
    const MmUser *users;
    if (!Account_CanHostFromInfo() || !s_name[0] || SDL_strcasecmp(s_name, United_UserName()) == 0)
        return 0;
    users = MmClient_Users(&n);         /* (gone offline since: nobody to see the invitation) */
    for (i = 0; users && i < n; i++)
        if (SDL_strcasecmp(users[i].name, s_name) == 0)
            return 1;
    return 0;
}

static void selectInvite(void)
{
    if (!invite_open())
        return;
    Account_Invite(s_name, 0);
    SetExitMenuFlag();
}

static void selectTournament(void)
{
    if (s_state == 1) {
        UnitedMatches_BrowseTournaments(s_name, s_info->legs, s_info->legCount);
        if (Account_HostWanted())       /* (a match against this player picked: out, to open it) */
            SetExitMenuFlag();
    }
}

/* SWOS_MATCHINFO_FAKE=full|none (the menu editor's scenes), with --menu=swos2020/matchInfoMenu: a
 * made-up player, nothing asked -- in all three rankings at the top (every row's stars, and the
 * two nationalities), or in none. */

static int32_t fake_info(void)
{
    static Info in;
    static const char *const label[MI_RANKS] = { "AMIGA", "DOS", "XBLA" };
    const char *fake = getenv("SWOS_MATCHINFO_FAKE");
    int32_t i;
    if (!fake || (strcmp(fake, "full") != 0 && strcmp(fake, "none") != 0 && strcmp(fake, "few") != 0 &&
                  strcmp(fake, "away") != 0))
        return 0;
    memset(&in, 0, sizeof in);
    in.ok = 1;
    in.uid = 12345;
    snprintf(in.country, sizeof in.country, "GB-SCT");
    snprintf(s_name, sizeof s_name, "A VERY LONG PLAYER NAME");
    if (strcmp(fake, "full") == 0) {
        for (i = 0; i < MI_RANKS; i++) {
            snprintf(in.rank[i].label, sizeof in.rank[i].label, "%s", label[i]);
            in.rank[i].srn = 2600 - i;
            in.rank[i].games = 100;
        }
        in.rankCount = MI_RANKS;
        in.split = 1;
        snprintf(in.nation[0], sizeof in.nation[0], "GB-SCT");
        snprintf(in.nation[1], sizeof in.nation[1], "DE");
    }
    if (strcmp(fake, "few") == 0 || strcmp(fake, "away") == 0) {     /* (many matches, a few, none: stars, RES, TRIAL) */
        for (i = 0; i < 2; i++) {
            snprintf(in.rank[i].label, sizeof in.rank[i].label, "%s", label[i]);
            in.rank[i].srn = i ? 1000 : 1500;
            in.rank[i].games = i ? 3 : 100;
        }
        in.rankCount = 2;
        if (strcmp(fake, "away") == 0) {    /* (many matches, but inactive: RES all the same) */
            in.rank[0].away = 1;
            in.rank[1].games = 100;
        }
        in.split = 1;
        snprintf(in.nation[0], sizeof in.nation[0], "DE");
    }
    s_info = &in;
    s_state = 1;
    return 1;
}

static void matchInfoMenu_OnInit(void)
{
    const char *test = getenv("SWOS_UNITED_TEST_INFO");
    if (fake_info())
        return;
    if (test && !s_testInfo) {
        static char name[40];
        char *colon;
        snprintf(name, sizeof name, "%s", test);
        if ((colon = strchr(name, ':')) != NULL) {
            s_testScreen = colon[1];
            *colon = 0;
        }
        s_testInfo = name;
        ask(name);
    }
}

/* The player's screen: who they are and their rankings, with RANKED MATCH and LEAGUE / TOURNAMENT
 * under them. Shown at once with what the game has (the name; the flag the lobby shows);
 * the site's answer fills in the rest. */
static int32_t s_miFlag[2], s_miSrn[MI_RANKS], s_miGames[MI_RANKS], s_miAway[MI_RANKS];
enum { kFewGames = 5, kTrialText = 13, kResText = 1 };   /* (light blue, grey: as the career's squad) */

static void mi_header_AfterDraw(MenuEntry *e)
{
    extern void OnlineMenus_DrawFlag(int32_t flag, int32_t x, int32_t y);
    int32_t i, x = e->x + 4;
    for (i = 0; i < 2; i++)
        if (s_miFlag[i] >= 0) {
            OnlineMenus_DrawFlag(s_miFlag[i], x, e->y + (e->dwHeight - 8) / 2);
            x += 12 + 2;
        }
}

/* The stars beside each SRN (SWOS 2020's showSRNStarsInPlayerInfoMenu). */
static void pim_stars_AfterDraw(MenuEntry *e)
{
    int32_t i;
    /* Beside each SRN, once the answer is in: the stars -- but RES for a player with only a few
     * matches in that ranking or one the site counts as inactive there (the rating stays, the
     * ranking's list leaves them out), and TRIAL for one who never played in it, as the career's
     * squad says of a reserve and a trialist. (A site that tells neither: the stars.) */
    for (i = 0; i < MI_RANKS; i++) {
        extern void *_charTables[];
        const char *word;
        uint8_t *ct;
        int16_t diff;
        if (e != entry_at(MatchInfoMenu_srn_01 + i) || s_state != 1)
            continue;
        word = s_miSrn[i] <= -5000 || s_miGames[i] == 0 ? "TRIAL" :
               s_miAway[i] || (s_miGames[i] > 0 && s_miGames[i] < kFewGames) ? "RES" : NULL;
        if (!word) {
            OnlineMenus_DrawStars(s_miSrn[i], e->x + e->dwWidth + 2, e->y + e->dwHeight / 2 - 4);   /* (as the lobby's) */
            continue;
        }
        ct = (uint8_t *)_charTables[((e->stringFlags & STR_FLAGS_MASK) >> 2) / 4];
        if (!ct)
            continue;
        diff = (int16_t)e->dwHeight - (int16_t)*(uint16_t *)(ct + CHARTABLE_CHARHEIGHT);   /* (the cell's text line) */
        DrawMenuText((uint16_t)(e->x + e->dwWidth + 3), (uint16_t)(e->y + (diff == 1 ? 1 : diff == 3 ? 2 : diff >> 1)),
                     word[0] == 'T' ? kTrialText : kResText, (uint8_t *)word, ct);
    }
}

static void matchInfoMenu_OnDraw(void)
{
    extern int32_t OnlineMenus_CountryFlag(const char *iso2);
    const int32_t in = s_state == 1 && s_info;
    char known[32] = "", nation[12] = "";
    int32_t i, srn = -5000;
    keep_alive();
    entry_at(MatchInfoMenu_header)->fg = (uintptr_t)s_name;
    entry_at(MatchInfoMenu_header)->afterDrawCb = mi_header_AfterDraw;
    /* the flags: their nationalities, two side by side for a player with two; one who gave none
     * has their country of residence's, when they show it; else none. (A site without the two
     * apart: its one flag. Until the answer is in: what the lobby has.) Where they connect from
     * is the lobby's LOC., not this screen's. */
    (void)Account_PlayerInfo(s_name, known, sizeof known, &srn);
    s_miFlag[0] = s_miFlag[1] = -1;
    if (in && s_info->split) {
        if (s_info->nation[0][0]) {
            s_miFlag[0] = OnlineMenus_CountryFlag(s_info->nation[0]);
            if (s_info->nation[1][0])
                s_miFlag[s_miFlag[0] >= 0 ? 1 : 0] = OnlineMenus_CountryFlag(s_info->nation[1]);
        } else if (s_info->residence[0]) {
            s_miFlag[0] = OnlineMenus_CountryFlag(s_info->residence);
        }
    } else if (in) {
        if (s_info->country[0])
            s_miFlag[0] = OnlineMenus_CountryFlag(s_info->country);
    } else {
        if (Account_PlayerNation(s_name, nation, sizeof nation) && nation[0])
            s_miFlag[0] = OnlineMenus_CountryFlag(nation);
        if (s_miFlag[0] < 0 && known[0])
            s_miFlag[0] = OnlineMenus_CountryFlag(known);
    }
    if (s_state < 0)                    /* (no answer: said where the table's heading is) */
        entry_at(MatchInfoMenu_rankingName_00)->fg = (uintptr_t)"NO INFO ABOUT THIS PLAYER";
    {   /* their id: the number alone, at the header's right end */
        static char id[12];
        id[0] = 0;
        if (in)
            snprintf(id, sizeof id, "%d", (int)s_info->uid);
        entry_at(MatchInfoMenu_id)->fg = (uintptr_t)id;
    }
    /* the three rankings, there from the start: a row's SRN when the answer has it, "-" for a
     * ranking they are not in */
    for (i = 0; i < MI_RANKS; i++) {
        static const char *const k_label[MI_RANKS] = { "AMIGA", "DOS", "XBLA" };
        static const char *const k_shown[MI_RANKS] = { "AMIGA SWOS", "PC SWOS (DOS)", "XBOX LIVE ARCADE" };
        static char srnText[MI_RANKS][12];
        int32_t k;
        s_miSrn[i] = -5000;
        s_miGames[i] = -1;
        s_miAway[i] = 0;
        for (k = 0; in && k < s_info->rankCount; k++)
            if (strcmp(s_info->rank[k].label, k_label[i]) == 0) {
                s_miSrn[i] = s_info->rank[k].srn;
                s_miGames[i] = s_info->rank[k].games;
                s_miAway[i] = s_info->rank[k].away;
            }
        if (s_miSrn[i] > -5000)
            snprintf(srnText[i], sizeof srnText[i], "%d", (int)s_miSrn[i]);
        else
            snprintf(srnText[i], sizeof srnText[i], "%s", in ? "-" : "");
        /* (only the text: colour and frame are the menu file's) */
        entry_at(MatchInfoMenu_rankingName_01 + i)->fg = (uintptr_t)k_shown[i];
        entry_at(MatchInfoMenu_srn_01 + i)->fg = (uintptr_t)srnText[i];
        entry_at(MatchInfoMenu_srn_01 + i)->afterDrawCb = pim_stars_AfterDraw;
    }
    entry_at(MatchInfoMenu_tournament)->bgColor = s_state == 1 ? kGreen : kGray;
    entry_at(MatchInfoMenu_invite)->bgColor = invite_open() ? kGreen : kGray;
    if (s_testScreen && s_state == 1) {
        const char which = s_testScreen;
        s_testScreen = 0;
        if (which == 't')
            selectTournament();
    }
}


#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(matchInfoMenu_OnInit),
    HANDLER(matchInfoMenu_OnDraw),
    HANDLER(selectInvite),
    HANDLER(selectTournament),
};
#undef HANDLER

void UnitedMatchInfo_Register(void)
{
    MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
}

#else

void UnitedMatchInfo_Register(void) {}
void UnitedMatchInfo_Forget(void) {}

#endif
