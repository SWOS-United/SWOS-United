/*
 * live_cast.c -- LIVE CAST: watching a live online match (SWOS 2020's "watch live matches";
 * include/record_proto.h RECORD_WATCH, docs/NETPLAY.md §7 "Watching a match live").
 *
 * The recorder (the matchmaking server run with --record) already has the match as a player's
 * game streams it -- what was DRAWN, frame by frame, with its sounds: the .SRP it keeps. A viewer
 * asks it for that stream and plays it in the replay viewer as it arrives, a few seconds behind
 * the players. Nothing is simulated, so the viewer's build and screen need not be the players':
 * a recording plays the same on any of them (resolution independent, docs/REPLAY_FORMAT_V2.md).
 *
 *   --watch=<host[:port]>           the match recorded the longest
 *   --watch=<host[:port]>,<id>      that match (its hex id, as --watch-list prints it)
 *   --watch-list=<host[:port]>      the live matches, then exits
 *
 * A thread reads the stream; the viewer's frame loop takes what has arrived (LiveCast_Pump).
 * SDL builds with netplay (the sockets); not the web, which has no TCP.
 */
#include "live_cast.h"

#if defined(SWOS_SDL_BUILD) && defined(SWOS_NETPLAY) && !defined(SWOS_WASM_BUILD)

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/time.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <SDL.h>

#include "mm_client.h"
#include "mod_api.h"         /* ModLiveMatch */
#include "record_proto.h"
#include "replay_v2.h"
#include "srp_writer.h"
#include "swos_io.h"

#define LIVE_FILE   "LIVE.SRP"
enum { kFrameHead = 20, kSpriteBytes = 6, kLag = 3,     /* (FRMS; seconds behind the players) */
       kWaiting = 256 * 1024 };                     /* bytes of frames read ahead of the viewer */
static int s_forkLag;                   /* a fork's match: its own seconds behind (0: kLag) */

static char     s_host[256];
static uint16_t s_port;
static uint64_t s_id;
static int32_t  s_armed, s_list;

static SDL_mutex  *s_lock;
static SDL_Thread *s_thread;
static int        s_sock = -1;
static volatile int32_t s_done;         /* the stream ended (or failed) */

/* What has arrived (under s_lock). */
static uint8_t       *s_meta;
static uint32_t       s_metaLen;
static uint16_t       s_tick, s_quirks;
static uint8_t       *s_frms;
static uint32_t       s_frmsLen, s_frmsCap;
static uint32_t      *s_offsets;
static uint32_t       s_frames, s_offsetsCap;
static SrpAudioEvent *s_audio;
static uint32_t       s_audioCount, s_audioCap;
static SrpChapter    *s_chap;
static uint32_t       s_chapCount, s_chapCap;
static uint16_t       s_score[2];
static int32_t        s_haveScore, s_outcome = -1;

/* ---- A FORK'S OWN LIVE MATCHES ----
 * A fork with live matches of its own (SWOS United: SWOS 2020's, on its livestream server) keeps
 * them in src/live_cast_fork.inc, which OpenSWOS does not have; it is included at the END of this
 * file, so it fills this file's buffers (s_meta, s_frms ...) as the reader does, and its
 * live_cast_fork() returns these hooks. With none, or no file, LIVE CAST is the recorder's alone. */
typedef struct {
    int32_t (*list)(ModLiveMatch *out, int32_t cap);    /* its matches (out NULL: how many); -1 none reached */
    int32_t (*owns)(uint64_t id);                       /* an id of its list */
    /* what its last list had for a match of the recorder's (m->id) that the recorder does not say --
     * the clock, the score, what it is played for: 1, 0 not there */
    int32_t (*tell)(ModLiveMatch *m);
    int32_t (*start)(uint64_t id);                      /* connected, its reader filling the buffers: 0 */
    void    (*stop)(void);                              /* its connection ended, its reader joined */
    int32_t lag;                                        /* seconds behind its live edge (0: kLag) */
} LiveCastFork;
static const LiveCastFork *live_cast_fork(void);

/* What the viewer has been given. */
static uint32_t s_given, s_givenAudio;
static int32_t  s_seeked, s_ended, s_viewing;
static uint32_t s_lastPump;             /* when LiveCast_Pump last ran (SDL_GetTicks) */
static int32_t  s_wasPaused;            /* the viewer was paused at the last pump */
static int32_t  s_buffering;            /* the viewer waits for the stream to be its lag ahead again */
static int32_t  s_behind;               /* the match's past is still coming in (LiveCast_Pump) */
static uint32_t s_rateAt, s_rateFrom;   /* when the arrivals were last looked at, and s_given then */
static int32_t  s_rateSlow;             /* looks in a row at which they came no faster than played */

int32_t LiveCast_Request(const char *spec, int32_t list)
{
    const char *comma, *colon;
    size_t n;
    if (!spec || !spec[0])
        return 1;
    comma = strchr(spec, ',');
    n = comma ? (size_t)(comma - spec) : strlen(spec);
    if (n >= sizeof s_host)
        return 1;
    memcpy(s_host, spec, n);
    s_host[n] = 0;
    colon = strrchr(s_host, ':');
    s_port = MmClient_DefaultPort();
    if (colon) {
        s_port = (uint16_t)atoi(colon + 1);
        s_host[colon - s_host] = 0;
    }
    s_id = comma ? strtoull(comma + 1, NULL, 16) : 0;
    s_armed = 1;
    s_list = list;
    return 0;
}

