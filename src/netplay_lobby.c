/*
 * netplay_lobby.c -- where two connected players set their match up.
 * include/netplay_lobby.h has the model; docs/NETPLAY.md, "The lobby", the story.
 *
 * THREE MESSAGES, each on a p2p_link channel of its own (include/p2p_link.h):
 *
 *   STATE   each player's own side: team, tactic, ready, name. The host's also
 *           carries the match rules and their generation; the joiner's echoes the
 *           rules generation it has seen. Re-sent on every change; the link keeps
 *           only the newest.
 *   START   host -> joiner: the whole match setup (netplay_setup.c), built from
 *           both sides, plus WHICH of the joiner's STATE messages it was built from.
 *   ANSWER  joiner -> host: yes or no to that START.
 *
 * WHY START HAS AN ANSWER. A START is built from the joiner's side as the host last
 * saw it, and the joiner may have changed it since -- un-readied, picked another
 * team -- with the change still in flight. So the joiner accepts a START only if it
 * names the joiner's newest STATE, and says no otherwise; the host goes back to the
 * lobby and says why. Without the answer the host would kick off a match the joiner
 * never agreed to, and the two would desync on frame 0 at best.
 *
 * WHEN EACH SIDE KICKS OFF. The host when the ANSWER arrives; the joiner when the
 * link reports its ANSWER delivered. Both then close the link, and the joiner's BYE
 * cannot beat the ANSWER to the host, because delivery means the host already has
 * it. Messages stay readable after a link fails, so the lobby reads them before it
 * looks at the link state.
 *
 * READY GOES DOWN when what you agreed to changes: your own team or tactic, the
 * OTHER player's team or tactic, or (for the joiner) the host's rules. A match only
 * starts from two ready flags set after the last change either of them could see.
 *
 * THE CHAT has a channel too (CH_CHAT). Its message is the sender's last CHAT_WINDOW lines
 * with the number of the first: the link keeps only the newest message, so each one carries
 * what an earlier, replaced one may not have delivered, and the receiver takes the lines
 * numbered past the last it has. Numbered per lobby, not per connection, so a rematch's
 * reconnect re-sends the window and nothing is shown twice.
 *
 * THE USER TACTICS. Six slots, USER A-F, shared by both teams. Each player's USER
 * tactic travels with their STATE, and the match puts player 1's in USER A and
 * player 2's in USER B -- SWOS 2020's convention -- so two players who both use
 * their own "USER A" do not overwrite each other. Both machines keep a copy of
 * their six slots from before the match and put it back afterwards
 * (NetplayLobby_RestoreTactics): playing online never changes a player's library.
 */
#include "kit_variants.h"
#include "squad_extras.h"
#include "mod_hooks.h"    /* lobbyKeepsReady */
#include "netplay_lobby.h"
#include "world_rules.h"     /* the host's stoppage time */

#if defined(SWOS_SDL_BUILD) || defined(SWOS_AMIGA_NETPLAY)

#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>

#include "endian_helpers.h"
#include "netplay_match.h"
#include "netplay_setup.h"
#include "p2p_link.h"
#include "sim_state.h"
#include "online_account.h"  /* Account_MatchInfo: what a match counts for, for its recording */
#include "replay_v2.h"     /* ReplayRec_SetSetup: the resumable recording */
#include "teams.h"          /* TeamName_Copy */
#include "match_record.h"   /* MatchRecord_Lobby: the lobby announced to LIVE CAST's viewers */
#include "record_proto.h"   /* Record_MatchId */
#include "custom_team.h"   /* CustomTeam_Allowed: what a team from the other player may be */
#include "team_packs.h"    /* TeamPacks_Memory: the fun cup's teams */
#include "team_proto.h"    /* the server's word on both teams */
#include "test_rules.h"     /* the host's CARDS/INJURIES switch */
#include "chat_style.h"     /* SWOS_LOBBY_CHAT_DYNAMIC_FONT */
#include "match_chat.h"     /* MatchChat_Clean: what a chat line may hold */
#include "mod_api.h"        /* ModFriendlyRules: a gameplay mod's rules for a friendly */
#include "seed_proto.h"     /* the match's random numbers, from the server (issue #28) */

#include "net_clock.h"                  /* SDL_GetPerformanceCounter: key entropy fallback */
#ifdef SWOS_SDL_BUILD
#include <time.h>
#define NET_TIME_BITS ((uint64_t)time(NULL) << 32)
#else                                   /* where the beam is, and the clock again */
#define NET_TIME_BITS ((uint64_t)*(volatile uint32_t *)0xDFF004u << 32 ^ SDL_GetTicks())
#endif

#ifdef SWOS_NETPLAY

extern TeamFileEx _selectedTeams[SELECTED_TEAMS_MAX];
extern uint16_t   _numSelectedTeams;
extern uint8_t    _teamTacticsUSERA[], _teamTacticsUSERB[], _teamTacticsUSERC[];
extern uint8_t    _teamTacticsUSERD[], _teamTacticsUSERE[], _teamTacticsUSERF[];
extern uint16_t   _gameLength, _minSubstitutes, _maxSubstitutes;
extern uint16_t   _pitchTypeOrSeason, _friendlyPitchType, _pitchType;
extern uint16_t   _gameType, _trainingGame, _isCareer;
extern uint16_t   _extraTimeState, _penaltiesState, _secondLeg, _playing2ndGame;
extern uint16_t   _team1GoalsFirstLeg, _team2GoalsFirstLeg;

enum { CH_STATE = 0, CH_START = 1, CH_ANSWER = 2, CH_CHAT = 5 };   /* (3 and 4: the match report, PRED) */

enum {
    TACTIC_BYTES   = 370,
    TEAM_PLAYER_CONTROLLED = 2,         /* TEAM_PLAYER_COACH (data/SWOS2_IDA.h TeamControls) */
    RANDOM_PITCH   = 0xFFFF,
};

#define STATE_MAGIC   0x53554C42u       /* "SULB" */
#define START_MAGIC   0x53555354u       /* "SUST" */
#define ANSWER_MAGIC  0x5355414Eu       /* "SUAN" */
#define LOBBY_VERSION 11    /* 2: START carries the match's packet key; 3: and the kick-off state;
                               4: the cup rules; 5: the host's switches; 6: FRAME DELAY's extra
                               frames (STATE) and the match's delay (START); 7: the match's
                               mode and the service's match / leg ids (the rules); 8: each player's
                               CALL BENCH (STATE), which the host puts in the setup; 9: each player's
                               KIT COLOURS (STATE): the setup's rule is EXTENDED only if both are;
                               10: whether each player chose his kit on the UNIFORM screen (STATE),
                               which the host puts in the setup; 11: START carries the match's
                               number (the server's random numbers) and a mod's words, no longer
                               the host's state -- both kick off from the start-up state (issue
                               #28). (Not a version: the STATE's byte
                               of LOBBY_FEATURE_*, after the rest -- a version 10 build without it
                               reads up to its own end and leaves it.) */

/* STATE: magic, version, player, ready, activity, hasTeam, tactic, rulesGen, the ten
 * rules, the name, the team, the USER tactic, the extra delay frames, the CALL BENCH, the
 * KIT COLOURS, whether the kit was chosen; then the features (my_features), which a build
 * from before them neither sends nor reads -- one STATE_BASE_BYTES long is read with none. */
enum { RULE_WORDS = 15 };            /* (the last five: the mode, the match id and the leg id) */
enum { CHAT_WINDOW = 8, CHAT_MAGIC = 0x43484154 /* "CHAT" */ };
enum { STATE_BASE_BYTES = 4 + 2 + 4 + 2 + 2 + RULE_WORDS * 2 + LOBBY_NAME_MAX + NETPLAY_TEAM_BYTES +
                          TACTIC_BYTES + 1 + 1 + 1 + 1,
       STATE_BYTES = STATE_BASE_BYTES + 1 };
/* START: magic, version, the joiner STATE generation it was built on, rulesGen, the
 * packet key, the match's input delay, the match's number (0: no random numbers from the
 * server, the host's own); then the setup's length and the setup; then the count of a
 * gameplay mod's words and the words (the host's rules for a friendly, mod_hooks.h). */
enum { KEY_BYTES = 16, START_HEADER = 4 + 2 + 2 + 2 + KEY_BYTES + 2 + 4 };
/* ANSWER: magic, version, the START generation, accepted, why not (ANSWER_*). */
enum { ANSWER_BYTES = 4 + 2 + 2 + 1 + 1 };
enum { ANSWER_CHANGED = 0, ANSWER_SETUP = 1, ANSWER_NO_SEED = 2, ANSWER_OLD_NUMBER = 3 };

/* THE MATCH'S RANDOM NUMBERS (issue #28). The host's own, once: the setup carried the seeds
 * its game had, so a doctored game could pick seeds whose match it had seen. Now, when the
 * matchmaker started the pairing it gave each player a key (MATCH:, seed_proto.h); each START
 * is a match with a number of its own, and both players ask the server for that match's
 * numbers -- the host on sending it, the joiner once it has checked it -- and the server gives
 * them when both have asked: after the setup is fixed. The joiner takes no number it has seen
 * before (a known match's numbers again); the host kicks off with the joiner's yes and the
 * numbers in hand, or not at all. The key is the pairing's, for all its rematches. */
enum { SEED_ASK_MS = 300, SEED_JOINER_MS = 5000, SEED_HOST_MS = 7000, SEED_KICKOFF_MS = 10000 };
static struct {
    int32_t  have;
    uint8_t  key[SEED_KEY_BYTES];
    uint32_t number;                    /* host: the last START's; joiner: the last one taken */
} s_matchKey;

void NetplayLobby_SetMatchKey(const uint8_t *key)
{
    memset(&s_matchKey, 0, sizeof s_matchKey);
    if (key) {
        memcpy(s_matchKey.key, key, SEED_KEY_BYTES);
        s_matchKey.have = 1;
        if (getenv("SWOS_SEED_UNKNOWN_KEY"))    /* (test: a key the server never gave) */
            s_matchKey.key[0] ^= 0xA5;
    }
}

static struct {
    LobbyState  state;
    int32_t     me;                     /* 1 host, 2 joiner */
    LobbyPlayer players[2];
    LobbyRules  rules;
    uint16_t    rulesGen;               /* host: bumped per change. joiner: the host's, as seen */
    uint16_t    peerRulesSeen;          /* host: what the joiner last echoed */
    int32_t     dirty;                  /* our STATE needs sending */

    uint16_t    peerStateGen;           /* the peer's STATE we last applied */
    uint16_t    startGen;               /* host: the START on offer */
    uint16_t    startHandled;           /* joiner: newest START answered */
    uint16_t    answerHandled;          /* host: newest ANSWER read */
    int32_t     accepted;               /* joiner: said yes to the START on offer */

    char        peerIp[24];
    uint16_t    peerPort, localPort;
    int32_t     delay;                  /* AUTO: the link's agreed delay */
    int32_t     matchDelay;             /* the START's (0: none agreed yet) */
    int32_t     simWidth;               /* the simulation draw width both agreed */

    int32_t     tacticsSaved;
    uint8_t     savedTactics[6 * TACTIC_BYTES];

    uint8_t    *setup;                  /* the agreed match setup, both sides (ApplyMatch) */
    uint32_t    setupLen;
    uint32_t    modWords[MOD_MATCH_WORDS];  /* a gameplay mod's, the host's for this match (both) */
    int32_t     haveModWords;
    /* The match's random numbers (s_matchKey): */
    uint32_t    matchNo;                /* the START's number, 0 none */
    int32_t     seedWanted, seedHave;
    uint64_t    seed;
    uint32_t    seedSince, seedAskedAt;
    uint16_t    seedStartGen;           /* joiner: the START it is for */
    uint32_t    acceptedAt;             /* joiner: when it said yes (SEED_KICKOFF_MS) */
    int32_t     answered;               /* host: the joiner said yes */
    uint8_t     packetKey[KEY_BYTES];   /* ...and the key its GGPO packets are checksummed with */
    int32_t     keyMade;                /* host: packetKey made for the next START already, so the
                                         * match id is known in the lobby (lobby_cast) */
    uint32_t    readySince;             /* host: when one of the two was last seen ready (ms), 0 never */
    int32_t     cast;                   /* host: the lobby is announced (MatchRecord_Lobby) */

    char        notice[64];

    /* The chat (CH_CHAT). */
    LobbyChatLine chat[LOBBY_CHAT_KEEP];
    int32_t     chatCount;
    uint32_t    chatSerial;
    char        said[CHAT_WINDOW][LOBBY_CHAT_TEXT + 1];   /* our last lines, the oldest first */
    uint16_t    saidNext;               /* the number our next line gets (1..) */
    int32_t     saidCount;
    int32_t     chatDirty;              /* our window needs sending */
    uint16_t    heardUpTo;              /* the other player's last line we have */
    uint16_t    chatGen;                /* their CH_CHAT message we last read */
    int32_t     peerAnnounced;          /* the bot has said they are here */
} s_lobby;

static uint8_t *tactic_slot(int32_t i)
{
    switch (i) {
    case 0:  return _teamTacticsUSERA;
    case 1:  return _teamTacticsUSERB;
    case 2:  return _teamTacticsUSERC;
    case 3:  return _teamTacticsUSERD;
    case 4:  return _teamTacticsUSERE;
    default: return _teamTacticsUSERF;
    }
}

enum { kLegPlayers = 16 };
static LobbyPlayer *mine(void)   { return &s_lobby.players[s_lobby.me - 1]; }
static LobbyPlayer *theirs(void) { return &s_lobby.players[2 - s_lobby.me]; }

/* What this build does beyond LOBBY_VERSION (LOBBY_FEATURE_*), for the STATE's last byte. */
static int32_t my_features(void)
{
    return LOBBY_FEATURE_RANKED_LEG_FIRST | (MatchRecord_LiveCast() ? LOBBY_FEATURE_LOBBY_CAST : 0);
}

static void set_notice(const char *text)
{
    snprintf(s_lobby.notice, sizeof s_lobby.notice, "%s", text ? text : "");
}

/* ---- the chat ---- */

#if SWOS_LOBBY_CHAT_DYNAMIC_FONT
/* A line as the chat font draws it (MatchChat_Clean: no control characters, '?' for what the
 * font lacks, trimmed, at most LOBBY_CHAT_TEXT bytes, cut on a character) -- what we say, and
 * what the other player sends, which is theirs to make up. `len` bounds the input. */
static void chat_clean(char *out, const char *in, uint32_t len)
{
    char tmp[4 * LOBBY_CHAT_TEXT + 1];
    if (len > sizeof tmp - 1)
        len = sizeof tmp - 1;
    len = (uint32_t)strnlen(in, len);           /* (a string may end before len) */
    memcpy(tmp, in, len);
    tmp[len] = 0;
    MatchChat_Clean(tmp, out, LOBBY_CHAT_TEXT + 1);
}
#else   /* the game's own font (chat_style.h) */
/* A line as the menus draw it: printable, capitals, trimmed, at most LOBBY_CHAT_TEXT --
 * what we say, and what the other player sends, which is theirs to make up. */
