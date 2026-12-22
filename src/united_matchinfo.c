/*
 * united_matchinfo.c -- MATCH INFO: a click on a player's name (the online list, the lobby,
 * RANKINGS). SWOS 2020's menus and its getPlayerAndMatchInfo (src/mpgame.cpp): matchInfoMenu's
 * PLAYER / RANKED MATCH / LEAGUE / TOURNAMENT, playerInfoMenu (id, country, online rankings with
 * their SRN and stars), oooInfoMenu (open ranked matches) and tournaInfoMenu (open league and cup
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
#include "menu_load_json.h"
#include "menu_system.h"
#include "mm_client.h"
#include "online_menus.h"
#include "swos2020_menus.h"

enum { MI_RANKS = 3, MI_LEGS = 1024, MI_OOO = 64, MI_TOURNAS = 32, OOO_ROWS = 8 };   /* (MI_LEGS, MI_TOURNAS: as united_matches.c's MAX_LEGS) */
enum { kGreen = 14, kGray = 7, kOrange = 4, kDarkBlue = 3, kRed = 10 };

typedef struct {
    int32_t ok, uid;
    char    country[32];
    int32_t rankCount;
    struct { char label[8]; int32_t srn; } rank[MI_RANKS];
    OpenLeg legs[MI_LEGS];
    int32_t legCount;
    OpenLeg ooo[MI_OOO];
    int32_t oooCount;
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
        return "PC DOS";
    if (strcmp(ranking, "XBOX SWOS WORLD ONLINE") == 0)
        return "XBOX";
    return NULL;
}