int32_t LiveCast_Armed(void) { return s_armed; }

/* A connection to s_host:s_port within ~2 s (a menu waits on it), blocking after. */
static int open_socket(void)
{
    struct addrinfo hints, *res = NULL;
    char port[8];
    int s;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(port, sizeof port, "%u", (unsigned)s_port);
    if (getaddrinfo(s_host, port, &hints, &res) != 0 || !res) {
        fprintf(stderr, "[live] %s: cannot resolve it\n", s_host);
        return -1;
    }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s >= 0) {
        const int fl = fcntl(s, F_GETFL, 0);
        struct pollfd pf;
        int err = 0;
        socklen_t el = sizeof err;
        fcntl(s, F_SETFL, fl | O_NONBLOCK);
        if (connect(s, res->ai_addr, res->ai_addrlen) != 0 && errno != EINPROGRESS)
            err = errno;
        pf.fd = s;
        pf.events = POLLOUT;
        if (!err && (poll(&pf, 1, 2000) != 1 || getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) != 0))
            err = ETIMEDOUT;
        fcntl(s, F_SETFL, fl);
        if (err) {
            fprintf(stderr, "[live] %s:%u: %s\n", s_host, (unsigned)s_port, strerror(err));
            close(s);
            s = -1;
        } else {
            struct timeval tv = { 3, 0 };   /* (a list's answer; a watch's reader is unbounded) */
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        }
    }
    freeaddrinfo(res);
    return s;
}

static int send_all(int s, const uint8_t *p, size_t n)
{
    while (n) {
        const ssize_t k = send(s, p, n, MSG_NOSIGNAL);
        if (k <= 0)
            return -1;
        p += k;
        n -= (size_t)k;
    }
    return 0;
}

/* (a list with `flags`: RECORD_WATCH_ANNOUNCED) */
static int ask_list(int s, uint8_t flags)
{
    uint8_t m[RECORD_HEADER_LEN + 6];
    memcpy(m + RECORD_HEADER_LEN, RECORD_VIEWER_MAGIC, 4);
    m[RECORD_HEADER_LEN + 4] = RECORD_PROTOCOL;
    m[RECORD_HEADER_LEN + 5] = flags;
    Record_PutHeader(m, RECORD_WATCH_LIST, flags ? 6 : 5);
    return send_all(s, m, RECORD_HEADER_LEN + (flags ? 6 : 5));
}

static int ask(int s, uint8_t type, uint64_t id)
{
    uint8_t m[RECORD_HEADER_LEN + 13];
    memcpy(m + RECORD_HEADER_LEN, RECORD_VIEWER_MAGIC, 4);
    m[RECORD_HEADER_LEN + 4] = RECORD_PROTOCOL;
    Record_Put64(m + RECORD_HEADER_LEN + 5, id);
    Record_PutHeader(m, type, type == RECORD_WATCH ? 13 : 5);
    return send_all(s, m, RECORD_HEADER_LEN + (type == RECORD_WATCH ? 13 : 5));
}

/* One message: 0 read, -1 the stream is over. `buf` grows as needed. */
/* recv, waited for a quarter of a second at a time so stop() ends the reader by s_stopReader: a
 * shutdown() from another thread does not wake a recv() everywhere (the original Xbox's stack left
 * the reader in it, and the viewer's way out waiting for the reader for ever). */
static volatile int32_t s_stopReader;
static ssize_t live_recv(int s, uint8_t *to, size_t n)
{
    for (;;) {
        struct pollfd pf = { .fd = s, .events = POLLIN };
        const int r = poll(&pf, 1, 250);
        if (s_stopReader)
            return -1;
        if (r > 0)
            break;
        if (r < 0 && errno != EINTR)
            return -1;
    }
    return recv(s, to, n, 0);
}

static int read_message(int s, uint8_t *type, uint8_t **buf, uint32_t *cap, uint32_t *len)
{
    uint8_t h[RECORD_HEADER_LEN];
    uint32_t got = 0;
    while (got < RECORD_HEADER_LEN) {
        const ssize_t k = live_recv(s, h + got, RECORD_HEADER_LEN - got);
        if (k <= 0)
            return -1;
        got += (uint32_t)k;
    }
    *type = h[0];
    *len = ((uint32_t)h[1] << 16) | ((uint32_t)h[2] << 8) | h[3];
    if (*len > RECORD_MAX_PAYLOAD)
        return -1;
    if (*len + 1 > *cap) {
        uint8_t *nb = (uint8_t *)realloc(*buf, *len + 1);
        if (!nb)
            return -1;
        *buf = nb;
        *cap = *len + 1;
    }
    for (got = 0; got < *len;) {
        const ssize_t k = live_recv(s, *buf + got, *len - got);
        if (k <= 0)
            return -1;
        got += (uint32_t)k;
    }
    return 0;
}

