/*
 * mod_discord2020.c -- the discord2020 mod (bin/mods/discord2020; static in SWOS United): an
 * online match on Discord, SWOS 2020's LIVE TICKERS and LIVE SCORE BOARDS (include/live_ticker.h).
 * SWOS 2020's are LiveTicker::poll(), livescoreWebhook() and postToDiscordProxy() (its
 * src/mpgame.cpp, src/util/util.cpp); the lines here are its lines, its emoji (its Discord
 * server's own) and its channels.
 *
 * What it hears comes through OpenSWOS's mod hooks for an online match as played (mod_api.h):
 * netFrame (a frame played, again after a rollback), matchMoment (an injury, a substitution:
 * every run), soundEvent (the PC sound events: goals, cards, the woodwork, ...) and netConfirmed.
 * The lobby (online_menus.c) says who plays whom and how the match ended: LiveTicker_Begin/End.
 * Its setting: [mod.discord2020] webhook = a test channel's (SWOS.ini). There is no switch for the
 * posts since 2026-12-08: an older SWOS.ini's post = off is passed over.
 */
#include "live_ticker.h"

#ifdef SWOS_SDL_BUILD

#include "project_identity.h"
#include "mod_api.h"
#include "mods.h"
#include "netplay_lobby.h"
#include "dos_gameplay.h"    /* DosGameplay_TargetFps */
#include "dos_sound.h"
#include "dos_mode.h"
#include "game_types.h"
#include "mm_client.h"
#include "mjson.h"
#ifdef SWOS_HTTPS
#include "https_client.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

extern TeamGeneralInfo _topTeamData, _bottomTeamData;
extern TeamGeneralInfo *_lastTeamPlayed;
extern Sprite   *_lastPlayerPlayed, *_lastKeeperPlayed, *_bookedPlayer;
extern Sprite    _goalie1Sprite, _goalie2Sprite;
extern uint16_t  _ingameTeamPlayerOffsets[];
extern uint16_t  _statsTeam1Goals, _statsTeam2Goals, _team1PenaltyGoals, _team2PenaltyGoals;
extern uint16_t  _gameState, _penalty, _cameraDirection, _pitchNumberAndType;
extern uint16_t  _penaltiesState[1], _savedTeam1Goals[1], _savedTeam2Goals[1];
extern Sprite   *_penaltyShooterSprite;
extern uint16_t  _team1PenaltyAttempts, _team2PenaltyAttempts, _playingPenalties;
extern uint8_t   _gameTime[];

/* SWOS 2020's Discord server's emoji. */
#define EMO_PLAY    "<:play:368864435189710848>"
#define EMO_TICK    "<:tick:284642999319920641>"
#define EMO_BALL    "<:ball:1049883986450731080>"
#define EMO_YELLOW  "<:yellow:1049885198982058004>"
#define EMO_RED     "<:red:1049884826141982830>"
static const char *const k_styleEmoji[GAMEPLAY_STYLES] = {
    "<:amiga:1050533088062607360>", "<:dos:1050532548519931915>", "<:xbox:1050546296513110046>",
};
static const char *const k_injuryEmoji[8] = {
    "", "<:injury1:1049879183343489075>", "<:injury2:1049879642179375185>",
    "<:injury3:1049880059885920256>", "<:injury4:1049880468243349574>",
    "<:injury5:1049880800201551934>", "<:injury6:1049881107706957824>",
    "<:injury7:1049881644808556574>",
};
static const char *const k_pitchNames[7] = { "FROZEN", "MUDDY", "WET", "SOFT", "NORMAL", "DRY", "HARD" };

/* ---- the settings ---- */

#define SLUG "discord2020"

static int32_t s_cfgOn = 1;
static char    s_webhook[256];

/* [mod.discord2020] webhook (SWOS_DISCORD=0 and SWOS_DISCORD_WEBHOOK for a run); the mod
 * off (a rig's), nothing. Read at each match's start, in the lobby -- never inside a frame. */
static void read_settings(void)
{
    const char *env = getenv("SWOS_DISCORD_WEBHOOK");
    s_cfgOn = Mods_IsOn(SLUG);          /* (no setting: it posts, always -- the owner, 2026-12-08) */
    snprintf(s_webhook, sizeof s_webhook, "%s", env && env[0] ? env : ModApi_Setting(SLUG, "webhook", ""));
    env = getenv("SWOS_DISCORD");
    if (env && env[0])
        s_cfgOn = s_cfgOn && strcmp(env, "0") != 0;
}

/* A matchmaker on this machine or the local network: a test, not a match for Discord. */
static int32_t local_server(void)
{
    const char *h = MmClient_DefaultHost();
    int32_t b = 0;
    if (!h || !h[0])
        return 0;
    if (strcmp(h, "localhost") == 0 || strncmp(h, "127.", 4) == 0 || strncmp(h, "10.", 3) == 0 ||
        strncmp(h, "192.168.", 8) == 0 || strcmp(h, "::1") == 0)
        return 1;
    if (sscanf(h, "172.%d.", &b) == 1 && b >= 16 && b <= 31)
        return 1;
    return 0;
}

/* ---- posting, on a thread of its own ---- */

typedef struct Post {
    struct Post *next;
    char         type[32];
    char        *text;
} Post;