static void chat_clean(char *out, const char *in, uint32_t len)
{
    uint32_t n = 0, i;
    for (i = 0; i < len && in[i] && n < LOBBY_CHAT_TEXT; i++) {
        char c = in[i];
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        if (c < ' ' || c > 'Z')
            c = c == '_' ? '-' : '?';
        if (c == ' ' && n == 0)
            continue;
        out[n++] = c;
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}
#endif

static void chat_add_cont(int32_t who, const char *text, int32_t cont);
static void chat_add(int32_t who, const char *text) { chat_add_cont(who, text, 0); }
static void chat_add_cont(int32_t who, const char *text, int32_t cont)
{
    LobbyChatLine *l;
    if (s_lobby.chatCount == LOBBY_CHAT_KEEP) {
        memmove(&s_lobby.chat[0], &s_lobby.chat[1], (LOBBY_CHAT_KEEP - 1) * sizeof s_lobby.chat[0]);
        s_lobby.chatCount--;
    }
    l = &s_lobby.chat[s_lobby.chatCount++];
    l->who = who;
    l->cont = cont;
    snprintf(l->text, sizeof l->text, "%s", text);
    s_lobby.chatSerial++;
    fprintf(stderr, "[chat] %s: %s\n", who == LOBBY_CHAT_ME ? "me" : who == LOBBY_CHAT_THEM ? "them" : "bot",
            l->text);
}

/* CH_CHAT: "CHAT", the number of the first line, how many, then each line's length and
 * characters. */
static void send_chat(void)
{
    uint8_t buf[4 + 2 + 1 + CHAT_WINDOW * (1 + LOBBY_CHAT_TEXT)], *q = buf;
    int32_t i;
    BE_WRITE_U32(q, CHAT_MAGIC);                                        q += 4;
    BE_WRITE_U16(q, (uint16_t)(s_lobby.saidNext - s_lobby.saidCount)); q += 2;
    *q++ = (uint8_t)s_lobby.saidCount;
    for (i = 0; i < s_lobby.saidCount; i++) {
        const uint32_t n = (uint32_t)strlen(s_lobby.said[i]);
        *q++ = (uint8_t)n;
        memcpy(q, s_lobby.said[i], n);
        q += n;
    }
    if (P2PLink_Send(CH_CHAT, buf, (uint32_t)(q - buf)) == 0)
        s_lobby.chatDirty = 0;
}

static void read_chat(void)
{
    uint32_t len = 0;
    uint16_t gen = 0, seq;
    const uint8_t *m = P2PLink_Received(CH_CHAT, &len, &gen), *q, *end;
    int32_t n, i;
    if (!m || gen == s_lobby.chatGen)
        return;
    s_lobby.chatGen = gen;
    if (len < 7 || BE_READ_U32(m) != CHAT_MAGIC)
        return;
    end = m + len;
    seq = BE_READ_U16(m + 4);
    n   = m[6];
    q   = m + 7;
    for (i = 0; i < n && q < end; i++, seq++) {
        char line[LOBBY_CHAT_TEXT + 1];
        uint32_t l = *q++;
        if (l > (uint32_t)(end - q))
            return;
        if ((int16_t)(seq - s_lobby.heardUpTo) > 0) {   /* (numbers wrap: compared as a difference) */
            chat_clean(line, (const char *)q, l);
            if (line[0])
                chat_add(LOBBY_CHAT_THEM, line);
            s_lobby.heardUpTo = seq;
        }
        q += l;
    }
}

int32_t NetplayLobby_Say(const char *text)
{
    char line[LOBBY_CHAT_TEXT + 1];
    chat_clean(line, text ? text : "", 4 * LOBBY_CHAT_TEXT);
    if (!line[0] || s_lobby.state == LOBBY_CLOSED)
        return 1;
    if (s_lobby.saidCount == CHAT_WINDOW) {
        memmove(s_lobby.said[0], s_lobby.said[1], (CHAT_WINDOW - 1) * sizeof s_lobby.said[0]);
        s_lobby.saidCount--;
    }
    snprintf(s_lobby.said[s_lobby.saidCount++], sizeof s_lobby.said[0], "%s", line);
    s_lobby.saidNext++;
    s_lobby.chatDirty = 1;
    chat_add(LOBBY_CHAT_ME, line);
    if (P2PLink_State() == P2P_CONNECTED && s_lobby.state != LOBBY_RECONNECTING)
        send_chat();
    return 0;
}

/* The bot's lines can be longer than a player's: wrapped at a space, a line each -- as wide as
 * the lobby draws a line: its 28 capitals in the game's font (SWOS_LOBBY_CHAT_DYNAMIC_FONT 0, a
 * row of the menu, which does not wrap), the whole line in the chat font (which wraps it itself). */
#if SWOS_LOBBY_CHAT_DYNAMIC_FONT
enum { BOT_LINE = LOBBY_CHAT_TEXT };
#else
enum { BOT_LINE = 28 < LOBBY_CHAT_TEXT ? 28 : LOBBY_CHAT_TEXT };
#endif
void NetplayLobby_ChatNotice(const char *text)
{
    const char *p = text ? text : "";
    int32_t first = 1;
    while (*p) {
        char line[LOBBY_CHAT_TEXT + 1];
        uint32_t n = (uint32_t)strlen(p), cut = n;
        if (n > BOT_LINE) {
            cut = BOT_LINE;
            while (cut > 0 && p[cut] != ' ')
                cut--;
            if (cut == 0)
                cut = BOT_LINE;
        }
        chat_clean(line, p, cut);
        if (line[0]) {
            chat_add_cont(LOBBY_CHAT_BOT, line, !first);
            first = 0;
        }
        p += cut;
        while (*p == ' ')
            p++;
    }
}

int32_t              NetplayLobby_ChatCount(void)  { return s_lobby.chatCount; }
uint32_t             NetplayLobby_ChatSerial(void) { return s_lobby.chatSerial; }
const LobbyChatLine *NetplayLobby_ChatLine(int32_t i)
{
    return i >= 0 && i < s_lobby.chatCount ? &s_lobby.chat[i] : NULL;
}

/* The lobby closes with a reason: the reason, in the chat too, where it stays. */
static void fail_with(const char *text)
{
    s_lobby.state = LOBBY_FAILED;
    set_notice(text);
    NetplayLobby_ChatNotice(text);
}

/* Field by field: the struct has padding (before matchId), which a memcmp would read. */
/* The terms a player agrees to by being ready: everything but the service's match and leg ids,
 * which are its bookkeeping (a ranked match's ids arrive after it is played). */
static int32_t same_terms(const LobbyRules *a, const LobbyRules *b)
{
    return a->gameLength == b->gameLength && a->pitchType == b->pitchType && a->minSubs == b->minSubs &&
           a->maxSubs == b->maxSubs && a->legs == b->legs && a->tieBreak == b->tieBreak && a->leg == b->leg &&
           a->firstLeg1 == b->firstLeg1 && a->firstLeg2 == b->firstLeg2 && a->switches == b->switches &&
           a->mode == b->mode;
}

static int32_t rules_equal(const LobbyRules *a, const LobbyRules *b)
{
    return same_terms(a, b) && a->matchId == b->matchId && a->legId == b->legId;
}

static void clamp_rules(LobbyRules *r)
{
    r->switches &= NETPLAY_SW_ALL;      /* (an older host's CATCH UP / BALANCE: gone) */
    if (r->gameLength > 3)
        r->gameLength = 0;
    if (r->pitchType != RANDOM_PITCH && r->pitchType > 6)
        r->pitchType = RANDOM_PITCH;
    if (r->maxSubs > 5)
        r->maxSubs = 5;
    if (r->maxSubs == 0)
        r->minSubs = 0;
    else if (r->minSubs < 1 || r->minSubs > r->maxSubs)
        r->minSubs = 1;
    if (r->legs > 2)
        r->legs = 0;
    if (r->legs == 0)
        r->tieBreak = 0;
    else if (r->tieBreak != LOBBY_TIE_ET_PEN && r->tieBreak != LOBBY_TIE_PEN_ONLY)
        r->tieBreak = LOBBY_TIE_ET_PEN;
    if (r->legs != 2 || r->leg != 2) {
        r->leg = 1;
        r->firstLeg1 = r->firstLeg2 = 0;
    }
    if (r->firstLeg1 > 99)
        r->firstLeg1 = 99;
    if (r->firstLeg2 > 99)
        r->firstLeg2 = 99;
    if (r->mode > LOBBY_MODE_RANKED)
        r->mode = LOBBY_MODE_FRIENDLY;
    if (r->mode == LOBBY_MODE_FRIENDLY)
        r->matchId = r->legId = 0;
    r->switches &= NETPLAY_SW_ALL;
#ifndef SWOS_TEST_RULES
    /* A release has the no-cards rule compiled out: as the host it always plays with them.
     * As the joiner it keeps what the host sent -- forcing it on here would play a tester
     * host's no-cards match by other rules, a desync at the first booking -- and
     * rules_playable() keeps it from readying up instead. */
    if (s_lobby.me != 2)
        r->switches |= NETPLAY_SW_CARDS_INJURIES;
#endif
}

/* Whether this build can play the host's rules: a release cannot play without cards and
 * injuries (a tester build's host switch, test_rules.h); the browser plays friendlies only
 * (Playa, 2026-12-08: a desktop host's RANKED MATCH or LEAGUE / CUP game is refused, as its
 * OPEN offers neither -- online_account_united.c). */
#ifdef __EMSCRIPTEN__
#define NOT_IN_YOUR_BUILD (s_lobby.rules.mode != LOBBY_MODE_FRIENDLY ? \
                           "RANKED AND LEAGUE MATCHES: NOT IN THE BROWSER" : \
                           "HOST PLAYS WITHOUT CARDS: NOT IN YOUR BUILD")
#else
#define NOT_IN_YOUR_BUILD "HOST PLAYS WITHOUT CARDS: NOT IN YOUR BUILD"
#endif
static int32_t rules_playable(const LobbyRules *r)
{
#ifdef __EMSCRIPTEN__
    if (r->mode != LOBBY_MODE_FRIENDLY)
        return 0;
#endif
#ifdef SWOS_TEST_RULES
    (void)r;
    return 1;
#else
    return (r->switches & NETPLAY_SW_CARDS_INJURIES) != 0;
#endif
}

/* ---- the STATE message ---- */

static int32_t encode_state(uint8_t *out)
{
    LobbyPlayer *p = mine();
    uint8_t *q = out;

    /* The USER tactic is read out of its slot now, not when it was chosen: the slot
     * is the player's own and may have been edited since. */
    if (p->tactic >= TACTIC_USER_A)
        memcpy(&p->userTactic, tactic_slot(p->tactic - TACTIC_USER_A), TACTIC_BYTES);

    BE_WRITE_U32(q, STATE_MAGIC);                 q += 4;
    BE_WRITE_U16(q, LOBBY_VERSION);               q += 2;
    q[0] = (uint8_t)s_lobby.me;
    q[1] = (uint8_t)(p->ready ? 1 : 0);
    q[2] = (uint8_t)p->activity;
    q[3] = (uint8_t)(p->hasTeam ? 1 : 0);         q += 4;
    BE_WRITE_U16(q, (uint16_t)p->tactic);         q += 2;
    BE_WRITE_U16(q, s_lobby.rulesGen);            q += 2;
    BE_WRITE_U16(q, s_lobby.rules.gameLength);    q += 2;
    BE_WRITE_U16(q, s_lobby.rules.pitchType);     q += 2;
    BE_WRITE_U16(q, s_lobby.rules.minSubs);       q += 2;
    BE_WRITE_U16(q, s_lobby.rules.maxSubs);       q += 2;
    BE_WRITE_U16(q, s_lobby.rules.legs);          q += 2;
    BE_WRITE_U16(q, s_lobby.rules.tieBreak);      q += 2;
    BE_WRITE_U16(q, s_lobby.rules.leg);           q += 2;
    BE_WRITE_U16(q, s_lobby.rules.firstLeg1);     q += 2;
    BE_WRITE_U16(q, s_lobby.rules.firstLeg2);     q += 2;
    BE_WRITE_U16(q, s_lobby.rules.switches);      q += 2;
    BE_WRITE_U16(q, s_lobby.rules.mode);          q += 2;
    BE_WRITE_U32(q, s_lobby.rules.matchId);       q += 4;
    BE_WRITE_U32(q, s_lobby.rules.legId);         q += 4;
    memset(q, 0, LOBBY_NAME_MAX);
    memcpy(q, p->name, strnlen(p->name, LOBBY_NAME_MAX)); q += LOBBY_NAME_MAX;
    NetplaySetup_WriteTeam(q, &p->team);          q += NETPLAY_TEAM_BYTES;
    memcpy(q, &p->userTactic, TACTIC_BYTES);      q += TACTIC_BYTES;
    *q++ = (uint8_t)p->extraDelay;
    *q++ = (uint8_t)p->callBench;
    *q++ = (uint8_t)p->kitRule;                   /* (version 9) */
    *q++ = (uint8_t)(p->kitChosen ? 1 : 0);       /* (version 10) */
    *q++ = (uint8_t)my_features();                /* (after version 10's: an older build leaves it) */
    return (int32_t)(q - out);
}

static void send_state(void)
{
    uint8_t buf[STATE_BYTES];
    int32_t n = encode_state(buf);
    if (P2PLink_Send(CH_STATE, buf, (uint32_t)n) == 0)
        s_lobby.dirty = 0;
}

/* The other player's side is what they will play; ours stops being "agreed" when it
 * changes in any way that matters to the match. */
static int32_t side_differs(const LobbyPlayer *a, const LobbyPlayer *b)
{
    if (a->hasTeam != b->hasTeam || a->tactic != b->tactic || a->extraDelay != b->extraDelay ||
        a->kitChosen != b->kitChosen)       /* (it decides how the kits are worn: game_init.c) */
        return 1;
    if (a->hasTeam && memcmp(&a->team, &b->team, sizeof a->team) != 0)
        return 1;
    if (a->tactic >= TACTIC_USER_A && memcmp(&a->userTactic, &b->userTactic, TACTIC_BYTES) != 0)
        return 1;
    return 0;
}

static void team_check(void);      /* the matchmaking server's word on both teams */
/* (the ten kit bytes of a team header: prShirtType .. secSocksColor) */
#define KIT_FIRST_BYTE offsetof(TeamFile, prShirtType)
#define KIT_BYTES      (offsetof(TeamFile, secSocksColor) + 1 - KIT_FIRST_BYTE)
static int32_t (*s_kitsForMe)(uint8_t myKit[5]);     /* NetplayLobby_SetKitsHook */
static int32_t team_blocks(const LobbyPlayer *p);

