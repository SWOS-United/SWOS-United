/*
 * united_matches.c -- ranked and league / cup matches (SWOS United): the service side of
 * OpenSWOS's lobby hooks (include/online_account.h), ported from SWOS 2020's mpgame.cpp.
 *
 *   OPEN       SWOS 2020's openLobbyMenu: FRIENDLY, RANKED MATCH, LEAGUE / CUP. LEAGUE / CUP
 *              looks for the player's open league and cup matches (view=matches&uid=); with
 *              none, the same screen says so and offers ONLINE LEAGUES and JOIN DISCORD TO APPLY.
 *   THE LOBBY  both players' SRN for the game's style (view=userdetail: the Amiga ranking 5, the
 *              PC's 13, XBLA's 8 -- SWOS 2020's XBOX ranking, XBLA is its successor) as the bot's lines; a ranked match the two ratings do not allow --
 *              login_check.php's [SRN_DIFF_LIMIT], 750 and 1200 -- becomes a friendly (the
 *              host's rules). SELECT MATCH (league / cup, the host's): the first open leg
 *              between the two of them in a tournament of the game's style.
 *   RESULTS    each player sends their OWN, with their own account: view=matchleginsert,
 *              lid, pg/og their goals and the opponent's in the ninety minutes, pe/oe extra
 *              time, pp/op penalties -- POSTed, so the password stays out of the site's logs. A
 *              ranked match is first created on the site by the host (view=matchcreate,
 *              createOOO, or createOOOleg for the next match between the same two), whose ids go
 *              to the joiner in the lobby's rules. (SWOS 2020 sent the joiner's password to the
 *              host so the host could submit both. Not here.)
 *
 * With [mod.menus2020] account_site = swosunited a RANKED match is swos.swosunited.com's (SWOS-API
 * issue 4, JSON with the log-in's api_key): the SRNs from api/rankings/users (both rankings,
 * every player: the lobby knows the other player by name, not id); the host makes the session
 * after the first match (swos-matches/create, ranking + opponent's name) and a leg after each
 * later one (add-leg), and the ids go to the joiner in the rules as before. When both players'
 * builds can (LOBBY_FEATURE_RANKED_LEG_FIRST), the host makes the leg in the lobby instead, before
 * the kick-off, and START waits for it: its ids are in the rules at the kick-off, so both
 * recordings say which leg they are (MTCH), and each player reports on it at once -- a site that
 * does not answer, and the leg is made after the match as before. Each player reports
 * their own score (swos-matches/report: waiting until both have, then applied; conflict when the
 * two differ). Elo counts a session only once it is CLOSED, and closing deletes every leg not
 * yet applied -- so a player closes it on leaving the lobby only when their last report was the
 * one that applied it (both scores in). LEAGUE / CUP there (issue 5): the open legs from
 * api/open-matches ("league_matches", each with its duel_ranking_id), reported the same way;
 * the tournament system makes and closes those, and books their Elo.
 */
#include "online_account.h"
#include "project_identity.h"

#if PROJECT_ACCOUNTS && defined(SWOS_SDL_BUILD) && defined(SWOS_HTTPS) && defined(SWOS_NETPLAY)

#include "united_api.h"     /* (SWOS-API's client: third_party/swos-api) */
#include "united_outbox.h"  /* results kept until the site has them */
#include "united_srn.h"     /* the SRN rule */
#include "united_ui.h"
#include "netplay_match.h"      /* NETPLAY_SW_KICKOFF_BACK */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "dos_graphics.h"
#include "dos_mode.h"           /* the gameplay style: which ranking a game is for */
#include "https_client.h"
#include "menu_load_json.h"
#include "menu_system.h"
#include "mm_client.h"
#include "netplay_lobby.h"
#include "online_menus.h"
#include "platform_sdl.h"         /* Platform_OpenUrl */
#include "swos2020_menus.h"
#include "text_render.h"        /* GetTextWidth: a tournament name too wide for its cell */

#if defined(__has_include)
#if __has_include("united_secrets.h")
#include "united_secrets.h"
#endif
#endif
#ifndef UNITED_RANKED_CREATE_KEY
#define UNITED_RANKED_CREATE_KEY ""
#define UNITED_RANKED_ADDLEG_KEY ""
#endif

/* MAX_LEGS: a player's open league and cup legs, every tournament's together. It was 96, and a
 * player in a 100-leg league (gatifun: Butcher's League season 3, 150 open legs in all) had the
 * list filled by it, the others (ASL2, APL, La Liga) never shown (Playa, 2026-12-10). */
enum { UNRANKED = -5000, MAX_LEGS = 1024, MAX_JOBS = 8 };

/* ---- the requests: one at a time, in order ---- */

typedef enum { JOB_LIMITS, JOB_MY_DETAIL, JOB_PEER_DETAIL, JOB_MY_MATCHES, JOB_CREATE, JOB_SUBMIT, JOB_TOURNA,
               /* the new site's (swos.swosunited.com) */
               JOB_RANKING, JOB_N_CREATE, JOB_N_ADDLEG, JOB_N_REPORT, JOB_N_CLOSE, JOB_N_OPEN,
               JOB_N_FIRST_CREATE, JOB_N_FIRST_ADDLEG, JOB_N_TOURNA /* (FIRST_*: a leg before its kick-off: leg_first) */ } JobKind;
typedef struct {
    JobKind  kind;
    char     url[384];
    char     form[384];
    uint32_t legId;                     /* (JOB_RANKING: the ranking's id) */
    int32_t  tries;                     /* how often it has been sent without an answer to go by */
} Job;

static Job     s_jobs[MAX_JOBS];
static int32_t s_jobCount, s_running;
static uint32_t s_jobTicket;            /* (the running job's request, Https_StartAsync) */
static Job     s_current;

static void job_add(JobKind kind, const char *url, const char *form, uint32_t legId)
{
    Job *j;
    if (s_jobCount == MAX_JOBS)
        return;
    j = &s_jobs[s_jobCount++];
    j->kind = kind;
    snprintf(j->url, sizeof j->url, "%s", url);
    snprintf(j->form, sizeof j->form, "%s", form ? form : "");
    j->legId = legId;
    j->tries = 0;
}

/* ---- sent again ----
 * A result, or the match it is for, that the site gave no answer to go by (no connection, a
 * server error, too many requests, a reply that is not the site's) is sent again: after 5, 10,
 * 20, 40 and 60 seconds, then given up. What it sends again is safe to repeat (the site's API:
 * a second report replaces the player's first, create gives the open session back, a leg added
 * twice and never played is dropped when the session closes). Until it is answered -- or given
 * up -- no new match starts (result_pending). A result given up here is still in the results
 * file and goes from the menus (united_outbox.c). */
enum { MAX_TRIES = 5 };
typedef struct { Job job; uint32_t due; } Later;
static Later    s_later[MAX_JOBS];
static int32_t  s_laterCount;
static int32_t  s_retryTold, s_gateTold;

static int32_t retry_later(const Job *j, int32_t status)
{
    static const uint32_t kWait[MAX_TRIES] = { 5000, 10000, 20000, 40000, 60000 };
    Later *l;
    if (j->tries >= MAX_TRIES || s_laterCount == MAX_JOBS)
        return 0;
    l = &s_later[s_laterCount++];
    l->job = *j;
    l->due = SDL_GetTicks() + (status == 429 ? 60000 : kWait[j->tries]);    /* (429: the site's five-minute count) */
    l->job.tries++;
    fprintf(stderr, "[united] job %d (leg %u) not answered (%d): again in %u s, try %d of %d\n", (int)j->kind,
            (unsigned)j->legId, (int)status, (unsigned)((l->due - SDL_GetTicks()) / 1000), (int)l->job.tries, MAX_TRIES);
    if (!s_retryTold) {
        s_retryTold = 1;
        NetplayLobby_ChatNotice("MATCH SCORE NOT CONFIRMED YET: SENDING IT AGAIN");
    }
    return 1;
}

/* No answer to go by: nothing came, the server failed, or it asks to wait. (A reply of status
 * 200 that is not the site's -- a page -- is told by its caller, which reads it.) */
static int32_t no_answer(const HttpsReply *r)
{
    /* (<= 0: https_client.h's HTTPS_E..., no connection or no reply understood) */
    return r->status <= 0 || r->status >= 500 || r->status == 429 || r->status == 408;
}

/* The jobs whose time has come, back into the queue (now == 0: all of them, the lobby is closing). */
static void later_due(uint32_t now)
{
    int32_t i = 0;
    while (i < s_laterCount) {
        if ((now && (int32_t)(now - s_later[i].due) < 0) || s_jobCount == MAX_JOBS) {
            i++;
            continue;
        }
        s_jobs[s_jobCount++] = s_later[i].job;
        s_later[i] = s_later[--s_laterCount];
    }
}

/* ---- what the site said ---- */

typedef struct {
    int32_t have, failed, uid, srnAmiga, srnPC, srnXbla;
    char    name[24];
    char    country[32];                /* the old site's nation (a name), the new one's country of
                                         * residence or flag code */
} Player;

static Player   s_me, s_peer;
static OpenLeg  s_picked;               /* (LEAGUE / CUP's picked leg: with tournaInfoMenu below) */
static int32_t  s_havePicked;
static OpenLeg  s_legs[MAX_LEGS];
static int32_t  s_legCount, s_legsLoaded;
static uint32_t s_done[32];             /* legs this session submitted */
static int32_t  s_doneCount;
static int32_t  s_host, s_srnTold, s_testSelected;

/* A ranked match: the host's, between these two players in this lobby */
static uint32_t s_rankedMatchId;
static int32_t  s_rankedLegs;           /* ranked legs played to the end in this lobby: the next is +1 */
static int32_t  s_haveRules;            /* host: s_rulesMatch / s_rulesLeg to put in the rules */
static uint32_t s_rulesMatch, s_rulesLeg;
static int32_t  s_rulesNext;            /* (s_haveRules after a leg: the chat says NEXT MATCH SELECTED) */
static int32_t  done(uint32_t legId);
static AccountResult s_guestResult;     /* joiner: a ranked result waiting for the host's leg id */
static int32_t  s_guestWaiting;
static uint32_t s_guestSince;           /* ... since when (Account_ResultPending waits three minutes for the host's leg) */
static uint32_t s_guestLegBefore;
static AccountResult s_hostResult;      /* host: its own ranked result, waiting for the leg */
/* A ranked leg made before its kick-off (leg_first): the host's, for the next kick-off, and
 * whether it is being asked for or the site did not make it (this kick-off goes without: its
 * leg is made after the match); and on both sides the leg the match being played was made for. */
static uint32_t s_firstLeg;
static int32_t  s_firstAsking, s_firstFailed;
static char     s_firstFor[LOBBY_NAME_MAX + 1];     /* (the opponent it was made against) */
static uint32_t s_kickLeg;
static int32_t  s_hostPending;
/* the new site: the session this lobby's ranked matches are in, and whether this player's last
 * report was the one that applied its leg (then this player closes the session on leaving) */
static uint32_t s_sessionId;
static int32_t  s_lastApplied, s_rankingsAsked;

/* The ranking a game in this style is played for: 13 the PC's, 8 XBLA's (SWOS 2020's XBOX
 * ranking: XBLA is its successor), 5 the Amiga's for the rest. */
static int32_t ranking_for_style(int32_t style)
{
    return Srn_RankingForStyle(style);
}

static int32_t style_ranking(void)
{
    return ranking_for_style(_gGameplayStyle);
}

static int32_t srn_in(const Player *p, int32_t rid)
{
    return rid == 13 ? p->srnPC : rid == 8 ? p->srnXbla : p->srnAmiga;
}

static int32_t srn_for_style(const Player *p)
{
    const int32_t v = srn_in(p, style_ranking());
    return v == UNRANKED ? 1000 : v;    /* (SWOS 2020: an unranked player counts as 1000) */
}

static void parse_user(const char *xml, uint32_t len, Player *p)
{
    const char *end = xml + len, *q = xml, *b, *blockEnd;
    const char *id = strstr(xml, " id=\"");
    p->uid = id ? atoi(id + 5) : 0;
    p->srnAmiga = p->srnPC = p->srnXbla = UNRANKED;
    {
        char *nl;
        United_XmlText(xml, end, "nation", p->country, sizeof p->country);
        while ((nl = strpbrk(p->country, "\r\n")) != NULL)       /* ("United States\n") */
            *nl = 0;
    }
    while ((b = United_XmlBlock(q, end, "ranking", &blockEnd)) != NULL) {
        char v[16];
        int32_t rid;
        United_XmlText(b, blockEnd, "id", v, sizeof v);
        rid = atoi(v);
        United_XmlText(b, blockEnd, "srn", v, sizeof v);
        if (rid == 5)
            p->srnAmiga = atoi(v);
        else if (rid == 13)
            p->srnPC = atoi(v);
        else if (rid == 8)
            p->srnXbla = atoi(v);
        q = blockEnd;
    }
    p->have = p->uid > 0;
}

static void parse_legs(const char *xml, uint32_t len)
{
    const char *end = xml + len, *q = xml, *t, *tEnd;
    s_legCount = 0;
    while ((t = United_XmlBlock(q, end, "tournament", &tEnd)) != NULL) {
        char name[48], v[16], *hash;
        const char *m = t, *b, *bEnd;
        int32_t rid;
        uint32_t tid;
        United_XmlText(t, tEnd, "name", name, sizeof name);
        if ((hash = strstr(name, " (#")) != NULL)
            *hash = 0;
        United_XmlText(t, tEnd, "rankings_id", v, sizeof v);
        rid = atoi(v);
        United_XmlText(t, tEnd, "id", v, sizeof v);
        tid = (uint32_t)strtoul(v, NULL, 10);
        while (s_legCount < MAX_LEGS && (b = United_XmlBlock(m, tEnd, "match", &bEnd)) != NULL) {
            OpenLeg *l = &s_legs[s_legCount++];
            uint32_t i;
            l->kickoff = 0;             /* (the old site does not say) */
            United_XmlText(b, bEnd, "match_id", v, sizeof v);
            l->matchId = (uint32_t)strtoul(v, NULL, 10);
            United_XmlText(b, bEnd, "match_leg_id", v, sizeof v);
            l->legId = (uint32_t)strtoul(v, NULL, 10);
            l->rankingId = rid;
            l->tournaId = tid;
            l->group = -1;                      /* (the tournament says: JOB_TOURNA) */
            for (i = 0; name[i] && i < sizeof l->tournament - 1; i++)
                l->tournament[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 'a' + 'A' : name[i]);
            l->tournament[i] = 0;
            snprintf(l->title, sizeof l->title, "%s", name);
            United_XmlText(b, bEnd, "home_user", l->home, sizeof l->home);
            United_XmlText(b, bEnd, "away_user", l->away, sizeof l->away);
            m = bEnd;
        }
        q = tEnd;
    }
    s_legsLoaded = 1;
}

static int32_t s_rankingsPending;

