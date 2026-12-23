/*
 * united_ui.h -- SWOS United's online screens' own drawing and registration (src/united_ui.c,
 * src/united_*.c). The API they call is SWOS-API's client (third_party/swos-api/client,
 * include/united_api.h there).
 */
#ifndef UNITED_UI_H
#define UNITED_UI_H

#include "swos_types.h"

/* SWOS 2020's gameplay-style icons, 16x16 at (x, y) on the menu's screen: 0 the Amiga's tick,
 * 1 PC DOS, 2 XBOX (RANKINGS' buttons, CHOOSE GAMEPLAY's). SDL builds. */
void        United_StyleIconPixels(int32_t icon, uint8_t out[16 * 16]);
int32_t     United_ButtonIcons(void);
/* SWOS 2020's red page arrow (drawScrollButtons), 12x12 at (x, y): up, or down. SDL builds. */
void        United_DrawPageArrow(int32_t down, int32_t x, int32_t y);
/* SWOS 2020's difficulty stars (its starsMap), n of them at (x, y) (src/united_challenges.c). */
void        United_DrawStars(int32_t n, int32_t x, int32_t y);
/* A rating's stars, in halves (1 = half a star .. 10 = five): SWOS Galore's */
void        United_DrawRating(int32_t halves, int32_t x, int32_t y);
/* An open leg of a tournament or a ranked match. */
typedef struct {
    uint32_t matchId, legId, tournaId;
    uint32_t roundId;                   /* its round in the tournament (api/open-matches rounds_id); 0 none */
    int32_t  rankingId;
    int32_t  group;                     /* 1 a group (league) match, 0 a knockout one, -1 not known yet */
    /* a knockout leg's rule for a level tie, as the site gives it with the leg (api/open-matches'
     * "tiebreak"; 0: an older site without it): what its round allows, whether every other leg of
     * the match has been played, and those legs' goals added up, this player's first */
    int32_t  tie;
    int32_t  tieExtraMatch, tieExtraTime, tiePenalties, tieDecider, tieMine, tieTheirs;
    /* ... without it, from its tournament: how many legs the match itself has (0 not known), and
     * the other one's score of two in its ninety minutes once played */
    int32_t  tieLegs;
    int32_t  otherPlayed, otherMine, otherTheirs;
    int32_t  reported, repMine, repTheirs;      /* this player's report on this leg, the other's to come */
    int32_t  kickoff;                   /* its tournament's KICK-OFF (api/tournament details.kickoff_backwards):
                                         * 2 ANY WAY, 1 FORWARDS, 0 not said (the host's lobby row decides) */
    /* Its tournament's match rules (api/tournament details.game_length, pitch_type, substitutes,
     * bench), as the lobby's rules have them; hasRules 0: the site has not said, the defaults. */
    uint8_t  hasRules, gameLength, minSubs, maxSubs;
    uint16_t pitchType;
    char     tournament[32], home[24], away[24];
    char     title[48];                  /* the tournament's name as the site writes it (tournament: upper case, cut) */
    char     round[32];                  /* its round's name (api/tournament rounds[].name), upper case; "" none */
} OpenLeg;

/* tournaInfoMenu to look at a player's open legs, not to pick one (src/united_matches.c). */
void        UnitedMatches_BrowseTournaments(const char *player, const OpenLeg *legs, int32_t count);

/* SWOS 2020's ban list (PROJECT_BAN_LIST, src/online_account_united.c): 1 when `name` is banned
 * from `mode` -- "ALL LOG IN", "FRIENDLY MATCHES", "RANKED MATCHES". */
int32_t     United_Banned(const char *name, const char *mode);

/* The star rating an SRN earns, 36x10 at (x, y) on the menu's screen (the lobby's, SWOS 2020's):
 * src/online_menus_fork.inc. */
void        OnlineMenus_DrawStars(int32_t srn, int32_t x, int32_t y);
/* The lobby's little player running on the spot, in a kit (kit_art.h KitLook; type 1 front, 0 back;
 * frame 0..2), drawn into the menu frame. */
struct KitLook;
void        OnlineMenus_DrawRunner(const struct KitLook *k, int32_t type, int32_t frame, int32_t x, int32_t y);

/* SWOS United's screens (registered by Account_Init). */
void        UnitedRankings_Register(void);
void        UnitedLeagues_Register(void);
void        UnitedMatches_Register(void);
void        UnitedMatchInfo_Register(void);
/* MATCH INFO's kept answers let go: this account's open matches have changed (a result reported,
 * a match made). */
void        UnitedMatchInfo_Forget(void);
#endif /* UNITED_UI_H */