static int grow(void **p, uint32_t *cap, uint32_t need, size_t item)
{
    if (need <= *cap)
        return 0;
    uint32_t n = *cap ? *cap : 1024;
    while (n < need)
        n *= 2;
    void *np = realloc(*p, (size_t)n * item);
    if (!np)
        return -1;
    *p = np;
    *cap = n;
    return 0;
}

/* RECORD_REPLAY_FRAMES as the recorder sends a viewer one (record_proto.h). */
static int take_frames(const uint8_t *p, uint32_t len)
{
    uint32_t first, count, at = 6, k;
    if (len < 6)
        return -1;
    first = Record_Get32(p);
    count = Record_Get16(p + 4);
    if (first != s_frames)
        return -1;                          /* (in order, each once) */
    for (k = 0; k < count; k++) {
        uint32_t n;
        if (at + kFrameHead > len)
            return -1;
        n = kFrameHead + kSpriteBytes * Record_Get16(p + at);
        if (at + n > len || grow((void **)&s_frms, &s_frmsCap, s_frmsLen + n, 1) ||
            grow((void **)&s_offsets, &s_offsetsCap, s_frames + 1, sizeof *s_offsets))
            return -1;
        s_offsets[s_frames++] = s_frmsLen;
        memcpy(s_frms + s_frmsLen, p + at, n);
        s_frmsLen += n;
        at += n;
    }
    if (at + 2 > len)
        return -1;
    count = Record_Get16(p + at);
    at += 2;
    if (at + count * 8 + 2 > len || grow((void **)&s_audio, &s_audioCap, s_audioCount + count, sizeof *s_audio))
        return -1;
    for (k = 0; k < count; k++, at += 8) {
        SrpAudioEvent *e = &s_audio[s_audioCount++];
        e->frame = Record_Get32(p + at);
        e->kind = p[at + 4];
        e->channel = p[at + 5];
        e->id = (uint16_t)Record_Get16(p + at + 6);
    }
    count = Record_Get16(p + at);
    at += 2;
    if (at + count * 8 > len || grow((void **)&s_chap, &s_chapCap, s_chapCount + count, sizeof *s_chap))
        return -1;
    for (k = 0; k < count; k++, at += 8) {
        SrpChapter *c = &s_chap[s_chapCount++];
        c->frame = Record_Get32(p + at);
        c->kind = p[at + 4];
        c->team = p[at + 5];
        c->value = (uint16_t)Record_Get16(p + at + 6);
    }
    return 0;
}

static int SDLCALL reader(void *unused)
{
    uint8_t *buf = NULL, type;
    uint32_t cap = 0, len;
    (void)unused;
    while (read_message(s_sock, &type, &buf, &cap, &len) == 0) {
        SDL_LockMutex(s_lock);
        /* A match joined late comes with all of it so far, faster than the viewer takes it (its
         * stadium loads first): no more than this waits for it, the rest at the recorder. */
        while (type == RECORD_REPLAY_FRAMES && s_frmsLen > kWaiting && !s_stopReader) {
            SDL_UnlockMutex(s_lock);
            SDL_Delay(5);
            SDL_LockMutex(s_lock);
        }
        if (type == RECORD_REPLAY_META && len >= 4 && !s_meta) {
            s_tick = (uint16_t)Record_Get16(buf);
            s_quirks = (uint16_t)Record_Get16(buf + 2);
            s_meta = (uint8_t *)malloc(len - 4 + 1);
            if (s_meta) {
                memcpy(s_meta, buf + 4, len - 4);
                s_metaLen = len - 4;
            }
        } else if (type == RECORD_REPLAY_FRAMES) {
            if (take_frames(buf, len) != 0) {
                SDL_UnlockMutex(s_lock);
                fprintf(stderr, "[live] a malformed stream: stopped\n");
                break;
            }
        } else if (type == RECORD_REPLAY_SCORE && len >= 4) {
            s_score[0] = (uint16_t)Record_Get16(buf);
            s_score[1] = (uint16_t)Record_Get16(buf + 2);
            s_haveScore = 1;
        } else if (type == RECORD_END && len >= 1) {
            s_outcome = buf[0];
            SDL_UnlockMutex(s_lock);
            break;
        }
        SDL_UnlockMutex(s_lock);
    }
    free(buf);
    s_done = 1;
    return 0;
}

/* What the viewer has been given is its own copy: this one's bytes go (the frames keep their
 * numbers; s_offsets counts from the first not given). Under s_lock, with s_given == s_frames. */
static void let_go(void)
{
    s_frmsLen = 0;
}

/* Who plays the matches last listed: the stream does not say, and the score clock names them
 * (ReplayV2_PlayerName, from the snapshot's PLYR). */
static struct { uint64_t id; char players[2][24]; } s_known[64];

static void know(const ModLiveMatch *m, int32_t n)
{
    memset(s_known, 0, sizeof s_known);
    for (int32_t k = 0; k < n && k < (int32_t)(sizeof s_known / sizeof s_known[0]); k++) {
        s_known[k].id = m[k].id;
        memcpy(s_known[k].players, m[k].players, sizeof s_known[k].players);
    }
}