/* api/rankings/users: this player's and the other's SRN in that ranking (5 Amiga, 13 PC, 8 XBLA). */
static void parse_ranking(const char *body, uint32_t len, int32_t rid)
{
    UnitedJson all = { body, (int32_t)len }, users, u;
    int32_t pos = 0;
    if (!United_JsonFind(all, "$.users", &users))
        return;
    while (United_JsonNext(users, &pos, NULL, &u)) {
        char name[40], home[8];
        Player *p = NULL;
        United_JsonText(u, "$.name", name, sizeof name);
        if (SDL_strcasecmp(name, United_UserName()) == 0)
            p = &s_me;
        else if (s_peer.name[0] && SDL_strcasecmp(name, s_peer.name) == 0)
            p = &s_peer;
        if (!p)
            continue;
        if (rid == 13)
            p->srnPC = United_JsonInt(u, "$.rating");
        else if (rid == 8)
            p->srnXbla = United_JsonInt(u, "$.rating");
        else
            p->srnAmiga = United_JsonInt(u, "$.rating");
        if (!p->country[0])
            United_JsonText(u, "$.flag_code", p->country, sizeof p->country);
        /* the country they live in, when their profile shows it: before the nationality (a site
         * without the field: the nationality, as before). It is an ISO2 code, so one living in GB
         * keeps the flag of a home nation */
        United_JsonText(u, "$.residence_country", home, sizeof home);
        if (home[0] && !(strcmp(home, "GB") == 0 && SDL_strncasecmp(p->country, "GB-", 3) == 0))
            snprintf(p->country, sizeof p->country, "%s", home);
    }
}

/* This player's own report on an open leg: played here before, the other player's still to come. */
static void own_report(UnitedJson m, OpenLeg *l)
{
    UnitedJson reports, rep;
    char own[8], side[8];
    int32_t pos = 0;
    United_JsonText(m, "$.own_side", own, sizeof own);
    if (!own[0] || !United_JsonFind(m, "$.reports", &reports))
        return;
    while (United_JsonNext(reports, &pos, NULL, &rep)) {
        const int32_t home = United_JsonInt(rep, "$.homegoals"), away = United_JsonInt(rep, "$.awaygoals");
        United_JsonText(rep, "$.reported_side", side, sizeof side);
        if (strcmp(side, own) != 0)
            continue;
        l->reported = 1;
        l->repMine = own[0] == 'h' ? home : away;
        l->repTheirs = own[0] == 'h' ? away : home;
    }
}

/* api/open-matches: {"league_matches":[{"match_id","leg_id","duel_ranking_id","context_name",
 * "home_username","away_username",...}]} -- this player's open league and cup legs. */
static void ask_tourna(int32_t from);
static void parse_legs_json(const char *body, uint32_t len)
{
    UnitedJson all = { body, (int32_t)len }, list, m;
    int32_t pos = 0;
    s_legCount = 0;
    if (United_JsonFind(all, "$.league_matches", &list))
        while (s_legCount < MAX_LEGS && United_JsonNext(list, &pos, NULL, &m)) {
            OpenLeg *l = &s_legs[s_legCount++];
            char name[48], *hash;
            uint32_t i;
            memset(l, 0, sizeof *l);
            l->matchId = (uint32_t)United_JsonInt(m, "$.match_id");
            l->legId = (uint32_t)United_JsonInt(m, "$.leg_id");
            l->rankingId = United_JsonInt(m, "$.duel_ranking_id");
            l->tournaId = (uint32_t)United_JsonInt(m, "$.tournaments_id");
            l->group = United_JsonInt(m, "$.groups_id") > 0;     /* (0: a knockout round's) */
            United_JsonText(m, "$.context_name", name, sizeof name);
            if ((hash = strstr(name, " (#")) != NULL)
                *hash = 0;
            for (i = 0; name[i] && i < sizeof l->tournament - 1; i++)
                l->tournament[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 'a' + 'A' : name[i]);
            l->tournament[i] = 0;
            snprintf(l->title, sizeof l->title, "%s", name);
            United_JsonText(m, "$.home_username", l->home, sizeof l->home);
            United_JsonText(m, "$.away_username", l->away, sizeof l->away);
            own_report(m, l);
        }
    ask_tourna(0);
}

/* A league or cup leg's style is its TOURNAMENT's ranking (api/tournament: details.ranking_id, 13
 * the PC League's PCL1 / PCL2): open-matches' duel_ranking_id is not it -- a PC League leg came
 * as an Amiga one and its game was hosted AMIGA (Playa, 2026-12-09). The legs' tournaments are
 * asked one after the other, each once, from leg `from` on; the legs are ready when the last
 * has answered (one that does not keeps duel_ranking_id). */
static void ask_tourna(int32_t from)
{
    int32_t i, k;
    for (i = from; i < s_legCount; i++) {
        char query[32];
        if (!s_legs[i].tournaId)
            continue;
        for (k = 0; k < i && s_legs[k].tournaId != s_legs[i].tournaId; k++)
            ;
        if (k < i)
            continue;                   /* (asked already) */
        snprintf(query, sizeof query, "id=%u", (unsigned)s_legs[i].tournaId);
        job_add(JOB_N_TOURNA, United_NewApiUrl("tournament", query), NULL, s_legs[i].tournaId);
        return;
    }
    s_legsLoaded = 1;
}

/* A tournament's knockout ties this player has open legs of: how many legs each has (the round's
 * games_per_opponent) and, of two, the other one and its score once played. A league round's
 * matches are group matches, whatever their group says. */
static void parse_ties(UnitedJson all, uint32_t tournaId)
{
    enum { ROUNDS = 64 };
    struct { uint32_t id; int32_t legs, league; } rounds[ROUNDS];
    UnitedJson list, m;
    int32_t pos = 0, n = 0, i, k;
    char t[8];
    if (United_JsonFind(all, "$.rounds", &list))
        while (n < ROUNDS && United_JsonNext(list, &pos, NULL, &m)) {
            rounds[n].id = (uint32_t)United_JsonInt(m, "$.id");
            rounds[n].legs = United_JsonInt(m, "$.games_per_opponent");
            United_JsonText(m, "$.is_league", t, sizeof t);
            rounds[n++].league = strcmp(t, "true") == 0 || strcmp(t, "1") == 0;
        }
    if (!United_JsonFind(all, "$.matches", &list))
        return;
    for (i = 0; i < s_legCount; i++)
        if (s_legs[i].tournaId == tournaId) {
            s_legs[i].tieLegs = s_legs[i].otherPlayed = 0;
            s_legs[i].otherLeg = 0;
        }
    pos = 0;
    while (United_JsonNext(list, &pos, NULL, &m)) {
        const uint32_t matchId = (uint32_t)United_JsonInt(m, "$.match_id"), legId = (uint32_t)United_JsonInt(m, "$.leg_id");
        const uint32_t round = (uint32_t)United_JsonInt(m, "$.round_id");
        for (i = 0; matchId && legId && i < s_legCount; i++) {
            OpenLeg *l = &s_legs[i];
            if (l->matchId != matchId || l->tournaId != tournaId)
                continue;
            for (k = 0; k < n && rounds[k].id != round; k++)
                ;
            if (k == n)
                continue;
            if (rounds[k].league) {
                l->group = 1;
                continue;
            }
            l->tieLegs = rounds[k].legs;
            if (l->group != 0 || l->tieLegs != 2 || legId == l->legId)
                continue;
            l->otherLeg = legId;
            United_JsonText(m, "$.is_played", t, sizeof t);
            if (strcmp(t, "true") == 0 || strcmp(t, "1") == 0) {
                char home[40];
                const int32_t a = United_JsonInt(m, "$.score_a"), b = United_JsonInt(m, "$.score_b");
                int32_t mine = United_JsonInt(m, "$.home_profile_user_id") == United_UserId();
                United_JsonText(m, "$.home_name", home, sizeof home);
                mine |= SDL_strcasecmp(home, United_UserName()) == 0;       /* (this player at home there) */
                l->otherPlayed = 1;
                l->otherMine = mine ? a : b;
                l->otherTheirs = mine ? b : a;
            }
        }
    }
}

static void srn_lines(void);
static void submit(uint32_t legId, const AccountResult *r);
static void close_session(uint32_t session);

/* A JSON string's contents: quotes and backslashes escaped, control characters dropped. */
static void json_escape(const char *in, char *out, uint32_t cap)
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

static void job_done(const Job *j, const HttpsReply *r)
{
    const int32_t ok = r->status == 200 && r->body;
    switch (j->kind) {
    case JOB_LIMITS:
        if (ok)
            Srn_ReadLimits(r->body);
        break;
    case JOB_MY_DETAIL:
        if (ok)
            parse_user(r->body, r->length, &s_me);
        s_me.failed = !s_me.have;
        srn_lines();
        break;
    case JOB_PEER_DETAIL:
        if (ok)
            parse_user(r->body, r->length, &s_peer);
        s_peer.failed = !s_peer.have;
        srn_lines();
        break;
    case JOB_MY_MATCHES:
        if (ok)
            parse_legs(r->body, r->length);
        else
            s_legsLoaded = -1;
        break;
    case JOB_CREATE: {
        char id[32];
        unsigned long mid = 0, lid = 0;
        if (ok && United_XmlText(r->body, r->body + r->length, "id", id, sizeof id) &&
            sscanf(id, "%lu-%lu", &mid, &lid) == 2 && lid) {
            s_rankedMatchId = (uint32_t)mid;
            s_rulesMatch = (uint32_t)mid;
            s_rulesLeg = (uint32_t)lid;
            s_haveRules = 1;            /* (into the rules when the lobby is open again: the joiner's) */
            fprintf(stderr, "[united] ranked match created: %lu-%lu\n", mid, lid);
            if (s_hostPending) {
                s_hostPending = 0;
                submit((uint32_t)lid, &s_hostResult);
            }
        } else {
            s_hostPending = 0;
            NetplayLobby_ChatNotice("THE SITE DID NOT CREATE THE RANKED MATCH");
            fprintf(stderr, "[united] ranked match not created (%d)\n", (int)r->status);
        }
        break;
    }
    case JOB_RANKING:
        if (ok)
            parse_ranking(r->body, r->length, (int32_t)j->legId);
        else
            s_me.failed = s_peer.failed = 1;
        if (--s_rankingsPending <= 0 && !s_me.failed) {
            s_me.have = United_UserId() > 0;
            s_peer.have = 1;            /* (not in the ranking: unranked, 1000) */
        }
        srn_lines();
        break;
    case JOB_N_CREATE:
    case JOB_N_ADDLEG:
    case JOB_N_FIRST_CREATE:
    case JOB_N_FIRST_ADDLEG: {
        UnitedJson all = { r->body, (int32_t)r->length }, legs, first;
        const int32_t before = j->kind == JOB_N_FIRST_CREATE || j->kind == JOB_N_FIRST_ADDLEG;
        int32_t pos = 0;
        uint32_t mid = 0, lid = 0;
        if (ok) {
            mid = (uint32_t)United_JsonInt(all, "$.match_id");
            if (j->kind == JOB_N_ADDLEG || j->kind == JOB_N_FIRST_ADDLEG)
                lid = (uint32_t)United_JsonInt(all, "$.leg_id");
            else if (United_JsonFind(all, "$.open_leg_ids", &legs) && United_JsonNext(legs, &pos, NULL, &first))
                lid = (uint32_t)atol(first.p);
        }
        /* The session is closed (the other player's game closed it on leaving, or it was ended on
         * the site) or gone: no leg is added to it any more (session_closed / not_found). The
         * next leg starts a new session, made with create -- the leg before the kick-off at the
         * next poll, the leg of a match just played (its result kept) now. */
        if ((j->kind == JOB_N_ADDLEG || j->kind == JOB_N_FIRST_ADDLEG) && (!mid || !lid)) {
            char status[40];
            United_JsonText(all, "$.status", status, sizeof status);
            if (strcmp(status, "session_closed") == 0 || strcmp(status, "not_found") == 0) {
                fprintf(stderr, "[united] ranked session %u is closed (%s): the next leg makes a new one\n",
                        (unsigned)s_rankedMatchId, status);
                s_rankedMatchId = s_sessionId = 0;
                if (before) {
                    s_firstAsking = 0;
                } else if (s_hostPending && s_peer.name[0]) {
                    char key[96], opp[64], form[384];
                    json_escape(United_ApiKey(), key, sizeof key);
                    json_escape(s_peer.name, opp, sizeof opp);
                    snprintf(form, sizeof form,
                             "{\"api_key\":\"%s\",\"ranking_id\":%d,\"opponent_username\":\"%s\",\"leg_count\":1}",
                             key, (int)ranking_for_style(s_hostResult.style), opp);
                    job_add(JOB_N_CREATE, United_NewApiUrl("swos-matches/create", NULL), form, 0);
                }
                break;
            }
        }
        if (before) {
            /* the leg for the next kick-off: into the rules (the joiner's), START waits for it */
            s_firstAsking = 0;
            if (mid && lid && SDL_strcasecmp(s_firstFor, s_peer.name) == 0 &&
                NetplayLobby_Rules()->mode == LOBBY_MODE_RANKED) {
                s_rankedMatchId = s_sessionId = mid;
                s_firstLeg = lid;
                s_rulesMatch = mid;
                s_rulesLeg = lid;
                s_haveRules = 1;
                fprintf(stderr, "[united] ranked leg made before the kick-off: match %u leg %u\n", (unsigned)mid,
                        (unsigned)lid);
            } else if (!mid || !lid) {
                char status[40];
                United_JsonText(all, "$.status", status, sizeof status);
                s_firstFailed = 1;          /* (made after the match instead, as before) */
                s_rulesMatch = s_rankedMatchId;
                s_rulesLeg = 0;
                s_haveRules = 1;
                fprintf(stderr, "[united] ranked leg not made before the kick-off (%d %s): after the match then\n",
                        (int)r->status, status);
            }
            break;
        }
        if (mid && lid) {
            s_rankedMatchId = s_sessionId = mid;
            s_rulesMatch = mid;
            s_rulesLeg = lid;
            s_haveRules = 1;            /* (into the rules when the lobby is open again: the joiner's) */
            fprintf(stderr, "[united] ranked leg made on swos.swosunited.com: match %u leg %u\n", (unsigned)mid,
                    (unsigned)lid);
            if (s_hostPending) {
                s_hostPending = 0;
                submit(lid, &s_hostResult);
            }
        } else {
            char status[40];
            United_JsonText(all, "$.status", status, sizeof status);
            /* (no answer to go by: asked again, the host's result kept for the leg -- or, given up
             * here, made from the menus once the lobby is left: united_outbox.c) */
            if (no_answer(r) || (r->status == 200 && !status[0]) || strcmp(status, "invalid_api_key") == 0) {
                if (strcmp(status, "invalid_api_key") != 0 && retry_later(j, (int32_t)r->status))
                    break;
                s_hostPending = 0;
                s_retryTold = 0;
                s_firstFailed = 1;      /* (the next leg comes after its match: the joiner, waiting for
                                         *  this one's, would take it for that) */
                Outbox_Release(0);
                NetplayLobby_ChatNotice("THE SITE DOES NOT ANSWER: THE MATCH SCORE IS KEPT AND SENT LATER");
                break;
            }
            s_hostPending = 0;
            Outbox_Remove(0);
            NetplayLobby_ChatNotice("THE SITE DID NOT CREATE THE RANKED MATCH");
            fprintf(stderr, "[united] ranked match not created (%d %s)\n", (int)r->status, status);
        }
        break;
    }
    case JOB_N_REPORT: {
        UnitedJson all = { r->body, (int32_t)r->length };
        char status[40];
        United_JsonText(all, "$.status", status, sizeof status);
        /* already_recorded: the leg has its result already (a report sent again after its answer
         * was lost) -- with it "same_result", whether that result is the one reported here.
         * not_found: the leg is not there, dropped or deleted when its session closed. */
        if (strcmp(status, "applied") == 0 || strcmp(status, "waiting") == 0 ||
            strcmp(status, "already_recorded") == 0) {
            UnitedJson same;
            const int32_t recorded = strcmp(status, "already_recorded") == 0;
            const int32_t differs = recorded && United_JsonFind(all, "$.same_result", &same) && same.p &&
                                    strncmp(same.p, "true", 4) != 0;
            /* (recorded: this report may be the one that applied it, its answer lost -- so this
             * player closes the session too; closing twice is harmless) */
            s_lastApplied = status[0] == 'a';
            s_retryTold = 0;
            NetplayLobby_ChatNotice(status[0] == 'w' ? "MATCH SCORE SENT, WAITING FOR THE OTHER PLAYER" :
                                    differs ? "THE SITE HAS ANOTHER SCORE FOR THIS MATCH" :
                                    recorded ? "MATCH SCORE ALREADY RECORDED" : "MATCH SCORE CONFIRMED");
            if (differs)
                fprintf(stderr, "[united] leg %u is recorded with another score than reported here\n", (unsigned)j->legId);
            if (s_doneCount < (int32_t)(sizeof s_done / sizeof s_done[0]))
                s_done[s_doneCount++] = j->legId;
            Outbox_Remove(j->legId);
        } else if (no_answer(r) || (r->status == 200 && !status[0])) {
            /* (sent again: retry_later said so -- or, given up here, from the menus: united_outbox.c) */
            if (!retry_later(j, (int32_t)r->status)) {
                s_retryTold = 0;
                Outbox_Release(j->legId);
                NetplayLobby_ChatNotice("THE SITE DOES NOT ANSWER: THE MATCH SCORE IS KEPT AND SENT LATER");
            }
        } else {
            s_retryTold = 0;
            if (strcmp(status, "invalid_api_key") == 0)
                Outbox_Release(j->legId);       /* (with the next log-in's key) */
            else
                Outbox_Remove(j->legId);
            NetplayLobby_ChatNotice(strcmp(status, "conflict") == 0 ? "THE TWO SCORES DIFFER: NOT CONFIRMED" :
                                    strcmp(status, "community_banned") == 0 ? "YOU ARE BANNED: MATCH SCORE NOT TAKEN" :
                                    strcmp(status, "invalid_api_key") == 0 ? "LOG IN AGAIN: THE MATCH SCORE IS SENT THEN" :
                                    strcmp(status, "not_found") == 0 ? "THE SITE HAS NO SUCH MATCH: SCORE NOT TAKEN" :
                                                                       "MATCH SCORE NOT CONFIRMED");
            fprintf(stderr, "[united] result for leg %u not taken (%d %s)\n", (unsigned)j->legId, (int)r->status,
                    status);
        }
        break;
    }
    case JOB_TOURNA: {
        /* view=tournament: each <round>'s <groups> count (0 a knockout round) and its matches'
         * <mid>: a leg's match in a group round is a group match, in a knockout one not; a
         * tournament with no knockout round has only group matches (SWOS 2020's
         * getNumOfGroupsAndLegs) */
        const char *q = ok ? r->body : NULL, *end = ok ? r->body + r->length : NULL, *b, *bEnd;
        int32_t i, anyKo = 0, found[MAX_LEGS];
        memset(found, -1, sizeof found);
        while (q && (b = United_XmlBlock(q, end, "round", &bEnd)) != NULL) {
            char v[16];
            int32_t ko;
            United_XmlText(b, bEnd, "groups", v, sizeof v);
            ko = atoi(v) == 0;
            anyKo |= ko;
            for (i = 0; i < s_legCount; i++) {
                char mid[24];
                snprintf(mid, sizeof mid, "<mid>%u</mid>", (unsigned)s_legs[i].matchId);
                if (s_legs[i].tournaId == j->legId && found[i] < 0) {
                    const char *hit = strstr(b, mid);
                    if (hit && hit < bEnd)
                        found[i] = !ko;
                }
            }
            q = bEnd;
        }
        for (i = 0; i < s_legCount; i++)
            if (s_legs[i].tournaId == j->legId && s_legs[i].group < 0)
                s_legs[i].group = found[i] >= 0 ? found[i] : ok && !anyKo ? 1 : -1;
        if (s_picked.tournaId == j->legId)
            for (i = 0; i < s_legCount; i++)
                if (s_legs[i].legId == s_picked.legId)
                    s_picked.group = s_legs[i].group;
        break;
    }
    case JOB_N_OPEN:
        if (ok && United_JsonOk(r->body, r->length))
            parse_legs_json(r->body, r->length);
        else
            s_legsLoaded = -1;
        break;
    case JOB_N_TOURNA: {
        UnitedJson all = { ok ? r->body : NULL, ok ? (int32_t)r->length : 0 };
        const int32_t rid = ok ? United_JsonInt(all, "$.details.ranking_id") : 0;
        int32_t i, next = s_legCount, kickoff = 0;
        if (ok) {                       /* (the tournament's KICK-OFF: Micha's option, 2026-12-15) */
            char v[8];
            United_JsonText(all, "$.details.kickoff_backwards", v, sizeof v);
            if (v[0])
                kickoff = !strcmp(v, "true") || atoi(v) > 0 ? 2 : 1;
        }
        if (kickoff && s_havePicked && s_picked.tournaId == j->legId)
            s_picked.kickoff = kickoff;
        for (i = 0; i < s_legCount; i++)
            if (s_legs[i].tournaId == j->legId) {
                if (rid > 0 && s_legs[i].rankingId != rid) {
                    fprintf(stderr, "[united] leg %u: ranking %d (its tournament's), not %d\n",
                            (unsigned)s_legs[i].legId, (int)rid, (int)s_legs[i].rankingId);
                    s_legs[i].rankingId = rid;
                }
                if (kickoff)
                    s_legs[i].kickoff = kickoff;
                if (next == s_legCount)
                    next = i + 1;       /* (after its first leg: the order they are asked in) */
            }
        if (rid <= 0)
            fprintf(stderr, "[united] tournament %u: no ranking (%d)\n", (unsigned)j->legId, (int)r->status);
        if (ok)
            parse_ties(all, j->legId);
        ask_tourna(next);
        break;
    }
    case JOB_N_CLOSE: {
        UnitedJson all = { r->body, (int32_t)r->length };
        char status[40];
        United_JsonText(all, "$.status", status, sizeof status);
        fprintf(stderr, "[united] ranked session closed: %s\n", status);
        break;
    }
    case JOB_SUBMIT: {
        char msg[64];
        if (ok && United_XmlText(r->body, r->body + r->length, "message", msg, sizeof msg) &&
            SDL_strcasecmp(msg, "Saved") == 0) {
            s_retryTold = 0;
            NetplayLobby_ChatNotice("MATCH SCORE CONFIRMED");
            if (s_doneCount < (int32_t)(sizeof s_done / sizeof s_done[0]))
                s_done[s_doneCount++] = j->legId;
        } else if ((no_answer(r) || (ok && !United_XmlText(r->body, r->body + r->length, "message", msg, sizeof msg))) &&
                   retry_later(j, (int32_t)r->status)) {
            /* (sent again: no answer, or a reply that is not the site's scorecard) */
        } else {
            s_retryTold = 0;
            NetplayLobby_ChatNotice("MATCH SCORE NOT CONFIRMED");
            fprintf(stderr, "[united] result for leg %u not taken (%d): %.120s\n", (unsigned)j->legId,
                    (int)r->status, r->body ? r->body : "");
        }
        break;
    }
    }
}