static SDL_mutex  *s_qLock;
static SDL_cond   *s_qCond;
static Post       *s_qHead, *s_qTail;
static SDL_Thread *s_worker;

#ifdef SWOS_HTTPS
static char *json_content(const char *prefix, const char *text)
{
    size_t n = strlen(prefix) + strlen(text), o = 0;
    char *out = (char *)malloc(n * 6 + 32);
    const char *parts[2] = { prefix, text };
    int32_t k;
    if (!out)
        return NULL;
    o += (size_t)sprintf(out, "{\"content\":\"");
    for (k = 0; k < 2; k++) {
        const unsigned char *p;
        for (p = (const unsigned char *)parts[k]; *p; p++) {
            if (*p == '"' || *p == '\\') {
                out[o++] = '\\';
                out[o++] = (char)*p;
            } else if (*p == '\n') {
                out[o++] = '\\';
                out[o++] = 'n';
            } else if (*p < 0x20) {
                o += (size_t)sprintf(out + o, "\\u%04x", *p);
            } else {
                out[o++] = (char)*p;
            }
        }
    }
    strcpy(out + o, "\"}");
    return out;
}

static void send_post(const Post *p)
{
    char *body = NULL;
    const char *url;
    HttpsReply reply;
    int32_t attempt;

    if (s_webhook[0]) {             /* a test channel: every post, with the channel it is for */
        char prefix[48];
        snprintf(prefix, sizeof prefix, "`%s` ", p->type);
        body = json_content(prefix, p->text);
        url = s_webhook;
    } else {
        size_t n = strlen(p->text) * 3 + 1;
        char *esc = (char *)malloc(n);
        body = (char *)malloc(n + 64);
        if (esc && body) {
            Https_Escape(p->text, esc, (uint32_t)n);
            sprintf(body, "type=%s&content=%s", p->type, esc);
        }
        free(esc);
        url = PROJECT_DISCORD_PROXY;
    }
    if (!body)
        return;
    for (attempt = 0; attempt < 3; attempt++) {
        memset(&reply, 0, sizeof reply);
        Https_Request(url, body, &reply);
        Https_Free(&reply);
        if (reply.status != 429)
            break;
        SDL_Delay(2000);            /* Discord's rate limit: try again */
    }
    /* (never the URL: a test webhook is a secret) */
    fprintf(stderr, "[ticker] posted to %s: %d\n", p->type, (int)reply.status);
    free(body);
    SDL_Delay(300);                 /* (a webhook takes about five posts in two seconds) */
}
#endif

static int worker_main(void *unused)
{
    (void)unused;
    for (;;) {
        Post *p;
        SDL_LockMutex(s_qLock);
        while (!s_qHead)
            SDL_CondWait(s_qCond, s_qLock);
        p = s_qHead;
        s_qHead = p->next;
        if (!s_qHead)
            s_qTail = NULL;
        SDL_UnlockMutex(s_qLock);
#ifdef SWOS_HTTPS
        send_post(p);
#endif
        free(p->text);
        free(p);
    }
    return 0;
}

static int32_t s_test;                  /* SWOS_TICKER_TEST (below): the lines logged, never sent */

static void post(const char *type, const char *text)
{
    Post *p;
    fprintf(stderr, "[ticker] %s: %s\n", type, text);
    if (s_test)
        return;
#ifndef SWOS_HTTPS
    return;
#endif
    if (!s_qLock) {
        s_qLock = SDL_CreateMutex();
        s_qCond = SDL_CreateCond();
    }
    if (!s_worker) {
        s_worker = SDL_CreateThread(worker_main, "discord", NULL);
        if (!s_worker)
            return;
        SDL_DetachThread(s_worker);
    }
    p = (Post *)calloc(1, sizeof *p);
    if (!p || !(p->text = strdup(text))) {
        free(p);
        return;
    }
    snprintf(p->type, sizeof p->type, "%s", type);
    SDL_LockMutex(s_qLock);
    if (s_qTail)
        s_qTail->next = p;
    else
        s_qHead = p;
    s_qTail = p;
    SDL_CondSignal(s_qCond);
    SDL_UnlockMutex(s_qLock);
}

/* ---- the match ---- */

static LiveTickerMatch s_m;
static int32_t s_enabled;               /* this match goes to Discord */
static int32_t s_collect;               /* ... and this machine posts its moments (the host) */
static int32_t s_frame;                 /* the frame being played */
static int32_t s_confirmed;
static int32_t s_injuries[2];
static int32_t s_finalPosted;           /* the final whistle's line has gone */

enum {
    LINE,
    LINE_FINAL,                         /* the final whistle's: the score board goes with it */
    LINE_WOODWORK                       /* the post or the bar: once a touch (post_line) */
};

/* A moment reported in a frame that is not confirmed yet. */
#define PENDING_MAX 48
typedef struct {
    int32_t frame;
    int32_t injuryTeam;                 /* an injury: its team, for the score board's count */
    int32_t kind;                       /* LINE_... */
    char    text[320];
} Pending;
static Pending s_pending[PENDING_MAX];
static int32_t s_pendingCount;