static void drop_my_ready(void)
{
    if (mine()->ready) {
        mine()->ready = 0;
        s_lobby.dirty = 1;
    }
}

static void read_peer_state(void)
{
    uint32_t len = 0;
    uint16_t gen = 0;
    const uint8_t *m = P2PLink_Received(CH_STATE, &len, &gen);
    const uint8_t *q;
    LobbyPlayer got;
    LobbyRules rules;
    uint16_t rulesGen;

    memset(&rules, 0, sizeof rules);

    if (!m || gen == s_lobby.peerStateGen)
        return;
    s_lobby.peerStateGen = gen;
    if (len < (uint32_t)STATE_BASE_BYTES || BE_READ_U32(m) != STATE_MAGIC ||
        BE_READ_U16(m + 4) != LOBBY_VERSION || m[6] != (uint8_t)(3 - s_lobby.me))
        return;                                 /* not the other player's, in our format */

    memset(&got, 0, sizeof got);
    q = m + 6;
    got.known    = 1;
    got.ready    = q[1] ? 1 : 0;
    got.activity = q[2];
    got.hasTeam  = q[3] ? 1 : 0;                  q += 4;
    got.tactic   = BE_READ_U16(q);                q += 2;
    rulesGen     = BE_READ_U16(q);                q += 2;
    rules.gameLength = BE_READ_U16(q);            q += 2;
    rules.pitchType  = BE_READ_U16(q);            q += 2;
    rules.minSubs    = BE_READ_U16(q);            q += 2;
    rules.maxSubs    = BE_READ_U16(q);            q += 2;
    rules.legs       = BE_READ_U16(q);            q += 2;
    rules.tieBreak   = BE_READ_U16(q);            q += 2;
    rules.leg        = BE_READ_U16(q);            q += 2;
    rules.firstLeg1  = BE_READ_U16(q);            q += 2;
    rules.firstLeg2  = BE_READ_U16(q);            q += 2;
    rules.switches   = BE_READ_U16(q);            q += 2;
    rules.mode       = BE_READ_U16(q);            q += 2;
    rules.matchId    = BE_READ_U32(q);            q += 4;
    rules.legId      = BE_READ_U32(q);            q += 4;
    memcpy(got.name, q, LOBBY_NAME_MAX);          q += LOBBY_NAME_MAX;
    got.name[LOBBY_NAME_MAX] = '\0';
    NetplaySetup_ReadTeam(&got.team, q);          q += NETPLAY_TEAM_BYTES;
    memcpy(&got.userTactic, q, TACTIC_BYTES);     q += TACTIC_BYTES;
    got.extraDelay = *q <= LOBBY_EXTRA_DELAY_MAX ? *q : LOBBY_EXTRA_DELAY_MAX;
    q++;
    got.callBench  = *q <= 2 ? *q : 0;
    q++;
    got.kitRule    = *q == KIT_RULE_EXTENDED ? KIT_RULE_EXTENDED : KIT_RULE_ORIGINAL;
    q++;
    got.kitChosen  = *q ? 1 : 0;
    got.features   = len > (uint32_t)STATE_BASE_BYTES ? q[1] : 0;  /* (none from a build before them) */
    if (got.tactic < 0 || got.tactic > LOBBY_TACTIC_MAX)
        got.tactic = 0;
    /* A team is a team of the database, with at most its names, faces, kits and line-up
     * changed (a custom team, src/custom_team.c). One with different players or skills
     * is not played: the other player has no team here until they pick one that is, so
     * a match cannot start. Their own game says the same about what it was given. */
    if (got.hasTeam && !CustomTeam_Allowed(&got.team)) {
        got.hasTeam = 0;
        got.ready = 0;
        got.refused = 1;
    }

    int32_t kitChanged = 0;
    if (theirs()->known && side_differs(theirs(), &got)) {
        if (!ModHooks_LobbyKeepsReady())
            drop_my_ready();
        else                                /* (kept ready -- unless the kits now clash for us) */
            kitChanged = got.kitChosen != theirs()->kitChosen ||
                         memcmp((const uint8_t *)&got.team.team + KIT_FIRST_BYTE,
                                (const uint8_t *)&theirs()->team.team + KIT_FIRST_BYTE, KIT_BYTES) != 0;
    }
    /* A ready flag kept through the other side's change (SWOS 2020's lobby) is not kept through
     * a kit of theirs that changes this player's (the game moved him to his second kit, or back)
     * or leaves the two too alike for him -- he would be warned if he said ready now
     * (online_menus.c kits_alike_for_me). He is no longer ready, and told: a GO again is his
     * word that the kit he will play in is fine. */
    uint8_t kitBefore[5] = { 0 }, kitAfter[5] = { 0 };
    const int32_t recheck = kitChanged && mine()->ready && s_kitsForMe;
    int32_t alikeBefore = 0;
    if (recheck)
        alikeBefore = s_kitsForMe(kitBefore);   /* (against their side as it was) */
    got.verified = theirs()->verified;      /* the server's word stands until the team changes (team_check) */
    *theirs() = got;
    /* Only when it matters to him: his own kit is another now, or the two have only now become
     * alike. Alike before (he said PLAY ANYWAY) and his kit as it was: he stays ready. */
    if (recheck) {
        if (s_kitsForMe(kitAfter) && !alikeBefore) {
            drop_my_ready();
            NetplayLobby_ChatNotice("THE KITS NOW LOOK ALIKE - PLEASE CHECK THE COLOURS");
            fprintf(stderr, "[lobby] the other player's kit leaves the two alike: not ready\n");
        } else if (memcmp(kitBefore, kitAfter, sizeof kitBefore) != 0) {
            drop_my_ready();
            NetplayLobby_ChatNotice("YOUR KIT HAS CHANGED - PRESS GO TO CONFIRM");
            fprintf(stderr, "[lobby] the other player's kit changes this player's: not ready\n");
        }
    }
    if (!s_lobby.peerAnnounced && got.name[0]) {
        char line[LOBBY_NAME_MAX + 16];
        snprintf(line, sizeof line, "%s CONNECTED", got.name);
        NetplayLobby_ChatNotice(line);
        s_lobby.peerAnnounced = 1;
    }

    if (s_lobby.me == 2) {
        /* The host's rules. A change after the first sighting means the joiner has
         * not agreed to these yet. */
        if (rulesGen != s_lobby.rulesGen) {
            clamp_rules(&rules);
            if (s_lobby.rulesGen != 0 && !same_terms(&rules, &s_lobby.rules))
                drop_my_ready();
            s_lobby.rules    = rules;
            s_lobby.rulesGen = rulesGen;
            s_lobby.dirty    = 1;               /* echo the generation we now have */
            if (!rules_playable(&rules)) {
                drop_my_ready();
                set_notice(NOT_IN_YOUR_BUILD);
                fprintf(stderr, "[lobby] the host's rules (mode %u, switches %X) are not this build's to "
                        "play: %s -- not ready\n", (unsigned)rules.mode, (unsigned)rules.switches,
                        NOT_IN_YOUR_BUILD);
            }
        }
    } else {
        s_lobby.peerRulesSeen = rulesGen;
    }
}

/* ---- the USER tactics a match borrows ---- */

static void save_tactics(void)
{
    int32_t i;
    if (s_lobby.tacticsSaved)
        return;
    for (i = 0; i < 6; i++)
        memcpy(s_lobby.savedTactics + i * TACTIC_BYTES, tactic_slot(i), TACTIC_BYTES);
    s_lobby.tacticsSaved = 1;
}

/* The host's switches in force on this machine for one match (ApplyMatch), and this
 * player's own SHORT PRESSES to give back afterwards. */
static int32_t s_switchesHeld, s_ownLatch;

static void apply_switches(uint16_t sw)
{
    extern int  InputSDL_PressLatch(void);
    extern void InputSDL_SetPressLatch(int on);
    if (!s_switchesHeld)
        s_ownLatch = InputSDL_PressLatch();
    s_switchesHeld = 1;
    NetplayMatch_SetHostSwitches(sw);
    InputSDL_SetPressLatch((sw & NETPLAY_SW_SHORT_PRESSES) != 0);
    /* CARDS/INJURIES off: the old tester builds' rule, for this match, on both machines,
     * from the kick-off on (test_rules.h; the recording says so -- netplay_match.c). */
    TestRules_Force((sw & NETPLAY_SW_CARDS_INJURIES) ? -1 : 1);
    fprintf(stderr, "[lobby] the host's switches: short presses %s, kick-off sync %s, cards/injuries %s, "
            "stoppage time %s, kick-off back %s\n",
            (sw & NETPLAY_SW_SHORT_PRESSES) ? "ON" : "OFF", (sw & NETPLAY_SW_KICKOFF_SYNC) ? "ON" : "OFF",
            (sw & NETPLAY_SW_CARDS_INJURIES) ? "ON" : "OFF", (sw & NETPLAY_SW_STOPPAGE) ? "ON" : "OFF",
            (sw & NETPLAY_SW_KICKOFF_BACK) ? "ON" : "OFF");
}

static void release_switches(void)
{
    extern void InputSDL_SetPressLatch(int on);
    if (!s_switchesHeld)
        return;
    s_switchesHeld = 0;
    NetplayMatch_SetHostSwitches(-1);
    InputSDL_SetPressLatch(s_ownLatch);
    TestRules_Force(-1);
}

/* A gameplay mod's rules for the match the host offers (docs/MODS.md §36: the arcade mod's) --
 * decided here, on the host, from its own settings, and only for a single friendly. They go to
 * the joiner as the rest of the match does: the mod's words in the START, the slow clock
 * and the replays in the setup. The host's own AUTO REPLAYS and GAME LENGTH are put back after. */
static int32_t  s_modRulesHeld;
static uint16_t s_ownReplays, s_ownLength;

static void arm_mod_rules(void)
{
    extern uint16_t _gameLength, _autoReplays;
    ModFriendlyRules rules;
    ModHooks_ClearMatchState();
    if (s_lobby.rules.mode != LOBBY_MODE_FRIENDLY || s_lobby.rules.legs != 0 || !ModHooks_FriendlyRules(&rules))
        return;
    if (!s_modRulesHeld) {
        s_ownReplays = _autoReplays;
        s_ownLength  = s_lobby.rules.gameLength;   /* (the OPTIONS length assemble_match just set) */
    }
    s_modRulesHeld = 1;
    if (rules.slowClock)
        _gameLength = 3;
    if (rules.autoReplays >= 0)
        _autoReplays = (uint16_t)rules.autoReplays;
    fprintf(stderr, "[lobby] a mod's rules for this friendly: %s (slow clock %s, replays %s)\n",
            ModHooks_MatchName() ? ModHooks_MatchName() : "?", rules.slowClock ? "on" : "off",
            _autoReplays ? "on" : "off");
}

static void release_mod_rules(void)
{
    extern uint16_t _gameLength, _autoReplays;
    if (!s_modRulesHeld)
        return;
    s_modRulesHeld = 0;
    _autoReplays = s_ownReplays;
    _gameLength  = s_ownLength;         /* (the slow clock is the match's, never the player's option) */
}

void NetplayLobby_RestoreTactics(void)
{
    int32_t i;
    release_switches();
    release_mod_rules();
    if (!s_lobby.tacticsSaved)
        return;
    for (i = 0; i < 6; i++)
        memcpy(tactic_slot(i), s_lobby.savedTactics + i * TACTIC_BYTES, TACTIC_BYTES);
    s_lobby.tacticsSaved = 0;
}

/* ---- START and ANSWER ---- */

/* The match's packet key (ggpo_set_packet_key): 16 bytes nobody off the path can guess,
 * so nobody off the path can make a packet the session accepts -- before this, one
 * forged packet with the disconnect bit set ended a match. It crosses the link in the
 * clear, so it is no defence against somebody who can see this traffic; but they can
 * drop packets anyway, which no checksum prevents. */
static void make_packet_key(uint8_t *key);

/* The host's lobby, announced to LIVE CAST's viewers before its START (record_proto.h
 * RECORD_LOBBY; swos.eu lists it as an upcoming match, as SWOS 2020 did): once one of the two is
 * ready, while both let viewers watch them (LOBBY_FEATURE_LOBBY_CAST) and the matches are
 * recorded; the match id is the next START's (its key made now). Withdrawn when nobody has been
 * ready for a minute, or the lobby goes without a match; at the kick-off NetplayLobby_End lets the
 * players' recordings take over. */
enum { LOBBY_CAST_IDLE_MS = 60000 };

static void team_text(char *out, size_t cap, const LobbyPlayer *p)
{
    if (p->hasTeam)
        TeamName_Copy(out, cap, p->team.team.teamName, sizeof p->team.team.teamName);
    else if (cap)
        out[0] = '\0';
}

static void lobby_cast(void)
{
    const LobbyPlayer *host = &s_lobby.players[0], *guest = &s_lobby.players[1];
    const uint32_t now = SDL_GetTicks() | 1;
    MatchRecordLobby l;
    char team1[20], team2[20];
    int32_t want;

    if (s_lobby.me != 1)
        return;
    if (s_lobby.state == LOBBY_OPEN && (host->ready || (guest->known && guest->ready)))
        s_lobby.readySince = now;
    want = (s_lobby.state == LOBBY_OPEN || s_lobby.state == LOBBY_STARTING) && guest->known &&
           s_lobby.readySince && now - s_lobby.readySince < LOBBY_CAST_IDLE_MS &&
           NetplayLobby_BothHave(LOBBY_FEATURE_LOBBY_CAST) && MatchRecord_Target()[0];
    if (!want) {
        if (s_lobby.cast && s_lobby.state != LOBBY_KICKOFF) {   /* (at the kick-off: NetplayLobby_End) */
            MatchRecord_LobbyEnd(1);
            s_lobby.cast = 0;
            /* a new id for whatever comes next: an archive that saw this one end (swos.eu) takes
             * it for a match that is over, and would not show it again */
            if (s_lobby.state == LOBBY_OPEN)
                s_lobby.keyMade = 0;
        }
        return;
    }
    if (!s_lobby.keyMade) {
        make_packet_key(s_lobby.packetKey);
        s_lobby.keyMade = 1;
    }
    team_text(team1, sizeof team1, host);
    team_text(team2, sizeof team2, guest);
    memset(&l, 0, sizeof l);
    l.matchId = Record_MatchId(s_lobby.packetKey);
    l.ready = (host->ready ? 1 : 0) | (guest->ready ? 2 : 0);
    l.hostName = host->name;
    l.guestName = guest->name;
    l.team1 = team1;
    l.team2 = team2;
    MatchRecord_Lobby(&l);
    s_lobby.cast = 1;
}