static void add_rank(Info *in, const char *ranking, int32_t srn)
{
    const char *label = online_label(ranking);
    if (!label || in->rankCount == MI_RANKS)
        return;
    snprintf(in->rank[in->rankCount].label, sizeof in->rank[0].label, "%s", label);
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
                                "&fields=ranking_name,rating,match_id,leg_id,tournaments_id,home_name,away_name";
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
        if (United_JsonFind(all, "$.rankings", &list))
            while (United_JsonNext(list, &pos, NULL, &e)) {
                char name[48];
                United_JsonText(e, "$.ranking_name", name, sizeof name);
                add_rank(in, name, United_JsonInt(e, "$.rating"));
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
    if (q->own && q->key[0] && !overtaken(q)) {     /* their own ranked matches: only with their key */
        char form[384];
        UnitedStore_OpenMatchesForm(q->key, form, sizeof form);
        United_NewApiUrlTo(url, sizeof url, "open-matches", NULL);
        (void)UnitedStore_Request(url, form, UNITED_STORE_MS, &r);     /* (MATCH MAKING's marks have it) */
        if (r.status == 200 && r.body) {
            UnitedJson all = { r.body, (int32_t)r.length }, list, m;
            int32_t pos = 0;
            if (United_JsonFind(all, "$.ooo_matches", &list))
                while (in->oooCount < MI_OOO && United_JsonNext(list, &pos, NULL, &m)) {
                    OpenLeg *l = &in->ooo[in->oooCount++];
                    l->matchId = (uint32_t)United_JsonInt(m, "$.match_id");
                    l->legId = (uint32_t)United_JsonInt(m, "$.leg_id");
                    l->rankingId = United_JsonInt(m, "$.duel_ranking_id");
                    United_JsonText(m, "$.home_username", l->home, sizeof l->home);
                    United_JsonText(m, "$.away_username", l->away, sizeof l->away);
                }
            Https_Free(&r);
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
    t = SDL_CreateThread(worker, "matchinfo", q);
    if (t) {
        SDL_DetachThread(t);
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

static void cell(int32_t ordinal, const char *text, uint16_t color)
{
    MenuEntry *e = entry_at(ordinal);
    e->fg = (uintptr_t)text;
    e->background = ENTRY_FRAME_AND_BACK_COLOR;
    e->bgColor = color;
}

static void link_entry(int32_t ordinal, int32_t left, int32_t right, int32_t up, int32_t down)
{
    MenuEntry *e = entry_at(ordinal);
    e->leftEntry = (int8_t)left;
    e->rightEntry = (int8_t)right;
    e->upEntry = (int8_t)up;
    e->downEntry = (int8_t)down;
    e->directionLeft = e->directionRight = e->directionUp = e->directionDown = -1;
}

/* SWOS_UNITED_TEST_INFO=<name>[:p|o|t], with --menu=swos2020/matchInfoMenu: asks, and goes on to
 * that screen when the answer is in. */
static const char *s_testInfo;
static char s_testScreen;

static void selectPlayer(void)
{
    if (s_state == 1)
        OnlineMenus_Show("swos2020/playerInfoMenu");
}

/* RANKED MATCHES: the site gives that list only to the player it is about -- another player's
 * would always be empty, so the button is grey and does nothing there. */
static int32_t ooo_open(void)
{
    return s_state == 1 && SDL_strcasecmp(s_name, United_UserName()) == 0;
}

static void selectOOO(void)
{
    if (ooo_open())
        OnlineMenus_Show("swos2020/oooInfoMenu");
}

static void selectTournament(void)
{
    if (s_state == 1)
        UnitedMatches_BrowseTournaments(s_name, s_info->legs, s_info->legCount);
}

static void matchInfoMenu_OnInit(void)
{
    const char *test = getenv("SWOS_UNITED_TEST_INFO");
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

static void matchInfoMenu_OnDraw(void)
{
    static const int32_t buttons[3] = { MatchInfoMenu_player, MatchInfoMenu_ooo, MatchInfoMenu_tournament };
    int32_t i;
    keep_alive();
    entry_at(MatchInfoMenu_header)->fg = (uintptr_t)(s_state == 0 ? "LOADING..." : s_state < 0 ? "NO INFO ABOUT THIS PLAYER" : "MATCH INFO");
    for (i = 0; i < 3; i++)
        entry_at(buttons[i])->bgColor = s_state == 1 && (buttons[i] != MatchInfoMenu_ooo || ooo_open()) ? kGreen : kGray;
    if (s_testScreen && s_state == 1) {
        const char which = s_testScreen;
        s_testScreen = 0;
        if (which == 'p')
            selectPlayer();
        else if (which == 'o')
            selectOOO();
        else
            selectTournament();
    }
}

/* PLAYER */
static char s_pimInfo[64];

static void playerInfoMenu_OnInit(void) {}

/* The stars beside each SRN (SWOS 2020's showSRNStarsInPlayerInfoMenu). */
static void pim_stars_AfterDraw(MenuEntry *e)
{
    int32_t i;
    for (i = 0; s_info && i < s_info->rankCount; i++)
        if (e == entry_at(PlayerInfoMenu_srn_01 + i))
            OnlineMenus_DrawStars(s_info->rank[i].srn, e->x + e->dwWidth + 2, e->y + 4);
}

static void playerInfoMenu_OnDraw(void)
{
    char *c;
    int32_t i;

    keep_alive();
    if (!s_info)
        return;
    entry_at(PlayerInfoMenu_header)->fg = (uintptr_t)s_name;
    snprintf(s_pimInfo, sizeof s_pimInfo, "ID: %d, COUNTRY: %s", (int)s_info->uid, s_info->country);
    for (c = s_pimInfo; *c; c++)
        if (*c >= 'a' && *c <= 'z')
            *c = (char)(*c - 'a' + 'A');
    entry_at(PlayerInfoMenu_info)->fg = (uintptr_t)s_pimInfo;
    cell(PlayerInfoMenu_rankingName_00, "ONLINE RANKING", kOrange);
    cell(PlayerInfoMenu_srn_00, "SRN", kOrange);
    for (i = 0; i < MI_RANKS; i++) {
        static char srn[MI_RANKS][12];
        const int32_t have = i < s_info->rankCount;
        srn[i][0] = 0;
        if (have)
            snprintf(srn[i], sizeof srn[i], "%d", (int)s_info->rank[i].srn);
        cell(PlayerInfoMenu_rankingName_01 + i, have ? s_info->rank[i].label : "", kGray);
        cell(PlayerInfoMenu_srn_01 + i, srn[i], kGray);
        entry_at(PlayerInfoMenu_srn_01 + i)->afterDrawCb = pim_stars_AfterDraw;
    }
}


/* RANKED MATCH */
static int32_t s_oooPage;
static char    s_oooHead[32], s_oooPageText[16], s_oooInfo[32];
static char    s_oooHome[OOO_ROWS][24], s_oooAway[OOO_ROWS][24];

static int32_t ooo_pages(void)
{
    const int32_t n = s_info ? s_info->oooCount : 0;
    return n > 0 ? (n + OOO_ROWS - 1) / OOO_ROWS : 1;
}

static void ooo_arrow_AfterDraw(MenuEntry *e)
{
    United_DrawPageArrow(e == entry_at(OooInfoMenu_scrollDown), e->x + 2, e->y + 1);
}

static void oooInfoMenu_OnDraw(void)
{
    const MenuEntry *sel = selected();
    int32_t r;

    keep_alive();
    if (!s_info)
        return;
    entry_at(OooInfoMenu_header)->fg = (uintptr_t)s_name;
    entry_at(OooInfoMenu_header)->isInvisible = 0;
    entry_at(OooInfoMenu_header2)->isInvisible = 1;
    entry_at(OooInfoMenu_friendlyMatch)->isInvisible = 1;
    snprintf(s_oooHead, sizeof s_oooHead, "RANKED MATCHES (%d)", (int)s_info->oooCount);
    entry_at(OooInfoMenu_subHeader)->fg = (uintptr_t)s_oooHead;
    cell(OooInfoMenu_ranking_00, "RANKING", kOrange);
    cell(OooInfoMenu_home_00, "HOME PLAYER", kOrange);
    cell(OooInfoMenu_away_00, "AWAY PLAYER", kOrange);
    s_oooInfo[0] = 0;
    for (r = 0; r < OOO_ROWS; r++) {
        const int32_t idx = r + s_oooPage * OOO_ROWS;
        const OpenLeg *l = idx < s_info->oooCount ? &s_info->ooo[idx] : NULL;
        const int32_t on = l && (sel == entry_at(OooInfoMenu_ranking_01 + r) || sel == entry_at(OooInfoMenu_home_01 + r) ||
                                 sel == entry_at(OooInfoMenu_away_01 + r));
        char *c;
        s_oooHome[r][0] = s_oooAway[r][0] = 0;
        if (l) {
            snprintf(s_oooHome[r], sizeof s_oooHome[r], "%s", l->home);
            snprintf(s_oooAway[r], sizeof s_oooAway[r], "%s", l->away);
            for (c = s_oooHome[r]; *c; c++)
                if (*c >= 'a' && *c <= 'z')
                    *c = (char)(*c - 'a' + 'A');
            for (c = s_oooAway[r]; *c; c++)
                if (*c >= 'a' && *c <= 'z')
                    *c = (char)(*c - 'a' + 'A');
            if (on)
                snprintf(s_oooInfo, sizeof s_oooInfo, "ID: %u-%u", (unsigned)l->matchId, (unsigned)l->legId);
        }
        cell(OooInfoMenu_ranking_01 + r, !l ? "" : l->rankingId == 13 ? "PC DOS" : l->rankingId == 8 ? "XBLA" : "AMIGA", kGray);
        cell(OooInfoMenu_home_01 + r, s_oooHome[r], on ? kRed : l && strcmp(s_oooHome[r], s_name) != 0 ? kDarkBlue : kGray);
        cell(OooInfoMenu_away_01 + r, s_oooAway[r], on ? kRed : l && strcmp(s_oooAway[r], s_name) != 0 ? kDarkBlue : kGray);
        link_entry(OooInfoMenu_ranking_01 + r, -1, OooInfoMenu_home_01 + r, r ? OooInfoMenu_ranking_01 + r - 1 : -1,
                   r == OOO_ROWS - 1 ? OooInfoMenu_mexit : OooInfoMenu_ranking_01 + r + 1);
        link_entry(OooInfoMenu_home_01 + r, OooInfoMenu_ranking_01 + r, OooInfoMenu_away_01 + r, r ? OooInfoMenu_home_01 + r - 1 : -1,
                   r == OOO_ROWS - 1 ? OooInfoMenu_mexit : OooInfoMenu_home_01 + r + 1);
        link_entry(OooInfoMenu_away_01 + r, OooInfoMenu_home_01 + r, r < OOO_ROWS / 2 - 1 ? OooInfoMenu_scrollUp : OooInfoMenu_scrollDown,
                   r ? OooInfoMenu_away_01 + r - 1 : -1, r == OOO_ROWS - 1 ? OooInfoMenu_mexit : OooInfoMenu_away_01 + r + 1);
    }
    link_entry(OooInfoMenu_scrollUp, OooInfoMenu_away_01, -1, -1, OooInfoMenu_scrollDown);
    link_entry(OooInfoMenu_scrollDown, OooInfoMenu_away_01 + OOO_ROWS - 1, -1, OooInfoMenu_scrollUp, OooInfoMenu_mexit);
    link_entry(OooInfoMenu_mexit, -1, -1, OooInfoMenu_ranking_01 + OOO_ROWS - 1, -1);
    entry_at(OooInfoMenu_scrollUp)->afterDrawCb = entry_at(OooInfoMenu_scrollDown)->afterDrawCb = ooo_arrow_AfterDraw;
    snprintf(s_oooPageText, sizeof s_oooPageText, "(%d / %d)", (int)s_oooPage + 1, (int)ooo_pages());
    entry_at(OooInfoMenu_page)->fg = (uintptr_t)s_oooPageText;
    entry_at(OooInfoMenu_matchInfo)->fg = (uintptr_t)s_oooInfo;
}

static void oooInfo_scrollUp_onSelect(void)     { s_oooPage = (s_oooPage + ooo_pages() - 1) % ooo_pages(); }
static void oooInfo_scrollDown_onSelect(void)   { s_oooPage = (s_oooPage + 1) % ooo_pages(); }
static void oooInfoMenu_HomeUser_OnSelect(void) {}      /* (SWOS 2020's picks a match; here it is to look at) */
static void oooInfoMenu_AwayUser_OnSelect(void) {}
static void oooInfo_friendlyMatch_OnSelect(void) {}

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(matchInfoMenu_OnInit),
    HANDLER(matchInfoMenu_OnDraw),
    HANDLER(selectPlayer),
    HANDLER(selectOOO),
    HANDLER(selectTournament),
    HANDLER(playerInfoMenu_OnInit),
    HANDLER(playerInfoMenu_OnDraw),
    HANDLER(oooInfoMenu_OnDraw),
    HANDLER(oooInfo_scrollUp_onSelect),
    HANDLER(oooInfo_scrollDown_onSelect),
    HANDLER(oooInfoMenu_HomeUser_OnSelect),
    HANDLER(oooInfoMenu_AwayUser_OnSelect),
    HANDLER(oooInfo_friendlyMatch_OnSelect),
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