/* The state at the start of each frame, for what is seen from one frame to the next. */
#define SNAP_FRAMES 256
typedef struct {
    int32_t  frame;
    uint16_t gameState;
    int16_t  minute;
    uint8_t  shootout, playing;     /* (playing: _playingPenalties -- 0 again when the shoot-out ends) */
    uint16_t attempts[2], goals[2]; /* the shoot-out's kicks begun and goals, a team each */
    uint8_t  kickTeam;              /* the kick under way: its team (1, 2), 0 none */
    uint16_t kickGoals;             /* ... and that team's goals when it began */
    uint8_t  kickSaid;              /* ... and its miss said already (the commentary's events) */
} Snap;
static uint8_t s_kickSaid;          /* the kick under way's miss said (sound_event) -- a snapshot's */
static Snap s_snap[SNAP_FRAMES];

/* A goal, between its DOS_EV_GOAL and the DOS_EV_SCORE after it. */
static struct { int32_t have, team, own, shootout; char name[24]; } s_goal;
static int32_t s_penaltyTeam;           /* the last penalty's, for a miss */

static const char *ticker_type(void)
{
    return s_m.mode == LOBBY_MODE_RANKED ? "live_ticker_ranked"
         : s_m.mode == LOBBY_MODE_LEAGUE ? "live_ticker_tournament" : "live_ticker_friendly";
}

static const char *board_type(void)
{
    return s_m.mode == LOBBY_MODE_RANKED ? "live_scoreboard_ranked"
         : s_m.mode == LOBBY_MODE_LEAGUE ? "live_scoreboard_tourney" : "live_scoreboard_friendly";
}

static int32_t minute(void)
{
    return _gameTime[1] * 100 + _gameTime[2] * 10 + _gameTime[3];
}

static void copy_name(char *out, uint32_t cap, const int8_t *in, uint32_t inCap)
{
    uint32_t i = 0, o = 0;
    while (i < inCap && in[i] == ' ')
        i++;
    for (; i < inCap && in[i] && o + 1 < cap; i++)
        out[o++] = (char)in[i];
    while (o && out[o - 1] == ' ')
        o--;
    out[o] = 0;
}

static TeamGeneralInfo *team_info(int32_t team)
{
    return _topTeamData.teamNumber == team ? &_topTeamData : &_bottomTeamData;
}

static void sprite_name(const Sprite *s, char *out, uint32_t cap)
{
    const PlayerInfo *pi;
    if (!s || s->teamNumber < 1 || s->teamNumber > 2 || s->playerOrdinal < 1 || s->playerOrdinal > 16) {
        snprintf(out, cap, "?");
        return;
    }
    pi = (const PlayerInfo *)((const uint8_t *)team_info(s->teamNumber)->inGameTeamPtr +
                              _ingameTeamPlayerOffsets[s->playerOrdinal - 1] + 42);
    copy_name(out, cap, pi->shortName, sizeof pi->shortName);
}

static const char *team_name(int32_t team)
{
    return team == 1 || team == 2 ? s_m.team[team - 1] : "?";
}

/* "**1 - 0**": the ninety minutes and extra time (the shoot-out's are apart: while it is on, the
 * score counts its goals alone, and after it is the one before it again). */
static int32_t goals(int32_t team)
{
    if (_playingPenalties)
        return team == 1 ? _savedTeam1Goals[0] : _savedTeam2Goals[0];
    return team == 1 ? _statsTeam1Goals : _statsTeam2Goals;
}

/* This match had a shoot-out (its goals stay in their counters into the next match). */
static int32_t had_shootout(void)
{
    return (int16_t)_penaltiesState[0] == -1;
}

/* "`[A vs. B]`" */
static const char *vs(void)
{
    static char text[64];
    snprintf(text, sizeof text, "`[%s vs. %s]`", s_m.name[0], s_m.name[1]);
    return text;
}

static void flag_emoji(const char *iso2, char *out, uint32_t cap)
{
    if (strcmp(iso2, "GB-ENG") == 0)
        snprintf(out, cap, ":england:");
    else if (strcmp(iso2, "GB-SCT") == 0)
        snprintf(out, cap, ":scotland:");
    else if (strcmp(iso2, "GB-WLS") == 0)
        snprintf(out, cap, ":wales:");
    else if (strcmp(iso2, "GB-NIR") == 0)
        snprintf(out, cap, ":flag_gb:");
    else if (strlen(iso2) == 2)
        snprintf(out, cap, ":flag_%c%c:", iso2[0] | 0x20, iso2[1] | 0x20);
    else    /* SWOS 2020's: the pirate flag, as the character */
        snprintf(out, cap, "\xF0\x9F\x8F\xB4\xE2\x80\x8D\xE2\x98\xA0\xEF\xB8\x8F");
}

static void score_board(void);

/* The final whistle's line has been decided on: it, and the match's stats, which are final now. */
static void post_final(const char *text)
{
    s_finalPosted = 1;
    post(ticker_type(), text);
    score_board();
}

/* A confirmed frame's line. A ball that stays on the post or the bar hits it again frame after
 * frame, and the game says so each time: one line until it has been off the woodwork for a second.
 * Decided here, not as it is reported -- a rollback plays the frames again. */
static int32_t s_woodFrame;             /* the last confirmed touch */