static void jobs_pump(void)
{
    HttpsReply r;
    if (s_running) {
        if (!Https_TakeAsync(s_jobTicket, &r))
            return;
        s_running = 0;
        fprintf(stderr, "[united] job %d: %d\n", (int)s_current.kind, (int)r.status);
        job_done(&s_current, &r);
        Https_Free(&r);
    }
    later_due(SDL_GetTicks() | 1);
    if (!s_jobCount)
        return;
    s_current = s_jobs[0];
    if (getenv("SWOS_UNITED_DRY_RUN") && (s_current.kind == JOB_N_CREATE || s_current.kind == JOB_N_ADDLEG ||
                                          s_current.kind == JOB_N_FIRST_CREATE || s_current.kind == JOB_N_FIRST_ADDLEG ||
                                          s_current.kind == JOB_N_REPORT || s_current.kind == JOB_N_CLOSE)) {
        /* The same for the new site: the body without its api_key, and a made-up answer. */
        static uint32_t dryNewLeg = 800000;
        const char *body = strchr(s_current.form, ',');
        char reply[160];
        fprintf(stderr, "[united] dry run: %s {%s\n", strrchr(s_current.url, '/') + 1, body ? body + 1 : "}");
        if (s_current.kind == JOB_N_CREATE || s_current.kind == JOB_N_FIRST_CREATE)
            snprintf(reply, sizeof reply, "{\"status\":\"ok\",\"match_id\":700001,\"leg_ids\":[%u],"
                     "\"open_leg_ids\":[%u],\"created\":true,\"legs_added\":1}", (unsigned)(dryNewLeg + 1),
                     (unsigned)(dryNewLeg + 1));
        else if (s_current.kind == JOB_N_ADDLEG || s_current.kind == JOB_N_FIRST_ADDLEG)
            snprintf(reply, sizeof reply, "{\"status\":\"ok\",\"match_id\":700001,\"leg_id\":%u}",
                     (unsigned)(dryNewLeg + 1));
        else if (s_current.kind == JOB_N_REPORT)
            snprintf(reply, sizeof reply, "{\"status\":\"%s\"}", s_host ? "waiting" : "applied");
        else
            snprintf(reply, sizeof reply, "{\"status\":\"closed\",\"match_id\":700001}");
        if (s_current.kind == JOB_N_CREATE || s_current.kind == JOB_N_ADDLEG ||
            s_current.kind == JOB_N_FIRST_CREATE || s_current.kind == JOB_N_FIRST_ADDLEG)
            dryNewLeg++;
        r.status = 200;
        r.body = reply;
        r.length = (uint32_t)strlen(reply);
        {   /* SWOS_UNITED_DRY_FAIL=<n>: the first n requests get no answer (a test of sending again) */
            static int32_t failed;
            const char *n = getenv("SWOS_UNITED_DRY_FAIL");
            if (n && failed < atoi(n)) {
                failed++;
                r.status = 0;
                r.body = NULL;
                r.length = 0;
            }
        }
        memmove(&s_jobs[0], &s_jobs[1], (size_t)(s_jobCount - 1) * sizeof s_jobs[0]);
        s_jobCount--;
        job_done(&s_current, &r);
        return;
    }
    if (getenv("SWOS_UNITED_DRY_RUN") && (s_current.kind == JOB_CREATE || s_current.kind == JOB_SUBMIT)) {
        /* A test that must not change the site's rankings: what would have gone, without the
         * password or the site's key, and the answer the site gives when it takes it. */
        static uint32_t dryLeg = 900000;
        char shown[384], *cut, reply[96];
        snprintf(shown, sizeof shown, "%s", s_current.kind == JOB_SUBMIT ? s_current.form : s_current.url);
        if ((cut = strstr(shown, s_current.kind == JOB_SUBMIT ? "&username=" : "&hash=")) != NULL)
            *cut = 0;
        fprintf(stderr, "[united] dry run: %s %s\n", s_current.kind == JOB_SUBMIT ? "matchleginsert" : "matchcreate",
                s_current.kind == JOB_SUBMIT ? shown : strstr(shown, "format="));
        if (s_current.kind == JOB_SUBMIT)
            snprintf(reply, sizeof reply, "<scorecard><message>Saved</message></scorecard>");
        else
            snprintf(reply, sizeof reply, "<match><id>%u-%u</id></match>",
                     (unsigned)(s_rankedMatchId ? s_rankedMatchId : 1), (unsigned)++dryLeg);
        r.status = 200;
        r.body = reply;
        r.length = (uint32_t)strlen(reply);
        memmove(&s_jobs[0], &s_jobs[1], (size_t)(s_jobCount - 1) * sizeof s_jobs[0]);
        s_jobCount--;
        job_done(&s_current, &r);
        return;
    }
    if (Https_StartAsync(s_current.url, s_current.form[0] ? s_current.form : NULL, &s_jobTicket) != 0)
        return;                         /* (the slot is busy: next frame) */
    memmove(&s_jobs[0], &s_jobs[1], (size_t)(s_jobCount - 1) * sizeof s_jobs[0]);
    s_jobCount--;
    s_running = 1;
}

static void ask_limits(void)
{
    if (!Srn_HaveLimits())
        job_add(JOB_LIMITS, "https://swos.swosunited.com/swos2020/login_check.php", NULL, 0);
}

static void ask_user(JobKind kind, const char *name)
{
    char up[32], esc[96], query[160];
    uint32_t i;
    for (i = 0; name[i] && i < sizeof up - 1; i++)
        up[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 'a' + 'A' : name[i]);
    up[i] = 0;
    Https_Escape(up, esc, sizeof esc);
    snprintf(query, sizeof query, "usr=%s&format=xml", esc);
    job_add(kind, United_ApiUrl("userdetail", query), NULL, 0);
}

static void ask_legs(void)
{
    char query[64];
    if (United_NewSite()) {
        char key[96], form[160];
        json_escape(United_ApiKey(), key, sizeof key);
        snprintf(form, sizeof form, "{\"api_key\":\"%s\"}", key);
        s_legsLoaded = 0;
        job_add(JOB_N_OPEN, United_NewApiUrl("open-matches", NULL), form, 0);
        return;
    }
    snprintf(query, sizeof query, "uid=%d&format=xml", (int)United_UserId());
    s_legsLoaded = 0;
    job_add(JOB_MY_MATCHES, United_ApiUrl("matches", query), NULL, 0);
}

/* The new site: the three rankings in full, for this player's SRN and the other's. */
static void ask_rankings(void)
{
    static const int32_t ids[3] = { 5, 13, 8 };
    int32_t i;
    s_rankingsPending = 0;
    for (i = 0; i < 3; i++) {
        char query[48];
        snprintf(query, sizeof query, "ranking_id=%d", (int)ids[i]);
        job_add(JOB_RANKING, United_NewApiUrl("rankings/users", query), NULL, (uint32_t)ids[i]);
        s_rankingsPending++;
    }
}

/* ---- the SRN, and whether a ranked match may be played ---- */

static void srn_lines(void)
{
    const LobbyRules *rules = NetplayLobby_Rules();
    char line[64];
    if (s_srnTold)
        return;
    if (s_me.failed || s_peer.failed) {         /* (the site did not say: no ranked match) */
        s_srnTold = 1;
        if (s_host && rules->mode == LOBBY_MODE_RANKED) {
            LobbyRules r = *rules;
            NetplayLobby_ChatNotice("COULD NOT CHECK THE SRN");
            NetplayLobby_ChatNotice("CONTINUE TO PLAY FRIENDLY");
            r.mode = LOBBY_MODE_FRIENDLY;
            NetplayLobby_SetRules(&r);
        }
        return;
    }
    if (!s_me.have || !s_peer.have)
        return;
    s_srnTold = 1;
    snprintf(line, sizeof line, "SRN OF %s : %d", United_UserName(), (int)srn_for_style(&s_me));
    NetplayLobby_ChatNotice(line);
    snprintf(line, sizeof line, "SRN OF %s : %d", s_peer.name, (int)srn_for_style(&s_peer));
    NetplayLobby_ChatNotice(line);
    if (s_host && rules->mode == LOBBY_MODE_RANKED &&
        !Srn_RankedAllowed(srn_for_style(&s_me), srn_for_style(&s_peer), style_ranking())) {
        LobbyRules r = *rules;
        int32_t apart, free;
        Srn_Limits(&apart, &free);
        snprintf(line, sizeof line, "SRN DIFF CANNOT EXCEED %d", (int)apart);
        NetplayLobby_ChatNotice(line);
        NetplayLobby_ChatNotice("CONTINUE TO PLAY FRIENDLY");
        r.mode = LOBBY_MODE_FRIENDLY;
        NetplayLobby_SetRules(&r);
    }
}