static void make_packet_key(uint8_t *key)
{
#ifdef SWOS_SDL_BUILD
    FILE *f = fopen("/dev/urandom", "rb");      /* Linux, macOS, and Cygwin all have it */
    size_t got = f ? fread(key, 1, KEY_BYTES, f) : 0;
    if (f)
        fclose(f);
#else
    const size_t got = 0;                       /* (the Amiga: its clocks, below) */
#endif
    if (got != KEY_BYTES) {
        /* No entropy source: still different on every START, just not secret. */
        uint64_t x = SDL_GetPerformanceCounter() ^ NET_TIME_BITS ^
                     (uint64_t)(uintptr_t)&x;
        for (int32_t i = 0; i < KEY_BYTES; i++) {
            x += 0x9E3779B97F4A7C15ull;
            uint64_t z = x;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            key[i] = (uint8_t)((z ^ (z >> 31)) >> 24);
        }
    }
}

/* Host: put both sides and the rules where a match starts from. */
static void assemble_match(void)
{
    int32_t p;

    save_tactics();
    for (p = 0; p < 2; p++) {
        const LobbyPlayer *side = &s_lobby.players[p];
        TeamFileEx team = side->team;
        int32_t tactic = side->tactic;

        if (tactic >= TACTIC_USER_A) {
            memcpy(tactic_slot(p), &side->userTactic, TACTIC_BYTES);   /* A, or B */
            tactic = TACTIC_USER_A + p;
        }
        team.team.teamControls = TEAM_PLAYER_CONTROLLED;
        team.team.tactics      = (uint8_t)tactic;
        if (!NetplayLobby_SecondLeg()) {        /* (the rules may have left the tie since) */
            int32_t i;
            for (i = 0; i < kLegPlayers; i++)
                team.players[i].cardsInjuries = 0;
        }
        _selectedTeams[p] = team;
    }
    /* THE SAME TEAM ON BOTH SIDES. A match finds a team by its NUMBER -- country and
     * ordinal -- whenever it wants a player (InitInGameTeamStructure -> GetPlayerAtIndex
     * -> GetTeamPointer, which takes the first selected team with that number), so two
     * copies of one team were both player 1's: his line-up, his eleven, on both sides
     * (ReportBot 0019). The game itself never meets this -- a friendly cannot pick one
     * team twice -- so the second copy is given an ordinal of its own for the match.
     * Only the number: its name, kit, players and line-up are that player's. It is in
     * the setup the host sends, so both machines play the same two teams. */
    {
        extern uint16_t _currentTeamNumber, _selTeamNumber;
        TeamFile *a = &_selectedTeams[0].team, *b = &_selectedTeams[1].team;
        if (a->countryNumber == b->countryNumber && a->teamOrdinal == b->teamOrdinal) {
            uint8_t ordinal = 0xFE;
            while (ordinal == a->teamOrdinal ||
                   PACK_BE_U16(b->countryNumber, ordinal) == _currentTeamNumber ||
                   PACK_BE_U16(b->countryNumber, ordinal) == _selTeamNumber)
                ordinal--;
            fprintf(stderr, "[lobby] both players picked %.16s: player 2's copy plays as team "
                            "%02X:%02X so the match can tell them apart\n",
                    (const char *)a->teamName, b->countryNumber, ordinal);
            b->teamOrdinal = ordinal;
        }
    }
    _numSelectedTeams = 2;

    _gameLength        = s_lobby.rules.gameLength;
    _pitchTypeOrSeason = 0;
    _friendlyPitchType = s_lobby.rules.pitchType;
    _minSubstitutes    = s_lobby.rules.minSubs;
    _maxSubstitutes    = s_lobby.rules.maxSubs;
    _gameType          = 0;                     /* a friendly */
    _trainingGame      = 0;
    _isCareer          = 0;

    /* The cup rules, as SWOS 2020 plays them: a single leg, or a second one, is
     * settled by extra time and penalties or by penalties alone; a first leg of two
     * may end in a draw. The two players keep their sides for both legs -- nobody is
     * ever the away team -- so a second leg goes to the aggregate and then straight
     * to the tie-break, with no away goals (_playing2ndGame 0; game_state.c). The
     * friendly init clears these: the setup carries them back (NetplaySetup_TakeTieRules). */
    {
        const LobbyRules *r = &s_lobby.rules;
        int32_t second = r->legs == 2 && r->leg == 2;
        int32_t decide = r->legs == 1 || second;
        _extraTimeState     = (uint16_t)(decide && r->tieBreak == LOBBY_TIE_ET_PEN);
        _penaltiesState     = (uint16_t)decide;
        _secondLeg          = (uint16_t)second;
        _playing2ndGame     = 0;
        _team1GoalsFirstLeg = second ? r->firstLeg1 : 0;
        _team2GoalsFirstLeg = second ? r->firstLeg2 : 0;
    }
}

static void keep_setup(const uint8_t *setup, uint32_t len)
{
    free(s_lobby.setup);
    s_lobby.setup = (uint8_t *)malloc(len);
    s_lobby.setupLen = s_lobby.setup ? len : 0;
    if (s_lobby.setup)
        memcpy(s_lobby.setup, setup, len);
}

/* The seeds' question, now and again until answered (Poll). */
static void seed_ask(void)
{
    uint8_t packet[SEED_LEN];
    SeedMsg q;
    memset(&q, 0, sizeof q);
    q.type = SEED_ASK;
    memcpy(q.key, s_matchKey.key, SEED_KEY_BYTES);
    q.match = s_lobby.matchNo;
    if (!getenv("SWOS_SEED_MUTE"))              /* (test: the server never hears us) */
        P2PLink_AskServer(packet, SeedMsg_Write(packet, &q));
    s_lobby.seedAskedAt = SDL_GetTicks();
}

static void seed_begin(void)
{
    SeedMsg old;
    uint8_t buf[SEED_LEN];
    while (P2PLink_ServerAnswer(SEED_MAGIC, buf, sizeof buf) > 0)   /* (an earlier match's) */
        (void)SeedMsg_Read(buf, SEED_LEN, &old);
    s_lobby.seedWanted = 1;
    s_lobby.seedHave = 0;
    s_lobby.seedSince = SDL_GetTicks();
    seed_ask();
}

/* 1 the numbers are in (and in the setup), 0 still asking, -1 they will not come. */
static int32_t seed_poll(void)
{
    uint8_t buf[SEED_LEN];
    int32_t n;
    SeedMsg a;
    if (!s_lobby.seedWanted)
        return s_lobby.seedHave ? 1 : -1;
    while ((n = P2PLink_ServerAnswer(SEED_MAGIC, buf, sizeof buf)) > 0) {
        if (SeedMsg_Read(buf, n, &a) != 0 || a.match != s_lobby.matchNo ||
            memcmp(a.key, s_matchKey.key, SEED_KEY_BYTES) != 0)
            continue;
        if (a.type == SEED_UNKNOWN) {
            fprintf(stderr, "[lobby] the server does not know this match's key\n");
            s_lobby.seedWanted = 0;
            return -1;
        }
        if (a.type == SEED_GIVEN) {
            s_lobby.seed = a.value;
            s_lobby.seedHave = 1;
            s_lobby.seedWanted = 0;
            if (NetplaySetup_PutSeed(s_lobby.setup, s_lobby.setupLen, a.value) != 0)
                return -1;
            fprintf(stderr, "[lobby] match %u: the server's random numbers are in (month %u)\n",
                    (unsigned)s_lobby.matchNo, (unsigned)a.month);
            return 1;
        }
    }
    if (SDL_GetTicks() - s_lobby.seedSince >
        (uint32_t)(s_lobby.me == 1 ? SEED_HOST_MS : SEED_JOINER_MS)) {
        fprintf(stderr, "[lobby] match %u: no random numbers from the server\n", (unsigned)s_lobby.matchNo);
        s_lobby.seedWanted = 0;
        return -1;
    }
    if (SDL_GetTicks() - s_lobby.seedAskedAt >= SEED_ASK_MS)
        seed_ask();
    return 0;
}

static void send_answer(uint16_t startGen, int32_t accepted, int32_t why)
{
    uint8_t buf[ANSWER_BYTES];
    BE_WRITE_U32(buf, ANSWER_MAGIC);
    BE_WRITE_U16(buf + 4, LOBBY_VERSION);
    BE_WRITE_U16(buf + 6, startGen);
    buf[8] = (uint8_t)(accepted ? 1 : 0);
    buf[9] = (uint8_t)why;
    (void)P2PLink_Send(CH_ANSWER, buf, sizeof buf);
}

/* What the host's setup must be (issue #28): this game builds it from the lobby as the host's
 * does (NetplayLobby_Start), and NetplaySetup_Compare holds the two side by side. The host's
 * gameplay mod's words are its own rules for a friendly (arm_mod_rules): the slow clock they may
 * ask is the one thing in the setup that comes from them. Leaves the match's globals as the
 * host's setup will overwrite them anyway (read_start applies it straight after). */
static int32_t verify_setup(const uint8_t *got, uint32_t gotLen, int32_t modRules, char *why, uint32_t whyCap)
{
    extern uint16_t _gameLength, _allPlayerTeamsEqual;
    const uint16_t ownEqual = _allPlayerTeamsEqual;
    uint8_t *mine = (uint8_t *)malloc(NetplaySetup_MaxBytes());
    int32_t n, rc;
    if (!mine) {
        snprintf(why, whyCap, "OUT OF MEMORY");
        return 1;
    }
    assemble_match();
    if (modRules && s_lobby.rules.mode == LOBBY_MODE_FRIENDLY && s_lobby.rules.legs == 0 &&
        gotLen >= 18 && BE_READ_U16(got + 16) == 3)
        _gameLength = 3;                /* (a mod's slow clock: arm_mod_rules) */
    NetplaySetup_SetCallBench(s_lobby.players[0].callBench, s_lobby.players[1].callBench);
    NetplaySetup_SetKitRule(NetplayLobby_KitRule());
    NetplaySetup_SetKickoffBack((s_lobby.rules.switches & NETPLAY_SW_KICKOFF_BACK) != 0);
    NetplaySetup_SetKitChosen(s_lobby.players[0].kitChosen, s_lobby.players[1].kitChosen);
    _allPlayerTeamsEqual = 0;           /* (never online: NetplayLobby_Start) */
    n = NetplaySetup_Encode(mine, NetplaySetup_MaxBytes());
    _allPlayerTeamsEqual = ownEqual;
    rc = n <= 0 ? 1 : NetplaySetup_Compare(mine, (uint32_t)n, got, gotLen, why, whyCap);
    if (n <= 0)
        snprintf(why, whyCap, "THIS GAME'S OWN SETUP");
    free(mine);
    return rc;
}

/* Apply a setup without taking the player's ALL TEAMS EQUAL with it: online it is never in
 * force (game_init.c), and the setup says 0. */
static int32_t apply_setup(const uint8_t *setup, uint32_t len)
{
    extern uint16_t _allPlayerTeamsEqual;
    const uint16_t own = _allPlayerTeamsEqual;
    const int32_t rc = NetplaySetup_Apply(setup, len);
    _allPlayerTeamsEqual = own;
    return rc;
}

/* Joiner. */
static void read_start(void)
{
    uint32_t len = 0;
    uint16_t gen = 0;
    const uint8_t *m = P2PLink_Received(CH_START, &len, &gen);
    int32_t ok, why = ANSWER_CHANGED;
    uint32_t number = 0;
    char what[96] = "";

    if (!m || gen == s_lobby.startHandled)
        return;
    s_lobby.startHandled = gen;
    if (s_lobby.state == LOBBY_STARTING && s_lobby.accepted && s_lobby.matchNo) {
        /* A new START while we wait for the host to kick off the last one: it did not get
         * the server's numbers, and offers the match again (Poll). */
        fprintf(stderr, "[lobby] match %u was not kicked off; the host offers another\n",
                (unsigned)s_lobby.matchNo);
        NetplayLobby_RestoreTactics();
        s_lobby.accepted = 0;
        s_lobby.state = LOBBY_OPEN;
    }
    if (s_lobby.state != LOBBY_OPEN)
        return;

    ok = len > (uint32_t)START_HEADER + 4 &&
         BE_READ_U32(m) == START_MAGIC && BE_READ_U16(m + 4) == LOBBY_VERSION &&
         /* built on our newest side, which we have not changed since */
         BE_READ_U16(m + 6) == P2PLink_SentGeneration(CH_STATE) && !s_lobby.dirty &&
         BE_READ_U16(m + 8) == s_lobby.rulesGen &&
         mine()->ready && mine()->hasTeam &&
         /* and the server has vouched for both teams, or is not there (team_check) */
         !team_blocks(mine()) && !team_blocks(theirs());
    if (ok) {
        /* A match with the server's numbers has a number of its own, higher than any before:
         * one we have seen would be numbers the host has seen too. With a key, none is no
         * good either: the host would be playing its own seeds. */
        number = BE_READ_U32(m + 10 + KEY_BYTES + 2);
        if (s_matchKey.have && (number == 0 || number <= s_matchKey.number)) {
            fprintf(stderr, "[lobby] the host's match number %u is not past %u: refused\n",
                    (unsigned)number, (unsigned)s_matchKey.number);
            ok = 0;
            why = ANSWER_OLD_NUMBER;
        }
    }
    {
        uint32_t setupLen = ok ? BE_READ_U32(m + START_HEADER) : 0;
        const uint8_t *setup = m + START_HEADER + 4;
        const uint8_t *rest = setup + setupLen;
        uint32_t restLen = 0, words = 0, w;

        if (ok && (setupLen == 0 || setupLen > len - START_HEADER - 4))
            ok = 0;
        if (ok) {
            restLen = len - START_HEADER - 4 - setupLen;
            words = restLen >= 2 ? BE_READ_U16(rest) : 0;
            if (restLen < 2 || words > MOD_MATCH_WORDS || restLen != 2 + 4 * words) {
                fprintf(stderr, "[lobby] the host's START has a mod's words this build cannot read\n");
                ok = 0;
            }
        }
        if (ok) {
            save_tactics();
            s_lobby.haveModWords = 0;
            memset(s_lobby.modWords, 0, sizeof s_lobby.modWords);
            for (w = 0; w < words; w++) {
                s_lobby.modWords[w] = BE_READ_U32(rest + 2 + 4 * w);
                if (s_lobby.modWords[w])
                    s_lobby.haveModWords = 1;
            }
            if (verify_setup(setup, setupLen, s_lobby.haveModWords, what, sizeof what) != 0) {
                fprintf(stderr, "[lobby] the host's setup is not the lobby's: %s -- refused\n", what);
                NetplayLobby_ChatNotice("THE HOST'S MATCH SETUP DOES NOT MATCH THE LOBBY");
                NetplayLobby_RestoreTactics();
                ok = 0;
                why = ANSWER_SETUP;
            } else if (apply_setup(setup, setupLen) != 0) {
                NetplayLobby_RestoreTactics();
                ok = 0;
            } else {
                keep_setup(setup, setupLen);
                memcpy(s_lobby.packetKey, m + 10, KEY_BYTES);
                s_lobby.matchDelay = BE_READ_U16(m + 10 + KEY_BYTES);
            }
        }
    }
    if (ok && s_matchKey.have) {
        /* Yes, once the server has the numbers for both of us (Poll). */
        s_matchKey.number = number;
        s_lobby.matchNo = number;
        s_lobby.seedStartGen = gen;
        s_lobby.accepted = 0;
        s_lobby.state = LOBBY_STARTING;
        set_notice("STARTING");
        seed_begin();
        return;
    }
    send_answer(gen, ok, why);
    s_lobby.matchNo = 0;
    if (ok) {
        s_lobby.accepted = 1;
        s_lobby.state = LOBBY_STARTING;
        set_notice("STARTING");
    } else if (why == ANSWER_SETUP) {
        set_notice("THE HOST'S MATCH SETUP DOES NOT MATCH THE LOBBY");
    } else if (why == ANSWER_OLD_NUMBER) {
        set_notice("THE HOST REPEATED A MATCH - REFUSED");
    } else {
        set_notice("THE HOST STARTED BEFORE YOUR CHANGE ARRIVED");
    }
}