static void post_line(const char *text, int32_t frame, int32_t injuryTeam, int32_t kind)
{
    if (injuryTeam)
        s_injuries[injuryTeam - 1]++;
    if (kind == LINE_FINAL) {
        post_final(text);
        return;
    }
    if (kind == LINE_WOODWORK) {
        const int32_t since = frame - s_woodFrame;
        s_woodFrame = frame;
        if (since < DosGameplay_TargetFps())
            return;
    }
    post(ticker_type(), text);
}

static void add_event(const char *text, int32_t injuryTeam, int32_t kind)
{
    if (s_frame <= s_confirmed) {           /* (a frame already confirmed: nothing to wait for) */
        post_line(text, s_frame, injuryTeam, kind);
        return;
    }
    if (s_pendingCount == PENDING_MAX)
        return;
    s_pending[s_pendingCount].frame = s_frame;
    s_pending[s_pendingCount].injuryTeam = injuryTeam;
    s_pending[s_pendingCount].kind = kind;
    snprintf(s_pending[s_pendingCount].text, sizeof s_pending[0].text, "%s", text);
    s_pendingCount++;
}

static void add(const char *text, int32_t injuryTeam)
{
    add_event(text, injuryTeam, LINE);
}

static void won_str(char *out, uint32_t cap);
static void score_str(char *out, uint32_t cap);

/* The game has ended: EndOfGame's state, the DOS shoot-out's walk off (it skips that one:
 * goalkeeper.c), or the result. A half or extra time ends in none of them. */
static int32_t final_state(uint16_t state)
{
    return state == ST_GAME_ENDED || state == ST_PLAYERS_GOING_TO_SHOWER || state == ST_RESULT_AFTER_THE_GAME;
}

/* SWOS 2020's line, with the whistle. */
static void match_over_text(char *text, uint32_t cap)
{
    char won[64], score[96];
    won_str(won, sizeof won);
    score_str(score, sizeof score);
    snprintf(text, cap, ":alarm_clock: *(%d mins.)* %s *Match is over!* %s. %s", minute(), vs(), won, score);
}

void LiveTicker_Begin(const LiveTickerMatch *match)
{
    char text[400], flag1[48], flag2[48], mode[80];

    s_m = *match;
    read_settings();
    s_enabled = s_cfgOn && (s_webhook[0] || (PROJECT_DISCORD_PROXY[0] && !local_server() &&
                                             !getenv("SWOS_UNITED_DRY_RUN")));
    s_collect = s_enabled && s_m.host;
    s_frame = 0;
    s_confirmed = -1;
    s_pendingCount = 0;
    s_injuries[0] = s_injuries[1] = 0;
    s_finalPosted = 0;
    s_goal.have = 0;
    s_woodFrame = -1000;
    s_penaltyTeam = 0;
    memset(s_snap, 0xFF, sizeof s_snap);
    fprintf(stderr, "[ticker] this match %s on Discord%s\n", s_enabled ? "goes" : "does not go",
            !s_enabled ? "" : s_webhook[0] ? " (the test webhook)" : s_collect ? " (this machine posts)" : "");
    if (!s_collect)
        return;

    flag_emoji(s_m.country[0], flag1, sizeof flag1);
    flag_emoji(s_m.country[1], flag2, sizeof flag2);
    if (s_m.mode == LOBBY_MODE_RANKED)
        snprintf(mode, sizeof mode, "- **RANKED MATCH**");
    else if (s_m.mode == LOBBY_MODE_LEAGUE)
        snprintf(mode, sizeof mode, "- **%s**", s_m.tournament[0] ? s_m.tournament : "TOURNAMENT");
    else
        snprintf(mode, sizeof mode, "- **FRIENDLY MATCH**");
    {
        char *c;
        for (c = mode; *c; c++)
            if (*c >= 'a' && *c <= 'z')
                *c = (char)(*c - 'a' + 'A');
    }
    snprintf(text, sizeof text, ":tv: :radio: %s *Welcome to* ***%s %s (%s)*** *vs.* ***%s %s (%s)*** %s",
             s_m.style >= 0 && s_m.style < GAMEPLAY_STYLES ? k_styleEmoji[s_m.style] : "",
             s_m.name[0], flag1, s_m.team[0], s_m.name[1], flag2, s_m.team[1], mode);
    post(ticker_type(), text);
}