/* ---- OPEN: openLobbyMenu ---- */

static int32_t s_choice, s_notSigned, s_waitLegs, s_noKeys;
static const char *s_banned;            /* the mode HOST A MATCH has just refused this player, or NULL */
/* LEAGUE / CUP's match, picked on SWOS 2020's tournaInfoMenu before the game is opened */
static OpenLeg  s_picked;
static int32_t  s_havePicked, s_pickTold;
static void     pick_match(void);
static char    s_desc[4][56];

static MenuEntry *entry_at(int32_t ordinal) { return CalcMenuEntryAddress((uint16_t)ordinal); }

static void open_url(const char *url)
{
    if (url)
        Platform_OpenUrl(url);          /* (says so in the log when it cannot) */
}

static void openLobbyMenu_layout(void)
{
    static uint16_t headerX, headerW;
    MenuEntry *header = entry_at(OpenLobbyMenu_header);
    int32_t i;
    if (!headerW) {
        headerX = header->x;
        headerW = header->dwWidth;
    }
    if (s_notSigned) {
        extern uint8_t _currentMenu[];
        Menu *menu = (Menu *)_currentMenu;
        header->fg = (uintptr_t)"LEAGUE / TOURNAMENT";
        header->dwWidth = 120;                  /* (the title is longer than HOST A MATCH's box) */
        header->x = (uint16_t)(headerX + headerW / 2 - 60);
        entry_at(OpenLobbyMenu_friendly)->isInvisible = 1;
        if (menu->selectedEntry == entry_at(OpenLobbyMenu_friendly))
            menu->selectedEntry = entry_at(OpenLobbyMenu_ranked);
        entry_at(OpenLobbyMenu_ranked)->fg = (uintptr_t)"ONLINE LEAGUES";
        entry_at(OpenLobbyMenu_leagueAndTournament)->fg = (uintptr_t)"JOIN DISCORD TO APPLY";
        snprintf(s_desc[0], sizeof s_desc[0], "YOU ARE CURRENTLY NOT SIGNED FOR");
        snprintf(s_desc[1], sizeof s_desc[1], "TOURNAMENTS OR ONLINE LEAGUES.");
        snprintf(s_desc[2], sizeof s_desc[2], "DO YOU WANT TO JOIN AND COMPETE?");
        snprintf(s_desc[3], sizeof s_desc[3], "HERE ARE SOME LINKS FOR YOU.");
    } else {
        header->fg = (uintptr_t)"HOST A MATCH";
        header->x = headerX;
        header->dwWidth = headerW;
        entry_at(OpenLobbyMenu_friendly)->isInvisible = 0;
        entry_at(OpenLobbyMenu_ranked)->fg = (uintptr_t)"RANKED MATCH";
        entry_at(OpenLobbyMenu_leagueAndTournament)->fg = (uintptr_t)"LEAGUE / CUP";
        if (s_waitLegs) {
            snprintf(s_desc[0], sizeof s_desc[0], "%s", "");
            snprintf(s_desc[1], sizeof s_desc[1], "LOOKING FOR YOUR LEAGUE AND CUP MATCHES...");
            s_desc[2][0] = s_desc[3][0] = 0;
        } else if (s_banned) {                  /* (SWOS 2020's showFeatureNotAvailableMessage) */
            snprintf(s_desc[0], sizeof s_desc[0], "%s", "");
            snprintf(s_desc[1], sizeof s_desc[1], "YOU ARE BANNED FROM %s.", s_banned);
            snprintf(s_desc[2], sizeof s_desc[2], "PLEASE CONTACT THE SITE MANAGER.");
            s_desc[3][0] = 0;
        } else if (s_noKeys) {                  /* (RANKED MATCH pressed in a build without the keys) */
            snprintf(s_desc[0], sizeof s_desc[0], "THIS BUILD CANNOT HOST RANKED MATCHES:");
            snprintf(s_desc[1], sizeof s_desc[1], "IT WAS MADE WITHOUT SENSIBLESOCCER.DE'S KEYS.");
            snprintf(s_desc[2], sizeof s_desc[2], "YOU CAN STILL JOIN A RANKED MATCH");
            snprintf(s_desc[3], sizeof s_desc[3], "THAT ANOTHER PLAYER HOSTS.");
        } else {
            int32_t apart, free;
            Srn_Limits(&apart, &free);
            snprintf(s_desc[0], sizeof s_desc[0], "RANKED MATCHES:");
            snprintf(s_desc[1], sizeof s_desc[1], "THE SRN GAP MUST NOT EXCEED %d,", (int)apart);
            snprintf(s_desc[2], sizeof s_desc[2], "UNLESS BOTH PLAYERS HAVE %d OR MORE.", (int)free);
            snprintf(s_desc[3], sizeof s_desc[3], "PLAYERS OUTSIDE THIS LIMIT CANNOT JOIN.");
        }
    }
    for (i = 0; i < 4; i++)
        entry_at(OpenLobbyMenu_description1 + i)->fg = (uintptr_t)s_desc[i];
}

static void openLobbyMenu_OnInit(void)
{
    ask_limits();
    openLobbyMenu_layout();
}

static void openLobbyMenu_OnDraw(void)
{
    /* MATCH MAKING is not drawn while OPEN is up, and its OnDraw is what pumps the client:
     * unpumped, the server's pings went unanswered and it dropped this player while they
     * were choosing (hostGameMessageMenu_OnDraw does the same). Nothing left to host for:
     * back to MATCH MAKING, which says SERVER: OFFLINE. */
    MmClient_Poll();
    if (MmClient_State() != MM_CONNECTED) {
        s_choice = -1;
        SetExitMenuFlag();
        return;
    }
    jobs_pump();
    if (s_waitLegs && s_legsLoaded) {
        s_waitLegs = 0;
        if (s_legsLoaded > 0 && s_legCount > 0) {
            pick_match();                       /* (SWOS 2020's selectMatchFromTourney) */
            if (s_havePicked) {
                s_choice = LOBBY_MODE_LEAGUE;
                SetExitMenuFlag();
            }
        } else {
            s_notSigned = 1;
        }
    }
    openLobbyMenu_layout();
}

static void selectFriendly(void)
{
    s_banned = United_Banned(United_UserName(), "FRIENDLY MATCHES") ? "FRIENDLY MATCHES" : NULL;
    if (s_banned)
        return;
    s_choice = LOBBY_MODE_FRIENDLY;
    SetExitMenuFlag();
}

static void selectRanked(void)
{
    if (s_notSigned) {
        open_url(Account_Url(ACCOUNT_LINK_LEAGUES));
        return;
    }
    s_banned = United_Banned(United_UserName(), "RANKED MATCHES") ? "RANKED MATCHES" : NULL;
    if (s_banned)
        return;
    if (!United_NewSite() && !UNITED_RANKED_CREATE_KEY[0]) {     /* (a build without the old site's keys) */
        s_noKeys = 1;                           /* (said by openLobbyMenu_layout, which redraws the lines) */
        return;
    }
    s_choice = LOBBY_MODE_RANKED;
    SetExitMenuFlag();
}

static void selectLeagueAndTournament(void)
{
    if (s_notSigned) {
        open_url(Account_Url(ACCOUNT_LINK_DISCORD));
        return;
    }
    if (s_waitLegs)
        return;
    s_banned = NULL;                    /* (a ban from the others is not from league and cup matches) */
    s_waitLegs = 1;
    ask_legs();
}

static void selectExitOpenLobby(void)
{
    s_choice = -1;
    SetExitMenuFlag();
}

int32_t Account_ChosenStyle(void)
{
    if (s_choice != LOBBY_MODE_LEAGUE || !s_havePicked)
        return -1;
    return s_picked.rankingId == 13 ? GAMEPLAY_DOS : s_picked.rankingId == 8 ? GAMEPLAY_XBLA : GAMEPLAY_AMIGA;
}

/* The selected league / cup leg, if it is known here. */
static const OpenLeg *current_leg(void)
{
    const LobbyRules *rules = NetplayLobby_Rules();
    int32_t i;
    if (rules->mode != LOBBY_MODE_LEAGUE || !rules->legId)
        return NULL;
    for (i = 0; i < s_legCount; i++)
        if (s_legs[i].legId == rules->legId)
            return &s_legs[i];
    return s_havePicked && s_picked.legId == rules->legId ? &s_picked : NULL;
}

int32_t Account_CupLocked(void)
{
    const OpenLeg *l = current_leg();
    return l && l->group == 1;
}

int32_t Account_KickoffRule(void)
{
    const OpenLeg *l = current_leg();
    return l && l->kickoff ? l->kickoff - 1 : -1;
}

int32_t Account_PlayerInfo(const char *name, char *country, uint32_t cap, int32_t *srn)
{
    const Player *p = !name ? NULL : SDL_strcasecmp(name, United_UserName()) == 0 ? &s_me :
                      SDL_strcasecmp(name, s_peer.name) == 0 ? &s_peer : NULL;
    if (!p || !p->have)
        return 0;
    snprintf(country, cap, "%s", p->country);
    *srn = srn_in(p, style_ranking());
    return 1;
}

const char *Account_MatchOpponent(void)
{
    if (s_choice != LOBBY_MODE_LEAGUE || !s_havePicked)
        return 0;
    return SDL_strcasecmp(s_picked.home, United_UserName()) == 0 ? s_picked.away : s_picked.home;
}

int32_t Account_JoinAllowed(const char *name)
{
    const char *opp;
    /* A joiner's game cannot see what a game is for (the matchmaker keeps no such thing), so SWOS
     * 2020's check at JOIN is made here, by the game they ask to join. */
    if ((s_choice == LOBBY_MODE_RANKED && United_Banned(name, "RANKED MATCHES")) ||
        (s_choice == LOBBY_MODE_FRIENDLY && United_Banned(name, "FRIENDLY MATCHES"))) {
        fprintf(stderr, "[united] %s is banned from this kind of match\n", name);
        return 0;
    }
    /* (RANKED MATCH in XBLA opens a friendly until its ranking is played for: online_menus.c host_in_style) */
    if (s_choice == LOBBY_MODE_RANKED && _gGameplayStyle != GAMEPLAY_XBLA && !Srn_MayPlay(name, _gGameplayStyle)) {
        static char told[40];               /* (asked each frame the request is there) */
        if (name && strcmp(told, name) != 0) {
            snprintf(told, sizeof told, "%s", name);
            fprintf(stderr, "[united] %s is too far away for a ranked match\n", name);
        }
        return 0;
    }
    if (s_choice != LOBBY_MODE_LEAGUE || !s_havePicked || !name)
        return 1;
    opp = SDL_strcasecmp(s_picked.home, United_UserName()) == 0 ? s_picked.away : s_picked.home;
    return SDL_strcasecmp(name, opp) == 0;
}

int32_t Account_ChooseMode(void)
{
    s_choice = -1;
    s_notSigned = s_waitLegs = s_noKeys = 0;
    s_banned = NULL;
    s_havePicked = 0;
    OnlineMenus_Show("swos2020/openLobbyMenu");
    return s_choice;
}

/* ---- the lobby ---- */

static uint32_t s_cupMatch;             /* the tie the lobby's rules were last made for */
static LobbyRules s_cupKept;            /* (and its leg and first score, should CUP be pressed) */

void Account_LobbyOpened(int32_t host)
{
    s_host = host;
    s_srnTold = 0;
    s_testSelected = 0;
    s_haveRules = 0;
    s_guestWaiting = 0;
    s_hostPending = 0;
    s_firstLeg = 0;
    s_firstAsking = s_firstFailed = 0;
    s_firstFor[0] = 0;
    s_kickLeg = 0;
    s_rankedMatchId = 0;
    s_rankedLegs = 0;
    s_sessionId = 0;
    s_lastApplied = s_rankingsAsked = 0;
    memset(&s_peer, 0, sizeof s_peer);
    memset(&s_me, 0, sizeof s_me);
    s_me.srnAmiga = s_me.srnPC = s_me.srnXbla = s_peer.srnAmiga = s_peer.srnPC = s_peer.srnXbla = UNRANKED;
    ask_limits();
    if (!United_NewSite())
        ask_user(JOB_MY_DETAIL, United_UserName());
    ask_legs();
    s_pickTold = 0;
    s_cupMatch = 0;
    if (host && s_havePicked && NetplayLobby_Rules()->mode == LOBBY_MODE_LEAGUE) {
        s_rulesMatch = s_picked.matchId;        /* (into the rules once the lobby is open: LobbyPoll) */
        s_rulesLeg = s_picked.legId;
        s_haveRules = 1;
        fprintf(stderr, "[united] hosting %s: match %u leg %u, %s v %s\n", s_picked.tournament,
                (unsigned)s_picked.matchId, (unsigned)s_picked.legId, s_picked.home, s_picked.away);
    }
}

void Account_LobbyPeer(const char *name)
{
    char *c;
    if ((s_firstLeg || s_firstAsking) && !s_rankedLegs && SDL_strcasecmp(name, s_firstFor) != 0) {
        /* another opponent before anything was played: the session made against the last one is
         * not theirs -- closed (it has nothing to lose), and one made against them instead */
        if (s_host && s_rankedMatchId)
            close_session(s_rankedMatchId);
        s_firstLeg = 0;
        s_firstAsking = s_firstFailed = 0;
        s_rankedMatchId = s_sessionId = 0;
        if (s_host) {
            s_rulesMatch = s_rulesLeg = 0;
            s_haveRules = 1;
        }
    }
    snprintf(s_peer.name, sizeof s_peer.name, "%s", name);
    for (c = s_peer.name; *c; c++)      /* (the lobby shows the account's spelling; the site's is small) */
        if (*c >= 'A' && *c <= 'Z')
            *c = (char)(*c - 'A' + 'a');
    if (!United_NewSite()) {
        ask_user(JOB_PEER_DETAIL, s_peer.name);
    } else if (!s_rankingsAsked) {
        s_rankingsAsked = 1;
        ask_rankings();
    }
}

/* The new site's ranked session closed: its Elo counted, each leg without a result deleted. */
static void close_session(uint32_t session)
{
    char key[96], form[200];
    json_escape(United_ApiKey(), key, sizeof key);
    snprintf(form, sizeof form, "{\"api_key\":\"%s\",\"match_id\":%u}", key, (unsigned)session);
    job_add(JOB_N_CLOSE, United_NewApiUrl("swos-matches/close", NULL), form, 0);
}

/* Leaving the lobby: the new site's ranked session closed (its Elo is counted only then) by the
 * player whose report applied the last leg, and whatever is still queued sent first -- up to a
 * few seconds, the lobby's link already finished with. */
