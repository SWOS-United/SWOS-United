/*
 * online_account.h -- accounts on a project's online service (SDL builds with netplay).
 *
 * OpenSWOS has none: a player types a name and plays, and the matchmaking server never asks
 * who they are (src/online_account.c). A fork with accounts -- SWOS United, whose players log
 * in to sensiblesoccer.de -- sets PROJECT_ACCOUNTS in include/project_identity.h and supplies
 * these functions from a file of its own; OpenSWOS's file compiles to nothing then. Everything
 * the multiplayer screens need to know about accounts goes through here (src/online_menus.c):
 * whether a password is asked for and checked, the web pages to send a player to, and the
 * check itself.
 *
 * Whatever a fork's accounts are, the CHAT is not one of their services: it runs over the
 * lobby's own link between the two players (netplay_lobby.h).
 */
#ifndef ONLINE_ACCOUNT_H
#define ONLINE_ACCOUNT_H

#include "swos_types.h"

typedef enum {
    ACCOUNT_LINK_REGISTER,          /* REGISTER */
    ACCOUNT_LINK_PASSWORD,          /* MY PASSWORD? */
    ACCOUNT_LINK_USERNAME,          /* MY USERNAME? */
    ACCOUNT_LINK_LEAGUES,           /* the online leagues (the LEAGUE / CUP screen) */
    ACCOUNT_LINK_DISCORD,           /* where to apply for one (the same screen) */
    ACCOUNT_LINKS
} AccountLink;

/* What the service has beyond the log-in. A screen OpenSWOS imported from SWOS 2020 for
 * one (RANKINGS, LEAGUES, MATCH LOGS, the ranked and league/cup matches of OPEN) shows its
 * button only when the service says it has it; the screens' handlers are the fork's own,
 * registered by Account_Init (MenuJson_RegisterSymbols). */
typedef enum {
    ACCOUNT_HAS_RANKINGS,
    ACCOUNT_HAS_LEAGUES,
    ACCOUNT_HAS_MATCH_LOGS,
    ACCOUNT_HAS_RANKED,         /* OPEN offers FRIENDLY, RANKED MATCH and LEAGUE / CUP */
    ACCOUNT_HAS_TEAM_IMPORT,    /* MY CUSTOM TEAMS offers IMPORT FROM SWOS 2020 */
    ACCOUNT_FEATURES
} AccountFeature;

void        Account_Init(void);                 /* once, with the online menus */
int32_t     Account_Has(AccountFeature feature);

/* A password is asked for and checked at LOGIN. 0: a name is all. */
int32_t     Account_Enabled(void);
/* The log-in screen's line under its title ("LOGIN TO YOUR SENSIBLESOCCER.DE ACCOUNT"). */
const char *Account_Prompt(void);
/* A web page, NULL for none (its button is hidden). */
const char *Account_Url(AccountLink link);
/* Its button's text where the service has its own for it (a link that is not what the button
 * says elsewhere); NULL: the usual one. */
const char *Account_UrlLabel(AccountLink link);

/* The check, off the menu's thread: Begin, then Poll each frame until it is not 0 --
 * 1 the account is good, -1 it is not (Account_Error says why, in the menus' capitals). */
void        Account_Begin(const char *user, const char *password);
int32_t     Account_Poll(void);
void        Account_LogOut(void);               /* this session's log-in forgotten (LOG OUT) */
const char *Account_Error(void);
/* The remembered password, where the service can take it masked (ACCOUNT_PASSWORD_BYTES
 * bytes XOR the service's own mask, as hex): no password on disk that gives the password back.
 * CanWrap 1: the service can. Then a log-in with the typed password the service took gives the
 * mask, once (Account_PasswordMask 1); BeginWrapped logs in with password XOR mask, and a
 * refusal of it with Account_WrongPassword 1 means the stored one is no good any more. */
enum { ACCOUNT_PASSWORD_BYTES = 22 };
int32_t     Account_CanWrap(void);
int32_t     Account_PasswordMask(uint8_t mask[ACCOUNT_PASSWORD_BYTES]);
void        Account_BeginWrapped(const char *user, const char *wrappedHex);
int32_t     Account_WrongPassword(void);
/* After a good log-in: the name as the account spells it, for the log-in field and SWOS.ini only
 * (names are sent in small letters); "" when the service does not say. */
const char *Account_ShownName(void);
/* What the service gave to show a matchmaker who `name` is (a signed token, sent before the log-in
 * there: MmClient_SetAccountToken); "" when the service gives none, nobody is logged in, or `name`
 * is not the account's. */
const char *Account_MatchmakerToken(const char *name);