/* The recording as it stands, written where the viewer reads it. */
static int write_snapshot(void)
{
    SrpContent c;
    uint32_t n = 0;
    uint8_t *file;
    char path[1280];
    FILE *f;
    memset(&c, 0, sizeof c);
    c.meta = s_meta;
    c.metaLen = s_metaLen;
    c.frms = s_frms;
    c.frmsLen = s_frmsLen;
    c.offsets = s_offsets;
    c.frameCount = s_frames;
    c.audio = s_audio;
    c.audioCount = s_audioCount;
    c.chapters = s_chap;
    c.chapterCount = s_chapCount;
    c.tickRate = s_tick;
    c.quirks = s_quirks;
    for (uint32_t k = 0; s_id && k < sizeof s_known / sizeof s_known[0]; k++)
        if (s_known[k].id == s_id && s_known[k].players[0][0] && s_known[k].players[1][0]) {
            c.players[0] = s_known[k].players[0];
            c.players[1] = s_known[k].players[1];
        }
    file = Srp_Build(&c, &n);
    if (!file)
        return -1;
    snprintf(path, sizeof path, "%s/%s", swos_save_dir(), LIVE_FILE);
    f = fopen(path, "wb");
    if (!f || fwrite(file, 1, n, f) != n) {
        if (f)
            fclose(f);
        free(file);
        return -1;
    }
    fclose(f);
    free(file);
    s_given = s_frames;
    s_givenAudio = s_audioCount;
    let_go();
    return 0;
}

/* The live matches, as data: the count, or -1 when the recorder cannot be reached. `soon`: the ones
 * before their kick-off too. */
static int32_t list_data(ModLiveMatch *out, int32_t cap, int32_t soon)
{
    uint8_t *buf = NULL, type;
    uint32_t bcap = 0, len, at, k, count;
    const int sock = open_socket();
    if (sock < 0)
        return -1;
    {
        struct timeval tv = { 2, 0 };
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    }
    if (ask_list(sock, soon ? RECORD_WATCH_ANNOUNCED : 0) != 0 || read_message(sock, &type, &buf, &bcap, &len) != 0 ||
        type != RECORD_WATCH_MATCHES || len < 2) {
        close(sock);
        free(buf);
        return -1;
    }
    close(sock);
    count = Record_Get16(buf);
    for (k = 0, at = 2; k < count && at + 12 <= len; k++) {
        ModLiveMatch m;
        char *str[4];
        memset(&m, 0, sizeof m);
        m.minute = -1;
        m.id = Record_Get64(buf + at);
        m.frames = Record_Get32(buf + at + 8);
        m.soon = soon && !m.frames;
        at += 12;
        str[0] = m.players[0]; str[1] = m.players[1]; str[2] = m.teams[0]; str[3] = m.teams[1];
        for (int i = 0; i < 4; i++) {
            const uint32_t sl = at < len ? buf[at++] : 0;
            const uint32_t take = sl < 23 ? sl : 23;
            if (at + take <= len)
                memcpy(str[i], buf + at, take);
            at += sl;
        }
        if (out && (int32_t)k < cap)
            out[k] = m;
    }
    free(buf);
    return (int32_t)(count < (uint32_t)cap || !out ? count : (uint32_t)cap);
}

static int run_list(void)
{
    ModLiveMatch m[64];
    const int32_t n = list_data(m, 64, 0);
    if (n < 0) {
        fprintf(stdout, "LIVE: no answer from %s:%u\n", s_host, (unsigned)s_port);
        return 1;
    }
    fprintf(stdout, "LIVE: %d match(es) on %s:%u\n", (int)n, s_host, (unsigned)s_port);
    for (int32_t k = 0; k < n; k++)
        fprintf(stdout, "  %016llx  %s v %s  (%s v %s)  %u frames\n", (unsigned long long)m[k].id, m[k].players[0],
                m[k].players[1], m[k].teams[0], m[k].teams[1], (unsigned)m[k].frames);
    return 0;
}

static int32_t s_waiting;               /* match `s_id` is asked for, its reader on (ModApi_LiveWaitBegin) */

/* Connects and asks for match `s_id`: 0, its reader is filling the buffers. */
static int32_t begin(void)
{
    s_done = 0;
    s_outcome = -1;
    if (!s_lock)
        s_lock = SDL_CreateMutex();
    if (!s_lock)
        return 1;
    s_forkLag = 0;
    if (live_cast_fork() && live_cast_fork()->owns(s_id)) {    /* (one of the fork's matches) */
        s_forkLag = live_cast_fork()->lag;
        if (live_cast_fork()->start(s_id) != 0)
            return 1;
    } else {
        s_sock = open_socket();
        if (s_sock < 0 || ask(s_sock, RECORD_WATCH, s_id) != 0)
            return 1;
        s_thread = SDL_CreateThread(reader, "live-cast", NULL);
        if (!s_thread)
            return 1;
    }
    return 0;
}

/* Asks for match `s_id` (one waited for is already), waits for its look and first frames, then
 * writes them as the .SRP the viewer opens. 0 = ready to view. */