static void net_frame(int32_t frame)
{
    char text[320];
    Snap now, *prev;
    int32_t i, n;

    if (!s_collect)
        return;
    /* Played again: what this frame and the ones after it reported is gone until they say it again. */
    for (i = n = 0; i < s_pendingCount; i++)
        if (s_pending[i].frame < frame)
            s_pending[n++] = s_pending[i];
    s_pendingCount = n;
    s_frame = frame;

    now.frame = frame;
    now.gameState = _gameState;
    now.minute = (int16_t)minute();
    now.shootout = (int16_t)_penaltiesState[0] == -1;
    now.playing = _playingPenalties != 0;
    now.attempts[0] = _team1PenaltyAttempts;
    now.attempts[1] = _team2PenaltyAttempts;
    now.goals[0] = _team1PenaltyGoals;
    now.goals[1] = _team2PenaltyGoals;
    now.kickTeam = 0;
    now.kickGoals = 0;
    {   /* (played again from here: the flag as it was at this frame's start) */
        const Snap *was = &s_snap[(uint32_t)frame & (SNAP_FRAMES - 1)];
        if (was->frame == frame)
            s_kickSaid = was->kickSaid;
    }
    now.kickSaid = s_kickSaid;
    prev = &s_snap[(uint32_t)(frame - 1) & (SNAP_FRAMES - 1)];
    if (frame == 0) {
        uint32_t pitch = _pitchNumberAndType & 0xFF;
        snprintf(text, sizeof text, EMO_BALL " *(0 min.)* %s Kick-off (Pitch Type: %s)", vs(),
                 pitch < 7 ? k_pitchNames[pitch] : "?");
        add(text, 0);
    } else if (prev->frame == frame - 1) {
        if (now.gameState != prev->gameState && now.gameState == ST_FIRST_HALF_ENDED) {
            snprintf(text, sizeof text, ":hourglass: *(45 mins.)* %s *It's halftime...* : **%d - %d**",
                     vs(), goals(1), goals(2));
            add(text, 0);
        }
        {
            /* 105 only: at 90 and 120 the match is over, or goes on to extra time or the shoot-out,
             * which say so ("Match is over!", the shoot-out's line) */
            static const int16_t marks[1] = { 105 };
            for (i = 0; i < 1; i++)
                if (prev->minute < marks[i] && now.minute >= marks[i]) {
                    snprintf(text, sizeof text, ":hourglass: *(%d mins.)* %s **%d - %d**", marks[i], vs(),
                             goals(1), goals(2));
                    add(text, 0);
                }
        }
        if (now.shootout && !prev->shootout) {
            snprintf(text, sizeof text, EMO_PLAY " *(%d mins.)* %s *Penalty shootout started*", now.minute, vs());
            add(text, 0);
        }
        {   /* A shoot-out kick missed (Playa, 2026-11-23: SWOS 2020 posted only a save in the match).
             * NextPenalty counts a kick as it BEGINS (goalkeeper.c): when the next one begins, or the
             * shoot-out ends, the one before is decided -- missed when its team's goals have not moved
             * since it began. From the match state at each frame's start (the snapshots), so a rollback
             * that plays the kick again says it again, as the goals' lines are. */
            const int32_t begun = now.attempts[0] + now.attempts[1] != prev->attempts[0] + prev->attempts[1];
            const int32_t ended = prev->playing && !now.playing;
            now.kickTeam = prev->kickTeam;
            now.kickGoals = prev->kickGoals;
            if ((begun || ended) && prev->kickTeam && now.goals[prev->kickTeam - 1] == prev->kickGoals &&
                !now.kickSaid) {    /* (a miss no commentary said: wide, or off the post and out) */
                snprintf(text, sizeof text,
                         ":x: *(%d mins.)* %s **%s** *MISSED A PENALTY!!!* in penalty shootout : **%d - %d**",
                         now.minute, vs(), team_name(prev->kickTeam), (int)now.goals[0], (int)now.goals[1]);
                add(text, 0);
            }
            if (begun) {
                now.kickTeam = now.attempts[0] != prev->attempts[0] ? 1 : 2;
                now.kickGoals = now.goals[now.kickTeam - 1];
            } else if (ended || !now.playing) {
                now.kickTeam = 0;
            }
            if (begun || ended)
                now.kickSaid = s_kickSaid = 0;      /* (a new kick: nothing said of it) */
        }
        if (final_state(now.gameState) && !final_state(prev->gameState)) {
            char over[320];
            match_over_text(over, sizeof over);
            add_event(over, 0, LINE_FINAL);
        }
    }
    s_snap[(uint32_t)frame & (SNAP_FRAMES - 1)] = now;
}

static void net_confirmed(int32_t frame)
{
    int32_t i, n;
    if (!s_collect || frame <= s_confirmed)
        return;
    s_confirmed = frame;
    for (i = n = 0; i < s_pendingCount; i++) {
        if (s_pending[i].frame <= frame) {
            post_line(s_pending[i].text, s_pending[i].frame, s_pending[i].injuryTeam, s_pending[i].kind);
        } else {
            s_pending[n++] = s_pending[i];
        }
    }
    s_pendingCount = n;
}

/* matchMoment: an injury (arg its severity) or a substitution, by the players' slots. */
static void moment(const ModMatchEvent *e)
{
    char text[320], raw[24], n1[24], n2[24];
    const int32_t team = e->team + 1;
    if (!s_collect || team < 1 || team > 2 ||
        (e->kind != MODEVENT_INJURY && e->kind != MODEVENT_SUBSTITUTION))
        return;
    ModApi_MatchPlayerName(e->team, e->player, raw, sizeof raw);
    copy_name(n1, sizeof n1, (const int8_t *)raw, (uint32_t)strlen(raw));
    if (e->kind == MODEVENT_INJURY) {
        const int32_t arg = e->arg;
        snprintf(text, sizeof text, "%s *(%d mins.)* %s **%s (%s)** *got injured*",
                 k_injuryEmoji[arg >= 1 && arg <= 7 ? arg : 0], minute(), vs(), n1, team_name(team));
        add(text, team);
    } else {
        ModApi_MatchPlayerName(e->team, e->arg, raw, sizeof raw);
        copy_name(n2, sizeof n2, (const int8_t *)raw, (uint32_t)strlen(raw));
        snprintf(text, sizeof text, ":arrows_counterclockwise: *(%d mins.)* %s **%s** *comes in for* **%s** **(%s)**",
                 minute(), vs(), n1, n2, team_name(team));
        add(text, 0);
    }
}