/* Host. */
static void read_answer(void)
{
    uint32_t len = 0;
    uint16_t gen = 0;
    const uint8_t *m = P2PLink_Received(CH_ANSWER, &len, &gen);

    if (!m || gen == s_lobby.answerHandled)
        return;
    s_lobby.answerHandled = gen;
    if (s_lobby.state != LOBBY_STARTING || len < (uint32_t)ANSWER_BYTES ||
        BE_READ_U32(m) != ANSWER_MAGIC || BE_READ_U16(m + 4) != LOBBY_VERSION ||
        BE_READ_U16(m + 6) != s_lobby.startGen)
        return;
    if (m[8]) {
        s_lobby.answered = 1;           /* (kicks off with the numbers in hand: Poll) */
    } else {
        NetplayLobby_RestoreTactics();
        s_lobby.state = LOBBY_OPEN;
        s_lobby.matchDelay = 0;
        s_lobby.seedWanted = 0;
        set_notice(m[9] == ANSWER_SETUP      ? "THE OTHER GAME REFUSED THIS MATCH SETUP" :
                   m[9] == ANSWER_NO_SEED    ? "NO ANSWER FROM THE SERVER" :
                   m[9] == ANSWER_OLD_NUMBER ? "THE OTHER GAME REFUSED THE MATCH NUMBER" :
                                               "THE OTHER PLAYER CHANGED THEIR SIDE - TRY AGAIN");
    }
}

/* ---- the lobby ---- */

/* Where the match will be played: the connected peer, and our end of the link. */
static void take_peer_address(void)
{
    const char *peer = P2PLink_PeerText();
    char *colon;

    snprintf(s_lobby.peerIp, sizeof s_lobby.peerIp, "%s", peer);
    colon = strchr(s_lobby.peerIp, ':');
    if (colon) {
        *colon = '\0';
        s_lobby.peerPort = (uint16_t)atoi(colon + 1);
    }
    s_lobby.localPort = P2PLink_LocalPort();
    s_lobby.delay     = P2PLink_AgreedDelay();
    if (s_lobby.delay < 0)
        s_lobby.delay = 2;                      /* both sides fall back the same way */
    s_lobby.simWidth  = P2PLink_AgreedSimWidth();
    if (s_lobby.simWidth < 0)
        s_lobby.simWidth = 336;                 /* ditto: SCREEN_WIDTH */
}

void NetplayLobby_Begin(int32_t localPlayer, const char *localName)
{
    free(s_lobby.setup);
    memset(&s_lobby, 0, sizeof s_lobby);
    s_lobby.me    = localPlayer == 2 ? 2 : 1;
    s_lobby.state = LOBBY_OPEN;
    s_lobby.saidNext = 1;
    mine()->known = 1;
    snprintf(mine()->name, sizeof mine()->name, "%s",
             (localName && localName[0]) ? localName : (s_lobby.me == 1 ? "PLAYER 1" : "PLAYER 2"));

    /* Where the match will be played. Read now, while the link is certainly up: the
     * other side closes its link as soon as it kicks off, and the BYE that follows
     * clears the peer's address. */
    take_peer_address();

    if (s_lobby.me == 1) {
        /* What the friendly menu would start from (FriendlyMenu, menus.c): the game
         * length and a fixed pitch from OPTIONS, otherwise a random pitch; and three
         * substitutes from five (Redhair, 2026-12-16; the friendly menu's two before). */
        s_lobby.rules.gameLength = _gameLength;
        s_lobby.rules.pitchType  = _pitchType <= 6 ? _pitchType : RANDOM_PITCH;
        s_lobby.rules.minSubs    = 3;
        s_lobby.rules.maxSubs    = 5;
        /* The switches: all on (the lobby no longer shows them), SHORT PRESSES too, whatever
         * the host's own [input] latch_presses says. */
        {
            uint16_t sw = NETPLAY_SW_DEFAULT | NETPLAY_SW_KICKOFF_BACK;   /* (KICK-OFF: ANY WAY) */
            if (WorldRules_On(WRULE_STOPPAGE))     /* (a world's stoppage time, as the host has it) */
                sw |= NETPLAY_SW_STOPPAGE;
            s_lobby.rules.switches = sw;
        }
        clamp_rules(&s_lobby.rules);
        s_lobby.rulesGen = 1;
    }
    s_lobby.dirty = 1;
}

void NetplayLobby_End(void)
{
    /* The announcement: its match kicks off now (its HELLOs take over), or it never will */
    if (s_lobby.cast)
        MatchRecord_LobbyEnd(s_lobby.state != LOBBY_KICKOFF);
    s_lobby.cast = 0;
    s_lobby.state = LOBBY_CLOSED;
}

/* SWOS_LOBBY_FAKE=<scene>: the lobby as it looks in that scene, with no link -- for a picture of
 * the menu (the menu editor's, as SWOS_MM_FAKE is MATCH MAKING's). Nothing is sent or read: Poll
 * leaves it as it is. The scenes, the host's view unless the name says otherwise:
 *   alone      no other player yet              arrived    both here, no teams
 *   choosing   the other is choosing a team     arranging  ... arranging their team
 *   teams      both teams, nobody ready         oneready   this player ready
 *   bothready  both ready: START                client     the joiner's view, the host ready
 *   starting   the start being agreed           left       the other player left
 *   lost       the connection lost              reconnect  after a match, finding them again
 *   refused    the other's team not a database team
 *   unknown    the server does not know this player's team
 *   ranked     a ranked match, both teams       league     a league / cup match, both teams
 *   highping   both teams, a round trip of 999 ms (the widest LATENCY)
 * LATENCY shows SWOS_LOBBY_FAKE_PING ms, else 16 (999 in highping). SWOS_LOBBY_FAKE_SAY=<text>: a
 * chat line of the other player's. */
static int32_t s_fake, s_fakePing = -1;

int32_t NetplayLobby_FakePingMs(void)
{
    return s_fake && s_lobby.state != LOBBY_FAILED ? s_fakePing : -1;
}

static void fake_team(LobbyPlayer *p, const char *name)
{
    p->hasTeam = 1;
    snprintf((char *)p->team.team.teamName, sizeof p->team.team.teamName, "%s", name);
}

int32_t NetplayLobby_Fake(void)
{
    static const char *const kScenes[] = { "alone", "arrived", "choosing", "arranging", "teams",
        "oneready", "bothready", "client", "starting", "left", "lost", "reconnect", "refused",
        "unknown", "ranked", "league", "highping" };
    const char *v = getenv("SWOS_LOBBY_FAKE");
    LobbyPlayer *host, *guest;
    uint32_t i;
    char line[64];

    if (!v || s_lobby.state != LOBBY_CLOSED)
        return s_fake && s_lobby.state != LOBBY_CLOSED;
    for (i = 0; i < sizeof kScenes / sizeof kScenes[0] && strcmp(v, kScenes[i]); i++)
        ;
    if (i == sizeof kScenes / sizeof kScenes[0])
        return 0;
    NetplayLobby_Begin(1, "REDHAIR");
    s_fake = 1;
    s_lobby.delay = 1;
    s_fakePing = getenv("SWOS_LOBBY_FAKE_PING") ? atoi(getenv("SWOS_LOBBY_FAKE_PING"))
               : !strcmp(v, "highping") ? 999 : 16;
    host = &s_lobby.players[0];
    guest = &s_lobby.players[1];
    fprintf(stderr, "[lobby] SWOS_LOBBY_FAKE=%s: a made-up lobby, nothing is sent\n", v);
    if (!strcmp(v, "alone"))
        return 1;

    guest->known = 1;
    snprintf(guest->name, sizeof guest->name, "%s",         /* (..._GUEST: another name, to try the cell) */
             getenv("SWOS_LOBBY_FAKE_GUEST") && *getenv("SWOS_LOBBY_FAKE_GUEST") ? getenv("SWOS_LOBBY_FAKE_GUEST")
                                                                                   : "ONLYAMIGA");
    snprintf(line, sizeof line, "%s CONNECTED", guest->name);
    chat_add(LOBBY_CHAT_BOT, line);
    chat_add(LOBBY_CHAT_BOT, "SRN OF REDHAIR : 1002");
    chat_add(LOBBY_CHAT_BOT, "SRN OF ONLYAMIGA : 1000");
    chat_add(LOBBY_CHAT_THEM, "HI, GOOD LUCK");
    chat_add(LOBBY_CHAT_ME, "YOU TOO");
    if (getenv("SWOS_LOBBY_FAKE_SAY")) {    /* (a line of the other player's, to try the chat's width) */
        char said[LOBBY_CHAT_TEXT + 1];
        chat_clean(said, getenv("SWOS_LOBBY_FAKE_SAY"), 4 * LOBBY_CHAT_TEXT);
        chat_add(LOBBY_CHAT_THEM, said);
    }
    if (!strcmp(v, "arrived"))
        return 1;

    fake_team(host, "BAYERN MUNCHEN");
    if (!strcmp(v, "choosing") || !strcmp(v, "arranging")) {
        guest->activity = !strcmp(v, "choosing") ? LOBBY_ACTIVITY_CHOOSING_TEAM : LOBBY_ACTIVITY_ARRANGING_TEAM;
        return 1;
    }
    fake_team(guest, "LOKOMOTIV MOSCOW");
    if (!strcmp(v, "refused")) {
        guest->refused = 1;
        guest->hasTeam = 0;
    } else if (!strcmp(v, "unknown")) {
        host->verified = LOBBY_TEAM_REFUSED_UNKNOWN;
    } else if (!strcmp(v, "oneready")) {
        host->ready = 1;
    } else if (!strcmp(v, "bothready") || !strcmp(v, "starting")) {
        host->ready = guest->ready = 1;
        if (!strcmp(v, "starting")) {
            s_lobby.state = LOBBY_STARTING;
            set_notice("STARTING");
        }
    } else if (!strcmp(v, "client")) {
        /* The joiner's lobby: player 2's, with the host's rules as the host made them. */
        LobbyRules r = s_lobby.rules;
        s_lobby.me = 2;
        guest->known = 1;
        host->ready = 1;
        snprintf(host->name, sizeof host->name, "%s", "ONLYAMIGA");
        snprintf(guest->name, sizeof guest->name, "%s", "REDHAIR");
        s_lobby.rules = r;
    } else if (!strcmp(v, "left") || !strcmp(v, "lost")) {
        fail_with(!strcmp(v, "left") ? "THE OTHER PLAYER LEFT" : "LOST THE CONNECTION");
    } else if (!strcmp(v, "reconnect")) {
        s_lobby.state = LOBBY_RECONNECTING;
    } else if (!strcmp(v, "ranked") || !strcmp(v, "league")) {
        s_lobby.rules.mode = !strcmp(v, "ranked") ? LOBBY_MODE_RANKED : LOBBY_MODE_LEAGUE;
    }
    return 1;
}

/* An online session is open: from here until NetplayLobby_End everything that goes
 * into a match -- the squads, who may be picked -- is the online match's
 * (test_rules.c: the testers' rule is off for all of it, not only the frames). */
int32_t NetplayLobby_IsOpen(void)
{
    return s_lobby.state != LOBBY_CLOSED;
}

int32_t NetplayLobby_Rematch(const char *notice)
{
    char addr[32];
    const char *list[1] = { addr };

    NetplayLobby_RestoreTactics();
    free(s_lobby.setup);
    s_lobby.setup    = NULL;
    s_lobby.setupLen = 0;
    s_lobby.seedWanted = s_lobby.seedHave = s_lobby.answered = 0;

    /* Message generations start again at 1 with every connection (p2p_link.h), so the
     * ones this lobby has already handled would hide the new link's first messages. */
    s_lobby.peerStateGen  = 0;
    s_lobby.startGen      = 0;
    s_lobby.startHandled  = 0;
    s_lobby.answerHandled = 0;
    s_lobby.peerRulesSeen = 0;          /* the joiner echoes the rules again */
    s_lobby.accepted      = 0;
    s_lobby.chatGen       = 0;
    s_lobby.chatDirty     = 1;          /* the window again, on the new link */
    s_lobby.matchDelay    = 0;          /* AUTO is measured again; the extras stay */

    /* Both sides stay; neither is ready for a match nobody has agreed to yet. */
    mine()->ready      = 0;
    mine()->activity   = LOBBY_ACTIVITY_NONE;
    theirs()->ready    = 0;
    theirs()->activity = LOBBY_ACTIVITY_NONE;
    s_lobby.dirty      = 1;
    set_notice(notice);

    if (!s_lobby.peerIp[0]) {
        fail_with("THE OTHER PLAYER'S ADDRESS WAS LOST");
        return 1;
    }
    snprintf(addr, sizeof addr, "%s:%u", s_lobby.peerIp, (unsigned)s_lobby.peerPort);
    P2PLink_SetPlayer(s_lobby.me);      /* the host stays the host: whose style is played */
    if (P2PLink_Punch(list, 1, s_lobby.localPort) != 0) {
        fail_with("COULD NOT RECONNECT");
        return 1;
    }
    s_lobby.state = LOBBY_RECONNECTING;
    return 0;
}