void Account_LobbyClosed(void)
{
    const uint32_t session = s_sessionId ? s_sessionId : NetplayLobby_Rules()->matchId;
    int32_t closes;
    uint32_t waited = 0;
    /* The results first, the close after them: closing deletes each leg of the session that has
     * no report yet, so a close that overtook a report would lose that match. What waited to be
     * sent again goes once more, now; a report still unanswered after that leaves the session
     * open (the site closes nothing on its own that has a result to come): united_outbox.c closes it
     * once it has sent that. */
    later_due(0);
    while ((s_jobCount || s_running) && waited < 8000) {
        jobs_pump();
        SDL_Delay(10);
        waited += 10;
    }
    /* (asked after the results went: the report sent just now may be the one that applied its leg) */
    /* (or by the host whose session has only the leg made for a kick-off that never came) */
    closes = United_NewSite() && session && NetplayLobby_Rules()->mode == LOBBY_MODE_RANKED &&
             (s_lastApplied || (s_host && s_firstLeg && !s_rankedLegs));
    if (closes && !s_laterCount && !s_jobCount && !s_running && !Outbox_HasSession(session) && !s_hostPending) {
        close_session(session);
        while ((s_jobCount || s_running) && waited < 8000) {
            jobs_pump();
            SDL_Delay(10);
            waited += 10;
        }
    } else if (closes)
        fprintf(stderr, "[united] session %u not closed: a result is still unanswered\n", (unsigned)session);
    if (s_laterCount || s_jobCount)
        fprintf(stderr, "[united] the lobby is left with %d request(s) unanswered\n", (int)(s_laterCount + s_jobCount));
    Outbox_ReleaseAll();                /* (a result among them is sent from the menus) */
    s_laterCount = 0;
    s_retryTold = s_gateTold = 0;
    s_sessionId = 0;
    s_lastApplied = 0;
}

/* A ranked match's leg made before its kick-off: the new site's, when both players' builds can
 * (an older one takes a leg id in the rules after a match for the match just played). */
static int32_t leg_first(void)
{
    return United_NewSite() && NetplayLobby_Rules()->mode == LOBBY_MODE_RANKED &&
           NetplayLobby_BothHave(LOBBY_FEATURE_RANKED_LEG_FIRST);
}

/* host: the leg for the next kick-off, once the ranked match may be played (the SRNs) and the
 * last one's result is in -- the session made with the first, a leg added to it for each after */
static void ask_leg_first(void)
{
    char key[96], opp[64], form[384];
    if (!s_host || !leg_first() || NetplayLobby_State() != LOBBY_OPEN)
        return;
    if (s_firstLeg) {
        /* made already: back into the rules if they lost it (LEAGUE / CUP picked in between) */
        if (NetplayLobby_Rules()->legId != s_firstLeg && !s_haveRules) {
            s_rulesMatch = s_rankedMatchId;
            s_rulesLeg = s_firstLeg;
            s_haveRules = 1;
        }
        return;
    }
    if (!s_srnTold || !s_peer.name[0] || s_firstAsking || s_firstFailed || Account_ResultPending())
        return;
    json_escape(United_ApiKey(), key, sizeof key);
    json_escape(s_peer.name, opp, sizeof opp);
    snprintf(s_firstFor, sizeof s_firstFor, "%s", s_peer.name);
    if (!s_rankedMatchId) {
        snprintf(form, sizeof form, "{\"api_key\":\"%s\",\"ranking_id\":%d,\"opponent_username\":\"%s\",\"leg_count\":1}",
                 key, (int)style_ranking(), opp);
        job_add(JOB_N_FIRST_CREATE, United_NewApiUrl("swos-matches/create", NULL), form, 0);
    } else {
        snprintf(form, sizeof form, "{\"api_key\":\"%s\",\"match_id\":%u}", key, (unsigned)s_rankedMatchId);
        job_add(JOB_N_FIRST_ADDLEG, United_NewApiUrl("swos-matches/add-leg", NULL), form, 0);
    }
    s_firstAsking = 1;
}

static int32_t open_legs_of(uint32_t matchId);

/* The score of a tie's other leg, if it has been played: this player's goals and the other's. */
static int32_t other_score(const OpenLeg *l, int32_t *a, int32_t *b)
{
    const OpenLeg *other = NULL;
    OutboxResult own;
    int32_t i;
    for (i = 0; i < s_legCount; i++)    /* (still open on the site) */
        if (s_legs[i].matchId == l->matchId && s_legs[i].legId != l->legId)
            other = &s_legs[i];
    if (l->otherPlayed) {
        *a = l->otherMine;
        *b = l->otherTheirs;
    } else if (Outbox_Played(other ? other->legId : l->otherLeg, &own)) {
        *a = own.mine[0];
        *b = own.theirs[0];
    } else if (other && other->reported) {
        *a = other->repMine;
        *b = other->repTheirs;
    } else {
        return 0;
    }
    return 1;
}

/* A knockout tie's cup rules, the host's: one leg is settled by extra time and penalties; of two,
 * the first may end level and the second goes to the aggregate. Which of the two is played first
 * is the players' choice (the site lists the higher leg id first), and the second may come in
 * another lobby, on another day: the first one's score is the site's, or this player's own while
 * the site has not confirmed it. Within a lobby NetplayLobby_MatchPlayed moves the tie on. */
static void cup_rules(const OpenLeg *l)
{
    const int32_t legs = l->tieLegs ? l->tieLegs : open_legs_of(l->matchId);
    const int32_t fresh = s_cupMatch != l->matchId;
    int32_t first1 = 0, first2 = 0;
    LobbyRules r = *NetplayLobby_Rules();
    char line[64];
    if (!s_legsLoaded || (legs != 2 && l->tieLegs != 1))
        return;                         /* (not known yet, or a best of more: the host's CUP) */
    if (!fresh && r.legs == legs) {
        s_cupKept = r;
        return;
    }
    if (legs == 1) {
        r.leg = 1;
    } else if (!fresh) {
        r.leg = s_cupKept.leg;
        r.firstLeg1 = s_cupKept.firstLeg1;
        r.firstLeg2 = s_cupKept.firstLeg2;
    } else if (other_score(l, &first1, &first2)) {
        r.leg = 2;                      /* (player 1 is the host: this player) */
        r.firstLeg1 = (uint16_t)first1;
        r.firstLeg2 = (uint16_t)first2;
    } else {
        r.leg = 1;
        r.firstLeg1 = r.firstLeg2 = 0;
    }
    r.legs = (uint16_t)legs;
    {   /* (other legs start the tie at its first: the format, then the leg) */
        LobbyRules format = r;
        format.leg = 1;
        NetplayLobby_SetRules(&format);
        format = *NetplayLobby_Rules();
        r.tieBreak = format.tieBreak;
        NetplayLobby_SetRules(&r);
    }
    s_cupMatch = l->matchId;
    s_cupKept = *NetplayLobby_Rules();
    if (!fresh)
        return;
    if (legs == 1)
        snprintf(line, sizeof line, "KNOCKOUT MATCH: A DRAW GOES TO EXTRA TIME AND PENALTIES");
    else if (r.leg == 2)
        snprintf(line, sizeof line, "KNOCKOUT MATCH, 2ND LEG: THE FIRST ENDED %u-%u", (unsigned)r.firstLeg1,
                 (unsigned)r.firstLeg2);
    else
        snprintf(line, sizeof line, "KNOCKOUT MATCH, 1ST OF 2 LEGS");
    NetplayLobby_ChatNotice(line);
    fprintf(stderr, "[united] match %u leg %u: a tie of %d, its leg %u, first %u-%u\n", (unsigned)l->matchId,
            (unsigned)l->legId, (int)legs, (unsigned)r.leg, (unsigned)r.firstLeg1, (unsigned)r.firstLeg2);
}

void Account_LobbyPoll(void)
{
    const LobbyRules *rules = NetplayLobby_Rules();
    jobs_pump();
    ask_leg_first();
    /* a league / cup leg: whether it is a group match, from its tournament (the old site's
     * legs do not say), once a tournament; then a group match plays no cup */
    {
        static uint32_t asked[8];
        const OpenLeg *l = current_leg();
        int32_t i;
        if (l && l->group < 0 && l->tournaId && !United_NewSite()) {
            for (i = 0; i < 8 && asked[i] && asked[i] != l->tournaId; i++)
                ;
            if (i < 8 && !asked[i]) {
                char query[48];
                asked[i] = l->tournaId;
                snprintf(query, sizeof query, "id=%u&format=xml", (unsigned)l->tournaId);
                job_add(JOB_TOURNA, United_ApiUrl("tournament", query), NULL, l->tournaId);
            }
        }
        if (s_host && NetplayLobby_State() == LOBBY_OPEN && Account_CupLocked() && rules->legs != 0) {
            LobbyRules r = *rules;
            r.legs = 0;
            NetplayLobby_SetRules(&r);
            fprintf(stderr, "[united] a group match: the cup is off\n");
        }
        if (s_host && NetplayLobby_State() == LOBBY_OPEN && rules->mode == LOBBY_MODE_LEAGUE && l && l->group == 0 &&
            !done(l->legId))
            cup_rules(l);
        /* the competition's KICK-OFF, when it says: the host's row follows it, greyed (online_menus.c) */
        if (s_host && NetplayLobby_State() == LOBBY_OPEN && rules->mode == LOBBY_MODE_LEAGUE && l && l->kickoff &&
            ((rules->switches & NETPLAY_SW_KICKOFF_BACK) != 0) != (l->kickoff == 2)) {
            LobbyRules r = *rules;
            r.switches ^= NETPLAY_SW_KICKOFF_BACK;
            NetplayLobby_SetRules(&r);
            NetplayLobby_ChatNotice(l->kickoff == 2 ? "KICK-OFF: ANY WAY (THE COMPETITION'S RULE)"
                                                    : "KICK-OFF: FORWARDS (THE COMPETITION'S RULE)");
            fprintf(stderr, "[united] tournament %u: kick-off %s\n", (unsigned)l->tournaId,
                    l->kickoff == 2 ? "any way" : "forwards");
        }
    }
    /* SWOS_UNITED_TEST_SELECT: a test's host presses SELECT MATCH once it can */
    if (getenv("SWOS_UNITED_TEST_SELECT") && s_host && rules->mode == LOBBY_MODE_LEAGUE && !rules->legId &&
        s_legsLoaded > 0 && s_peer.name[0] && !s_testSelected) {
        s_testSelected = 1;
        Account_SelectMatch();
    }
    /* host: a ranked match the site has just made, into the rules -- the joiner's ids */
    if (s_host && s_haveRules && NetplayLobby_State() == LOBBY_OPEN) {
        LobbyRules r = *rules;
        s_haveRules = 0;
        r.matchId = s_rulesMatch;
        r.legId = s_rulesLeg;
        NetplayLobby_SetRules(&r);
        if (rules->mode == LOBBY_MODE_LEAGUE)
            NetplayLobby_ChatNotice(!s_rulesLeg ? "NO OPEN MATCH LEFT BETWEEN YOU" :
                                    s_rulesNext ? "NEXT MATCH SELECTED" : "MATCH SELECTED");
        s_rulesNext = 0;
        if (!s_rulesLeg)
            s_testSelected = 0;                 /* (SWOS_UNITED_TEST_SELECT: the host picks again) */
    }
    /* joiner: the leg id of the ranked match just played arrives with the host's rules */
    if (!s_host && s_guestWaiting && rules->mode == LOBBY_MODE_RANKED && rules->legId &&
        rules->legId != s_guestLegBefore) {
        s_guestWaiting = 0;
        if (rules->matchId)
            s_sessionId = rules->matchId;
        submit(rules->legId, &s_guestResult);
    }
}

/* The last match's result is not confirmed yet: its match is being made on the site, its report
 * is on its way or being sent again, or the joiner still waits for the leg from the host (three
 * minutes at most: the host may have given up). No new match until then -- the host's START
 * (Account_LobbyCanStart) and each player's ready (online_menus.c become_ready). */
static int32_t is_result_job(JobKind k)
{
    return k == JOB_CREATE || k == JOB_N_CREATE || k == JOB_N_ADDLEG || k == JOB_SUBMIT || k == JOB_N_REPORT;
}
int32_t Account_ResultPending(void)
{
    int32_t i;
    if (s_hostPending || (s_guestWaiting && SDL_GetTicks() - s_guestSince < 180000))
        return 1;
    if (s_running && is_result_job(s_current.kind))
        return 1;
    for (i = 0; i < s_jobCount; i++)
        if (is_result_job(s_jobs[i].kind))
            return 1;
    for (i = 0; i < s_laterCount; i++)
        if (is_result_job(s_later[i].job.kind))
            return 1;
    return 0;
}

/* START waits for the last match's result to be confirmed, for the SRN check of a ranked match,
 * and for SELECT MATCH of a league one. */
int32_t Account_LobbyCanStart(void)
{
    const LobbyRules *rules = NetplayLobby_Rules();
    if (Account_ResultPending()) {
        if (!s_gateTold && s_host && NetplayLobby_State() == LOBBY_OPEN) {
            s_gateTold = 1;
            NetplayLobby_ChatNotice("NO NEW MATCH UNTIL THE LAST SCORE IS CONFIRMED");
        }
        return 0;
    }
    s_gateTold = 0;
    if (rules->mode == LOBBY_MODE_RANKED) {
        /* (the leg made before the kick-off: in the rules, or the site did not make it) */
        if (s_host && s_srnTold && leg_first() && !s_firstFailed && (!s_firstLeg || rules->legId != s_firstLeg))
            return 0;
        return s_srnTold;
    }
    if (rules->mode == LOBBY_MODE_LEAGUE) {
        /* the match picked before opening is between this host and one player: anyone else
         * waits (SELECT MATCH can still pick one of ours against them) */
        if (s_host && s_havePicked && rules->legId == s_picked.legId && s_peer.name[0]) {
            const char *opp = SDL_strcasecmp(s_picked.home, United_UserName()) == 0 ? s_picked.away : s_picked.home;
            if (SDL_strcasecmp(opp, s_peer.name) != 0) {
                if (!s_pickTold) {
                    char line[64];
                    s_pickTold = 1;
                    snprintf(line, sizeof line, "THIS MATCH IS AGAINST %s", opp);
                    NetplayLobby_ChatNotice(line);
                }
                return 0;
            }
        }
        return rules->legId != 0 && !done(rules->legId);      /* (a played leg is not played again) */
    }
    return 1;
}

static const OpenLeg *leg_by_id(uint32_t legId)
{
    int32_t i;
    for (i = 0; i < s_legCount; i++)
        if (s_legs[i].legId == legId)
            return &s_legs[i];
    return NULL;
}

const char *Account_MatchText(void)
{
    static char text[40];
    const LobbyRules *rules = NetplayLobby_Rules();
    if (rules->mode == LOBBY_MODE_LEAGUE) {
        const OpenLeg *l = rules->legId ? leg_by_id(rules->legId) : NULL;
        if (!rules->legId)
            return "(MATCH NOT SELECTED YET)";
        snprintf(text, sizeof text, "MATCH FOR %.17s", l ? l->tournament : "A TOURNAMENT");
        return text;
    }
    if (rules->mode == LOBBY_MODE_RANKED)
        return "RANKED MATCH";
    return "(NO MATCH SELECTED)";                     /* (SWOS 2020's words) */
}

const char *Account_MatchTournament(void)
{
    const LobbyRules *rules = NetplayLobby_Rules();
    const OpenLeg *l = rules->mode == LOBBY_MODE_LEAGUE && rules->legId ? leg_by_id(rules->legId) : NULL;
    return l && l->tournament[0] ? l->tournament : 0;
}

