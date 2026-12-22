/*
 * united_store.h -- the site's answers, kept for a while and shared (src/united_store.c).
 *
 * MATCH MAKING's marks, LEAGUE / CUP, the lobby, a player's information and the league screens
 * each asked the site for themselves, often the same thing seconds apart. An answer asked for
 * through here is kept under its address and body, and whoever asks the same again within
 * `maxAgeMs` gets that one. Only what the site answered well is kept (200, "status":"ok").
 *
 * What this player's own matches change -- a result taken, a match made or closed -- makes all
 * of it old: UnitedStore_Forget.
 */
#ifndef UNITED_STORE_H
#define UNITED_STORE_H

#include "swos_types.h"
#include "https_client.h"

enum { UNITED_STORE_MS = 5 * 60 * 1000 };       /* how long an answer counts */

/* Blocking, for a thread of the caller's: the kept answer, or the site's (and that one kept).
 * `out` is the caller's, freed with Https_Free. Returns 1 when it came from the store. */
int32_t UnitedStore_Request(const char *url, const char *form, uint32_t maxAgeMs, HttpsReply *out);
/* The menus' Https_StartAsync / Https_TakeAsync with the store in front (the menus' thread only).
 * Start: 0 on its way -- or here already --, else the slots are busy: try again. */
int32_t UnitedStore_StartAsync(const char *url, const char *form, uint32_t maxAgeMs, uint32_t *ticket);
int32_t UnitedStore_TakeAsync(uint32_t ticket, HttpsReply *out);
/* api/open-matches' body, the same for everyone who asks (so that they share one answer): the
 * key, the legs' tournaments with them (include) and of each leg the values that are read
 * (fields). A site that knows neither sends every value and no tournaments, as before. */
void    UnitedStore_OpenMatchesForm(const char *apiKey, char *out, uint32_t cap);
/* Everything kept is old (and a player's information with it, united_matchinfo.c). */
void    UnitedStore_Forget(void);

#endif