static void sound_event(uint8_t event, uint16_t arg)
{
    char text[320], name[24];
    int32_t team;

    if (!s_collect)
        return;
    switch (event) {
    case DOS_EV_GOAL:
    case DOS_EV_OWN_GOAL: {             /* (the scorer as GoalScored takes them, handleGoalScored) */
        Sprite *s = _lastPlayerPlayed;
        if (_lastKeeperPlayed && (s == &_goalie1Sprite || s == &_goalie2Sprite))
            s = _lastKeeperPlayed;
        sprite_name(s, s_goal.name, sizeof s_goal.name);
        s_goal.own = event == DOS_EV_OWN_GOAL;
        team = s ? s->teamNumber : 0;
        s_goal.team = s_goal.own ? 3 - team : team;
        s_goal.shootout = arg & 1;
        s_goal.have = 1;
        s_penaltyTeam = 0;
        break;
    }
    case DOS_EV_SCORE:                  /* right after the goal: the new score */
        if (!s_goal.have)
            break;
        s_goal.have = 0;
        if (s_goal.shootout)
            snprintf(text, sizeof text, "%s *(%d mins.)* %s **%s** *%s* **%s** in penalty shootout : **%d - %d**",
                     s_goal.own ? ":man_facepalming:" : ":soccer:", minute(), vs(), s_goal.name,
                     s_goal.own ? "scored an own goal for" : "scored for", team_name(s_goal.team),
                     (int)_team1PenaltyGoals, (int)_team2PenaltyGoals);
        else
            snprintf(text, sizeof text, "%s *(%d mins.)* %s **%s** *%s* **%s** : **%d - %d**",
                     s_goal.own ? ":man_facepalming:" : ":soccer:", minute(), vs(), s_goal.name,
                     s_goal.own ? "scored an own goal for" : "scored for", team_name(s_goal.team),
                     goals(1), goals(2));
        add(text, 0);
        break;
    case DOS_EV_YELLOW_CARD:
    case DOS_EV_RED_CARD:
        sprite_name(_bookedPlayer, name, sizeof name);
        snprintf(text, sizeof text, "%s *(%d mins.)* %s **%s (%s)** *%s*",
                 event == DOS_EV_RED_CARD ? EMO_RED : EMO_YELLOW, minute(), vs(), name,
                 team_name(_bookedPlayer ? _bookedPlayer->teamNumber : 0),
                 event == DOS_EV_RED_CARD ? "got sent off" : "got booked");
        add(text, 0);
        break;
    case DOS_EV_WOODWORK:               /* (SWOS 2020: the team that played it last) */
        team = _lastTeamPlayed ? _lastTeamPlayed->teamNumber : 0;
        snprintf(text, sizeof text, "%s *(%d mins.)* %s **%s** *hit the %s!!!* : **%d - %d**",
                 arg ? ":grey_exclamation:" : ":white_square_button:", minute(), vs(), team_name(team),
                 arg ? "post" : "bar", goals(1), goals(2));
        add_event(text, 0, LINE_WOODWORK);
        break;
    case DOS_EV_CORNER:                 /* for the other team (game_timers.c) */
        team = _lastTeamPlayed ? 3 - _lastTeamPlayed->teamNumber : 0;
        snprintf(text, sizeof text, EMO_PLAY " *(%d mins.)* %s *Corner kick for* **%s**... it is still **%d - %d**",
                 minute(), vs(), team_name(team), goals(1), goals(2));
        add(text, 0);
        break;
    case DOS_EV_PENALTY:                /* the team fouled: camera direction 0 is the top team's */
        team = (_cameraDirection == 0 ? &_topTeamData : &_bottomTeamData)->teamNumber;
        s_penaltyTeam = team;
        snprintf(text, sizeof text, EMO_PLAY " *(%d mins.)* %s *Penalty for* **%s** : **%d - %d**",
                 minute(), vs(), team_name(team), goals(1), goals(2));
        add(text, 0);
        break;
    case DOS_EV_KEEPER_SAVED:
    case DOS_EV_NEAR_MISS:
        if (arg & 1) {      /* a shoot-out kick saved or missed: the commentary's penalty_saved /
                             * penalty_missed (dos_sound.c) -- said now, with its taker; once a kick */
            const Sprite *k = _penaltyShooterSprite;
            if (s_kickSaid || !k)
                break;
            s_kickSaid = 1;
            sprite_name((Sprite *)k, name, sizeof name);
            snprintf(text, sizeof text,
                     ":x: *(%d mins.)* %s **%s** *(%s)* *MISSED A PENALTY!!!* in penalty shootout : **%d - %d**",
                     minute(), vs(), name, team_name(k->teamNumber), (int)_team1PenaltyGoals, (int)_team2PenaltyGoals);
            add(text, 0);
            break;
        }
        /* a penalty in the match missed */
        if (!_penalty || !s_penaltyTeam)
            break;
        snprintf(text, sizeof text, ":x: *(%d mins.)* %s **%s** *MISSED A PENALTY!!!* : **%d - %d**",
                 minute(), vs(), team_name(s_penaltyTeam), goals(1), goals(2));
        s_penaltyTeam = 0;
        add(text, 0);
        break;
    default:
        break;
    }
}