/* What the match about to kick off counts for, for its recording: SWOS 2020's livestream
 * metadata (tournaId, matchId, matchLegId, tournaName, isCupMode, rankedLegCount, the home
 * player). A ranked leg's ids are here when it was made before the kick-off (leg_first: both
 * players' builds); else the site makes the leg when its result is reported, after the match
 * (matchId is the series', from its second leg). No round name: the site does not give it with
 * a leg. */
void Account_MatchInfo(AccountMatchInfo *info)
{
    const LobbyRules *rules = NetplayLobby_Rules();
    memset(info, 0, sizeof *info);
    info->mode = rules->mode;
    if (rules->mode == LOBBY_MODE_RANKED) {
        info->rankingId = style_ranking();
        info->rankedLeg = s_rankedLegs + 1;
        info->matchId = rules->matchId;
        /* (called at the kick-off: the leg this match was made for, reported on when it is over) */
        s_kickLeg = leg_first() ? rules->legId : 0;
        info->legId = s_kickLeg;
    } else if (rules->mode == LOBBY_MODE_LEAGUE) {
        const OpenLeg *l = current_leg();
        const char *host = s_host ? United_UserName() : s_peer.name;
        info->matchId = rules->matchId;
        info->legId = rules->legId;
        info->cup = -1;
        if (l) {
            info->rankingId = l->rankingId;
            info->tournaId = l->tournaId;
            info->cup = l->group < 0 ? -1 : !l->group;
            snprintf(info->tournament, sizeof info->tournament, "%s", l->title[0] ? l->title : l->tournament);
            if (l->home[0] && host[0])
                info->homePlayer = SDL_strcasecmp(l->home, host) == 0 ? 1 : 2;
        }
    }
}

/* This leg's result has been taken -- or is on its way: queued or being sent (a rematch can end
 * before the last report has gone). */
static int32_t done(uint32_t legId)
{
    int32_t i;
    for (i = 0; i < s_doneCount; i++)
        if (s_done[i] == legId)
            return 1;
    for (i = 0; i < s_jobCount; i++)
        if ((s_jobs[i].kind == JOB_SUBMIT || s_jobs[i].kind == JOB_N_REPORT) && s_jobs[i].legId == legId)
            return 1;
    for (i = 0; i < s_laterCount; i++)      /* (being sent again) */
        if ((s_later[i].job.kind == JOB_SUBMIT || s_later[i].job.kind == JOB_N_REPORT) && s_later[i].job.legId == legId)
            return 1;
    if (s_running && (s_current.kind == JOB_SUBMIT || s_current.kind == JOB_N_REPORT) && s_current.legId == legId)
        return 1;
    return Outbox_Has(legId);               /* (played, its result still to be confirmed) */
}

/* A match's legs still to play here (open on the site, not done). */
static int32_t open_legs_of(uint32_t matchId)
{
    int32_t i, n = 0;
    for (i = 0; i < s_legCount; i++)
        if (s_legs[i].matchId == matchId && !done(s_legs[i].legId))
            n++;
    return n;
}

/* A player's row in the matchmaking list: their MATCH INFO, as SWOS 2020 opens it there
 * (mpgame.cpp:10648; src/united_matchinfo.c). */
void Account_UserSelected(const char *name)
{
    if (name && name[0])
        Account_ShowPlayer(name);
}

/* SELECT MATCH: the first open leg between the two of us in a tournament of this game's style. */
void Account_SelectMatch(void)
{
    const int32_t rid = style_ranking();
    int32_t i, wrongStyle = 0;
    if (!s_host || s_legsLoaded <= 0)
        return;
    for (i = 0; i < s_legCount; i++) {
        const OpenLeg *l = &s_legs[i];
        const int32_t ours = (SDL_strcasecmp(l->home, United_UserName()) == 0 && SDL_strcasecmp(l->away, s_peer.name) == 0) ||
                             (SDL_strcasecmp(l->away, United_UserName()) == 0 && SDL_strcasecmp(l->home, s_peer.name) == 0);
        if (!ours || done(l->legId))
            continue;
        if (l->rankingId != rid) {
            wrongStyle = 1;
            continue;
        }
        {
            LobbyRules r = *NetplayLobby_Rules();
            r.matchId = l->matchId;
            r.legId = l->legId;
            NetplayLobby_SetRules(&r);
            NetplayLobby_ChatNotice("MATCH SELECTED");
            fprintf(stderr, "[united] selected %s, match %u leg %u\n", l->tournament, (unsigned)l->matchId,
                    (unsigned)l->legId);
        }
        return;
    }
    NetplayLobby_ChatNotice(wrongStyle ? "YOUR MATCH IS FOR THE OTHER GAME STYLE" :
                                         "NO OPEN LEAGUE OR CUP MATCH BETWEEN YOU");
}

/* ---- results ---- */

/* The new site's report, in the results file first. */
static void submit_new(uint32_t legId, const AccountResult *r)
{
    char form[384];
    OutboxResult o;
    memset(&o, 0, sizeof o);
    o.legId = legId;
    o.session = r->mode != LOBBY_MODE_RANKED ? 0 : s_sessionId ? s_sessionId : r->matchId;
    memcpy(o.mine, r->mine, sizeof o.mine);
    memcpy(o.theirs, r->theirs, sizeof o.theirs);
    if (r->mode == LOBBY_MODE_RANKED)
        Outbox_Remove(0);               /* (written down without a leg: it has one now) */
    Outbox_Add(&o);
    Outbox_Form(&o, form, sizeof form);
    job_add(JOB_N_REPORT, United_NewApiUrl("swos-matches/report", NULL), form, legId);
}

static void submit(uint32_t legId, const AccountResult *r)
{
    char user[96], pass[160], form[384];
    char up[40];
    uint32_t i;
    const char *name = United_UserName();
    if (United_NewSite() && (r->mode == LOBBY_MODE_RANKED || r->mode == LOBBY_MODE_LEAGUE)) {
        submit_new(legId, r);
        return;
    }
    for (i = 0; name[i] && i < sizeof up - 1; i++)
        up[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 'a' + 'A' : name[i]);
    up[i] = 0;
    Https_Escape(up, user, sizeof user);
    Https_Escape(United_Password(), pass, sizeof pass);
    /* extra time and penalties only when there were any (SWOS 2020 doAutoResultEntering) */
    if (!r->mine[1] && !r->theirs[1] && !r->mine[2] && !r->theirs[2])
        snprintf(form, sizeof form, "lid=%u&pg=%d&og=%d&format=xml&username=%s&password=%s", (unsigned)legId,
                 (int)r->mine[0], (int)r->theirs[0], user, pass);
    else if (!r->mine[2] && !r->theirs[2])
        snprintf(form, sizeof form, "lid=%u&pg=%d&og=%d&pe=%d&oe=%d&format=xml&username=%s&password=%s",
                 (unsigned)legId, (int)r->mine[0], (int)r->theirs[0], (int)r->mine[1], (int)r->theirs[1], user, pass);
    else
        snprintf(form, sizeof form, "lid=%u&pg=%d&og=%d&pe=%d&oe=%d&pp=%d&op=%d&format=xml&username=%s&password=%s",
                 (unsigned)legId, (int)r->mine[0], (int)r->theirs[0], (int)r->mine[1], (int)r->theirs[1],
                 (int)r->mine[2], (int)r->theirs[2], user, pass);
    job_add(JOB_SUBMIT, United_ApiUrl("matchleginsert", NULL), form, legId);
}

/* The host, after a league or cup leg: the same match's next open leg (a two-legged tie's second,
 * SWOS 2020's getNextSelectedMatchInfoTemp) into the rules, so the rematch is that leg and not the
 * one just played -- which both players then skipped as done, so a second leg's score never went
 * to the site. None: the rules' leg is cleared and START waits for SELECT MATCH. */
static void next_leg(uint32_t matchId, uint32_t playedLeg)
{
    const int32_t rid = style_ranking();
    const OpenLeg *pick = NULL, *played = leg_by_id(playedLeg);
    const uint32_t tourna = played ? played->tournaId : s_picked.legId == playedLeg ? s_picked.tournaId : 0;
    int32_t i, pass;
    /* SWOS 2020's: the same match's next leg. The new site makes each meeting of a league its own
     * match (PCL1: matchday 1 and matchday 10, two match ids), so then the next open meeting of the
     * two of us in the same tournament (Playa, 2026-12-09: the 2nd and 3rd legs). */
    for (pass = 0; pass < 2 && !pick; pass++)
        for (i = 0; i < s_legCount && !(pick && pass == 0); i++) {
            const OpenLeg *l = &s_legs[i];
            const int32_t ours = (SDL_strcasecmp(l->home, United_UserName()) == 0 && SDL_strcasecmp(l->away, s_peer.name) == 0) ||
                                 (SDL_strcasecmp(l->away, United_UserName()) == 0 && SDL_strcasecmp(l->home, s_peer.name) == 0);
            if (!ours || l->legId == playedLeg || done(l->legId) || l->rankingId != rid)
                continue;
            if (pass == 0 ? l->matchId != matchId : !tourna || l->tournaId != tourna)
                continue;
            if (!pick || l->legId < pick->legId)   /* (the earliest meeting: leg ids by matchday) */
                pick = l;
        }
    s_rulesMatch = pick ? pick->matchId : 0;
    s_rulesLeg = pick ? pick->legId : 0;
    s_haveRules = 1;                    /* (into the rules when the lobby is open again) */
    s_rulesNext = 1;
    if (pick) {
        s_picked = *pick;
        fprintf(stderr, "[united] next leg: %s, match %u leg %u, %s v %s\n", pick->tournament,
                (unsigned)pick->matchId, (unsigned)pick->legId, pick->home, pick->away);
    } else {
        fprintf(stderr, "[united] no open leg left between us after leg %u\n", (unsigned)playedLeg);
    }
}

/* A ranked match whose leg is still to be made: in the results file too. */
static void keep_unmade(const AccountResult *r)
{
    OutboxResult o;
    if (!s_peer.name[0])
        return;
    memset(&o, 0, sizeof o);
    o.kind = r->host ? OUTBOX_TO_MAKE : OUTBOX_TO_FIND;
    o.rankingId = ranking_for_style(r->style);
    snprintf(o.opponent, sizeof o.opponent, "%s", s_peer.name);
    memcpy(o.mine, r->mine, sizeof o.mine);
    memcpy(o.theirs, r->theirs, sizeof o.theirs);
    Outbox_Add(&o);
}

void Account_MatchPlayed(const AccountResult *r)
{
    if (!r->completed)
        return;
    if (r->mode == LOBBY_MODE_LEAGUE && r->legId) {
        if (!done(r->legId))
            submit(r->legId, r);
        if (r->host)
            next_leg(r->matchId, r->legId);
        return;
    }
    if (r->mode != LOBBY_MODE_RANKED)
        return;
    s_rankedLegs++;
    if (s_kickLeg && United_NewSite()) {
        /* its leg was made before the kick-off: both report on it now; the host's rules lose it,
         * and the next kick-off's leg is asked for once this result is in (ask_leg_first) */
        const uint32_t leg = s_kickLeg;
        s_kickLeg = 0;
        if (r->host) {
            s_firstLeg = 0;
            s_firstFailed = 0;
            s_rulesMatch = s_rankedMatchId;
            s_rulesLeg = 0;
            s_haveRules = 1;
        } else if (r->matchId) {
            s_sessionId = r->matchId;
        }
        if (!done(leg))
            submit(leg, r);
        return;
    }
    if (r->host)
        s_firstFailed = 0;              /* (this one went without: the next is asked for again) */
    if (r->host && United_NewSite()) {
        char key[96], opp[64], form[384];
        if (!s_peer.name[0])
            return;
        json_escape(United_ApiKey(), key, sizeof key);
        json_escape(s_peer.name, opp, sizeof opp);
        if (!s_rankedMatchId) {
            snprintf(form, sizeof form, "{\"api_key\":\"%s\",\"ranking_id\":%d,\"opponent_username\":\"%s\",\"leg_count\":1}",
                     key, (int)ranking_for_style(r->style), opp);
            job_add(JOB_N_CREATE, United_NewApiUrl("swos-matches/create", NULL), form, 0);
        } else {
            snprintf(form, sizeof form, "{\"api_key\":\"%s\",\"match_id\":%u}", key, (unsigned)s_rankedMatchId);
            job_add(JOB_N_ADDLEG, United_NewApiUrl("swos-matches/add-leg", NULL), form, 0);
        }
        s_hostResult = *r;              /* (sent once the site has made the leg) */
        s_hostPending = 1;
        keep_unmade(r);
        return;
    }
    if (r->host) {
        char query[256];
        if (!s_peer.uid || !s_me.uid)
            return;
        if (!s_rankedMatchId)
            snprintf(query, sizeof query, "format=xml&rid=%d&hid=%d&aid=%d&action=createOOO&hash=%s",
                     (int)ranking_for_style(r->style), (int)s_me.uid, (int)s_peer.uid, UNITED_RANKED_CREATE_KEY);
        else
            snprintf(query, sizeof query, "format=xml&mid=%u&hid=%d&aid=%d&action=createOOOleg&hash=%s",
                     (unsigned)s_rankedMatchId, (int)s_me.uid, (int)s_peer.uid, UNITED_RANKED_ADDLEG_KEY);
        job_add(JOB_CREATE, United_ApiUrl("matchcreate", query), NULL, 0);
        s_hostResult = *r;              /* (sent once the site has made the leg: JOB_CREATE) */
        s_hostPending = 1;
        return;
    }
    s_guestResult = *r;
    s_guestWaiting = 1;
    s_guestSince = SDL_GetTicks();
    s_guestLegBefore = NetplayLobby_Rules()->legId;
    if (United_NewSite())
        keep_unmade(r);
}

/* ---- tournaInfoMenu: SELECT A LEAGUE OR CUP MATCH ----
 *
 * SWOS 2020's (src/menus/tournaInfo.mnu, tournaInfoMenu_OnDraw and its handlers in mpgame.cpp),
 * shown by LEAGUE / CUP once this player's open legs have come (view=matches or api/open-matches):
 * their tournaments on the left (the chosen one's style, AMIGA, DOS or XBLA, heads the right list; SWOS
 * 2020 had a RANKING column, PC DOS), the one under the cursor in red, and its legs on the right
 * (HOME V AWAY, by opponent: ti_order; the leg under the cursor's ids below). The
 * cells' colours are the menu file's (ti_state). FIRE on a leg picks it: the game is opened for that
 * leg in its ranking's style (Account_ChosenStyle). EXIT goes back to OPEN's three choices.
 * SWITCH TO FRIENDLY MATCH is hidden here, as SWOS 2020 hides it while a game is being opened. */
enum { TI_ROWS = 11, TI_MAX = 32, kTiRed = 10, kTiOrange = 6 };

typedef struct { char name[32]; int32_t rankingId, first[MAX_LEGS], count; } TiTourna;
static TiTourna s_ti[TI_MAX];
static int32_t  s_tiCount, s_tiCur, s_tiPage, s_tiMatchPage;
static char     s_tiName[TI_ROWS][24], s_tiHome[TI_ROWS][24], s_tiAway[TI_ROWS][24];
static char     s_tiHead1[24], s_tiHead2[40], s_tiPage1[16], s_tiPage2[16], s_tiInfo[32];
/* The list shown: this player's legs to pick from, or MATCH INFO's for a look (s_tiPlayer's). */
static const OpenLeg *s_tiSrc;
static int32_t  s_tiSrcCount, s_tiBrowse;
static int32_t  s_tiFake, s_tiFakeRow = -1;     /* (SWOS_TOURNA_FAKE, ti_fake) */
static char     s_tiPlayer[32];