/* ---- ranked and league / cup matches (a service with ACCOUNT_HAS_RANKED) ----
 *
 * OPEN asks the service what the match counts for (its screen: FRIENDLY, RANKED MATCH,
 * LEAGUE / CUP): a LOBBY_MODE_* (netplay_lobby.h), or -1 to open nothing. The host's choice
 * goes into the lobby's rules, where the joiner sees it, with the service's match and leg ids
 * once there are any; the service follows the lobby through the calls below, on both
 * machines, and may change the host's rules itself (NetplayLobby_SetRules: a ranked match
 * the players' ratings do not allow played as a friendly, a league match selected). Its lines
 * go into the chat (NetplayLobby_ChatNotice). */
int32_t     Account_ChooseMode(void);
/* After Account_ChooseMode: the gameplay style the chosen match is played in (0 the Amiga's, 1
 * the PC's -- a league or cup match's ranking), so OPEN does not ask; -1 OPEN asks the player. */
int32_t     Account_ChosenStyle(void);
/* May this player join the game this player is hosting? 0: the host's game refuses them (a
 * league or cup match picked before opening is for its opponent alone -- SWOS 2020's "YOU ARE
 * NOT ALLOWED TO JOIN"). */
int32_t     Account_JoinAllowed(const char *name);
/* What the service knows of a lobby player, for the lobby's LOCATIONS and stars: 1 known --
 * country (an ISO2 code such as "DE" or "GB-ENG", or a country's name) and their SRN in the game's
 * style (-5000 unranked); 0 not (yet). */
int32_t     Account_PlayerInfo(const char *name, char *country, uint32_t cap, int32_t *srn);
/* A lobby player's nationality as their profile has it (the first, where it has two): an ISO2
 * code or a home nation's "GB-ENG"; 1 known, 0 not. For the lobby's LOCATIONS, where the
 * matchmaker says the country a player connects from (MmClient_CountryOf): that country is
 * shown, and "GB" as the home nation of the player's nationality when it is one. */
int32_t     Account_PlayerNation(const char *name, char *nation, uint32_t cap);
/* A player's screen opened where a game can be opened (the matchmaking list, not in a lobby):
 * HostFromInfo(1) before it, (0) after. In its list of the player's league and cup matches one
 * against this player can then be picked; HostWanted says so, and Account_ChooseMode goes
 * straight to that match. */
void        Account_HostFromInfo(int32_t allowed);
int32_t     Account_HostWanted(void);
int32_t     Account_CanHostFromInfo(void);
/* An invitation made on a player's screen (mode: 0, the kind is asked when the game is opened):
 * HostWanted says so too; InviteTaken gives the player (-1: none, a league match was picked), and
 * the game opened next is for that player alone (Account_JoinAllowed). */
void        Account_Invite(const char *name, int32_t mode);
int32_t     Account_InviteTaken(char *name, uint32_t cap);
/* 1: the selected match is a league (group) match, so the lobby's CUP stays OFF and greyed. */
int32_t     Account_CupLocked(void);
/* 1: the selected match sets the lobby's CUP rows itself -- a group match (OFF), or a knockout leg
 * whose legs and tie-break are its round's (the host's poll puts them back each frame): the rows
 * are shown, greyed, and not the host's to change. */
int32_t     Account_CupFixed(void);
/* 1: a tournament's match is selected (a league or cup leg): its conditions are the same for
 * everyone, so GAME LENGTH, PITCH TYPE, SUBSTITUTES and KICK-OFF are the competition's -- what the
 * site does not say (today all but the kick-off) is 3 MINS, RANDOM, 3 FROM 5, ANY WAY. The rows
 * are shown, greyed; a friendly's and a ranked match's stay the host's. */
int32_t     Account_RulesFixed(void);
/* 1: SELECT MATCH has a match to pick (the host's; none selected, an open one between the two). */
int32_t     Account_CanSelectMatch(void);
/* The selected match's KICK-OFF, its competition's rule: 1 ANY WAY, 0 FORWARDS; -1 none (a friendly, a
 * ranked match, a competition that does not say): the host's lobby row decides. */
int32_t     Account_KickoffRule(void);
void        Account_LobbyOpened(int32_t host);
void        Account_LobbyPeer(const char *name);    /* the other player's name has arrived */
void        Account_LobbyPoll(void);                /* each frame the lobby is up */
void        Account_LobbyClosed(void);              /* the player has left the lobby (blocks briefly) */
/* 0 holds the host's START (greyed): the service is still deciding what the match is -- a
 * ranked match's ratings not in yet, a league match not selected. */
int32_t     Account_LobbyCanStart(void);
/* 1 while the last match's result is not confirmed by the service yet (being sent, or sent
 * again): no new match until then -- a player does not become ready, the host's START is held. */
int32_t     Account_ResultPending(void);
/* The lobby's MATCH row: what this match is for ("(NO MATCH INFO)"), NULL hides the row and
 * its SELECT MATCH button. */