static int32_t start(void)
{
    if (!s_waiting && begin() != 0)
        return 1;
    s_waiting = 0;
    /* A recorder's match comes with all of it so far (its 50 frames at once); a fork's stream from
     * its live edge, a frame at a time: a few will do, and the viewer is never kept waiting long. */
    const uint32_t need = s_forkLag ? 5 : 50, patience = s_forkLag ? 5000 : 15000, began = SDL_GetTicks();
    for (uint32_t waited = 0; waited < patience; waited += 10) {
        SDL_LockMutex(s_lock);
        const int ready = s_meta && s_frames >= need;
        SDL_UnlockMutex(s_lock);
        if (ready || s_done)
            break;
        SDL_Delay(10);
    }
    fprintf(stderr, "[live] %u frames after %u ms\n", (unsigned)s_frames, (unsigned)(SDL_GetTicks() - began));
    SDL_LockMutex(s_lock);
    const int ok = s_meta && s_frames > 0 && write_snapshot() == 0;
    SDL_UnlockMutex(s_lock);
    if (!ok) {
        fprintf(stderr, "[live] %s:%u: %s\n", s_host, (unsigned)s_port,
                s_outcome == 2 ? "no such match live" : "no match to watch");
        return 1;
    }
    s_seeked = 0;
    s_lastPump = 0;
    s_wasPaused = 0;
    s_buffering = 1;                    /* (from the start: not the first few frames, then a wait) */
    s_behind = !s_forkLag;              /* (a fork's stream starts at its live edge) */
    s_rateAt = 0;
    s_rateSlow = 0;
    s_ended = 0;
    s_viewing = 1;
    fprintf(stderr, "[live] watching %s:%u from frame %u\n", s_host, (unsigned)s_port, (unsigned)s_given);
    return 0;
}

/* The connection closed, the reader joined, every buffer freed: ready for the next match. */
static void stop(void)
{
    s_stopReader = 1;
    if (s_sock >= 0) {
        shutdown(s_sock, SHUT_RDWR);
        close(s_sock);
        s_sock = -1;
    }
    if (s_thread) {
        SDL_WaitThread(s_thread, NULL);
        s_thread = NULL;
    }
    s_stopReader = 0;
    if (live_cast_fork())
        live_cast_fork()->stop();       /* (its own, if it was one of its matches) */
    free(s_meta); free(s_frms); free(s_offsets); free(s_audio); free(s_chap);
    s_meta = s_frms = NULL;
    s_offsets = NULL;
    s_audio = NULL;
    s_chap = NULL;
    s_metaLen = s_frmsLen = s_frmsCap = s_frames = s_offsetsCap = 0;
    s_audioCount = s_audioCap = s_chapCount = s_chapCap = 0;
    s_given = s_givenAudio = 0;
    s_haveScore = 0;
    s_viewing = 0;
}

int32_t LiveCast_Run(char *viewPath, uint32_t cap)
{
    if (s_list) {
        const int r = run_list();
        fflush(stdout);
        exit(r);
    }
    if (start() != 0) {
        fprintf(stdout, "LIVE: %s\n", s_outcome == 2 ? "no such match live" : "nothing to watch");
        fflush(stdout);
        return 1;
    }
    snprintf(viewPath, cap, "%s", LIVE_FILE);
    return 0;
}

/* Each frame the viewer draws: the frames that arrived since, kLag seconds behind the latest;
 * and when the match is over and its last frame has been shown, the viewer is left. */
