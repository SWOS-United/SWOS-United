/*
 * seed_proto.h -- the match's random numbers, from the matchmaking server (issue #28).
 *
 * WHY THE SERVER. Everything random in a match -- each player's form at the kick-off
 * (ApplyTeamTactics: up to 12 % on every skill), and every Rand() after it -- starts from
 * the generators' state. Whoever chooses that state can choose the match: a host that
 * picked it could try seeds until his side's form came out high. So neither player picks
 * it. The server does, and gives it to the two games only when BOTH have asked for it.
 *
 * WHY ONLY THEN. The matchmaker hands a match over at its START, and the two games set
 * the match up in their lobby AFTER that -- teams, tactics, rules. A number known at the
 * matchmaker's START would be known while they are being chosen, and a doctored game could
 * work out the form for every team it might pick. So the number is asked for at the
 * LOBBY's start: the host asks when it sends its START, the joiner when it has that START
 * in hand -- at which point the setup can no longer change (the joiner checks it against
 * the lobby: netplay_lobby.c). The server answers neither until both have asked; then
 * both get the same number, and the same again however often they ask (a lost answer).
 *
 * THE KEYS. At the matchmaker's START the server gives each of the two players a key of
 * their own (MATCH:<32 hex>, Connections.cpp): that key says which match, and which of
 * its two players, is asking. Each player knows only his own, so neither can ask in the
 * other's name -- a host that could would have the number before the joiner had seen
 * his START. A match of the lobby has a number (1, 2, ... -- the START carries the host's,
 * and the joiner takes none it has had before), so a rematch gets a new draw and an old
 * one cannot be had twice.
 *
 * One datagram each way on the server's UDP port, shared with the team check (team_proto.h)
 * and the relay's control packets, told apart by the magic and the exact length. Big-endian.
 *
 *   0   4  "SWSD"
 *   4   1  SEED_PROTOCOL
 *   5   1  type        SEED_ASK, or the answer: SEED_GIVEN / SEED_WAIT / SEED_UNKNOWN
 *   6   2  0
 *   8  16  the asker's key
 *  24   4  the lobby's match number
 *  28   8  the number (SEED_GIVEN; 0 otherwise)
 *  36   1  the month at the server, 1..12 (SEED_GIVEN; for a seasonal pitch, later)
 *  37   3  0
 */
#ifndef SEED_PROTO_H
#define SEED_PROTO_H

#include <stdint.h>
#include <string.h>

#define SEED_MM_HEADER  "MATCH:"    /* the matchmaker's message: this player's key, 32 hex digits */
#define SEED_MAGIC      "SWSD"
#define SEED_PROTOCOL   1
#define SEED_ASK        1
#define SEED_GIVEN      2       /* both have asked: here it is */
#define SEED_WAIT       3       /* the other player has not asked yet: ask again */
#define SEED_UNKNOWN    4       /* no match with that key (a server restarted since): give up */
#define SEED_KEY_BYTES  16
#define SEED_LEN        40

typedef struct {
    uint8_t  type;
    uint8_t  key[SEED_KEY_BYTES];
    uint32_t match;
    uint64_t value;
    uint8_t  month;
} SeedMsg;

static inline int32_t SeedMsg_Write(uint8_t *p, const SeedMsg *m)
{
    int32_t i;
    memset(p, 0, SEED_LEN);
    memcpy(p, SEED_MAGIC, 4);
    p[4] = SEED_PROTOCOL;
    p[5] = m->type;
    memcpy(p + 8, m->key, SEED_KEY_BYTES);
    for (i = 0; i < 4; i++)
        p[24 + i] = (uint8_t)(m->match >> (24 - 8 * i));
    for (i = 0; i < 8; i++)
        p[28 + i] = (uint8_t)(m->value >> (56 - 8 * i));
    p[36] = m->month;
    return SEED_LEN;
}

/* 0 = `p` is a seed packet, now in *m. */
static inline int32_t SeedMsg_Read(const uint8_t *p, int32_t len, SeedMsg *m)
{
    int32_t i;
    if (len != SEED_LEN || memcmp(p, SEED_MAGIC, 4) != 0 || p[4] != SEED_PROTOCOL)
        return 1;
    m->type = p[5];
    memcpy(m->key, p + 8, SEED_KEY_BYTES);
    m->match = 0;
    for (i = 0; i < 4; i++)
        m->match = m->match << 8 | p[24 + i];
    m->value = 0;
    for (i = 0; i < 8; i++)
        m->value = m->value << 8 | p[28 + i];
    m->month = p[36];
    return 0;
}

#endif /* SEED_PROTO_H */