const char *Account_MatchText(void);
/* A league or cup match's tournament, its whole name (a fork's Discord posts: SWOS United's discord2020 mod); 0 when
 * the match is not one, or none is picked yet. */
const char *Account_MatchTournament(void);
/* That match's round when it is a cup's knockout leg, as the site names it ("FINAL", upper case);
 * 0 for a league or group leg -- the original shows none for those either -- or when not known. */
const char *Account_MatchRound(void);
/* While hosting a league or cup match: the one player it is for (sent with the game, so another
 * player's game can refuse to join it: SWOS 2020's ALLOWED PLAYER); 0 for any other game. */
const char *Account_MatchOpponent(void);
void        Account_SelectMatch(void);              /* SELECT MATCH */
/* A player's row chosen in the matchmaking list (SWOS 2020 opens MATCH INFO / PLAYER INFO
 * there): the service shows what it has about them, or nothing. */
void        Account_UserSelected(const char *name);

/* MATCH INFO for a player, by name: a click on a name (the online list, the lobby, RANKINGS).
 * Returns when the player leaves it; nothing where the service has no such thing. */
void        Account_ShowPlayer(const char *name);

/* IMPORT FROM SWOS 2020 (MY CUSTOM TEAMS, src/custom_team.c). Start asks for the logged-in player's
 * teams; Poll, each draw, says how it stands, the two lines to show and whether the slots changed;
 * Answer is YES (1) or NO (0) to overwriting; Reset forgets what was last said. */
enum { TEAM_IMPORT_IDLE, TEAM_IMPORT_BUSY, TEAM_IMPORT_ASKING, TEAM_IMPORT_MAX = 3 };
void        Account_TeamImportStart(void);
int32_t     Account_TeamImportPoll(const char **line1, const char **line2, int32_t *changed);
void        Account_TeamImportAnswer(int32_t yes);
void        Account_TeamImportReset(void);

/* ---- IMPORT TACTICS' IMPORT FROM SWOS 2020 (a service with ACCOUNT_HAS_TEAM_IMPORT) ----
 *
 * The logged-in player's own tactics on the SWOS 2020 site, all of them (src/united_tacticimport.c).
 * Available: 1 while a player is logged in. Start fetches them; Poll each frame: BUSY, then DONE --
 * Count of them, each its File name ("NAME.TAC", capitals) and Bytes (370) -- or ERROR (line says
 * why, in the menus' capitals). Reset forgets it all (a fetch still on its way is let go). */
enum { TACTIC_IMPORT_IDLE, TACTIC_IMPORT_BUSY, TACTIC_IMPORT_DONE, TACTIC_IMPORT_ERROR,
       TACTIC_IMPORT_MAX = 96, TACTIC_IMPORT_BYTES = 370 };
int32_t     Account_TacticImportAvailable(void);
void        Account_TacticImportStart(void);
int32_t     Account_TacticImportPoll(const char **line);
int32_t     Account_TacticImportCount(void);
const char *Account_TacticImportFile(int32_t i);
const uint8_t *Account_TacticImportBytes(int32_t i);
void        Account_TacticImportReset(void);

/* After every match, on both machines: how it ended, from THIS player's side -- goals in the
 * ninety minutes, in extra time, in the shoot-out -- and whether it was played to the end. */
typedef struct {
    int32_t  mode;                  /* LOBBY_MODE_*: the rules it was played by */
    uint32_t matchId, legId;
    int32_t  host;                  /* this player opened the game */
    int32_t  completed;
    int32_t  style;                 /* GAMEPLAY_*: the style it was played in (its ranking) */
    int32_t  mine[3], theirs[3];    /* goals: [0] the ninety minutes, [1] extra time, [2] penalties */
    char     opponent[24];
} AccountResult;
void        Account_MatchPlayed(const AccountResult *result);

/* What the match about to kick off counts for, for its recording (replay_v2.h ReplayRec_SetMatch;
 * SWOS 2020's livestream metadata). An id is 0 when it is not known: a ranked leg is made before
 * the kick-off only when both players' builds can (united_matches.c leg_first), else when its
 * result is reported, after the match. A service without them: a friendly. */
typedef struct {
    int32_t  mode;                  /* LOBBY_MODE_* */
    int32_t  rankingId;             /* the service's ranking: 5 Amiga, 13 PC, 8 XBLA; 0 none */
    int32_t  rankedLeg;             /* a ranked match: its leg in this series, 1..; 0 otherwise */
    int32_t  cup;                   /* a league or cup match: 1 a knockout leg, 0 a group one, -1 not known */
    int32_t  homePlayer;            /* the fixture's home player: 1 the host, 2 the other; 0 none */
    uint32_t tournaId, matchId, legId;
    char     tournament[64], round[48];
} AccountMatchInfo;
void        Account_MatchInfo(AccountMatchInfo *info);

#endif /* ONLINE_ACCOUNT_H */