void LiveCast_Pump(void)
{
    if (!s_lock || !s_viewing)
        return;
    SDL_LockMutex(s_lock);
    if (s_frames > s_given) {
        uint32_t a1 = s_givenAudio;
        while (a1 < s_audioCount && s_audio[a1].frame < s_frames)
            a1++;
        const uint32_t from = s_offsets[s_given];
        if (ReplayV2_LiveAppend(s_frms + from, s_frmsLen - from, s_frames - s_given, s_audio + s_givenAudio,
                                a1 - s_givenAudio) == 0) {
            s_given = s_frames;
            s_givenAudio = a1;
            let_go();
        }
    }
    const int over = s_done && s_given == s_frames;
    SDL_UnlockMutex(s_lock);
    /* A match joined late comes with its past first, as fast as the network brings it. The picture
     * stands until that is in, and goes to the live edge once: a jump at every piece set the camera
     * and the pitch up again for each, a slide show for as long as it lasted (the original Xbox:
     * 14 s for 7 minutes of match), and one jump at the first piece left the viewer that far behind.
     * In = twice in a row no faster than twice the match's speed. */
    {
        const uint32_t now = SDL_GetTicks(), tick = s_tick ? s_tick : 50;
        if (!s_rateAt) {
            s_rateAt = now ? now : 1;
            s_rateFrom = s_given;
        }
        const uint32_t ms = now - s_rateAt;
        if (ms >= 400) {
            const uint32_t got = s_given - s_rateFrom;
            const int fast = (uint64_t)got * 1000u > (uint64_t)ms * tick * 2u;
            if (!fast)
                s_rateSlow++;
            else
                s_rateSlow = 0;
            if (!s_behind && fast && got > tick * (uint32_t)(s_forkLag ? s_forkLag : kLag))
                s_behind = 1;
            s_rateAt = now ? now : 1;
            s_rateFrom = s_given;
        }
        if (s_behind && (over || s_rateSlow >= 2)) {
            s_behind = 0;
            if (!ReplayV2_PlayerPaused())       /* (out of a pause it goes to the edge anyway) */
                s_seeked = 0;
            fprintf(stderr, "[live] at the live edge: frame %u\n", (unsigned)s_given);
        }
    }
    if (!s_seeked && !s_behind) {           /* (a match joined late: to near its live edge) */
        /* (a fork's stream that starts at the live edge: as soon as it is past its own lag) */
        const int32_t back = (int32_t)(s_tick ? s_tick : 50) * (s_forkLag ? s_forkLag : kLag);
        s_seeked = 1;
        if ((int32_t)s_given > (s_forkLag ? back : back * 2))
            ReplayV2_PlayerSeek((int32_t)s_given - back);
    }
    {   /* The game held while the match went on -- a window dragged on Windows (its move loop
         * stops the main loop), a slow load -- and the viewer would carry on from where it was
         * held, ever further behind: the time it lost skipped, up to the lag it keeps. A pause
         * of the viewer's own is not this (it does not pump-stall), nor is it undone. */
        const uint32_t now = SDL_GetTicks();
        const uint32_t lost = s_lastPump ? now - s_lastPump : 0;
        s_lastPump = now;
        extern uint16_t _paused;
        const int32_t paused = _paused != 0 || ReplayV2_PlayerPaused();
        const int32_t resumed = s_wasPaused && !paused;
        s_wasPaused = paused;
        if (resumed && !s_behind) {     /* (out of a pause: live again, not where it was paused) */
            const int32_t edge = (int32_t)s_given - (int32_t)(s_tick ? s_tick : 50) * (s_forkLag ? s_forkLag : kLag);
            if (edge > ReplayV2_PlayerFrame())
                ReplayV2_PlayerSeek(edge);
        } else if (lost > 250 && !paused && !s_buffering && !s_behind) {
            const int32_t tick = (int32_t)(s_tick ? s_tick : 50);
            const int32_t edge = (int32_t)s_given - tick * (s_forkLag ? s_forkLag : kLag);
            const int32_t at = ReplayV2_PlayerFrame();
            int32_t to = at + (int32_t)((uint64_t)lost * (uint32_t)tick / 1000u);
            if (to > edge)
                to = edge;
            if (to > at) {
                ReplayV2_PlayerSeek(to);
                /* (the jump's own frame is not time lost: the viewer sets the camera and the
                 *  pitch up again for it, which on a slow machine takes longer than the 250 ms
                 *  -- the original Xbox jumped again at every frame, a few pictures a second
                 *  for as long as the stream's edge was ahead) */
                s_lastPump = 0;
            }
        }
    }
    {   /* The viewer at the stream's edge with the match still on: it showed each frame as it
         * came, in the bursts the network brings them -- a slide show until the stalls had put
         * it far enough behind (the original Xbox, at a match's start: Redhair, 2026-12-07). It
         * waits once instead, the frame standing, until the stream is its lag ahead again. */
        const int32_t want = (int32_t)(s_tick ? s_tick : 50) * (s_forkLag ? s_forkLag : kLag);
        const int32_t ahead = (int32_t)s_given - ReplayV2_PlayerFrame();
        if (s_buffering) {
            if (over || ahead >= want)
                s_buffering = 0;
        } else if (!over && ahead <= 1) {
            s_buffering = 1;
        }
        ReplayV2_PlayerHold(over ? 0 : s_behind ? 2 : s_buffering ? 1 : 0);
    }
    if (over && !s_ended && ReplayV2_PlayerFrame() >= (int32_t)s_given - 1) {
        extern volatile uint16_t _playHighlightFlag;
        s_ended = 1;
        ReplayV2_PlayerMode(0);             /* (the recording then ends as any does: its loop returns) */
        _playHighlightFlag = 0;             /* (... and the viewer, as on ESC) */
    }
}

/* ---- the mods' calls (include/mod_api.h, "LIVE CAST") ---- */

static void use_default_server(void)
{
    snprintf(s_host, sizeof s_host, "%s", MmClient_DefaultHost());
    s_port = MmClient_DefaultPort();
}

static int32_t live_list(ModLiveMatch *out, int32_t cap, int32_t soon)
{
    int32_t n;
    if (s_viewing)
        return -1;
    use_default_server();
    n = list_data(out, cap, soon);
    if (live_cast_fork()) {             /* (the fork's matches after the recorder's) */
        const int32_t have = n > 0 ? n : 0;
        const int32_t more = live_cast_fork()->list(out ? out + have : NULL, out ? cap - have : 0);
        if (more >= 0)
            n = have + more;
        /* The recorder names its matches, no more; the fork's server follows the same matches
         * and knows each one's clock and score, and what it is played for (by the recorder's id). */
        for (int32_t k = 0; out && k < have && k < cap; k++)
            live_cast_fork()->tell(&out[k]);
    }
    if (out && n >= 0)
        know(out, n < cap ? n : cap);
    return n;
}