/* The opponent in leg l, for the player whose legs these are (`me`): the other name; a leg of
 * neither (not to be had here) is its own. */
static const char *ti_opponent(const OpenLeg *l, const char *me)
{
    return SDL_strcasecmp(l->home, me) == 0 ? l->away : l->home;
}

static int32_t ti_before(const OpenLeg *a, const OpenLeg *b)
{
    return a->matchId != b->matchId ? a->matchId < b->matchId : a->legId < b->legId;
}

/* A tournament's legs by opponent: the opponent of the lowest id first, then every other leg against
 * them (by id), then the next opponent the same way -- a player's two legs against someone stand
 * together. */
static void ti_order(TiTourna *t, const char *me)
{
    static int32_t s_sorted[MAX_LEGS];
    static uint8_t s_taken[MAX_LEGS];
    int32_t i, j, n = 0;
    for (i = 0; i < t->count; i++) {                /* by id (insertion: a tournament has few) */
        const int32_t v = t->first[i];
        for (j = i; j > 0 && ti_before(&s_tiSrc[v], &s_tiSrc[s_sorted[j - 1]]); j--)
            s_sorted[j] = s_sorted[j - 1];
        s_sorted[j] = v;
        s_taken[i] = 0;
    }
    for (i = 0; i < t->count; i++) {
        const char *opp;
        if (s_taken[i])
            continue;
        opp = ti_opponent(&s_tiSrc[s_sorted[i]], me);
        for (j = i; j < t->count; j++)
            if (!s_taken[j] && SDL_strcasecmp(ti_opponent(&s_tiSrc[s_sorted[j]], me), opp) == 0) {
                s_taken[j] = 1;
                t->first[n++] = s_sorted[j];
            }
    }
}

static void ti_group(void)
{
    int32_t i, t;
    s_tiCount = 0;
    for (i = 0; i < s_tiSrcCount; i++) {
        const OpenLeg *l = &s_tiSrc[i];
        if (!s_tiBrowse && done(l->legId))
            continue;
        for (t = 0; t < s_tiCount; t++)
            if (strcmp(s_ti[t].name, l->tournament) == 0 && s_ti[t].rankingId == l->rankingId)
                break;
        if (t == s_tiCount) {
            if (s_tiCount == TI_MAX)
                continue;
            memset(&s_ti[t], 0, sizeof s_ti[t]);
            snprintf(s_ti[t].name, sizeof s_ti[t].name, "%s", l->tournament);
            s_ti[t].rankingId = l->rankingId;
            s_tiCount++;
        }
        if (s_ti[t].count < MAX_LEGS)
            s_ti[t].first[s_ti[t].count++] = i;
    }
    for (t = 0; t < s_tiCount; t++)
        ti_order(&s_ti[t], s_tiBrowse || s_tiFake ? s_tiPlayer : United_UserName());
}

static int32_t ti_pages(int32_t n) { return n > 0 ? (n + TI_ROWS - 1) / TI_ROWS : 1; }

static void ti_upper(char *s)
{
    for (; *s; s++)
        if (*s >= 'a' && *s <= 'z')
            *s = (char)(*s - 'a' + 'A');
}

/* SWOS 2020's shortenName: the glyph that goes past the limit becomes a '.'. */
extern uint8_t _smallCharsTable[];

static void ti_shorten(char *s, int32_t limit)
{
    extern uint8_t _smallCharsTable[];
    const int32_t spacing = ((CharsTableHeader *)_smallCharsTable)->charSpacing;
    int32_t i, w = 0;
    for (i = 0; s[i]; i++) {
        uint8_t one[2] = { (uint8_t)s[i], 0 };
        w += GetTextWidth(one, _smallCharsTable) - spacing;
        if (w > limit) {
            while (i > 0 && s[i - 1] == ' ')
                i--;                    /* ("WORLD CUP." -- not "WORLD CUP .") */
            s[i] = '.';
            s[i + 1] = 0;
            break;
        }
    }
}

static MenuEntry *ti_selected(void)
{
    extern uint8_t _currentMenu[];
    return ((Menu *)_currentMenu)->selectedEntry;
}

static void ti_arrow_AfterDraw(MenuEntry *e)
{
    const int32_t down = e == entry_at(TournaInfoMenu_scrollDown) || e == entry_at(TournaInfoMenu_scrollDown2);
    United_DrawPageArrow(down, e->x + 2, e->y + 1);
}

/* Where DrawMenuItem puts an entry's text: its font, its colour, the line's top. 0: no font. */
static uint8_t *ti_text_at(const MenuEntry *e, uint16_t *colour, uint16_t *y)
{
    extern void *_charTables[];
    uint8_t *ct = (uint8_t *)_charTables[((e->stringFlags & STR_FLAGS_MASK) >> 2) / 4];
    int16_t diff;
    if (!ct)
        return NULL;
    diff = (int16_t)e->dwHeight - (int16_t)*(uint16_t *)(ct + CHARTABLE_CHARHEIGHT);
    *y = (uint16_t)(e->y + (diff == 1 ? 1 : diff == 3 ? 2 : diff >> 1));
    *colour = e->stringFlags & STR_COLOR_MASK;
    if (!*colour)
        *colour = 2;
    return ct;
}

/* A match's cell (home_xx, the whole width of the list): the V in the middle, HOME before it and
 * AWAY after it, a space of the font apart as in "HOME V AWAY" -- so the V of every row is in one
 * place, as the career's fixtures have it. */
static void ti_match_AfterDraw(MenuEntry *e)
{
    const int32_t r = (int32_t)(e - entry_at(TournaInfoMenu_home_01));
    const char *home = r >= 0 && r < TI_ROWS ? s_tiHome[r] : "";
    const char *away = r >= 0 && r < TI_ROWS ? s_tiAway[r] : "";
    uint16_t colour, y, vx, vw, space;
    uint8_t *ct = ti_text_at(e, &colour, &y);
    if (!ct || !home[0])
        return;
    vw = GetTextWidth((uint8_t *)"V", ct);
    vx = (uint16_t)(e->x + e->dwWidth / 2 - (vw + 1) / 2);     /* (as DrawMenuTextCentered) */
    space = (uint16_t)((CharsTableHeader *)ct)->spaceWidth;
    DrawMenuText((uint16_t)(vx - space - GetTextWidth((uint8_t *)home, ct)), y, colour, (uint8_t *)home, ct);
    DrawMenuText(vx, y, colour, (uint8_t *)"V", ct);
    DrawMenuText((uint16_t)(vx + vw + space), y, colour, (uint8_t *)away, ct);
}

/* The colour an entry has in the menu file (asked for before anything else is put there). */
static uint16_t ti_own(int32_t ordinal)
{
    static uint16_t s_own[TournaInfoMenu_numEntries];
    static uint8_t  s_read[TournaInfoMenu_numEntries];
    if (!s_read[ordinal]) {
        s_read[ordinal] = 1;
        s_own[ordinal] = entry_at(ordinal)->bgColor;
    }
    return s_own[ordinal];
}

/* What a list's cell shows has its own colour: the "state_colors" of the column's first row
 * (`rule`) in the menu file. name / ranking "empty", "filled", "selected", "online" (an opponent of
 * the tournament is in the lobby). The matches' row -- home, V, away alike -- "empty", "filled",
 * "selected", "online" (the opponent is in the lobby: ti_online). One the file does not give: red
 * for a list's selected row, orange for ranking / a match "online", "filled" for name "online",
 * else the cell's own. */
static uint16_t ti_state(int32_t rule, int32_t r, const char *state)
{
    extern int32_t MenuExtras_StateColor(int32_t ordinal, const char *state, int32_t fallback);
    const uint16_t own = ti_own(rule + r);
    if (strcmp(state, "online") == 0 && rule == TournaInfoMenu_name_01)   /* (without it: as "filled") */
        return (uint16_t)MenuExtras_StateColor(rule, state, MenuExtras_StateColor(rule, "filled", own));
    return (uint16_t)MenuExtras_StateColor(rule, state, strcmp(state, "selected") == 0 ? kTiRed :
                                            strcmp(state, "online") == 0 ? kTiOrange : own);
}

static void ti_cell(int32_t ordinal, const char *text, uint16_t color)
{
    MenuEntry *e = entry_at(ordinal);
    e->fg = (uintptr_t)text;
    e->bgColor = color;
}

/* The text colour an entry has in the menu file (asked for before anything else is put there). */
static uint16_t ti_own_text(int32_t ordinal)
{
    static uint16_t s_text[TournaInfoMenu_numEntries];
    static uint8_t  s_read[TournaInfoMenu_numEntries];
    if (!s_read[ordinal]) {
        s_read[ordinal] = 1;
        s_text[ordinal] = entry_at(ordinal)->stringFlags & STR_COLOR_MASK;
    }
    return s_text[ordinal];
}

/* A list cell's text colour in a state: the "<state>_text" of the column's "state_colors" (on its
 * first row, `rule`), else the cell's own (white). */
static void ti_text(int32_t rule, int32_t r, const char *state)
{
    extern int32_t MenuExtras_StateColor(int32_t ordinal, const char *state, int32_t fallback);
    char key[24];
    MenuEntry *e = entry_at(rule + r);
    snprintf(key, sizeof key, "%s_text", state);
    e->stringFlags = (uint16_t)((e->stringFlags & ~STR_COLOR_MASK) |
                                (MenuExtras_StateColor(rule, key, ti_own_text(rule + r)) & STR_COLOR_MASK));
}

/* A list's row with nothing in it: neither the mouse nor the cursor stops on it. */
static void ti_row_used(int32_t a, int32_t used)
{
    extern void SetCurrentEntry(uint16_t ordinal);
    MenuEntry *sel = ti_selected();
    entry_at(a)->isDisabled = used ? 0 : 1;
    if (!used && sel == entry_at(a))
        SetCurrentEntry(TournaInfoMenu_mexit);      /* (the list got shorter under the cursor) */
}

/* A list's two arrows: there when it has more than one page. 1 when they are. */
static int32_t ti_arrows(int32_t up, int32_t down, int32_t n)
{
    extern void SetCurrentEntry(uint16_t ordinal);
    const int32_t shown = ti_pages(n) > 1;
    MenuEntry *sel = ti_selected();
    entry_at(up)->isInvisible = entry_at(down)->isInvisible = shown ? 0 : 1;
    if (!shown && (sel == entry_at(up) || sel == entry_at(down)))
        SetCurrentEntry(TournaInfoMenu_mexit);      /* (the list got shorter under the cursor) */
    return shown;
}

static void ti_link(int32_t ordinal, int32_t left, int32_t right, int32_t up, int32_t down)
{
    MenuEntry *e = entry_at(ordinal);
    e->leftEntry = (int8_t)left;
    e->rightEntry = (int8_t)right;
    e->upEntry = (int8_t)up;
    e->downEntry = (int8_t)down;
    e->directionLeft = e->directionRight = e->directionUp = e->directionDown = -1;
}

/* The leg on row r of the right-hand list, or NULL. */

/* The opponent of this leg is in the lobby now: it can be played. Not in MATCH INFO's look at
 * somebody's matches. */
static int32_t ti_online(const OpenLeg *l)
{
    const char *me = s_tiFake ? s_tiPlayer : United_UserName(), *opponent;
    int32_t i, n = 0;
    const MmUser *users;
    if (s_tiFake && MmClient_State() != MM_CONNECTED)   /* (some of them, for the picture; with
                                                         *  SWOS_MM_FAKE its made-up lobby's) */
        return !s_tiBrowse && (l->matchId % 7 == 2 || l->matchId % 7 == 5) && l->matchId < 1025;
    if (s_tiBrowse || MmClient_State() != MM_CONNECTED)
        return 0;
    opponent = SDL_strcasecmp(l->home, me) == 0 ? l->away : l->home;
    users = MmClient_Users(&n);
    for (i = 0; users && i < n; i++)
        if (SDL_strcasecmp(users[i].name, opponent) == 0)
            return 1;
    return 0;
}

static int32_t ti_tourna_online(const TiTourna *t)
{
    for (int32_t i = 0; i < t->count; i++)
        if (ti_online(&s_tiSrc[t->first[i]]))
            return 1;
    return 0;
}

static const OpenLeg *ti_leg(int32_t r)
{
    const TiTourna *t = s_tiCur >= 0 && s_tiCur < s_tiCount ? &s_ti[s_tiCur] : NULL;
    const int32_t idx = r + s_tiMatchPage * TI_ROWS;
    return t && idx < t->count ? &s_tiSrc[t->first[idx]] : NULL;
}

/* SWOS_TOURNA_FAKE=select|states|one|info: the menu opened by itself with made-up matches, for a picture of
 * it (the menu editor's, as SWOS_MM_FAKE is MATCH MAKING's): a list to pick from, with more than a
 * page on either side; every state of a cell at once (the third match as with the cursor on it); one
 * tournament; MATCH INFO's look. */
static void ti_fake(void)
{
    static const char *const k_names[] = { "RETROZOGGA", "SCHAMOLLI", "DROMBI", "BRIXIO", "RUDYLEINRAMONE", "SETH",
                                           "ELMICHAJ", "NOVEL", "A VERY LONG PLAYER NAME", "JOPS", "STRIKER", "KEEPER" };
    static const char *const k_cups[] = { "DSL 26/27", "SWOS WORLD CUP 2026 ONLINE", "PC LEAGUE 1", "XBLA CUP", "EURO CUP",
                                          "AMIGA LEAGUE 2", "WINTER CUP", "SPRING CUP", "SUMMER CUP", "AUTUMN CUP",
                                          "DOS MASTERS", "FRIENDS LEAGUE" };
    static OpenLeg s_made[48];
    const char *v = getenv("SWOS_TOURNA_FAKE");
    int32_t t, i, n = 0, states;
    if (s_tiSrc || !v || !v[0])
        return;
    states = strcmp(v, "states") == 0;
    if (states)
        s_tiFakeRow = 2;
    s_tiFake = 1;
    snprintf(s_tiPlayer, sizeof s_tiPlayer, "YOUR NAME");
    for (t = 0; t < (strcmp(v, "one") == 0 ? 1 : states ? 5 : 12); t++)
        for (i = 0; i < (t != 0 ? 3 : states ? 6 : 12); i++) {
            OpenLeg *l = &s_made[n++];
            /* (select's first tournament: six opponents, each twice -- the return legs' ids after
             *  all the first legs', home and away swapped -- for ti_order's groups) */
            const int32_t twice = t == 0 && !states && strcmp(v, "select") == 0, o = twice ? i % 6 : i;
            const int32_t home = (o >= 3 && o != 8) != (twice && i >= 6);
            snprintf(l->tournament, sizeof l->tournament, "%s", k_cups[t]);
            snprintf(l->home, sizeof l->home, "%s", home ? s_tiPlayer : k_names[o]);
            snprintf(l->away, sizeof l->away, "%s", home ? k_names[o] : s_tiPlayer);
            l->rankingId = t == 2 ? SRN_PC : t == 3 ? SRN_XBLA : SRN_AMIGA;
            l->matchId = 1000 + (uint32_t)n;
            l->legId = 0xF0000000u + (uint32_t)n;
        }
    s_tiSrc = s_made;
    s_tiSrcCount = n;
    s_tiBrowse = strcmp(v, "info") == 0;
    ti_group();
}