/* ---- the end ---- */

/* SWOS 2020's getScoreStr(true): "**2 - 1**", with the aggregate and the shoot-out. */
static void score_str(char *out, uint32_t cap)
{
    char agg[48] = "", pens[48] = "";
    if (s_m.legs == 2 && s_m.leg == 2)
        snprintf(agg, sizeof agg, "**%d - %d** ON AGG, ", s_m.firstLeg1 + goals(1), s_m.firstLeg2 + goals(2));
    if (had_shootout())
        snprintf(pens, sizeof pens, ", **%d - %d** ON PENS%s", (int)_team1PenaltyGoals, (int)_team2PenaltyGoals,
                 minute() > 90 ? " AET" : "");
    snprintf(out, cap, "%s**%d - %d**%s", agg, goals(1), goals(2), pens);
}

/* ... and getWonStr(true). */
static void won_str(char *out, uint32_t cap)
{
    int32_t a = goals(1), b = goals(2);
    if (s_m.legs == 2 && s_m.leg == 1) {
        snprintf(out, cap, "*1ST LEG:*");
        return;
    }
    if (s_m.legs == 2) {
        a += s_m.firstLeg1;
        b += s_m.firstLeg2;
    }
    if (a == b && had_shootout()) {
        a = _team1PenaltyGoals;
        b = _team2PenaltyGoals;
    }
    if (a == b)
        snprintf(out, cap, "*GAME TIED*");
    else
        snprintf(out, cap, "**%s** *WON*", s_m.name[a > b ? 0 : 1]);
}

static void score_board(void)
{
    static const char *const kModes[3] = { "FRIENDLY", "TOURNAMENT", "RANKED" };
    const TeamStatisticsData *t1 = team_info(1)->teamStatsPtr, *t2 = team_info(2)->teamStatsPtr;
    char text[1800], score[96], flag1[48], flag2[48], mode[96], leg[16] = "";
    int32_t o = 0, poss = 0, total;

    if (!t1 || !t2)
        return;
    flag_emoji(s_m.country[0], flag1, sizeof flag1);
    flag_emoji(s_m.country[1], flag2, sizeof flag2);
    score_str(score, sizeof score);
    if (s_m.mode == LOBBY_MODE_LEAGUE && s_m.tournament[0])
        snprintf(mode, sizeof mode, "TOURNAMENT (%s)", s_m.tournament);
    else
        snprintf(mode, sizeof mode, "%s", kModes[s_m.mode >= 0 && s_m.mode <= 2 ? s_m.mode : 0]);
    {
        char *c;
        for (c = mode; *c; c++)
            if (*c >= 'a' && *c <= 'z')
                *c = (char)(*c - 'a' + 'A');
    }
    if (s_m.legs == 2)
        snprintf(leg, sizeof leg, s_m.leg == 1 ? " (1ST LEG)" : " (2ND LEG)");
    total = (uint16_t)t1->ballPossession + (uint16_t)t2->ballPossession;
    if (total)
        poss = (int32_t)((uint32_t)(uint16_t)t1->ballPossession * 100u / (uint32_t)total);

#define LINE(...) o += snprintf(text + o, o < (int32_t)sizeof text ? sizeof text - (uint32_t)o : 0, __VA_ARGS__)
    LINE(EMO_PLAY " **%s** %s *(%s)* vs **%s** %s *(%s)* %s " EMO_TICK "\n",
         s_m.name[0], flag1, s_m.team[0], s_m.name[1], flag2, s_m.team[1], score);
    LINE("```Location     :   %s - %s\n", s_m.location[0][0] ? s_m.location[0] : "?",
         s_m.location[1][0] ? s_m.location[1] : "?");
    LINE("Game Mode    :   %s\n", mode);
    LINE("Game Style   :   %s\n", Gameplay_StyleName(s_m.style));
    LINE("Game DB      :   %s\n", s_m.teamDb);
    LINE("Pitch Type   :   %s\n", (_pitchNumberAndType & 0xFF) < 7 ? k_pitchNames[_pitchNumberAndType & 0xFF] : "?");
    LINE("Tactics      :   %s - %s\n", s_m.tactic[0], s_m.tactic[1]);
    if (s_m.legs == 2 && s_m.leg == 2)
        LINE("Score        :  %2d  -  %d (AGG.)\n", s_m.firstLeg1 + goals(1), s_m.firstLeg2 + goals(2));
    LINE("Score        :  %2d  -  %d%s\n", goals(1), goals(2), leg);
    if (had_shootout())
        LINE("Score        :  %2d  -  %d (PENS.)\n", (int)_team1PenaltyGoals, (int)_team2PenaltyGoals);
    LINE("Possession   : %2d%%  -  %d%%\n", total ? poss : 0, total ? 100 - poss : 0);
    LINE("Attempts     :  %2d  -  %d\n", t1->goalAttempts, t2->goalAttempts);
    LINE("On Target    :  %2d  -  %d\n", t1->onTarget, t2->onTarget);
    LINE("Corners      :  %2d  -  %d\n", t1->cornersWon, t2->cornersWon);
    LINE("Fouls        :  %2d  -  %d\n", t1->foulsConceded, t2->foulsConceded);
    LINE("Yellow Cards :  %2d  -  %d\n", t1->bookings, t2->bookings);
    LINE("Red Cards    :  %2d  -  %d\n", t1->sendingsOff, t2->sendingsOff);
    LINE("Injuries     :  %2d  -  %d\n```", s_injuries[0], s_injuries[1]);
#undef LINE
    post(board_type(), text);
}

