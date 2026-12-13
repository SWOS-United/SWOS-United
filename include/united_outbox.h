/*
 * united_outbox.h -- online results kept in a file until the site has them (src/united_outbox.c).
 *
 * Each result of a ranked, league or cup match is written down before it is sent and taken out
 * when the site has answered. What is left over -- the site down, the lobby left, the game
 * closed -- is sent from any menu once the player is logged in, this run or a later one.
 */
#ifndef UNITED_OUTBOX_H
#define UNITED_OUTBOX_H

#include "swos_types.h"

/* A ranked match played before the site had its leg: the host makes it, the joiner finds it. */
enum { OUTBOX_LEG = 0, OUTBOX_TO_MAKE = 1, OUTBOX_TO_FIND = 2 };

typedef struct {
    int32_t  kind;                      /* OUTBOX_* */
    uint32_t legId;                     /* 0 unless OUTBOX_LEG */
    uint32_t session;                   /* a ranked match's session, closed once its legs have their results; 0 none */
    int32_t  rankingId;                 /* OUTBOX_TO_MAKE / _FIND: the ranking and the other player */
    char     opponent[40];
    int32_t  mine[3], theirs[3];        /* AccountResult's goals: ninety minutes, extra time, penalties */
} OutboxResult;

/* Written down; the lobby sends it (nothing is sent from here until Outbox_Release). */
void    Outbox_Add(const OutboxResult *r);
/* The site has answered for good: out of the file. legId 0: the lobby's match without a leg,
 * which has got one (Outbox_Add it with that) or will not get any. */
void    Outbox_Remove(uint32_t legId);
/* The lobby has given up on it (legId 0: the match without a leg), or is being left: what is in
 * the file goes from here. */
void    Outbox_Release(uint32_t legId);
void    Outbox_ReleaseAll(void);
/* This player has a result for the leg that the site has not confirmed. */
int32_t Outbox_Has(uint32_t legId);
/* ... or any for the session. */
int32_t Outbox_HasSession(uint32_t session);
/* This player's result for a leg played in this run or still in the file, confirmed or not. */
int32_t Outbox_Played(uint32_t legId, OutboxResult *r);
/* A text inside a JSON string, escaped. */
void    Outbox_JsonEscape(const char *in, char *out, uint32_t cap);
/* The body of the site's report for a result (swos-matches/report), with the session's key. */
void    Outbox_Form(const OutboxResult *r, char *form, uint32_t cap);

#endif /* UNITED_OUTBOX_H */