static void tournaInfoMenu_OnDraw(void)
{
    MenuEntry *sel = ti_selected();
    int32_t r, lastName = 0, lastLeg = 0;       /* (the last rows in use) */
    int32_t arrows;                             /* (the competitions' are shown) */

    ti_fake();
    jobs_pump();
    if (MmClient_State() == MM_CONNECTED)
        MmClient_Poll();
    /* the cursor on a tournament makes it the one shown (SWOS 2020's g_CurTourna) */
    for (r = 0; r < TI_ROWS; r++)
        if (sel == entry_at(TournaInfoMenu_name_01 + r) &&
            r + s_tiPage * TI_ROWS < s_tiCount && s_tiCur != r + s_tiPage * TI_ROWS) {
            s_tiCur = r + s_tiPage * TI_ROWS;
            s_tiMatchPage = 0;
        }

    snprintf(s_tiHead1, sizeof s_tiHead1, "COMPETITIONS (%d)", (int)s_tiCount);
    if (s_tiCur < s_tiCount)                    /* the chosen competition's style before it */
        snprintf(s_tiHead2, sizeof s_tiHead2, "%s MATCHES TO PLAY (%d)",
                 s_ti[s_tiCur].rankingId == 13 ? "DOS" : s_ti[s_tiCur].rankingId == 8 ? "XBLA" : "AMIGA",
                 (int)s_ti[s_tiCur].count);
    else
        snprintf(s_tiHead2, sizeof s_tiHead2, "MATCHES TO PLAY (0)");
    entry_at(TournaInfoMenu_subHeader1)->fg = (uintptr_t)s_tiHead1;
    entry_at(TournaInfoMenu_subHeader2)->fg = (uintptr_t)s_tiHead2;
    entry_at(TournaInfoMenu_header)->isInvisible = s_tiBrowse ? 0 : 1;
    entry_at(TournaInfoMenu_header2)->isInvisible = s_tiBrowse ? 1 : 0;
    if (s_tiBrowse)
        entry_at(TournaInfoMenu_header)->fg = (uintptr_t)s_tiPlayer;
    entry_at(TournaInfoMenu_friendlyMatch)->isInvisible = 1;

    s_tiInfo[0] = 0;
    for (r = 0; r < TI_ROWS; r++) {
        const int32_t t = r + s_tiPage * TI_ROWS;
        const OpenLeg *l = ti_leg(r);
        const int32_t on = l && (sel == entry_at(TournaInfoMenu_home_01 + r) || r == s_tiFakeRow);
        s_tiName[r][0] = s_tiHome[r][0] = s_tiAway[r][0] = 0;
        if (t < s_tiCount) {
            snprintf(s_tiName[r], sizeof s_tiName[r], "%s", s_ti[t].name);
            ti_upper(s_tiName[r]);
            ti_shorten(s_tiName[r], entry_at(TournaInfoMenu_name_01 + r)->dwWidth - 5);
        }
        {
            const int32_t tOnline = t < s_tiCount && t != s_tiCur && ti_tourna_online(&s_ti[t]);
            const char *ts = t >= s_tiCount ? "empty" : t == s_tiCur ? "selected" : tOnline ? "online" : "filled";
            ti_cell(TournaInfoMenu_name_01 + r, s_tiName[r], ti_state(TournaInfoMenu_name_01, r, ts));
            ti_text(TournaInfoMenu_name_01, r, ts);
        }
        if (l) {
            snprintf(s_tiHome[r], sizeof s_tiHome[r], "%s", l->home);
            snprintf(s_tiAway[r], sizeof s_tiAway[r], "%s", l->away);
            ti_upper(s_tiHome[r]);
            ti_upper(s_tiAway[r]);
            {   /* each name in its half: from the cell's edge to a space off the V */
                const int32_t half = entry_at(TournaInfoMenu_home_01 + r)->dwWidth / 2 - 2 -
                                     (GetTextWidth((uint8_t *)"V", _smallCharsTable) + 1) / 2 -
                                     ((CharsTableHeader *)_smallCharsTable)->spaceWidth;
                ti_shorten(s_tiHome[r], half);
                ti_shorten(s_tiAway[r], half);
            }
            if (on)
                snprintf(s_tiInfo, sizeof s_tiInfo, "ID: %u-%u", (unsigned)l->matchId, (unsigned)l->legId);
        }
        /* the match is one cell, home_xx: HOME V AWAY (ti_match_AfterDraw) */
        {
            const char *ms = !l ? "empty" : on ? "selected" : ti_online(l) ? "online" : "filled";
            ti_cell(TournaInfoMenu_home_01 + r, "", ti_state(TournaInfoMenu_home_01, r, ms));
            ti_text(TournaInfoMenu_home_01, r, ms);
        }
        entry_at(TournaInfoMenu_home_01 + r)->afterDrawCb = ti_match_AfterDraw;
        ti_row_used(TournaInfoMenu_name_01 + r, t < s_tiCount);
        ti_row_used(TournaInfoMenu_home_01 + r, l != NULL);
        if (t < s_tiCount)
            lastName = r;
        if (l)
            lastLeg = r;
    }
    if (s_tiCount)
        snprintf(s_tiPage1, sizeof s_tiPage1, "(%d / %d)", (int)s_tiPage + 1, (int)ti_pages(s_tiCount));
    else
        s_tiPage1[0] = 0;
    if (s_tiCur < s_tiCount)
        snprintf(s_tiPage2, sizeof s_tiPage2, "(%d / %d)", (int)s_tiMatchPage + 1, (int)ti_pages(s_ti[s_tiCur].count));
    else
        s_tiPage2[0] = 0;
    entry_at(TournaInfoMenu_page1)->fg = (uintptr_t)s_tiPage1;
    entry_at(TournaInfoMenu_page2)->fg = (uintptr_t)s_tiPage2;
    entry_at(TournaInfoMenu_matchInfo)->fg = (uintptr_t)s_tiInfo;

    entry_at(TournaInfoMenu_scrollUp)->afterDrawCb = entry_at(TournaInfoMenu_scrollDown)->afterDrawCb =
        entry_at(TournaInfoMenu_scrollUp2)->afterDrawCb = entry_at(TournaInfoMenu_scrollDown2)->afterDrawCb =
            ti_arrow_AfterDraw;

    arrows = ti_arrows(TournaInfoMenu_scrollUp, TournaInfoMenu_scrollDown, s_tiCount);
    ti_arrows(TournaInfoMenu_scrollUp2, TournaInfoMenu_scrollDown2, s_tiCur < s_tiCount ? s_ti[s_tiCur].count : 0);

    /* SWOS 2020's links, the lower arrows' to the last rows in use (up and down go past the empty
     * ones by themselves); without the arrows between them, the lists' rows lead to each other */
    for (r = 0; r < TI_ROWS; r++) {
        const int32_t last = r == TI_ROWS - 1, upper = r < 3;
        ti_link(TournaInfoMenu_name_01 + r, -1,
                !arrows ? TournaInfoMenu_home_01 + (r < lastLeg ? r : lastLeg) :
                upper ? TournaInfoMenu_scrollUp : TournaInfoMenu_scrollDown,
                r ? TournaInfoMenu_name_01 + r - 1 : -1, last ? TournaInfoMenu_mexit : TournaInfoMenu_name_01 + r + 1);
        ti_link(TournaInfoMenu_home_01 + r,
                !arrows ? TournaInfoMenu_name_01 + (r < lastName ? r : lastName) :
                upper ? TournaInfoMenu_scrollUp : TournaInfoMenu_scrollDown,
                upper ? TournaInfoMenu_scrollUp2 : TournaInfoMenu_scrollDown2,
                r ? TournaInfoMenu_home_01 + r - 1 : -1, last ? TournaInfoMenu_mexit : TournaInfoMenu_home_01 + r + 1);
    }
    ti_link(TournaInfoMenu_scrollUp, TournaInfoMenu_name_01, TournaInfoMenu_home_01, -1, TournaInfoMenu_scrollDown);
    ti_link(TournaInfoMenu_scrollDown, TournaInfoMenu_name_01 + lastName, TournaInfoMenu_home_01 + lastLeg,
            TournaInfoMenu_scrollUp, TournaInfoMenu_mexit);
    ti_link(TournaInfoMenu_scrollUp2, TournaInfoMenu_home_01, -1, -1, TournaInfoMenu_scrollDown2);
    ti_link(TournaInfoMenu_scrollDown2, TournaInfoMenu_home_01 + lastLeg, -1, TournaInfoMenu_scrollUp2, TournaInfoMenu_mexit);
    ti_link(TournaInfoMenu_mexit, -1, -1, TournaInfoMenu_name_01 + TI_ROWS - 1, -1);
}

static void ti_turn(int32_t *page, int32_t n, int32_t dir)
{
    if (n > 0)
        *page = (*page + dir + ti_pages(n)) % ti_pages(n);
}

static void tournaInfo_scrollUp_onSelect(void)    { ti_turn(&s_tiPage, s_tiCount, -1); }
static void tournaInfo_scrollDown_onSelect(void)  { ti_turn(&s_tiPage, s_tiCount, +1); }
static void tournaInfo_scrollUp2_onSelect(void)
{
    if (s_tiCur < s_tiCount)
        ti_turn(&s_tiMatchPage, s_ti[s_tiCur].count, -1);
}
static void tournaInfo_scrollDown2_onSelect(void)
{
    if (s_tiCur < s_tiCount)
        ti_turn(&s_tiMatchPage, s_ti[s_tiCur].count, +1);
}
/* Up or down (a stick, the cursor keys, the wheel) at a list's edge: down on a page's last row shows
 * the next page with the cursor on its first, up on the first row the page before with the cursor on
 * its last. No further than the list goes -- there the cursor moves on as ever, down to EXIT -- and
 * only here: the arrows go round. 1 when a page was turned (MenuSystem_ScrollAtEdge). */
int32_t United_MatchListScroll(int32_t down)
{
    extern uint8_t _currentMenu[];
    extern void SetCurrentEntry(uint16_t ordinal);
    static const int16_t kColumn[2] = { TournaInfoMenu_name_01, TournaInfoMenu_home_01 };
    const MenuEntry *sel = ti_selected();
    if (((const Menu *)_currentMenu)->onDraw != (MenuVoidFn)tournaInfoMenu_OnDraw)
        return 0;
    for (int32_t c = 0; c < 2; c++) {
        int32_t *page = c < 1 ? &s_tiPage : &s_tiMatchPage;
        const int32_t n = c < 1 ? s_tiCount : s_tiCur < s_tiCount ? s_ti[s_tiCur].count : 0;
        if (sel != entry_at(kColumn[c] + (down ? TI_ROWS - 1 : 0)))
            continue;
        if (down ? *page + 1 >= ti_pages(n) : *page <= 0)
            return 0;
        *page += down ? 1 : -1;
        SetCurrentEntry((uint16_t)(kColumn[c] + (down ? 0 : TI_ROWS - 1)));
        return 1;
    }
    return 0;
}

static void tournaInfo_name_onSelect(void)    {}
static void tournaInfo_friendlyMatch_OnSelect(void) {}

/* FIRE on a leg of this player's: it is the match (SWOS 2020's setSelectedMatchInfo). */
static void ti_pick_row(void)
{
    MenuEntry *sel = ti_selected();
    int32_t r;
    if (s_tiBrowse || s_tiFake)
        return;                         /* (MATCH INFO: to look at) */
    for (r = 0; r < TI_ROWS; r++)
        if (sel == entry_at(TournaInfoMenu_home_01 + r)) {
            const OpenLeg *l = ti_leg(r);
            if (!l || (SDL_strcasecmp(l->home, United_UserName()) != 0 && SDL_strcasecmp(l->away, United_UserName()) != 0))
                return;
            s_picked = *l;
            s_havePicked = 1;
            SetExitMenuFlag();
            return;
        }
}
static void tournaInfoMenu_HomeUser_OnSelect(void) { ti_pick_row(); }

static void pick_match(void)
{
    s_tiSrc = s_legs;
    s_tiSrcCount = s_legCount;
    s_tiBrowse = 0;
    ti_group();
    s_tiCur = s_tiPage = s_tiMatchPage = 0;
    s_havePicked = 0;
    OnlineMenus_Show("swos2020/tournaInfoMenu");
}

void UnitedMatches_BrowseTournaments(const char *player, const OpenLeg *legs, int32_t count)
{
    s_tiSrc = legs;
    s_tiSrcCount = count;
    s_tiBrowse = 1;
    snprintf(s_tiPlayer, sizeof s_tiPlayer, "%s", player);
    ti_group();
    s_tiCur = s_tiPage = s_tiMatchPage = 0;
    OnlineMenus_Show("swos2020/tournaInfoMenu");
    s_tiBrowse = 0;
}

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(openLobbyMenu_OnInit),
    HANDLER(openLobbyMenu_OnDraw),
    HANDLER(selectFriendly),
    HANDLER(selectRanked),
    HANDLER(selectLeagueAndTournament),
    HANDLER(selectExitOpenLobby),
    HANDLER(tournaInfoMenu_OnDraw),
    HANDLER(tournaInfo_scrollUp_onSelect),
    HANDLER(tournaInfo_scrollDown_onSelect),
    HANDLER(tournaInfo_scrollUp2_onSelect),
    HANDLER(tournaInfo_scrollDown2_onSelect),
    HANDLER(tournaInfo_name_onSelect),
    HANDLER(tournaInfo_friendlyMatch_OnSelect),
    HANDLER(tournaInfoMenu_HomeUser_OnSelect),
};
#undef HANDLER

void UnitedMatches_Register(void)
{
    MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
}

#else

#include <string.h>

int32_t     Account_ChooseMode(void)            { return 0; }
void        Account_LobbyOpened(int32_t host)   { (void)host; }
void        Account_LobbyPeer(const char *name) { (void)name; }
void        Account_LobbyPoll(void)             {}
void        Account_LobbyClosed(void)           {}
int32_t     Account_ChosenStyle(void)           { return -1; }
int32_t     Account_JoinAllowed(const char *name) { (void)name; return 1; }
int32_t     Account_PlayerInfo(const char *name, char *country, uint32_t cap, int32_t *srn)
{ (void)name; (void)country; (void)cap; (void)srn; return 0; }
int32_t     Account_CupLocked(void)             { return 0; }
int32_t     Account_LobbyCanStart(void)         { return 1; }
int32_t     Account_ResultPending(void)         { return 0; }
const char *Account_MatchText(void)             { return 0; }
const char *Account_MatchTournament(void)       { return 0; }
const char *Account_MatchOpponent(void)         { return 0; }
void        Account_ShowPlayer(const char *name) { (void)name; }
void        Account_SelectMatch(void)           {}
void        Account_UserSelected(const char *name) { (void)name; }
void        Account_MatchPlayed(const AccountResult *result) { (void)result; }
void        Account_MatchInfo(AccountMatchInfo *info) { memset(info, 0, sizeof *info); }
void        UnitedMatches_Register(void)        {}
int32_t     Account_KickoffRule(void)           { return -1; }
int32_t     United_MatchListScroll(int32_t down) { (void)down; return 0; }

#endif