void NetplayLobby_Poll(void)
{
    LobbyState st = s_lobby.state;

    if (s_fake)                         /* (SWOS_LOBBY_FAKE: a picture, no link) */
        return;
    lobby_cast();
    if (st == LOBBY_CLOSED || st == LOBBY_FAILED || st == LOBBY_KICKOFF)
        return;
    P2PLink_Poll();

    if (st == LOBBY_RECONNECTING) {
        if (P2PLink_State() == P2P_FAILED) {
            fail_with("YOUR OPPONENT DID NOT COME BACK");
            return;
        }
        /* The same wait mpWaitingMenu makes before a first lobby: linked, and the
         * input delay agreed between the two. */
        if (P2PLink_State() != P2P_CONNECTED || P2PLink_AgreedDelay() < 0)
            return;
        take_peer_address();                /* a NAT may have moved the peer's port */
        s_lobby.state = LOBBY_OPEN;
    }

    /* Messages before the link state: they stay readable after the link goes. */
    read_peer_state();
    read_chat();
    if (s_lobby.me == 2)
        read_start();
    else
        read_answer();

    /* The match's random numbers (s_matchKey), while a START is under way. */
    if (s_lobby.state == LOBBY_STARTING && s_matchKey.have && s_lobby.matchNo &&
        (s_lobby.seedWanted || s_lobby.seedHave)) {
        const int32_t got = seed_poll();
        if (s_lobby.me == 2 && !s_lobby.accepted && got != 0) {
            send_answer(s_lobby.seedStartGen, got > 0, ANSWER_NO_SEED);
            if (got > 0) {
                s_lobby.accepted = 1;
                s_lobby.acceptedAt = SDL_GetTicks();
            } else {
                NetplayLobby_RestoreTactics();
                s_lobby.state = LOBBY_OPEN;
                s_lobby.matchDelay = 0;
                set_notice("NO ANSWER FROM THE SERVER");
            }
        } else if (s_lobby.me == 1 && got < 0) {
            /* No numbers, no match: the host's own would be the host's choice again. The
             * joiner, if it said yes, is told by the link going quiet -- it never hears a
             * kick-off, and its own wait is the shorter (SEED_JOINER_MS). */
            NetplayLobby_RestoreTactics();
            s_lobby.state = LOBBY_OPEN;
            s_lobby.matchDelay = 0;
            s_lobby.answered = 0;
            set_notice("NO ANSWER FROM THE SERVER");
        } else if (s_lobby.me == 1 && got > 0 && s_lobby.answered) {
            s_lobby.state = LOBBY_KICKOFF;
            set_notice("");
        }
    } else if (s_lobby.state == LOBBY_STARTING && s_lobby.me == 1 && s_lobby.answered) {
        s_lobby.state = LOBBY_KICKOFF;  /* (no server's numbers in this lobby: the host's own) */
        set_notice("");
    }

    /* With the server's numbers the host kicks off later than our yes -- when its own numbers
     * are in too -- so we kick off when it does: it hangs up (below). Kicking off at the ack,
     * our hanging up would take its link, and the server, from it before then. */
    if (s_lobby.state == LOBBY_STARTING && s_lobby.me == 2 && s_lobby.accepted &&
        P2PLink_Delivered(CH_ANSWER) && !s_lobby.matchNo)
        s_lobby.state = LOBBY_KICKOFF;
    if (s_lobby.state == LOBBY_STARTING && s_lobby.me == 2 && s_lobby.accepted && s_lobby.matchNo &&
        P2PLink_State() == P2P_CONNECTED && SDL_GetTicks() - s_lobby.acceptedAt > SEED_KICKOFF_MS) {
        fprintf(stderr, "[lobby] match %u: the host never kicked off\n", (unsigned)s_lobby.matchNo);
        NetplayLobby_RestoreTactics();
        s_lobby.accepted = 0;
        s_lobby.state = LOBBY_OPEN;
        s_lobby.matchDelay = 0;
        set_notice("NO ANSWER FROM THE SERVER");
    }
    /* The same, when the link ends before our answer's ack arrived. The host kicks
     * off the moment it READS the answer and hangs up straight away (link_close's
     * BYE), so on a link with any latency the BYE can overtake the ack -- and the
     * joiner used to read it as "the other player left", while the host waited in
     * its session for a peer that never came. Found by the relay's network
     * emulator, the first to disturb this link (netplay_netem only touches GGPO's).
     *
     * Having said yes, a host that hangs up (or goes quiet: both BYEs lost) has
     * kicked off -- in STARTING the only other way out is quitting, and then the
     * match's own "never arrived" timeout ends it cleanly. */
    if (s_lobby.state == LOBBY_STARTING && s_lobby.me == 2 && s_lobby.accepted &&
        P2PLink_State() == P2P_FAILED &&
        (P2PLink_Failure() == P2P_FAIL_PEER_LEFT || P2PLink_Failure() == P2P_FAIL_LOST))
        s_lobby.state = LOBBY_KICKOFF;
    if (s_lobby.state == LOBBY_KICKOFF)
        return;

    if (P2PLink_State() != P2P_CONNECTED) {
        P2PLinkFailure why = P2PLink_State() == P2P_FAILED ? P2PLink_Failure() : P2PLink_Notice();
        NetplayLobby_RestoreTactics();          /* a start that was under way borrowed them */
        fail_with(why == P2P_FAIL_PEER_LEFT ? "THE OTHER PLAYER LEFT" :
                  why == P2P_FAIL_LOST      ? "LOST THE CONNECTION" :
                                              "THE CONNECTION FAILED");
        return;
    }

    if (s_lobby.state == LOBBY_OPEN)
        team_check();
    if (s_lobby.state == LOBBY_OPEN && !s_fake) {  /* AUTO as the link has it now (p2p_link.c) */
        const int32_t d = P2PLink_AgreedDelay();
        if (d >= 0 && d != s_lobby.delay) {
            fprintf(stderr, "[lobby] input delay: AUTO %d (was %d)\n", (int)d, (int)s_lobby.delay);
            s_lobby.delay = d;
        }
    }
    if (s_lobby.state == LOBBY_OPEN) {     /* this game's player's CALL BENCH, as it is now */
        extern int InputSDL_CallBench(int player);
        const int32_t bench = InputSDL_CallBench(1);
        if (bench != mine()->callBench) {
            mine()->callBench = bench;
            s_lobby.dirty = 1;
        }
        if (KitVariants_Rule() != mine()->kitRule) {      /* this game's KIT COLOURS, as it is now */
            mine()->kitRule = KitVariants_Rule();
            s_lobby.dirty = 1;
        }
    }
    if (s_lobby.state == LOBBY_OPEN && s_lobby.dirty)
        send_state();
    if (s_lobby.chatDirty && (s_lobby.state == LOBBY_OPEN || s_lobby.state == LOBBY_STARTING))
        send_chat();
}

LobbyState         NetplayLobby_State(void)       { return s_lobby.state; }
int32_t            NetplayLobby_LocalPlayer(void) { return s_lobby.me; }
int32_t            NetplayLobby_IsHost(void)      { return s_lobby.me == 1; }
const LobbyRules  *NetplayLobby_Rules(void)       { return &s_lobby.rules; }
const char        *NetplayLobby_Notice(void)      { return s_lobby.notice; }

const LobbyPlayer *NetplayLobby_Player(int32_t player)
{
    if (player != 1 && player != 2)
        return NULL;
    return &s_lobby.players[player - 1];
}

int32_t NetplayLobby_BothHave(int32_t feature)
{
    return (my_features() & feature) == feature && theirs()->known && (theirs()->features & feature) == feature;
}

void NetplayLobby_SetTeam(const TeamFileEx *team)
{
    LobbyPlayer *p = mine();
    if (s_lobby.state != LOBBY_OPEN || !team)
        return;
    p->team    = *team;
    p->hasTeam = 1;
    /* The team's own formation, as the friendly menu would start it. A team record
     * naming a USER slot keeps it only when that slot is ours to send. */
    p->tactic  = team->team.tactics <= LOBBY_TACTIC_MAX ? team->team.tactics : 0;
    p->kitChosen = 0;
    p->ready   = 0;
    s_lobby.dirty = 1;
    set_notice("");
}

void NetplayLobby_SetKitsHook(int32_t (*kitsForMe)(uint8_t myKit[5]))
{
    s_kitsForMe = kitsForMe;
}

void NetplayLobby_SetKit(const TeamFile *kits, int32_t chosen)
{
    LobbyPlayer *p = mine();
    uint8_t *to = (uint8_t *)&p->team.team + KIT_FIRST_BYTE;
    const uint8_t *from = (const uint8_t *)kits + KIT_FIRST_BYTE;
    if (s_lobby.state != LOBBY_OPEN || !p->hasTeam || !kits ||
        (memcmp(to, from, KIT_BYTES) == 0 && p->kitChosen == (chosen ? 1 : 0)))
        return;
    memcpy(to, from, KIT_BYTES);
    p->kitChosen = chosen ? 1 : 0;
    p->ready = 0;
    s_lobby.dirty = 1;
}

void NetplayLobby_SetKitChosen(int32_t chosen)
{
    LobbyPlayer *p = mine();
    if (s_lobby.state != LOBBY_OPEN || p->kitChosen == (chosen ? 1 : 0))
        return;
    p->kitChosen = chosen ? 1 : 0;
    p->ready = 0;
    s_lobby.dirty = 1;
}

int32_t NetplayLobby_KitRule(void)
{
    return s_lobby.players[0].kitRule == KIT_RULE_EXTENDED &&
           s_lobby.players[1].kitRule == KIT_RULE_EXTENDED ? KIT_RULE_EXTENDED : KIT_RULE_ORIGINAL;
}

void NetplayLobby_SetTactic(int32_t tactic)
{
    LobbyPlayer *p = mine();
    if (s_lobby.state != LOBBY_OPEN || tactic < 0 || tactic > LOBBY_TACTIC_MAX)
        return;
    p->tactic = tactic;
    p->ready  = 0;
    s_lobby.dirty = 1;
    set_notice("");
}

void NetplayLobby_SetReady(int32_t ready)
{
    LobbyPlayer *p = mine();
    if (s_lobby.state != LOBBY_OPEN || (ready && !p->hasTeam))
        return;
    if (ready && s_lobby.me == 2 && !rules_playable(&s_lobby.rules)) {
        set_notice(NOT_IN_YOUR_BUILD);
        return;
    }
    if (ready && NetplayLobby_LegBlocked(&p->team)) {
        set_notice("REPLACE YOUR INJURED OR SENT OFF PLAYERS");
        return;
    }
    if (p->ready != (ready ? 1 : 0)) {
        p->ready = ready ? 1 : 0;
        s_lobby.dirty = 1;
    }
    set_notice("");
}

void NetplayLobby_SetActivity(int32_t activity)
{
    if (s_lobby.state != LOBBY_OPEN || mine()->activity == activity)
        return;
    mine()->activity = activity;
    s_lobby.dirty = 1;
}

/* ---- what a first leg leaves behind ----
 *
 * SWOS 2020 copies both teams back after a first leg, and the second is played with what it left
 * on them (updateCardsInjuriesAndEtc). Here each game reads it off the match it has just played,
 * and the two played the same match, so nothing has to be sent. In the player's cardsInjuries,
 * as a friendly's init reads it: the injury in its top three bits; a sending-off as two cards,
 * which is numYellowCards 2 again, so that he cannot come on from the bench. The same player
 * is found through playerIndex: a substitution moves him in the match's order, not in the team's. */
enum { CARDS_SENT_OFF = 2 << 2, CARDS_MASK = 0x1C, INJURY_MASK = 0xE0, INJURY_KNOCK = 0x20 };

static void leg_carry(LobbyPlayer *side, const TeamGame *played)
{
    int32_t i;
    for (i = 0; i < kLegPlayers; i++) {
        const PlayerInfo *pi = &played->players[i];
        const int32_t idx = pi->playerIndex;
        uint8_t status = 0;
        if (idx < 0 || idx >= kLegPlayers)
            continue;
        if (pi->isInjured)
            status |= (uint8_t)pi->injuriesBitfield & INJURY_MASK;
        if ((uint8_t)pi->numYellowCards >= 2)
            status |= CARDS_SENT_OFF;
        side->team.players[idx].cardsInjuries = status;
        if (status)
            fprintf(stderr, "[lobby] second leg: %.22s (%.16s) carries %s%s (level %d)\n",
                    (const char *)side->team.players[idx].playerName, (const char *)side->team.team.teamName,
                    status & CARDS_SENT_OFF ? "a sending-off " : "",
                    status & INJURY_MASK ? "an injury" : "", (int)(status >> 5));
    }
}

static void leg_clear(void)
{
    int32_t p, i;
    for (p = 0; p < 2; p++)
        for (i = 0; i < kLegPlayers; i++)
            s_lobby.players[p].team.players[i].cardsInjuries = 0;
}

int32_t NetplayLobby_SecondLeg(void)
{
    return s_lobby.rules.legs == 2 && s_lobby.rules.leg == 2;
}

int32_t NetplayLobby_LegBlocked(const TeamFileEx *team)
{
    int32_t slot;
    if (!NetplayLobby_SecondLeg())
        return 0;
    for (slot = 0; slot < 11; slot++) {
        const int32_t idx = team->team.playerNumbers[slot];
        uint8_t status;
        if (idx >= kLegPlayers)
            continue;
        status = team->players[idx].cardsInjuries;
        if ((status & CARDS_MASK) >= CARDS_SENT_OFF || (status & INJURY_MASK) > INJURY_KNOCK)
            return 1;
    }
    return 0;
}

void NetplayLobby_MatchPlayed(int32_t completed, int32_t goals1, int32_t goals2)
{
    LobbyRules *r = &s_lobby.rules;
    {   /* the bot says how it ended */
        char line[LOBBY_CHAT_TEXT + 1];
        if (completed)
            snprintf(line, sizeof line, "FULL TIME: %d-%d", (int)goals1, (int)goals2);
        else
            snprintf(line, sizeof line, "THE MATCH ENDED EARLY");
        NetplayLobby_ChatNotice(line);
    }
    /* Both machines, each on its copy: they played the same match, so the joiner has
     * the host's next rules before they arrive, and a GO pressed meanwhile stands
     * (read_peer_state takes ready down only for rules that differ). */
    if (r->legs != 2 || !completed)
        return;
    if (r->leg == 1) {
        extern TeamGame _topTeamInGame, _bottomTeamInGame;
        const char *test = getenv("SWOS_LOBBY_TEST_LEG");   /* <side 1|2>:<player>:<status>,... */
        r->leg = 2;
        r->firstLeg1 = (uint16_t)(goals1 < 0 ? 0 : goals1);
        r->firstLeg2 = (uint16_t)(goals2 < 0 ? 0 : goals2);
        leg_carry(&s_lobby.players[0], &_topTeamInGame);    /* (player 1 is the top team) */
        leg_carry(&s_lobby.players[1], &_bottomTeamInGame);
        while (test && *test) {
#ifdef SWOS_SDL_BUILD
            int side, player, status;
            if (sscanf(test, "%d:%d:%i", &side, &player, &status) == 3 && (side == 1 || side == 2) &&
                player >= 0 && player < kLegPlayers)
                s_lobby.players[side - 1].team.players[player].cardsInjuries = (uint8_t)status;
#endif
            test = strchr(test, ',');
            test = test ? test + 1 : NULL;
        }
    } else {
        r->leg = 1;
        leg_clear();
    }
    clamp_rules(r);
    if (s_lobby.me == 1)
        s_lobby.rulesGen++;
    s_lobby.dirty = 1;
    NetplayLobby_ChatNotice(r->leg == 2 ? "THE SECOND LEG IS NEXT" : "THE TIE IS OVER");
    if (r->leg == 2)
        fprintf(stderr, "[lobby] cup: the second leg is next; the first ended %u-%u\n",
                (unsigned)r->firstLeg1, (unsigned)r->firstLeg2);
    else
        fprintf(stderr, "[lobby] cup: the tie is over; the next match is a first leg\n");
}