int32_t ModApi_LiveList(ModLiveMatch *out, int32_t cap) { return live_list(out, cap, 0); }

int32_t ModApi_LiveListAll(ModLiveMatch *out, int32_t cap)
{
    const int32_t n = live_list(out, cap, 1);
    int32_t played = 0;
    for (int32_t k = 0; out && k < n && k < cap; k++)
        if (!out[k].soon) {             /* (those being played first, each in its order) */
            const ModLiveMatch m = out[k];
            memmove(&out[played + 1], &out[played], (size_t)(k - played) * sizeof m);
            out[played++] = m;
        }
    return n;
}

/* ModApi_LiveAny: the last answer, asked again in the background at most every 20 s. */
static SDL_atomic_t s_anyAnswer = { -1 };
static SDL_atomic_t s_anyBusy;
static uint32_t     s_anyAsked;

static int SDLCALL any_thread(void *unused)
{
    (void)unused;
    SDL_AtomicSet(&s_anyAnswer, ModApi_LiveList(NULL, 0) > 0 ? 1 : SDL_AtomicGet(&s_anyAnswer) == -2 ? -1 : 0);
    SDL_AtomicSet(&s_anyBusy, 0);
    return 0;
}

int32_t ModApi_LiveAny(void)
{
    const uint32_t now = SDL_GetTicks();
    if (!s_viewing && (!s_anyAsked || now - s_anyAsked >= 20000) && SDL_AtomicCAS(&s_anyBusy, 0, 1)) {
        SDL_Thread *t;
        s_anyAsked = now ? now : 1;
        t = SDL_CreateThread(any_thread, "live-any", NULL);
        if (t)
            SDL_DetachThread(t);
        else
            SDL_AtomicSet(&s_anyBusy, 0);
    }
    return SDL_AtomicGet(&s_anyAnswer);
}

static uint32_t s_lobbyAsked;           /* when the lobby was last asked for its teams (ModApi_LiveWaitTeams) */

int32_t ModApi_LiveWaitBegin(uint64_t id)
{
    if (s_viewing || s_waiting)
        return -1;
    use_default_server();
    s_id = id;
    if (begin() != 0) {
        stop();
        return -1;
    }
    s_waiting = 1;
    s_lobbyAsked = SDL_GetTicks();          /* (the list just shown is new enough) */
    return 0;
}

int32_t ModApi_LiveWaitPoll(void)
{
    int32_t on;
    if (!s_waiting)
        return -2;
    SDL_LockMutex(s_lock);
    on = s_meta && s_frames > 0 ? 1 : !s_done ? 0 : s_outcome == 2 ? -1 : -2;
    SDL_UnlockMutex(s_lock);
    return on;
}

/* (one asking at a time; its answer lies in s_lobby until it is taken) */
static SDL_atomic_t s_lobbyBusy;
static SDL_SpinLock s_lobbyLock;
static ModLiveMatch s_lobby;
static int32_t      s_lobbyNew;

static int SDLCALL lobby_thread(void *unused)
{
    static ModLiveMatch m[64];
    const uint64_t id = s_lobby.id;
    const int32_t n = list_data(m, 64, 1);
    (void)unused;
    for (int32_t k = 0; k < n; k++)
        if (m[k].id == id) {
            SDL_AtomicLock(&s_lobbyLock);
            s_lobby = m[k];
            s_lobbyNew = 1;
            SDL_AtomicUnlock(&s_lobbyLock);
        }
    SDL_AtomicSet(&s_lobbyBusy, 0);
    return 0;
}

int32_t ModApi_LiveWaitTeams(ModLiveMatch *m)
{
    const uint32_t now = SDL_GetTicks();
    int32_t took = 0;
    SDL_AtomicLock(&s_lobbyLock);
    if (s_lobbyNew && s_lobby.id == m->id) {
        memcpy(m->teams, s_lobby.teams, sizeof m->teams);
        took = 1;
    }
    s_lobbyNew = 0;
    SDL_AtomicUnlock(&s_lobbyLock);
    if (s_waiting && now - s_lobbyAsked >= 10000 && SDL_AtomicCAS(&s_lobbyBusy, 0, 1)) {
        SDL_Thread *t;
        s_lobbyAsked = now;
        s_lobby.id = m->id;
        t = SDL_CreateThread(lobby_thread, "live-lobby", NULL);
        if (t)
            SDL_DetachThread(t);
        else
            SDL_AtomicSet(&s_lobbyBusy, 0);
    }
    return took;
}

void ModApi_LiveWaitEnd(void)
{
    if (s_waiting)
        stop();
    s_waiting = 0;
}