void LiveTicker_End(int32_t finished, const char *why)
{
    char text[400];
    const char *me, *other;

    if (!s_enabled)
        return;
    s_enabled = 0;
    me = s_m.name[s_m.localPlayer == 2 ? 1 : 0];
    other = s_m.name[s_m.localPlayer == 2 ? 0 : 1];
    if (finished) {
        if (!s_collect)
            return;
        net_confirmed(0x7FFFFFFF);       /* every frame was played */
        if (!s_finalPosted) {                   /* (a test's cut-off match has no whistle) */
            match_over_text(text, sizeof text);
            post_final(text);
        }
        s_collect = 0;
        return;
    }
    s_collect = 0;
    /* Cut short. The player who left says so -- the other's game hears "THE OTHER PLAYER LEFT"
     * and says nothing, so it is said once; a game that went quiet (killed, crashed, the network)
     * is said by the one still there. */
    if (!why)
        why = "";
    if (strcmp(why, "YOU LEFT THE MATCH") == 0 || strcmp(why, "YOU CLOSED THE GAME") == 0) {
        snprintf(text, sizeof text, ":bangbang: *(%d mins.)* %s **%s** quit the match with *%s* : **%d - %d**",
                 minute(), vs(), me, why[4] == 'L' ? "ESC" : "the window closed", goals(1), goals(2));
        post(ticker_type(), text);
        post("quitter_report", text);
    } else if (strcmp(why, "THE CONNECTION WENT QUIET") == 0 || strcmp(why, "A NETWORK ERROR ENDED THE MATCH") == 0) {
        snprintf(text, sizeof text, ":rotating_light: *(%d mins.)* %s **%s** *lost the connection to* **%s** : **%d - %d**",
                 minute(), vs(), me, other, goals(1), goals(2));
        post(ticker_type(), text);
        post("quitter_report", text);
    } else if (strcmp(why, "THE TWO GAMES WENT OUT OF STEP") == 0 && s_m.host) {
        snprintf(text, sizeof text, ":rotating_light: *(%d mins.)* %s *The match ended: the two games went out of step* : **%d - %d**",
                 minute(), vs(), goals(1), goals(2));
        post(ticker_type(), text);
    }
}

/* SWOS_TICKER_TEST=1: an offline match (the PRACTICE shoot-out's test: SWOS_PRACTICE_SHOOTOUT_TEST)
 * told to the ticker as an online one's host would -- each frame its netFrame and netConfirmed --
 * the lines logged ([ticker] ...) and never sent anywhere. */
static void ticker_test_frame(void)
{
    static int32_t begun;
    const int32_t f = (int32_t)ModApi_MatchFrames();
    if (!getenv("SWOS_TICKER_TEST"))
        return;
    if (!begun) {
        begun = 1;
        s_test = 1;
        memset(&s_m, 0, sizeof s_m);
        s_m.host = 1;
        s_enabled = s_collect = 1;
        s_frame = 0;
        s_confirmed = -1;
        s_pendingCount = 0;
        s_finalPosted = 0;
        s_goal.have = 0;
        s_woodFrame = -1000;
        s_penaltyTeam = 0;
        memset(s_snap, 0xFF, sizeof s_snap);
    }
    net_frame(f);
    net_confirmed(f);
}

/* "discord": another mod's post on SWOS 2020's Discord (SWOS United's challenge wins and shared
 * scenarios: online-records, challenges2020), by the same settings, thread and relay as the match's.
 *   post  {"type": a channel of the relay's ("live_stats_scenario"), "content"}
 * 0 queued; -1 posting is off (the mod off, SWOS_DISCORD=0) or the call is not one. */
static int32_t discord_service(const char *method, const char *args, char *out, uint32_t cap)
{
    static char type[32], content[2000];
    (void)out; (void)cap;
    if (strcmp(method, "post") != 0)
        return -1;
    const int len = (int)strlen(args);
    if (mjson_get_string(args, len, "$.type", type, sizeof type) <= 0 ||
        mjson_get_string(args, len, "$.content", content, sizeof content) <= 0)
        return -1;
    read_settings();
    if (!s_cfgOn)
        return -1;
    post(type, content);
    return 0;
}

static void discord_init(void)
{
    ModApi_RegisterService(SLUG, "discord", discord_service);
}

const ModDef ModDef_discord2020 = {
    .slug         = SLUG,
    .init         = discord_init,
    .matchFrame   = ticker_test_frame,
    .netFrame     = net_frame,
    .netConfirmed = net_confirmed,
    .matchMoment  = moment,
    .soundEvent   = sound_event,
};

#endif /* SWOS_SDL_BUILD */