void NetplayLobby_SetExtraDelay(int32_t frames)
{
    frames = frames < 0 ? 0 : frames > LOBBY_EXTRA_DELAY_MAX ? LOBBY_EXTRA_DELAY_MAX : frames;
    if (frames == mine()->extraDelay || s_lobby.state != LOBBY_OPEN)
        return;
    mine()->extraDelay = frames;
    mine()->ready = 0;                  /* (the other side's goes down when it reads this) */
    s_lobby.dirty = 1;
}

int32_t NetplayLobby_AutoDelay(void) { return s_lobby.delay; }

void NetplayLobby_SetRules(const LobbyRules *rules)
{
    LobbyRules r;
    if (s_lobby.state != LOBBY_OPEN || s_lobby.me != 1 || !rules)
        return;
    r = *rules;
    /* Another cup format is another tie: it starts at its first leg. */
    if (r.legs != s_lobby.rules.legs || r.tieBreak != s_lobby.rules.tieBreak)
        r.leg = 1;
    clamp_rules(&r);
    if (rules_equal(&r, &s_lobby.rules))
        return;
    s_lobby.rules = r;
    s_lobby.rulesGen++;
    s_lobby.dirty = 1;
    set_notice("");
}

/* ---- the team check ----
 *
 * In a match the matchmaking server arranged, this game asks the server about BOTH
 * teams -- its own and the one the other player sent -- each as the id and checksum of
 * what it would actually play (CustomTeam_Claim). A team the server refuses stops the
 * match being started here, whatever the other game says of it: that is what makes a
 * doctored team the honest player's to refuse.
 *
 * One datagram, sent again every 400 ms until it is answered, eight times at most. A
 * server that never answers (an old one, or one that is down) leaves the teams
 * unverified and the match playable: the local checks still stand, and a player cannot
 * silence the OTHER game's question. */
enum { kCheckResendMs = 400, kCheckTries = 8 };

static struct {
    TeamCheckTeam asked[2];         /* by player, what was last asked of each */
    int32_t       has[2];
    uint32_t      nonce;
    uint32_t      sentAt;
    int32_t       tries;            /* > 0 while an answer is awaited */
} s_check;

/* The players 17.. (a world's long bench brings them on; team_proto.h TEAMCHECK_PROTOCOL_EXTRAS):
 * asked once the teams' answer is in -- the server's answer is one packet deep here -- for each
 * team that has them, two tries; no answer (a server from before) leaves them unverified. */
enum { kExtrasTries = 2 };
static struct {
    TeamCheckTeam asked[2];
    int32_t       has[2];
    uint32_t      nonce;
    uint32_t      sentAt;
    int32_t       tries;            /* > 0 while an answer is awaited */
    int32_t       due;              /* the teams' answer is in: ask about their players 17.. */
} s_xcheck;

static int32_t refused(const LobbyPlayer *p)
{
    return p->verified == LOBBY_TEAM_REFUSED_UNKNOWN || p->verified == LOBBY_TEAM_REFUSED_CHANGED;
}

/* A match may not start on this player's team: the server refused it, or -- where
 * there is a server to ask -- has not answered about it yet. (An answer that never
 * comes ends as LOBBY_TEAM_NO_ANSWER after kCheckTries, about three seconds.) A start
 * that did not wait would begin on a team whose refusal was still on its way. */
static int32_t team_blocks(const LobbyPlayer *p)
{
    return refused(p) || (P2PLink_HasServer() && p->hasTeam &&
                          (p->verified == LOBBY_TEAM_UNASKED || s_xcheck.due || s_xcheck.tries > 0));
}

static void xcheck_send(void)
{
    uint8_t packet[TEAMCHECK_MAX_LEN];
    TeamCheck c;
    memset(&c, 0, sizeof c);
    c.protocol = TEAMCHECK_PROTOCOL_EXTRAS;
    c.type = TEAMCHECK_ASK;
    c.nonce = s_xcheck.nonce;
    for (int32_t p = 0; p < 2; p++)
        if (s_xcheck.has[p])
            c.team[c.count++] = s_xcheck.asked[p];
    if (c.count)
        P2PLink_AskServer(packet, TeamCheck_Write(packet, &c));
    s_xcheck.sentAt = SDL_GetTicks();
}

/* The players 17.. of both teams: asked when the teams' own answer is in. */
static void xcheck_start(void)
{
    s_xcheck.due = 0;
    s_xcheck.tries = 0;
    for (int32_t p = 0; p < 2; p++) {
        s_xcheck.has[p] = 0;
        if (!s_check.has[p])
            continue;
        const TeamFileEx *t = &s_lobby.players[p].team;
        s_xcheck.asked[p] = s_check.asked[p];
        s_xcheck.has[p] = SquadExtras_Checksum(PACK_BE_U16(t->team.countryNumber, t->team.teamOrdinal),
                                               s_xcheck.asked[p].checksum);
        if (s_xcheck.has[p] && p != s_lobby.me - 1 && getenv("SWOS_TEAMCHECK_CORRUPT_EXTRAS"))
            s_xcheck.asked[p].checksum[0] ^= 0x5A;     /* (test: the other's players 17.. doctored) */
    }
    if (s_xcheck.has[0] || s_xcheck.has[1]) {
        s_xcheck.nonce = s_check.nonce * 1103515245u + 12345u;
        s_xcheck.tries = 1;
        xcheck_send();
    }
}

static void team_check_send(void)
{
    uint8_t packet[TEAMCHECK_MAX_LEN];
    TeamCheck c;
    int32_t p;

    memset(&c, 0, sizeof c);
    c.type = TEAMCHECK_ASK;
    c.nonce = s_check.nonce;
    for (p = 0; p < 2; p++)
        if (s_check.has[p])
            c.team[c.count++] = s_check.asked[p];
    if (c.count)
        P2PLink_AskServer(packet, TeamCheck_Write(packet, &c));
    s_check.sentAt = SDL_GetTicks();
}

static void team_check(void)
{
    uint8_t packet[TEAMCHECK_MAX_LEN];
    TeamCheck c;
    int32_t p, i, n, changed = 0;

    if (!P2PLink_HasServer()) {
        memset(&s_check, 0, sizeof s_check);
        return;
    }
    /* What each side would play, now. A team that has changed is asked about afresh. */
    for (p = 0; p < 2; p++) {
        LobbyPlayer *pl = &s_lobby.players[p];
        TeamCheckTeam now;
        int32_t has = pl->hasTeam && (p == s_lobby.me - 1 || pl->known);

        memset(&now, 0, sizeof now);
        if (has)
            CustomTeam_Claim(&pl->team, now.uuid, now.checksum);
        /* For a test (TEAMCHECK_REFUSE=1 scripts/relay_test.sh): the other player's
         * team as if it had been doctored -- a checksum that is not its data's. */
        if (has && p != s_lobby.me - 1 && getenv("SWOS_TEAMCHECK_CORRUPT"))
            now.checksum[0] ^= 0x5A;
        if (has != s_check.has[p] || (has && memcmp(&now, &s_check.asked[p], sizeof now) != 0)) {
            s_check.has[p] = has;
            s_check.asked[p] = now;
            pl->verified = LOBBY_TEAM_UNASKED;
            changed = 1;
        }
    }
    if (changed) {
        s_xcheck.due = s_xcheck.tries = 0;
        s_check.nonce = s_check.nonce * 1664525u + 1013904223u + SDL_GetTicks();
        s_check.tries = (s_check.has[0] || s_check.has[1]) ? 1 : 0;
        if (s_check.tries)
            team_check_send();
    }

    n = P2PLink_ServerAnswer(TEAMCHECK_MAGIC, packet, (int32_t)sizeof packet);
    if (n > 0 && TeamCheck_Read(packet, n, &c) == 0 && c.type == TEAMCHECK_ANSWER &&
        c.protocol == TEAMCHECK_PROTOCOL_EXTRAS && c.nonce == s_xcheck.nonce && s_xcheck.tries > 0) {
        for (i = 0; i < c.count; i++)
            for (p = 0; p < 2; p++) {
                LobbyPlayer *pl = &s_lobby.players[p];
                if (!s_xcheck.has[p] || memcmp(c.team[i].uuid, s_xcheck.asked[p].uuid, 16) != 0 ||
                    memcmp(c.team[i].checksum, s_xcheck.asked[p].checksum, 8) != 0)
                    continue;
                fprintf(stderr, "[lobby] team check: player %d's %.16s (its players 17..) is %s\n", (int)p + 1,
                        (const char *)pl->team.team.teamName,
                        c.team[i].status == TEAMCHECK_OK ? "canonical" :
                        c.team[i].status == TEAMCHECK_UNKNOWN ? "not on the server's list: unverified" :
                        "REFUSED: the server's copy of them is other data");
                if (c.team[i].status == TEAMCHECK_CHANGED) {
                    pl->verified = LOBBY_TEAM_REFUSED_CHANGED;
                    drop_my_ready();
                }
            }
        s_xcheck.tries = 0;
        n = 0;
    } else if (s_xcheck.tries > 0 && SDL_GetTicks() - s_xcheck.sentAt >= (uint32_t)kCheckResendMs) {
        if (s_xcheck.tries >= kExtrasTries) {
            fprintf(stderr, "[lobby] team check: no answer about the players 17.. (an older server): unverified\n");
            s_xcheck.tries = 0;
        } else {
            s_xcheck.tries++;
            xcheck_send();
        }
    }
    if (s_xcheck.due)
        xcheck_start();
    if (n > 0 && TeamCheck_Read(packet, n, &c) == 0 && c.type == TEAMCHECK_ANSWER && c.nonce == s_check.nonce &&
        c.protocol == TEAMCHECK_PROTOCOL && s_check.tries > 0) {
        for (i = 0; i < c.count; i++)
            for (p = 0; p < 2; p++) {
                LobbyPlayer *pl = &s_lobby.players[p];
                if (!s_check.has[p] || memcmp(c.team[i].uuid, s_check.asked[p].uuid, 16) != 0 ||
                    memcmp(c.team[i].checksum, s_check.asked[p].checksum, 8) != 0)
                    continue;
                pl->verified = c.team[i].status == TEAMCHECK_OK      ? LOBBY_TEAM_CANONICAL :
                               c.team[i].status == TEAMCHECK_UNKNOWN ? LOBBY_TEAM_REFUSED_UNKNOWN :
                                                                       LOBBY_TEAM_REFUSED_CHANGED;
                /* A team of a pack held in memory (SWOS United's fun cup) is on no server's list:
                 * this game's own copy of it is what it is checked against. */
#ifdef SWOS_SDL_BUILD
                if (pl->verified == LOBBY_TEAM_REFUSED_UNKNOWN &&
                    TeamPacks_Memory(pl->team.team.countryNumber, NULL) && CustomTeam_Allowed(&pl->team)) {
                    pl->verified = LOBBY_TEAM_NO_ANSWER;
                    fprintf(stderr, "[lobby] team check: player %d's %.16s is a fun cup team: as this game's "
                                    "own file has it, unverified by the server\n", (int)p + 1,
                            (const char *)pl->team.team.teamName);
                    continue;
                }
#endif
                fprintf(stderr, "[lobby] team check: player %d's %.16s is %s\n", (int)p + 1,
                        (const char *)pl->team.team.teamName,
                        pl->verified == LOBBY_TEAM_CANONICAL ? "canonical" :
                        pl->verified == LOBBY_TEAM_REFUSED_UNKNOWN ? "REFUSED: the server has no team with that id" :
                        "REFUSED: the server's copy of that team is other data");
                /* Nobody stays ready to play a team the server refuses. */
                if (refused(pl))
                    drop_my_ready();
            }
        s_check.tries = 0;
        s_xcheck.due = 1;           /* (now their players 17..: xcheck_start, the next poll) */
    } else if (s_check.tries > 0 && SDL_GetTicks() - s_check.sentAt >= (uint32_t)kCheckResendMs) {
        if (s_check.tries >= kCheckTries) {
            for (p = 0; p < 2; p++)
                if (s_check.has[p] && s_lobby.players[p].verified == LOBBY_TEAM_UNASKED)
                    s_lobby.players[p].verified = LOBBY_TEAM_NO_ANSWER;
            fprintf(stderr, "[lobby] team check: the server did not answer; the teams are unverified\n");
            s_check.tries = 0;
        } else {
            s_check.tries++;
            team_check_send();
        }
    }
}

int32_t NetplayLobby_CanStart(void)
{
    const LobbyPlayer *host = &s_lobby.players[0], *joiner = &s_lobby.players[1];
    if (s_fake)                         /* (SWOS_LOBBY_FAKE: no link to wait for -- both ready is enough) */
        return s_lobby.me == 1 && s_lobby.state == LOBBY_OPEN && host->hasTeam && host->ready &&
               joiner->known && joiner->hasTeam && joiner->ready;
    return s_lobby.me == 1 && s_lobby.state == LOBBY_OPEN &&
           !team_blocks(host) && !team_blocks(joiner) &&     /* the server has vouched for both, or is not there */
           !NetplayLobby_LegBlocked(&host->team) && !NetplayLobby_LegBlocked(&joiner->team) &&
           P2PLink_State() == P2P_CONNECTED &&
           host->hasTeam && host->ready && joiner->known && joiner->hasTeam && joiner->ready &&
           s_lobby.peerRulesSeen == s_lobby.rulesGen &&
           /* the joiner has seen our side as it is now */
           !s_lobby.dirty && P2PLink_Delivered(CH_STATE);
}