int32_t ModApi_LiveWatch(uint64_t id)
{
    extern void ShowHighlights(void);
    extern void ReplayV2_Unload(void);
    extern int32_t ReplayV2_Load(const uint8_t *name);
    int32_t rc;
    if (s_viewing)
        return -1;
    if (s_waiting && s_id != id)
        ModApi_LiveWaitEnd();
    use_default_server();
    s_id = id;
    if (start() != 0) {
        stop();
        return -1;
    }
    ReplayV2_Unload();
    if (ReplayV2_Load((const uint8_t *)LIVE_FILE) != 0) {
        stop();
        return -1;
    }
    ReplayV2_PlayerMode(1);
    ShowHighlights();                       /* (the stadium, the viewer, back to the menu) */
    ReplayV2_PlayerMode(0);
    rc = s_ended ? 0 : 1;                   /* the match's end, or the viewer's ESC */
    ReplayV2_Unload();
    stop();
    return rc;
}

#if defined(__has_include)
#if __has_include("live_cast_fork.inc")
#define LIVE_CAST_FORK 1
#include "live_cast_fork.inc"           /* defines live_cast_fork() */
#endif
#endif
#ifndef LIVE_CAST_FORK
static const LiveCastFork *live_cast_fork(void) { return NULL; }
#endif

#else

int32_t LiveCast_Request(const char *spec, int32_t list) { (void)spec; (void)list; return 1; }
int32_t LiveCast_Armed(void) { return 0; }
int32_t LiveCast_Run(char *viewPath, uint32_t cap) { (void)viewPath; (void)cap; return 1; }
void    LiveCast_Pump(void) {}
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
int32_t ModApi_LiveList(ModLiveMatch *out, int32_t cap) { (void)out; (void)cap; return -1; }
int32_t ModApi_LiveListAll(ModLiveMatch *out, int32_t cap) { (void)out; (void)cap; return -1; }
int32_t ModApi_LiveWatch(uint64_t id) { (void)id; return -1; }
int32_t ModApi_LiveWaitBegin(uint64_t id) { (void)id; return -1; }
int32_t ModApi_LiveWaitPoll(void) { return -2; }
void    ModApi_LiveWaitEnd(void) {}
int32_t ModApi_LiveWaitTeams(ModLiveMatch *m) { (void)m; return 0; }
#if defined(__EMSCRIPTEN__) && defined(SWOS_HTTPS)
/* The web build: no recorder (no TCP) and no thread, so the TV asks swos.eu's live list -- every
 * live match there, SWOS United's (its recorder's, through swos.eu) and SWOS 2020's -- with the
 * browser's own fetch, which runs beside the game: each frame only looks whether the answer has
 * come (Https_TakeAsync). LIVE CAST opens the match it picks on swos.eu (LiveCast_WebLink,
 * mod_menus2020.c). */
#include <stdio.h>
#include <string.h>
#include <SDL.h>
#include "https_client.h"
#include "mjson.h"
#define LIVE_WEB_LIST_URL "https://swos.eu:2020/api/live"
#define LIVE_WEB_WATCH    "https://swos.eu/rpl/"

static char s_webStream[64];            /* the match the TV opens; "" none */

/* What swos.eu's own front page picks for its TV: of the matches not ended (matchState 2), the
 * one most watched -- of equals, the later in the list (the newer). Returns how many are live. */
static int32_t web_pick(const char *js, int len)
{
    int32_t n = 0;
    double best = -1;
    s_webStream[0] = 0;
    for (int i = 0; i < 64; i++) {
        char path[16], id[sizeof s_webStream];
        const char *p;
        int plen, ok = 1;
        double state = 1, viewers = 0;
        snprintf(path, sizeof path, "$[%d]", i);
        if (mjson_find(js, len, path, &p, &plen) != MJSON_TOK_OBJECT)
            break;
        if (mjson_get_string(p, plen, "$.streamId", id, sizeof id) <= 0)
            continue;
        mjson_get_number(p, plen, "$.matchState", &state);
        if ((int)state == 2)
            continue;
        n++;
        for (const char *c = id; *c; c++)    /* (an address's part: its letters only) */
            if (!((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') ||
                  *c == '-' || *c == '_'))
                ok = 0;
        mjson_get_number(p, plen, "$.viewers", &viewers);
        if (ok && viewers >= best) {
            best = viewers;
            strcpy(s_webStream, id);
        }
    }
    return n;
}

int32_t ModApi_LiveAny(void)
{
    static int32_t  answer = -1;
    static uint32_t ticket, asked;
    const uint32_t now = SDL_GetTicks();
    if (ticket) {
        HttpsReply r;
        if (Https_TakeAsync(ticket, &r)) {
            ticket = 0;
            if (r.status == 200 && r.body)
                answer = web_pick(r.body, (int)r.length) > 0;
            Https_Free(&r);
        }
    } else if (!asked || now - asked >= 20000) {
        asked = now ? now : 1;
        Https_StartAsync(LIVE_WEB_LIST_URL, NULL, &ticket);
    }
    return answer;
}

const char *LiveCast_WebLink(void)
{
    static char url[sizeof LIVE_WEB_WATCH + 3 + sizeof s_webStream];
    if (!s_webStream[0])
        return LIVE_WEB_WATCH;              /* (no match live: swos.eu's list) */
    snprintf(url, sizeof url, "%s?s=%s", LIVE_WEB_WATCH, s_webStream);
    return url;
}
#else
int32_t ModApi_LiveAny(void) { return -1; }
#endif
#endif

#endif