int32_t NetplayLobby_Start(void)
{
    uint8_t *buf;
    int32_t n;

    uint32_t cap;
    int32_t k;

    if (!NetplayLobby_CanStart())
        return 1;
    cap = START_HEADER + 4 + NetplaySetup_MaxBytes() + 2 + 4 * MOD_MATCH_WORDS;
    buf = (uint8_t *)malloc(cap);
    if (!buf)
        return 1;

    assemble_match();
    arm_mod_rules();                    /* (before the setup is taken: it carries the slow clock) */
    /* Each player's CALL BENCH, the host's player 1: the setup carries both, so both games
     * count the taps the same way (bench_subs.c bench_taps_off). */
    NetplaySetup_SetCallBench(s_lobby.players[0].callBench, s_lobby.players[1].callBench);
    /* KIT COLOURS: the variants and the CIEDE2000 rule only when both players have them on; else
     * both games choose the kits by the original's tables, in their base colours. */
    NetplaySetup_SetKitRule(NetplayLobby_KitRule());
    NetplaySetup_SetKickoffBack((s_lobby.rules.switches & NETPLAY_SW_KICKOFF_BACK) != 0);
    /* Who chose a kit on the UNIFORM screen: how both games dress the match (game_init.c). */
    NetplaySetup_SetKitChosen(s_lobby.players[0].kitChosen, s_lobby.players[1].kitChosen);
    if (!s_lobby.keyMade)               /* (made in the lobby already: its id is announced) */
        make_packet_key(s_lobby.packetKey);
    s_lobby.keyMade = 1;
    /* The match's number for the server's random numbers: a new one for every START. */
    s_lobby.matchNo = s_matchKey.have ? ++s_matchKey.number : 0;
    if (s_lobby.matchNo > 1 && getenv("SWOS_LOBBY_SAME_NUMBER"))  /* (test: a host repeating a match) */
        s_lobby.matchNo = --s_matchKey.number;
    BE_WRITE_U32(buf, START_MAGIC);
    BE_WRITE_U16(buf + 4, LOBBY_VERSION);
    BE_WRITE_U16(buf + 6, s_lobby.peerStateGen);
    BE_WRITE_U16(buf + 8, s_lobby.rulesGen);
    memcpy(buf + 10, s_lobby.packetKey, KEY_BYTES);
    /* The START's delay: AUTO, and the larger of the two players' extra frames -- as builds before
     * 2026-12-16 play it for both. A build since takes the larger extra off again and adds only its
     * own player's (own_delay): AUTO is the floor for both, an extra no one else's. */
    s_lobby.matchDelay = s_lobby.delay + (mine()->extraDelay > theirs()->extraDelay ?
                                          mine()->extraDelay : theirs()->extraDelay);
    if (getenv("SWOS_LOBBY_TEST_START_DELAY"))        /* (test: a host's START with more in it) */
        s_lobby.matchDelay += atoi(getenv("SWOS_LOBBY_TEST_START_DELAY"));
    BE_WRITE_U16(buf + 10 + KEY_BYTES, (uint16_t)s_lobby.matchDelay);
    BE_WRITE_U32(buf + 10 + KEY_BYTES + 2, s_lobby.matchNo);
    {
        /* ALL TEAMS EQUAL is never online (game_init.c): the setup says so, for the recording. */
        extern uint16_t _allPlayerTeamsEqual;
        const uint16_t ownEqual = _allPlayerTeamsEqual;
        _allPlayerTeamsEqual = 0;
        n = NetplaySetup_Encode(buf + START_HEADER + 4, NetplaySetup_MaxBytes());
        _allPlayerTeamsEqual = ownEqual;
    }
    if (n <= 0) {
        free(buf);
        NetplayLobby_RestoreTactics();
        return 1;
    }
    if (getenv("SWOS_LOBBY_DOCTOR_SETUP")) {     /* (test: a host that changes the match) */
        const char *what = getenv("SWOS_LOBBY_DOCTOR_SETUP");
        uint8_t *setup = buf + START_HEADER + 4;
        if (!strcmp(what, "equal"))
            BE_WRITE_U16(setup + 8 + 7 * 2, 1);                 /* ALL TEAMS EQUAL */
        else if (!strcmp(what, "length"))
            BE_WRITE_U16(setup + 8 + 4 * 2, 7);                 /* GAME LENGTH */
        else if (!strcmp(what, "team"))
            setup[82 + 684 + 100] ^= 0x01;                      /* a byte of player 2's team */
        fprintf(stderr, "[lobby] test: the setup doctored (%s)\n", what);
    }
    BE_WRITE_U32(buf + START_HEADER, (uint32_t)n);
    /* A gameplay mod's words: the host's rules for this friendly (arm_mod_rules), which both
     * games put in the match state they kick off from (NetplayLobby_ApplyMatch). */
    k = ModHooks_MatchWordsUsed() ? MOD_MATCH_WORDS : 0;
    BE_WRITE_U16(buf + START_HEADER + 4 + n, (uint16_t)k);
    s_lobby.haveModWords = 0;
    for (int32_t w = 0; w < k; w++) {
        s_lobby.modWords[w] = g_modMatchWords[w];
        s_lobby.haveModWords |= g_modMatchWords[w] != 0;
        BE_WRITE_U32(buf + START_HEADER + 4 + n + 2 + 4 * w, g_modMatchWords[w]);
    }
    if (P2PLink_Send(CH_START, buf, (uint32_t)(START_HEADER + 4 + n + 2 + 4 * k)) != 0) {
        free(buf);
        NetplayLobby_RestoreTactics();
        return 1;
    }
    keep_setup(buf + START_HEADER + 4, (uint32_t)n);
    free(buf);
    s_lobby.answered = 0;
    s_lobby.seedWanted = s_lobby.seedHave = 0;
    if (s_lobby.matchNo)
        seed_begin();
    s_lobby.startGen = P2PLink_SentGeneration(CH_START);
    s_lobby.state = LOBBY_STARTING;
    set_notice("STARTING");
    return 0;
}

/* (test) SWOS_LOBBY_TEST_SCRAMBLE=<region>[,<region>...]: the joiner changes those SIM regions
 * (sim_state.c's names) before the start-up state is loaded -- a leftover the load must take away
 * -- or, with SWOS_LOBBY_TEST_SCRAMBLE_AFTER=1, after it: a difference the match must show. Plain
 * value regions only; a pointer flipped would point nowhere. */
static void test_scramble(int32_t after)
{
    const char *list = getenv("SWOS_LOBBY_TEST_SCRAMBLE");
    char names[256], *tok, *next;
    if (!list || s_lobby.me != 2 || (getenv("SWOS_LOBBY_TEST_SCRAMBLE_AFTER") != NULL) != after)
        return;
    snprintf(names, sizeof names, "%s", list);
    for (tok = names; tok; tok = next) {
        next = strchr(tok, ',');
        if (next)
            *next++ = '\0';
        for (int32_t i = 0; i < g_simStateRegionCount; i++)
            if (!strcmp(g_simStateRegions[i].name, tok)) {
                ((uint8_t *)g_simStateRegions[i].addr)[0] ^= 0x5A;
                fprintf(stderr, "[lobby] test: %s changed %s the start-up state\n", tok,
                        after ? "after" : "before");
            }
    }
}

int32_t NetplayLobby_ApplyMatch(void)
{
    extern void InitTeams(void);
    int32_t rc;

    if (s_lobby.state != LOBBY_KICKOFF && s_lobby.state != LOBBY_CLOSED)
        return 1;
    if (!s_lobby.setup)
        return 1;
    /* The host's switches, before anything of the match is set up: CARDS/INJURIES
     * decides what the init below does with injured and booked players. */
    apply_switches(s_lobby.rules.switches);
    /* Both of us from the state the game started with, then the setup, then the match's own
     * init: the same state through the same steps, whatever either of us played before -- a
     * match that ended out of step left a rematch out of step from frame 0 (2026-09-19) -- and
     * whatever a doctored game would bring in (issue #28: until then the host's own state was
     * carried, and with it whatever the host liked). This machine keeps its own LOCAL fields:
     * the HUD is placed for this display (sim_state.c). Then a gameplay mod's words, the host's
     * rules for a friendly, and the switches again (what they set lives in the state too). */
    {
        uint32_t size = SimState_Size(SIM_TIER_SIM);
        uint8_t *mine;
        test_scramble(0);
        mine = (uint8_t *)malloc(size);
        if (mine)
            SimState_Save(mine, SIM_TIER_SIM);
        if (SimState_LoadStartState() != 0)
            fprintf(stderr, "[lobby] no start-up state to kick off from: this game's own state\n");
        else if (mine)
            SimState_RestoreLocal(mine, SIM_TIER_SIM);
        free(mine);
        ModHooks_ClearMatchState();
        if (s_lobby.haveModWords && ModHooks_MatchWordsUsed())
            memcpy(g_modMatchWords, s_lobby.modWords, sizeof g_modMatchWords);
        apply_switches(s_lobby.rules.switches);
        test_scramble(1);
    }
    rc = apply_setup(s_lobby.setup, s_lobby.setupLen);
    /* The recording keeps it: with the kick-off state and every frame's input it plays
     * this match again exactly (replay_v2.h). */
#ifdef SWOS_SDL_BUILD
    if (rc == 0) {
        AccountMatchInfo info;
        ReplayMatch match;
        ReplayRec_SetSetup(s_lobby.setup, s_lobby.setupLen);
        /* ... and what the match counts for (MTCH): the service's ranking, league or cup ids. */
        Account_MatchInfo(&info);
        match.mode = info.mode;
        match.rankingId = info.rankingId;
        match.rankedLeg = info.rankedLeg;
        match.cup = info.cup;
        match.homePlayer = info.homePlayer;
        match.tournaId = info.tournaId;
        match.matchId = info.matchId;
        match.legId = info.legId;
        match.tournament = info.tournament;
        match.round = info.round;
        ReplayRec_SetMatch(&match);
    }
#endif
    free(s_lobby.setup);
    s_lobby.setup = NULL;
    s_lobby.setupLen = 0;
    if (rc != 0)
        return rc;
    NetplayMatch_SetPacketKey(s_lobby.packetKey);
    s_lobby.keyMade = 0;                /* (the next match's key, its id, is made in the next lobby) */
    InitTeams();            /* as the friendly menu does before PlayFriendly (ChooseTeamsMenu) */
    NetplaySetup_ArmTieRules(1);    /* the friendly init clears them; it takes these back */
    return 0;
}

/* This player's input delay in the match: AUTO -- the START's, the host's -- and this player's own
 * extra frames only. GGPO delays only the local player's input by it (netplay.c
 * ggpo_set_frame_delay), so the two may differ: the other player's extra is theirs.
 *
 * The START's AUTO is taken up to the one this game agreed itself (s_lobby.delay: the larger of
 * the two proposals, which both sides have), never above: a host's game could otherwise put any
 * number there and give the other player a delay it does not play itself. Below it is taken as
 * it comes -- a proposal that went up just before the START leaves the host's game the lower
 * one, and both then play that. */
static int32_t own_delay(void)
{
    const int32_t larger = mine()->extraDelay > theirs()->extraDelay ? mine()->extraDelay : theirs()->extraDelay;
    int32_t autoDelay = s_lobby.matchDelay ? s_lobby.matchDelay - larger : s_lobby.delay;
    if (s_lobby.matchDelay && autoDelay > s_lobby.delay) {
        static int32_t told;            /* (asked by the lobby's drawing too: said once a START) */
        if (told != s_lobby.matchDelay)
            fprintf(stderr, "[lobby] the START's input delay %d is above the one agreed here (%d): %d taken\n",
                    (int)autoDelay, (int)s_lobby.delay, (int)s_lobby.delay);
        told = s_lobby.matchDelay;
        autoDelay = s_lobby.delay;
    }
    return (autoDelay > 0 ? autoDelay : 0) + mine()->extraDelay;
}

void NetplayLobby_Peer(char *ip, uint32_t ipCap, uint16_t *peerPort, uint16_t *localPort,
                       int32_t *delay, int32_t *simWidth)
{
    if (ip && ipCap)
        snprintf(ip, ipCap, "%s", s_lobby.peerIp);
    if (peerPort)  *peerPort  = s_lobby.peerPort;
    if (localPort) *localPort = s_lobby.localPort;
    if (delay)
        *delay = own_delay();
    if (simWidth)  *simWidth  = s_lobby.simWidth;
}

#else  /* !SWOS_NETPLAY -- no link to set a match up over */

static LobbyRules  s_noRules;
int32_t            NetplayLobby_SecondLeg(void) { return 0; }
int32_t            NetplayLobby_LegBlocked(const TeamFileEx *team) { (void)team; return 0; }

void               NetplayLobby_Begin(int32_t localPlayer, const char *localName) { (void)localPlayer; (void)localName; }
void               NetplayLobby_SetMatchKey(const uint8_t *key) { (void)key; }
void               NetplayLobby_Poll(void) {}
void               NetplayLobby_End(void) {}
int32_t            NetplayLobby_Fake(void) { return 0; }
int32_t            NetplayLobby_FakePingMs(void) { return -1; }
int32_t            NetplayLobby_Rematch(const char *notice) { (void)notice; return 1; }
LobbyState         NetplayLobby_State(void) { return LOBBY_CLOSED; }
int32_t            NetplayLobby_LocalPlayer(void) { return 0; }
const LobbyPlayer *NetplayLobby_Player(int32_t player) { (void)player; return NULL; }
int32_t            NetplayLobby_BothHave(int32_t feature) { (void)feature; return 0; }
const LobbyRules  *NetplayLobby_Rules(void) { return &s_noRules; }
const char        *NetplayLobby_Notice(void) { return ""; }
void               NetplayLobby_SetTeam(const TeamFileEx *team) { (void)team; }
void               NetplayLobby_SetKitChosen(int32_t chosen) { (void)chosen; }
void               NetplayLobby_SetKit(const TeamFile *kits, int32_t chosen) { (void)kits; (void)chosen; }
void               NetplayLobby_SetKitsHook(int32_t (*kitsForMe)(uint8_t myKit[5])) { (void)kitsForMe; }
int32_t            NetplayLobby_KitRule(void) { return 0; }
int32_t            NetplayLobby_IsOpen(void) { return 0; }
void               NetplayLobby_SetTactic(int32_t tactic) { (void)tactic; }
void               NetplayLobby_SetReady(int32_t ready) { (void)ready; }
void               NetplayLobby_SetActivity(int32_t activity) { (void)activity; }
void               NetplayLobby_SetRules(const LobbyRules *rules) { (void)rules; }
void               NetplayLobby_MatchPlayed(int32_t completed, int32_t goals1, int32_t goals2)
{ (void)completed; (void)goals1; (void)goals2; }
int32_t            NetplayLobby_IsHost(void) { return 0; }
int32_t            NetplayLobby_CanStart(void) { return 0; }
int32_t            NetplayLobby_Start(void) { return 1; }
void               NetplayLobby_Peer(char *ip, uint32_t ipCap, uint16_t *peerPort,
                                     uint16_t *localPort, int32_t *delay, int32_t *simWidth)
{
    if (ip && ipCap) ip[0] = '\0';
    if (peerPort) *peerPort = 0;
    if (localPort) *localPort = 0;
    if (delay) *delay = 0;
    if (simWidth) *simWidth = 0;
}
void               NetplayLobby_RestoreTactics(void) {}
int32_t              NetplayLobby_Say(const char *text) { (void)text; return 1; }
void                 NetplayLobby_SetExtraDelay(int32_t frames) { (void)frames; }
int32_t              NetplayLobby_AutoDelay(void) { return 0; }
void                 NetplayLobby_ChatNotice(const char *text) { (void)text; }
int32_t              NetplayLobby_ChatCount(void) { return 0; }
const LobbyChatLine *NetplayLobby_ChatLine(int32_t i) { (void)i; return NULL; }
uint32_t             NetplayLobby_ChatSerial(void) { return 0; }
int32_t            NetplayLobby_ApplyMatch(void) { return 1; }

#endif /* SWOS_NETPLAY */
#endif /* SWOS_SDL_BUILD */
