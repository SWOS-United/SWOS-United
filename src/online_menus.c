/*
 * online_menus.c -- SWOS 2020's online-play menus, running in OpenSWOS.
 *
 * The menus are imported data: scripts/import_swos2020_menus.py turns the .mnu
 * files in swos-2020/src/menus into JSON under bin/data_json/menus/swos2020 and
 * into include/swos2020_menus.h (docs/MENUS.md section 10). This file supplies their
 * handlers to the JSON loader, under SWOS 2020's own names, so a handler ported
 * from swos-2020 (game.cpp, mpgame.cpp) keeps its name and its entry ordinals
 * (LogInMenu::header -> LogInMenu_header).
 *
 * Handlers get ported as the online features they drive arrive: the login service,
 * the matchmaking server, rollback netplay (src/netplay.c). A handler that is not
 * ported yet is bound to a no-op by the loader and logged once; --menu-selftest
 * reports the count.
 *
 * With no server, what works now: every imported menu opens, lays out and
 * navigates, and every exit button leaves its menu; the login form edits a username
 * and password and toggles its options; LOGIN goes to matchmaking in SWOS 2020's
 * own "server not connected" state, from where SETTINGS and RANKINGS open.
 */
#include "string_utils.h"
#include "test_rules.h"
#include "world.h"            /* World_OnlineEnter / _Leave: online is 96/97 */
#include "online_menus.h"
#include "conti_view.h"
#include "trophy_room.h"
#include "career_scorers.h"
#include "nat_rank_view.h"
#include "player_records.h"
#include "dos_mode.h"           /* the gameplay style: OPEN asks it, the lobby shows it */
#include "project_identity.h"  /* PROJECT_HIDE_SWOS2020_EXTRAS */
#include "mm_client.h"         /* the matchmaking server (docs/NETPLAY.md section 7) */
#include "p2p_menu.h"
#include "controls_menu.h"          /* OpenSWOS's own JSON-only menus */
#include "mods_menu.h"
#include "credits_menu.h"
#include "swos2020_menus.h"
#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "display.h"        /* FRONTBUFFER_ROW_STRIDE_BYTES: the rating stars */
#include "input_text.h"
#include "p2p_link.h"         /* the peer connection the handoff makes */
#include "netplay_lobby.h"    /* where the two players set the match up */
#include "netplay_match.h"    /* the live GGPO session */
#include "netplay_setup.h"    /* the cup rules a match takes at kick-off */
#include "game_types.h"       /* TeamFileEx, for the match the handoff starts */
#include "platform_sdl.h"     /* Platform_SetFrameHook: the link outlives a modal menu */
#include "swos_settings.h"    /* Settings_Save: the SERVER row keeps what was typed */
#include "teams.h"            /* LoadTeamFile, for the lobby's test knobs */
#include "game_loop.h"        /* _gFrameStepInput */
#include "match_record.h"     /* MatchRecord_SetConfigured: the RECORD MATCHES row */
#include "match_report.h"     /* the match report: HOW WAS THE MATCH?, SEND MATCH REPORTS */
#include "match_prediction.h" /* both players' PRED and SEEN cross after the match */
#include "uniform.h"          /* the UNIFORM screen, from the lobby's team screen */
#include "kit_variants.h"     /* KitVariants_SetLobbyRule: the kits as the match will choose them */
#include "team_colors.h"      /* SetInGameTeamsOnlineKits */
#include "menu_dialog.h"      /* THE KITS LOOK ALIKE, when its own screen is missing */
#include "custom_team.h"      /* MY CUSTOM TEAM */
#include "online_account.h"   /* accounts: none here; a fork's (SWOS United's) */
#ifdef SWOS_HTTPS
#include "mbedtls/sha256.h"     /* the remembered password's machine mask */
#endif
#include "chat_style.h"       /* SWOS_LOBBY_CHAT_DYNAMIC_FONT: the chat font, or the game's */
#include "chat_font.h"        /* the lobby's chat, drawn at the window's own pixels */
#include "match_chat.h"       /* ChatLine_*: the line typed into the chat field */
#include "gfx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>                /* SDL_GetTicks, for a test knob */

/* ---- A FORK'S OWN ONLINE SCREENS ----
 * A fork that draws these screens its own way (SWOS United: SWOS 2020's matchmaking table and
 * lobby) keeps that code in src/online_menus_fork.inc, which OpenSWOS does not have; it is
 * included at the END of this file, so its code sees this file's helpers, and its
 * online_menus_fork() returns these hooks. Each is optional; with none, or no file, every screen
 * is OpenSWOS's. So a merge of OpenSWOS never meets the fork's screens. */
typedef struct {
    void        (*init)(void);                      /* OnlineMenus_Init: register its handlers */
    int32_t     ownsMatchMaking;                    /* MATCH MAKING is the fork's (matchMakingDraw) */
    void        (*matchMakingDraw)(void);           /* each frame, after the join requests */
    void        (*joinRequested)(const char *who);  /* a player asks to join (and may) */
    void        (*autoJoining)(const char *owner);  /* SWOS_MM_AUTO=join is asking owner's game */
    int32_t     (*hostStyleLayout)(void);           /* CHOOSE GAMEPLAY laid out: 1 = the fork's */
    void        (*lobbyEntered)(int32_t player);    /* OnlineMenus_EnterLobby */
    void        (*lobbyLeft)(void);                 /* the lobby closed */
    void        (*lobbyLayout)(void);               /* each frame, after lobby_layout */
    const char *(*styleName)(int32_t style);        /* the lobby's GAMEPLAY text, NULL: OpenSWOS's */
    void        (*lobbyStatus)(int32_t lobbyState); /* after the connection status is set */
    void        (*lobbyRow)(int32_t row, const LobbyPlayer *p, int32_t canEdit);
    int32_t     (*chatColor)(const LobbyChatLine *l);   /* a line's colour (fixed font), -1 OpenSWOS's */
    void        (*readying)(void);                  /* GO pressed, about to be ready */
    void        (*liveMatchStart)(void);            /* a live match's kick-off (the lobby's rules in force) */
    void        (*liveMatchEnd)(int32_t finished, const char *why);
    void        (*settingsDraw)(void);              /* MULTIPLAYER SETTINGS, each frame */
    const char *(*userAt)(int32_t row);             /* the player on MATCH MAKING's users row, NULL none */
} OnlineMenusFork;
static const OnlineMenusFork *online_menus_fork(void);
#define FORK_HOOK(h) (online_menus_fork() && online_menus_fork()->h)

#define SWOS2020_MENU(name) "swos2020/" #name

/* SWOS 2020 mnu2h colour constants used below (mnu2h/Constants.py). */
enum {
    kGray = 7, kLightBrownWithYellowFrame = 6, kRed = 10, kPurple = 11,
    kLightBrownWithRedFrame = 12, kLightBlue = 13, kGreen = 14,
};

/* ---- entry access, the spelling SWOS 2020's handlers use (swos.h MenuEntry) ---- */
static MenuEntry *entry_at(int32_t ordinal)
{
    return CalcMenuEntryAddress((uint16_t)ordinal);
}

static void set_text(int32_t ordinal, const char *text)
{
    entry_at(ordinal)->fg = (uintptr_t)text;
}

static void set_visible(int32_t ordinal, int32_t visible)
{
    entry_at(ordinal)->isInvisible = visible ? 0 : 1;
}

/* SWOS 2020 setEntry(): text, selectable or not, background colour. */
static void set_entry(int32_t ordinal, const char *text, int32_t enabled, uint16_t color)
{
    MenuEntry *e = entry_at(ordinal);
    e->fg = (uintptr_t)text;
    e->isDisabled = enabled ? 0 : 1;
    e->bgColor = color;
}

/* ---- this player's team, as picked ----
 *
 * A kit chosen on the UNIFORM screen goes to the other player INSIDE the team: both of
 * its kits become the chosen one (lineup_end), so the match on both machines dresses
 * the side from the same record and nothing else needs sending. What that loses is the
 * team's own two kits -- which the UNIFORM screen needs again for SWITCH and RESET the
 * next time it is opened -- so they are remembered here from the moment a team is
 * picked, with enough of the team to know it is still the same one. */
static struct {
    int32_t valid;
    uint8_t country, ordinal;
    KitLook kit[2];
} s_picked;

/* The team a player chose in the lobby ([netplay] last_team): the next lobby starts with it --
 * a custom team (MY CUSTOM TEAM) by its slot, any other by its database id. */
static void remember_team(int32_t customSlot)
{
    extern PlatformInitOptions *g_arcadeOpts;
    extern const char *g_arcadeIniPath;
    const LobbyPlayer *p = NetplayLobby_Player(NetplayLobby_LocalPlayer());
    int32_t id;
    if (!p || !p->hasTeam || !g_arcadeOpts)
        return;
    /* (a slot's team by its slot; a team changed from the database's that is no slot's -- an online
     *  custom team -- is not kept: by its id the next lobby would bring the database's team) */
    id = customSlot >= 0 ? LAST_TEAM_CUSTOM | customSlot
       : CustomTeam_IsEdited(&p->team) ? -1 : p->team.team.countryNumber << 8 | p->team.team.teamOrdinal;
    if (g_arcadeOpts->last_team == id)
        return;
    g_arcadeOpts->last_team = id;
    if (g_arcadeIniPath)
        Settings_Save(g_arcadeOpts, g_arcadeIniPath);
}

static int32_t lobby_pick_team(const TeamFileEx *picked);

/* As a lobby opens with no team of ours: the one last chosen, as the database has it (its own
 * line-up and tactic), once a lobby -- TEAMS still changes it. Not in a test lobby (SWOS_LOBBY_TEAM
 * picks its own) nor the menu editor's made-up one. */
static int32_t s_lastTeamTried;

static void restore_last_team(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    extern uint8_t _teamFileBuffer[];
    extern int16_t LoadTeamFile(uint16_t number);
    const LobbyPlayer *p = NetplayLobby_Player(NetplayLobby_LocalPlayer());
    int32_t id, i;
    if (s_lastTeamTried || NetplayLobby_State() != LOBBY_OPEN || !p || p->hasTeam)
        return;
    s_lastTeamTried = 1;
    if (!g_arcadeOpts || (id = g_arcadeOpts->last_team) < 0 || getenv("SWOS_LOBBY_TEAM") ||
        NetplayLobby_FakePingMs() >= 0)
        return;
    if (id & LAST_TEAM_CUSTOM) {
        static TeamFileEx custom;
        if (CustomTeam_Load(id & 0xFF, &custom) && CustomTeam_Allowed(&custom) && lobby_pick_team(&custom))
            fprintf(stderr, "[lobby] the last team again: %.16s (custom team %d)\n",
                    (const char *)custom.team.teamName, (id & 0xFF) + 1);
        return;
    }
    {   /* (a team of another world -- World 2026-27's file 150 kept from a lobby there: online plays
         *  96/97 -- has no file here, and LoadTeamFile retries a missing one for ever: the lobby
         *  hung at its first draw. Tester report, 2026-12-20. Such a lobby starts with SELECT TEAM.) */
        extern int DataJson_CountryHasTeamFile(int countryNum);
        if (!DataJson_CountryHasTeamFile(id >> 8)) {
            fprintf(stderr, "[lobby] the last team (%d:%d) is not in this world's teams: SELECT TEAM\n",
                    id >> 8, id & 0xFF);
            return;
        }
    }
    if (LoadTeamFile((uint16_t)(id >> 8)) != 0)
        return;
    {
        const uint16_t count = *(uint16_t *)_teamFileBuffer;     /* host-native count, then records */
        const TeamFileEx *rec = (const TeamFileEx *)(_teamFileBuffer + 2);
        for (i = 0; i < count; i++)
            if (rec[i].team.countryNumber == (id >> 8) && rec[i].team.teamOrdinal == (id & 0xFF)) {
                if (CustomTeam_Allowed(&rec[i]) && lobby_pick_team(&rec[i]))
                    fprintf(stderr, "[lobby] the last team again: %.16s\n", (const char *)rec[i].team.teamName);
                return;
            }
    }
}

/* 0 = not taken: the other player's game would refuse it (CustomTeam_Allowed), and say
 * so only there, so this one says so here. */
static int32_t lobby_pick_team(const TeamFileEx *picked)
{
    extern void ShowErrorMenu(uint8_t *errorTextStr);
    static char notDatabase[] = "ONLY TEAMS OF THE DATABASE CAN BE PLAYED ONLINE";
    static TeamFileEx copy;
    const TeamFileEx *team = &copy;

    if (!CustomTeam_Allowed(picked)) {
        ShowErrorMenu((uint8_t *)notDatabase);
        return 0;
    }
    /* Online a team is 96/97's, numbered 1..16: an edited number past them (EDIT CUSTOM TEAMS
     * gives 1..99) goes back to the database's (Playa, 2026-12-10). On this side only, before
     * the team is sent, so both games play the same record. */
    copy = *picked;
    CustomTeam_OnlineNumbers(&copy);
    /* Picked fit: only a first leg played here leaves injuries and cards on it. */
    {
        int32_t i;
        for (i = 0; i < (int32_t)(sizeof copy.players / sizeof copy.players[0]); i++)
            copy.players[i].cardsInjuries = 0;
    }
    s_picked.valid = 1;
    s_picked.country = team->team.countryNumber;
    s_picked.ordinal = team->team.teamOrdinal;
    KitArt_FromTeam(&team->team, 0, &s_picked.kit[0]);
    KitArt_FromTeam(&team->team, 1, &s_picked.kit[1]);
    NetplayLobby_SetTeam(team);
    return 1;
}

/* The lobby's team with its own kits back, and the kit it was sent in (if that is not
 * its own first kit) as the choice the UNIFORM screen starts from. */
static void lobby_unbake_kit(TeamFileEx *team)
{
    KitLook sent;

    if (!s_picked.valid || s_picked.country != team->team.countryNumber ||
        s_picked.ordinal != team->team.teamOrdinal)
        return;
    KitArt_FromTeam(&team->team, 0, &sent);
    KitArt_ToTeam(&s_picked.kit[0], 0, &team->team);
    KitArt_ToTeam(&s_picked.kit[1], 1, &team->team);
    /* (a kit chosen that is the team's own first is a choice too: the lobby says so) */
    if (memcmp(&sent, &s_picked.kit[0], sizeof sent) != 0 ||
        NetplayLobby_Player(NetplayLobby_LocalPlayer())->kitChosen)
        Uniform_Choose(&team->team, &sent);
}

/* ---- the kits the match will be played in ----
 * SetInGameTeamsOnlineKits on copies of the two team headers, by the rule both games will
 * play, as kick-off will (game_init.c): the host's team first. What it wrote to the in-game
 * teams is put back. `out` (may be NULL): what each side wears (KitLook, include/kit_art.h),
 * the host's first; returns 1 when the two are still too alike. */
static int32_t online_kits(const TeamFile *host, int32_t hostChosen, const TeamFile *joiner,
                           int32_t joinerChosen, KitLook out[2])
{
    extern TeamGame _topTeamInGame, _bottomTeamInGame;
    static TeamGame keepTop, keepBottom;
    TeamFile a = *host, b = *joiner;
    int32_t alike, side;

    keepTop = _topTeamInGame;
    keepBottom = _bottomTeamInGame;
    KitVariants_SetLobbyRule(NetplayLobby_KitRule());
    alike = SetInGameTeamsOnlineKits(&a, &b, hostChosen, joinerChosen);
    KitVariants_SetLobbyRule(-1);
    for (side = 0; out && side < 2; side++) {
        const uint8_t *w = TeamColors_Worn(side ? &_bottomTeamInGame : &_topTeamInGame);
        if (w) {
            out[side].type = w[0]; out[side].stripes = w[1]; out[side].basic = w[2];
            out[side].shorts = w[3]; out[side].socks = w[4];
        } else {
            KitArt_FromTeam(side ? &b : &a, 0, &out[side]);
        }
    }
    _topTeamInGame = keepTop;
    _bottomTeamInGame = keepBottom;
    return alike;
}

/* The lobby's two sides as they will kick off, for its little players (online_menus_fork.inc
 * lobby_kits): worked out again only when a team, a choice or the rule has changed. 0 until
 * both sides have a team. */
static int32_t lobby_worn_kits(KitLook out[2])
{
    static struct { TeamFile team[2]; int32_t chosen[2], rule, valid; } key;
    static KitLook worn[2];
    const LobbyPlayer *p1 = NetplayLobby_Player(1), *p2 = NetplayLobby_Player(2);
    int32_t rule;

    if (!p1 || !p2 || !p1->known || !p2->known || !p1->hasTeam || !p2->hasTeam)
        return 0;
    rule = NetplayLobby_KitRule();
    if (!key.valid || key.chosen[0] != p1->kitChosen || key.chosen[1] != p2->kitChosen ||
        key.rule != rule || memcmp(&key.team[0], &p1->team.team, sizeof key.team[0]) != 0 ||
        memcmp(&key.team[1], &p2->team.team, sizeof key.team[1]) != 0) {
        key.team[0] = p1->team.team;
        key.team[1] = p2->team.team;
        key.chosen[0] = p1->kitChosen;
        key.chosen[1] = p2->kitChosen;
        key.rule = rule;
        key.valid = 1;
        (void)online_kits(&key.team[0], key.chosen[0], &key.team[1], key.chosen[1], worn);
    }
    out[0] = worn[0];
    out[1] = worn[1];
    return 1;
}

/* ---- THE KITS LOOK ALIKE ----
 * Before a player is ready: whether the two kits, as the match will dress them, are still
 * too alike -- then the game changes neither. A match is played in alike kits only when
 * BOTH players have said so: each is told, whoever chose (nobody chose: the rule settles
 * it, never alike). `mine`: this player's team header with its kit as it stands (a choice
 * over both kits); `mineChosen`: it is a choice. `out` (may be NULL): the two kits, the
 * host's first. */
static int32_t kits_alike_for_me(const TeamFile *mine, int32_t mineChosen, KitLook out[2])
{
    const int32_t me = NetplayLobby_LocalPlayer();
    const LobbyPlayer *other = NetplayLobby_Player(3 - me);

    if (!other || !other->known || !other->hasTeam)
        return 0;
    return me == 1 ? online_kits(mine, mineChosen, &other->team.team, other->kitChosen, out)
                   : online_kits(&other->team.team, other->kitChosen, mine, mineChosen, out);
}

/* ---- the UNIFORM screen, online (UniformMenu_SetOnlineHooks) ----
 * Both players may be on it at once. The other's kit is read from the lobby each frame --
 * which is polled here, since the lobby's own screen is not drawn meanwhile -- and this
 * player's goes out as the screen is left, not only when the team screen is. */
static int32_t uniform_other(TeamFile *kits, int32_t *chosen)
{
    const LobbyPlayer *other;
    NetplayLobby_Poll();
    other = NetplayLobby_Player(3 - NetplayLobby_LocalPlayer());
    if (!other || !other->known || !other->hasTeam)
        return 0;
    *kits = other->team.team;
    *chosen = other->kitChosen;
    return 1;
}

static void uniform_closed(void)
{
    extern TeamFileEx _selectedTeams[SELECTED_TEAMS_MAX];
    TeamFile kits;
    const int32_t chosen = Uniform_Chosen(&_selectedTeams[0].team, &kits);
    NetplayLobby_SetKit(&kits, chosen);
    NetplayLobby_Poll();                /* (sent now, not when the lobby is drawn again) */
}

/* NetplayLobby_SetKitsHook: this player's side as the lobby has it -- the kit he would wear,
 * and whether the two are too alike for him. */
static int32_t my_kits(uint8_t myKit[5])
{
    const int32_t me = NetplayLobby_LocalPlayer();
    const LobbyPlayer *p = NetplayLobby_Player(me);
    KitLook worn[2];
    int32_t alike;
    memset(worn, 0, sizeof worn);
    if (!p || !p->hasTeam || (me != 1 && me != 2))
        return 0;
    /* (the other player without a team yet: this one in his first kit, as the lobby shows him --
     * not nothing, which read as his kit changing the moment the other picked one) */
    KitArt_FromTeam(&p->team.team, 0, &worn[me - 1]);
    alike = kits_alike_for_me(&p->team.team, p->kitChosen, worn);
    {
        const KitLook *k = &worn[me - 1];
        myKit[0] = k->type; myKit[1] = k->stripes; myKit[2] = k->basic;
        myKit[3] = k->shorts; myKit[4] = k->socks;
    }
    return alike;
}

/* THE KITS LOOK ALIKE (below): 1 PLAY ANYWAY, 0 UNIFORM (or ESC). `kits`: the two, the host's first. */
static int32_t kits_warning(const KitLook kits[2]);

void OnlineMenus_Show(const char *name)
{
    uint8_t *menu = MenuJson_Load(name);
    if (!menu) {
        fprintf(stderr, "[online-menus] cannot show %s\n", name);
        return;
    }
    TestRules_Online(1);        /* test_rules.h: the testers' rule stops at this door */
    World_OnlineEnter();        /* (online is 96/97, whatever world is played offline: world_online.c) */
    ShowMenu(menu);
    World_OnlineLeave();
}

/* ======================================================================
 * logInMenu (swos-2020/src/menus/logIn.mnu; handlers in game.cpp)
 * ====================================================================== */
/* SWOS_MM_AUTO_PEER=<name>: the one player an automated test may play. Without it
 * the auto-joiner takes the first game on offer and the auto-host approves anyone --
 * fine against a server of our own, and wrong against a public one, where that is a
 * real player's game or a real player asking to join ours. Unset = any. */
static int32_t mm_auto_is_peer(const char *name)
{
    const char *peer = getenv("SWOS_MM_AUTO_PEER");
    return !peer || !peer[0] || (name && strcmp(name, peer) == 0);
}

/* SWOS_MM_AUTO: a test drives both ends of the matchmaking menu. */
enum { MM_AUTO_OFF = 0, MM_AUTO_HOST, MM_AUTO_JOIN };
static int32_t s_mmAuto;
static int32_t s_mmAutoDone;

static char s_username[33];
/* The row SWOS 2020 used for a password is the SERVER address here: our
 * matchmaker has no accounts (docs/NETPLAY.md 7 -- LOGIN: is a name and a blob,
 * and VerifyVersion is an empty TODO), so a password field would ask a player
 * for something nothing reads. The address is the one thing they DO have to be
 * told, and typing it here beats an environment variable. */
static char s_server[64];
static int32_t s_rememberLogin = 1;   /* the .mnu's initial ON/OFF texts */
static int32_t s_liveCast = 1;

/* A project with accounts (include/online_account.h: SWOS United's) asks for a PASSWORD in
 * that row instead, and checks the two at LOGIN; the server is then its own. */
static char    s_password[33];
static char    s_passwordShown[33];         /* what the row draws: '*'s, or the characters */
static int32_t s_showPassword;
static int32_t s_checking;                  /* LOGIN: the account is being checked */
static char    s_loginLine[64];             /* under the title: the prompt, or how the check went */

/* The log-in shown for SPEEDRUN, SWOS GALORE or CHALLENGES (OnlineMenus_ServerLogIn), not
 * MULTIPLAYER: LOGIN checks the account and closes the menu; who is logged in already; how it was
 * left. */
static int32_t s_speedrunLogin;             /* LOGIN_FOR_*, 0 MULTIPLAYER's */
static char    s_loggedInAs[33];
static int32_t s_speedrunResult;            /* 0 logged in, 1 PLAY OFFLINE, -1 EXIT / LOG OUT */
static void  (*s_serverNews)(void);

/* What the SERVER row shows: what the player typed, else what SWOS.ini holds, else
 * the server LOGIN will actually use -- the public default, or a test's SWOS_MM_HOST.
 * Upper-cased for the menu font (a host name is case-blind), in a buffer of its own
 * because set_text keeps the pointer. */
static const char *server_text(void)
{
    static char shown[80];
    const char *src;
    char *c;
    const char *cfg = MmClient_ConfiguredServer();

    if (s_server[0])
        src = s_server;
    else if (cfg && cfg[0])
        src = cfg;
    else
        src = MmClient_DefaultHost();
    snprintf(shown, sizeof shown, "%s", src);
    for (c = shown; *c; c++)
        if (*c >= 'a' && *c <= 'z')
            *c = (char)(*c - 'a' + 'A');
    return shown;
}

/* Keep it: the menu writes SWOS.ini the way the OPTIONS -> GAMEPLAY row does
 * (menus.c), through the live options and resolved path main.c publishes. */
static void server_save(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    extern const char *g_arcadeIniPath;
    MmClient_SetConfiguredServer(s_server);
    if (!g_arcadeOpts)
        return;
    snprintf(g_arcadeOpts->matchmaker, sizeof g_arcadeOpts->matchmaker, "%s", s_server);
    if (g_arcadeIniPath)
        Settings_Save(g_arcadeOpts, g_arcadeIniPath);
}

/* What this screen relabels and hides. Applied on EVERY draw, not once in onInit
 * -- the same trap lobby_layout() documents: coming back from a menu opened from
 * here (matchmaking, SETTINGS) restores this one from its template, so SWOS 2020's
 * USERNAME / PASSWORD / SHOW PASSWORD come back and the buttons lose their text,
 * and there is no onReturn to redo it in. Every assignment here is a pointer
 * store, so doing it each frame costs nothing. */
/* The two fields are in the field font ("font": "field" in the menu's JSON), which has small
 * letters, and take 22 characters, as a player's name has (SWOS 2020's took 21): the boxes
 * show them whole, the widest letters apart (22 of those, their end). A user name is the
 * same name whatever its case: it is typed, shown, kept and sent in small letters.
 * A name or password longer than that from before stays what it is (it can only get shorter). */
enum { kLoginChars = 22 };

static void name_small(char *s)
{
    for (; *s; s++)
        if (*s >= 'A' && *s <= 'Z')
            *s = (char)(*s - 'A' + 'a');
}

static char s_usernameShown[33];

static const char *username_shown(void)
{
    snprintf(s_usernameShown, sizeof s_usernameShown, "%s", s_username);
    return s_usernameShown;
}

static uint16_t login_cap(const char *s, size_t size)
{
    size_t n = strlen(s);
    if (n < kLoginChars)
        n = kLoginChars;
    return (uint16_t)(n + 1 < size ? n + 1 : size);
}

static int32_t login_saved_usable(void);

static const char *password_text(void)
{
    uint32_t i;
    if (!s_password[0] && login_saved_usable())
        return "********";              /* (the kept one: nothing of it to show) */
    for (i = 0; s_password[i] && i < sizeof s_passwordShown - 1; i++) {
        char c = s_password[i];     /* (the field font has the small letters: field_font.h) */
        s_passwordShown[i] = !s_showPassword ? '*' : (c >= ' ' && c <= '~') ? c : '?';
    }
    s_passwordShown[i] = 0;
    return s_passwordShown;
}

/* SWOS GALORE's and CHALLENGES' log-in: no way past it offline, NOTICE / LOG OUT in its place */
static int32_t login_only(void)
{
    return s_speedrunLogin == LOGIN_FOR_GALORE || s_speedrunLogin == LOGIN_FOR_CHALLENGES;
}

static void logInMenu_layout(void)
{
    const int32_t accounts = Account_Enabled();
    int32_t i;

    set_text(LogInMenu_header, s_speedrunLogin ? "SERVER LOGIN" : accounts ? "MULTIPLAYER LOGIN" : "PLAY ONLINE");
    if (login_only()) {         /* (SWOS 2020's: NOTICE, LOG OUT, MONTHLY CHART / ABOUT CHALLENGES) */
        set_text(LogInMenu_OfflinelogOut, s_loggedInAs[0] ? "LOG OUT" : "NOTICE");
        set_text(LogInMenu_news, s_speedrunLogin == LOGIN_FOR_GALORE ? "MONTHLY CHART" : "ABOUT CHALLENGES");
    }
    set_text(LogInMenu_subTitle, s_loginLine[0] ? s_loginLine : Account_Prompt());
    set_text(LogInMenu_username, accounts ? "USERNAME" : "NAME");
    set_text(LogInMenu_password, accounts ? "PASSWORD" : "SERVER");
    set_text(LogInMenu_usernameInput, s_username);
    set_text(LogInMenu_passwordInput, accounts ? password_text() : server_text());
    set_text(LogInMenu_logInContinue, "LOGIN");
    /* SPEEDRUN's (SWOS 2020's): PLAY OFFLINE and LATEST RUNS */
    if (!login_only())
        set_text(LogInMenu_OfflinelogOut, s_speedrunLogin ? "PLAY OFFLINE" : "ABOUT");
    /* The button is RANKINGS for a service with them, else SWOS 2020's NEWS (its "latest
     * runs" and a Discord link) -- hidden where the project has no news
     * (PROJECT_HIDE_SWOS2020_EXTRAS). */
    if (!login_only())
        set_text(LogInMenu_news,s_speedrunLogin ? "LATEST RUNS" : Account_Has(ACCOUNT_HAS_RANKINGS) ? "RANKINGS" : "NEWS");
    set_visible(LogInMenu_news, s_speedrunLogin || Account_Has(ACCOUNT_HAS_RANKINGS) || !PROJECT_HIDE_SWOS2020_EXTRAS);
    /* Under ABOUT: SWOS 2020 has it 8 to the left (34, the buttons above 42). */
    entry_at(LogInMenu_news)->x = entry_at(LogInMenu_OfflinelogOut)->x;
    /* SHOW PASSWORD only where there is one (the PASSWORD button switches it too: the row shows
     * which way it is before anything is typed); no live cast here. */
    entry_at(LogInMenu_showPasswordLabel)->isInvisible = accounts ? 0 : 1;
    entry_at(LogInMenu_showPassword)->isInvisible = accounts ? 0 : 1;
    entry_at(LogInMenu_liveCastLabel)->isInvisible = 1;
    entry_at(LogInMenu_liveCast)->isInvisible = 1;
    /* REGISTER, MY PASSWORD?, MY USERNAME?: the account's web pages, where it has them. */
    for (i = 0; i < 3; i++) {
        static const char *const label[3] = { "REGISTER", "MY PASSWORD?", "MY USERNAME?" };
        const char *own = Account_UrlLabel((AccountLink)i);
        set_text(LogInMenu_registerUser + i, own ? own : label[i]);
        entry_at(LogInMenu_registerUser + i)->isInvisible = Account_Url((AccountLink)i) ? 0 : 1;
    }
}

/* REMEMBER LOGIN INFO: the name is kept in SWOS.ini beside the server ([netplay] name,
 * remember_login) while the switch is on, and taken out of it when it is turned off
 * (ReportBot 0023: the switch was drawn and did nothing, so the name was typed again
 * at every start). */
static int login_password_read(char *out, size_t cap, const char *name, const char *hex);

static int32_t login_saved_load(const char *stored);

static void login_load(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    static int32_t loaded;

    if (loaded || !g_arcadeOpts)
        return;
    loaded = 1;
    s_rememberLogin = g_arcadeOpts->netplay_remember != 0;
    if (s_rememberLogin && !s_username[0])
        snprintf(s_username, sizeof s_username, "%s", g_arcadeOpts->netplay_name);   /* (as spelt there) */
    if (s_rememberLogin && !s_password[0] && !login_saved_load(g_arcadeOpts->netplay_password))
        login_password_read(s_password, sizeof s_password, s_username, g_arcadeOpts->netplay_password);
}

static void login_save(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    extern const char *g_arcadeIniPath;
    const char *name = s_rememberLogin ? s_username : "";

    if (!g_arcadeOpts)
        return;
    if (g_arcadeOpts->netplay_remember == s_rememberLogin && strcmp(g_arcadeOpts->netplay_name, name) == 0)
        return;                         /* nothing to write */
    g_arcadeOpts->netplay_remember = s_rememberLogin;
    snprintf(g_arcadeOpts->netplay_name, sizeof g_arcadeOpts->netplay_name, "%s", name);
    if (g_arcadeIniPath)
        Settings_Save(g_arcadeOpts, g_arcadeIniPath);
}

/* The remembered password: always 22 bytes (the field's width; a password shorter than that
 * padded with zeros), kept as hex in SWOS.ini.
 *
 * Where the account service takes it masked (Account_CanWrap: SWOS United's site) it is kept as
 * "w" + the password XOR a mask of this machine (login_machine_mask: its hardware secret and the
 * name) XOR the service's mask for the password (Account_PasswordMask, from a key only the
 * service and its answer to the typed password know). Nothing on this machine gives the password
 * back; LOGIN takes the machine's mask off and sends the rest, which the service unmasks
 * (Account_BeginWrapped). A refused one is forgotten, and the password asked for again.
 *
 * Elsewhere (the old site), and as SWOS.ini has it from before: XORed with a key made from the
 * name and this machine's secret -- not encryption, the code is public. Such a line is read once
 * more, and the next good log-in keeps the password the new way. A stored one that does not
 * decode (another name typed since, another machine) is dropped. */
enum { kPasswordBytes = kLoginChars, kSecretBytes = 16 };

static uint64_t mix64(uint64_t z)
{
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

/* This machine's own secret, from its hardware (src/machine_id.c); 0: none here. */
extern int MachineId_Secret(uint8_t secret[16]);

static int login_password_key(uint8_t *key, const char *name)
{
    uint8_t secret[kSecretBytes];
    uint64_t h = 0xcbf29ce484222325ull;
    const char *salt = "SWOSU login: ";
    if (!MachineId_Secret(secret))
        return 0;
    for (int i = 0; i < kSecretBytes; i++)
        h = (h ^ secret[i]) * 0x100000001b3ull;
    for (const char *c = salt; *c; c++)
        h = (h ^ (uint8_t)*c) * 0x100000001b3ull;
    for (const char *c = name; *c; c++)
        h = (h ^ (uint8_t)(*c >= 'A' && *c <= 'Z' ? *c - 'A' + 'a' : *c)) * 0x100000001b3ull;
    for (int i = 0; i < kPasswordBytes; i++)        /* (splitmix64 from there) */
        key[i] = (uint8_t)mix64(h += 0x9e3779b97f4a7c15ull);
    return 1;
}

static void login_password_store(char *hex, size_t cap, const char *name, const char *password)
{
    uint8_t key[kPasswordBytes];
    size_t len = strlen(password);
    hex[0] = 0;
    if (!name[0] || !len || len > kPasswordBytes || cap < 2 * kPasswordBytes + 1)
        return;                         /* (a longer one from before is not kept) */
    if (!login_password_key(key, name))
        return;
    for (int i = 0; i < kPasswordBytes; i++)
        snprintf(hex + 2 * i, 3, "%02x", (uint8_t)(((size_t)i < len ? (uint8_t)password[i] : 0) ^ key[i]));
}

static int login_password_read(char *out, size_t cap, const char *name, const char *hex)
{
    uint8_t key[kPasswordBytes], b[kPasswordBytes];
    int len = -1;
    if (!name[0] || strlen(hex) != 2 * kPasswordBytes || cap < kPasswordBytes + 1)
        return 0;
    if (!login_password_key(key, name))
        return 0;
    for (int i = 0; i < kPasswordBytes; i++) {
        unsigned v;
        if (sscanf(hex + 2 * i, "%2x", &v) != 1)
            return 0;
        b[i] = (uint8_t)(v ^ key[i]);
        if (b[i] == 0 && len < 0)
            len = i;
        else if (len >= 0 ? b[i] != 0 : (b[i] < ' ' || b[i] > '~'))
            return 0;                   /* (not this name's: zeros after the end, letters before it) */
    }
    if (len <= 0)
        return 0;
    memcpy(out, b, (size_t)len);
    out[len] = 0;
    return 1;
}

/* The password kept the new way, for this name ("": none) -- LOGIN with an empty field uses it. */
static char    s_savedFor[sizeof s_username];
static int32_t s_loginWrapped;          /* the log-in being checked sends the kept one */

/* This machine's mask for `name`: SHA-256("SWOSU device:" + its hardware secret + the name in
 * small letters), the first 22 bytes. 0: no secret here, or no SHA-256 in this build. */
static int login_machine_mask(uint8_t mask[kPasswordBytes], const char *name)
{
#ifdef SWOS_HTTPS
    static const char kSalt[] = "SWOSU device:";
    uint8_t text[sizeof kSalt - 1 + kSecretBytes + sizeof s_username], hash[32];
    size_t n = sizeof kSalt - 1;
    if (!MachineId_Secret(text + n))
        return 0;
    memcpy(text, kSalt, n);
    n += kSecretBytes;
    for (const char *c = name; *c && n < sizeof text; c++)
        text[n++] = (uint8_t)(*c >= 'A' && *c <= 'Z' ? *c - 'A' + 'a' : *c);
    const int ok = mbedtls_sha256(text, n, hash, 0) == 0;
    if (ok)
        memcpy(mask, hash, kPasswordBytes);
    memset(text, 0, sizeof text);
    memset(hash, 0, sizeof hash);
    return ok;
#else
    (void)mask; (void)name;
    return 0;
#endif
}

/* A "w" line in SWOS.ini: kept for the name it was saved with (login_load's). 0: not one. */
static int32_t login_saved_load(const char *stored)
{
    if (stored[0] != 'w' || strlen(stored + 1) != 2 * kPasswordBytes)
        return 0;
    snprintf(s_savedFor, sizeof s_savedFor, "%s", s_username);
    return 1;
}

static int32_t login_saved_usable(void)
{
    return s_savedFor[0] && SDL_strcasecmp(s_savedFor, s_username) == 0 && Account_CanWrap();
}

/* The kept one with this machine's mask taken off: what LOGIN sends. 0: it cannot be. */
static int32_t login_saved_wrapped(char *hex, size_t cap)
{
    extern PlatformInitOptions *g_arcadeOpts;
    uint8_t mask[kPasswordBytes];
    const char *stored = g_arcadeOpts ? g_arcadeOpts->netplay_password : "";
    if (!login_saved_usable() || stored[0] != 'w' || cap < 2 * kPasswordBytes + 1 ||
        !login_machine_mask(mask, s_username))
        return 0;
    for (int i = 0; i < kPasswordBytes; i++) {
        unsigned v;
        if (sscanf(stored + 1 + 2 * i, "%2x", &v) != 1)
            return 0;
        snprintf(hex + 2 * i, 3, "%02x", (uint8_t)(v ^ mask[i]));
    }
    memset(mask, 0, sizeof mask);
    return 1;
}

static void login_password_save(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    extern const char *g_arcadeIniPath;
    char hex[sizeof g_arcadeOpts->netplay_password];
    uint8_t mine[kPasswordBytes], site[ACCOUNT_PASSWORD_BYTES];
    const size_t len = strlen(s_password);
    if (!g_arcadeOpts)
        return;
    hex[0] = 0;
    if (!s_rememberLogin)
        s_savedFor[0] = 0;
    else if (s_loginWrapped)
        return;                         /* (logged in with the kept one: it stays as it is) */
    else if (Account_CanWrap()) {       /* the typed one the service took: kept the new way */
        s_savedFor[0] = 0;
        if (Account_PasswordMask(site) && len && len <= kPasswordBytes &&
            login_machine_mask(mine, s_username)) {
            hex[0] = 'w';
            for (int i = 0; i < kPasswordBytes; i++)
                snprintf(hex + 1 + 2 * i, 3, "%02x",
                         (uint8_t)(((size_t)i < len ? (uint8_t)s_password[i] : 0) ^ mine[i] ^ site[i]));
            snprintf(s_savedFor, sizeof s_savedFor, "%s", s_username);
        }
        memset(mine, 0, sizeof mine);
        memset(site, 0, sizeof site);
    } else
        login_password_store(hex, sizeof hex, s_username, s_password);
    if (strcmp(hex, g_arcadeOpts->netplay_password) == 0)
        return;
    snprintf(g_arcadeOpts->netplay_password, sizeof g_arcadeOpts->netplay_password, "%s", hex);
    if (g_arcadeIniPath)
        Settings_Save(g_arcadeOpts, g_arcadeIniPath);
}

static void logInMenu_OnInit(void)
{
    login_load();
    logInMenu_layout();
    /* A pad's or the keyboard's cursor starts where the next step is: on LOGIN when the name and
     * the password are both there (remembered), on PASSWORD when only the name is; else on the
     * name, the menu's own default. (The mouse goes by its pointer anyway.) */
    if (Account_Enabled() && s_username[0]) {
        extern uint8_t _currentMenu[];
        const int32_t havePassword = s_password[0] || login_saved_usable();
        ((Menu *)_currentMenu)->selectedEntry =
            entry_at(havePassword ? LogInMenu_logInContinue : LogInMenu_passwordInput);
    }
}

/* Runs every frame (the menu is flagged dos_redraw), so the toggles just follow state. */
static void login_connect(void);

static void logInMenu_OnDraw(void)
{
    if (s_checking) {                   /* LOGIN with an account: how the check is going */
        const int32_t r = Account_Poll();
        if (r > 0) {
            s_checking = 0;
            s_loginLine[0] = 0;
            if (Account_ShownName()[0] && SDL_strcasecmp(Account_ShownName(), s_username) == 0) {
                /* (the name as the account spells it: in the field, and kept so -- sent small anyway) */
                snprintf(s_username, sizeof s_username, "%s", Account_ShownName());
                login_save();
            }
            login_password_save();      /* (a password the site took: kept, while REMEMBER is on) */
            if (s_speedrunLogin) {      /* (SPEEDRUN's: logged in, on to its screens) */
                s_speedrunResult = 0;
                SetExitMenuFlag();
                return;
            }
            login_connect();
            return;
        }
        if (r < 0) {
            s_checking = 0;
            snprintf(s_loginLine, sizeof s_loginLine, "%s", Account_Error());
            fprintf(stderr, "[account] login failed: %s\n", s_loginLine[0] ? s_loginLine : "(no reason given)");
            if (s_loginWrapped && Account_WrongPassword()) {
                s_loginWrapped = 0;     /* (the kept one is no good: forgotten, the password asked for) */
                s_savedFor[0] = 0;
                login_password_save();
                snprintf(s_loginLine, sizeof s_loginLine, "SAVED PASSWORD REFUSED - TYPE IT AGAIN");
            }
        }
    }
    logInMenu_layout();
    set_text(LogInMenu_rememberLogInInfo, s_rememberLogin ? "ON" : "OFF");
    set_text(LogInMenu_showPassword, s_showPassword ? "ON" : "OFF");
    set_text(LogInMenu_liveCast, s_liveCast ? "ON" : "OFF");
}

/* The log-in form's selection moved on to `ordinal`: what a confirmed field leads to. The ENTER
 * that confirmed it is spent: held or not, it presses nothing more (the field's own handler goes
 * on to the next step itself). */
static void login_select(int ordinal)
{
    extern uint8_t _currentMenu[];
    extern uint16_t _fireResetFlag;
    ((Menu *)_currentMenu)->selectedEntry = entry_at(ordinal);
    _fireResetFlag = 1;
}

static void passwordInput_OnSelect(void);
static void logInMenuLogInContinue_OnSelect(void);

static void usernameInput_OnSelect(void)
{
    /* Typed as it comes, capitals or small (shown as typed): only how it looks -- it is sent in
     * small letters, and a good log-in puts the account's own spelling in its place. */
    InputText_SetRaw(1, 2);
    const uint16_t cancelled =
        InputText(login_cap(s_username, sizeof s_username), (uint8_t *)entry_at(LogInMenu_usernameInput));
    InputText_SetRaw(0, 0);
    login_save();
    /* A name typed and confirmed: the password is next, open to type in (a remembered one
     * there already: ENTER again logs in). */
    if (!cancelled && s_username[0] && Account_Enabled()) {
        login_select(LogInMenu_passwordInput);
        passwordInput_OnSelect();
    }
}

/* SERVER: type "host" or "host:port". Saved on the way out, so it is typed once
 * ever rather than once per session. */
static void serverInput_OnSelect(void)
{
    MenuEntry *e = entry_at(LogInMenu_passwordInput);
    const char *shown = server_text();

    /* Start from what is in force -- editing an address to change one digit is
     * the common case. */
    if (!s_server[0] && shown && shown[0])
        snprintf(s_server, sizeof s_server, "%s", shown);
    e->fg = (uintptr_t)s_server;
    InputText(sizeof s_server, (uint8_t *)e);
    e->fg = (uintptr_t)server_text();
    server_save();
}

/* PASSWORD (a project with accounts): typed as it is -- small letters, symbols -- and drawn
 * masked unless SHOW PASSWORD. */
static void passwordInput_OnSelect(void)
{
    MenuEntry *e = entry_at(LogInMenu_passwordInput);
    if (!Account_Enabled()) {
        serverInput_OnSelect();
        return;
    }
    e->fg = (uintptr_t)s_password;
    InputText_SetRaw(1, s_showPassword ? 2 : 0);
    const uint16_t cancelled = InputText(login_cap(s_password, sizeof s_password), (uint8_t *)e);
    InputText_SetRaw(0, 0);
    e->fg = (uintptr_t)password_text();
    if (!cancelled && InputText_EndedByTab()) {     /* TAB: on to LOGIN, to be pressed */
        login_select(LogInMenu_logInContinue);
        return;
    }
    /* ...and a password confirmed: logged in with it, as a web form does on ENTER */
    if (!cancelled && (s_password[0] || login_saved_usable()) && s_username[0]) {
        login_select(LogInMenu_logInContinue);
        logInMenuLogInContinue_OnSelect();
    }
}

static void showPassword_OnSelect(void)      { s_showPassword = !s_showPassword; }

static void rememberLogInInfo_OnSelect(void)
{
    s_rememberLogin = !s_rememberLogin;
    login_save();
    if (!s_rememberLogin)
        login_password_save();          /* (off: the kept password goes too) */
}
static void liveCast_OnSelect(void)          { s_liveCast = !s_liveCast; }

/* Which server to talk to. There is no account service -- the matchmaker has no
 * notion of a password, it takes a name and hands out introductions -- so LOGIN
 * connects with the username typed above and the password is not sent anywhere.
 *
 * Default is a matchmaker on this machine (scripts/run_matchmaker.sh), which is
 * what the whole local setup exists for. SWOS_MM_HOST / SWOS_MM_PORT point it
 * somewhere else without a rebuild. */
static const char *mm_host(void) { return MmClient_DefaultHost(); }
static uint16_t    mm_port(void) { return MmClient_DefaultPort(); }

/* LOGIN: start connecting, then show matchmaking. The connection is not waited
 * for here -- matchMakingMenu's OnDraw polls it and shows CONNECTING / ONLINE /
 * the failure, so a server that is not there leaves a usable menu saying so
 * rather than a frozen one. */
static void login_connect(void)
{
    char name[sizeof s_username];
    snprintf(name, sizeof name, "%s", s_username);
    name_small(name);                   /* (sent small, as to the site: the spelling is only shown) */
    MmClient_SetAccountToken(Account_MatchmakerToken(name));
    MmClient_Connect(mm_host(), mm_port(), name, NULL);
    OnlineMenus_Show(SWOS2020_MENU(matchMakingMenu));
}

static void logInMenuLogInContinue_OnSelect(void)
{
    if (s_checking)
        return;
    if (s_speedrunLogin && s_loggedInAs[0] && SDL_strcasecmp(s_username, s_loggedInAs) == 0) {
        s_speedrunResult = 0;           /* (logged in this session already, as this name) */
        login_save();
        SetExitMenuFlag();
        return;
    }
    if (Account_Enabled()) {
        /* The account first: checked off this thread, LOGIN's progress under the title. */
        char wrapped[2 * kPasswordBytes + 1];
        if (!s_username[0] || (!s_password[0] && !login_saved_usable())) {
            snprintf(s_loginLine, sizeof s_loginLine, "TYPE YOUR USERNAME AND PASSWORD");
            return;
        }
        login_save();
        snprintf(s_loginLine, sizeof s_loginLine, "CHECKING USERNAME AND PASSWORD...");
        s_loginWrapped = !s_password[0] && login_saved_wrapped(wrapped, sizeof wrapped);
        if (s_loginWrapped)
            Account_BeginWrapped(s_username, wrapped);
        else if (s_password[0])
            Account_Begin(s_username, s_password);
        else {                          /* (no secret on this machine any more: typed again) */
            snprintf(s_loginLine, sizeof s_loginLine, "TYPE YOUR USERNAME AND PASSWORD");
            return;
        }
        memset(wrapped, 0, sizeof wrapped);
        s_checking = 1;
        return;
    }
    if (!s_username[0])
        snprintf(s_username, sizeof s_username, "player");
    login_save();
    login_connect();
}

static void login_notice(const char *title, const char *text)
{
    static const char *const ok[] = { "OK" };
    MenuDialog_Show(title, text, ok, 1, 0);
}

/* ABOUT: the game's credits -- SPEEDRUN's PLAY OFFLINE; SWOS GALORE's NOTICE (nothing, as in SWOS
 * 2020) and CHALLENGES' (why a log-in), or, logged in, LOG OUT. */
static void logInMenuAbout_OnSelect(void)
{
    if (login_only()) {
        if (s_checking)
            return;
        if (!s_loggedInAs[0]) {
            if (s_speedrunLogin == LOGIN_FOR_CHALLENGES)    /* (showScenarioModeMenuLogInSkip) */
                login_notice("CHALLENGES", "LOGIN IS REQUIRED FOR THE LATEST SCENARIOS AND ONLINE FEATURES");
            return;
        }
        Account_LogOut();
        s_loggedInAs[0] = 0;
        s_speedrunResult = -1;
        SetExitMenuFlag();
        return;
    }
    if (s_speedrunLogin) {
        if (s_checking)
            return;
        s_speedrunResult = 1;
        login_save();
        SetExitMenuFlag();
        return;
    }
    CreditsMenu_Show();
}

int32_t OnlineMenus_ServerLogIn(int32_t purpose, const char *as, void (*news)(void))
{
    uint8_t *menu;
    if (!Account_Enabled())
        return 1;
    menu = MenuJson_Load(SWOS2020_MENU(logInMenu));
    if (!menu) {
        fprintf(stderr, "[online-menus] cannot show the log-in: offline\n");
        return 1;
    }
    snprintf(s_loggedInAs, sizeof s_loggedInAs, "%s", as ? as : "");
    login_load();
    if (s_loggedInAs[0])                /* (SWOS 2020 showed the logged-in player's name: as the account spells it) */
        snprintf(s_username, sizeof s_username, "%s",
                 SDL_strcasecmp(Account_ShownName(), s_loggedInAs) == 0 ? Account_ShownName() : s_loggedInAs);
    s_loginLine[0] = 0;
    s_speedrunLogin = purpose;
    s_serverNews = news;
    s_speedrunResult = -1;
    ShowMenu(menu);                     /* (offline play: no world switch, no online rules) */
    s_speedrunLogin = 0;
    s_serverNews = NULL;
    s_checking = 0;
    s_loginLine[0] = 0;
    fprintf(stderr, "[online-menus] %s log-in: %s\n", purpose == LOGIN_FOR_GALORE ? "swos galore"
            : purpose == LOGIN_FOR_CHALLENGES ? "challenges" : "speedrun",
            s_speedrunResult == 0 ? "logged in" : s_speedrunResult == 1 ? "play offline" : "left");
    return s_speedrunResult;
}

/* REGISTER, MY PASSWORD?, MY USERNAME?: the account's web pages, in the browser. */
static void open_account_page(AccountLink link)
{
    const char *url = Account_Url(link);
    if (url)
        Platform_OpenUrl(url);          /* (says so in the log when it cannot) */
}
static void registerUserMenuNews_OnSelect(void)  { open_account_page(ACCOUNT_LINK_REGISTER); }
static void registerUserMenuNews2_OnSelect(void) { open_account_page(ACCOUNT_LINK_PASSWORD); }
static void registerUserMenuNews3_OnSelect(void) { open_account_page(ACCOUNT_LINK_USERNAME); }

static void logInMenuNews_OnSelect(void)
{
    if (s_speedrunLogin == LOGIN_FOR_CHALLENGES) {          /* (showAboutScenarioMode) */
        login_notice("ABOUT CHALLENGES",
                     "CHALLENGES IS A GAME MODE WHERE YOU ACHIEVE THE OBJECTIVE OF PREDEFINED SCENARIOS.");
        return;
    }
    if (s_speedrunLogin && s_serverNews) {      /* (SWOS GALORE's MONTHLY CHART) */
        s_serverNews();
        return;
    }
    if (s_speedrunLogin) {                      /* (SPEEDRUN's LATEST RUNS: speedrun2020's screen) */
        uint8_t *news = MenuJson_Load(SWOS2020_MENU(newsMenu));
        if (news)
            ShowMenu(news);
        return;
    }
    if (Account_Has(ACCOUNT_HAS_RANKINGS))      /* (the log-in's RANKINGS, SWOS United's screen) */
        OnlineMenus_Show(SWOS2020_MENU(rankingsMenu));
    else
        OnlineMenus_Show(SWOS2020_MENU(newsMenu));
}

/* ======================================================================
 * matchMakingMenu (swos-2020/src/menus/matchMaking.mnu; handlers in mpgame.cpp)
 * ====================================================================== */
/* The lobby is redrawn from MmClient's state every frame, so these buffers hold
 * the text the menu entries point at. A MenuEntry stores a POINTER, so the
 * storage has to outlive the call that sets it -- a local would leave the menu
 * drawing freed stack. */
static char s_hostRow[MatchMakingMenu_kGS_MaxRows][MM_NAME_MAX + 8];
static char s_modeRow[MatchMakingMenu_kGS_MaxRows][16];
static char s_userRow[MatchMakingMenu_kGS_MaxRows2][MM_NAME_MAX + 4];
static char s_statusText[48];
static char s_numUsersText[24];
static char s_descText[64];

/* Which open game each visible host row stands for, so a click can resolve back
 * to a name. -1 = the row is empty. */
static int32_t s_rowGame[MatchMakingMenu_kGS_MaxRows];

/* Who is waiting on our yes or no (hostGameMessageMenu). */
static char s_joinAsker[MM_NAME_MAX];
static char s_openFor[32];          /* (an invitation: the one player this host's game is opened for) */

/* The table's colours are the menu's JSON: its header row's three boxes, and an ACTION box
 * with nothing to do (one to JOIN or ACCEPT is green). Read once, from the menu as loaded:
 * the rows are set again on every draw, a green box included. */
static uint16_t s_mmHeadColor[3] = { kGray, kGray, kGray }, s_mmActionIdle = kLightBlue;
/* A row's name and mode boxes: [0] a row with a game (or a player asking to join) in it, the
 * JSON's FIRST row; [1] an empty row, the JSON's LAST row. */
static uint16_t s_mmHostColor[2], s_mmModeColor[2];
/* The buttons under the table likewise: the JSON's colour is the one a button has when it can
 * be used (HOST MATCH with no game open, CANCEL with one, the rest when not busy); one that
 * cannot is grey. */
enum { kMmBtnSettings, kMmBtnCustomTeam, kMmBtnHost, kMmBtnCancel, kMmBtnExit, kMmBtnRankings,
       kMmBtnLeagues, kMmBtnMatchLogs, kMmBtnCount };
static uint16_t s_mmButtonColor[kMmBtnCount] = { kGreen, kGreen, kGreen, kGreen, kRed, kPurple, kPurple, kPurple };

/* Whether HOST MATCH (OPEN) and CANCEL (LEAVE) do anything now. Kept apart from their colour:
 * the handlers used to ask "is the box grey", which a menu that colours a usable button grey
 * (the JSON may) turned into a button that never answers. */
static int32_t s_mmCanHost, s_mmCanCancel;

static void mm_host_button(const char *text, int32_t enabled, int32_t usable, uint16_t color)
{
    set_entry(MatchMakingMenu_openGame, text, enabled, usable ? color : kGray);
    s_mmCanHost = usable;
}

static void mm_open_game(void);      /* (with OPEN, below) */

static void mm_cancel_button(const char *text, int32_t enabled, int32_t usable, uint16_t color)
{
    set_entry(MatchMakingMenu_cancelGame, text, enabled, usable ? color : kGray);
    s_mmCanCancel = usable;
}

static void matchMakingMenu_OnInit(void)
{
    static int32_t s_coloursRead;
    int32_t row;

    if (!s_coloursRead) {
        s_coloursRead = 1;
        s_mmHeadColor[0] = entry_at(MatchMakingMenu_host_00)->bgColor;
        s_mmHeadColor[1] = entry_at(MatchMakingMenu_mode_00)->bgColor;
        s_mmHeadColor[2] = entry_at(MatchMakingMenu_action_00)->bgColor;
        s_mmActionIdle   = entry_at(MatchMakingMenu_action_00 + 1)->bgColor;
        s_mmHostColor[0] = entry_at(MatchMakingMenu_host_00 + 1)->bgColor;
        s_mmModeColor[0] = entry_at(MatchMakingMenu_mode_00 + 1)->bgColor;
        s_mmHostColor[1] = entry_at(MatchMakingMenu_host_00 + MatchMakingMenu_kGS_MaxRows - 1)->bgColor;
        s_mmModeColor[1] = entry_at(MatchMakingMenu_mode_00 + MatchMakingMenu_kGS_MaxRows - 1)->bgColor;
        s_mmButtonColor[kMmBtnSettings]   = entry_at(MatchMakingMenu_menuSettings)->bgColor;
        s_mmButtonColor[kMmBtnCustomTeam] = entry_at(MatchMakingMenu_menuCustomTeam)->bgColor;
        s_mmButtonColor[kMmBtnHost]       = entry_at(MatchMakingMenu_openGame)->bgColor;
        s_mmButtonColor[kMmBtnCancel]     = entry_at(MatchMakingMenu_cancelGame)->bgColor;
        s_mmButtonColor[kMmBtnExit]       = entry_at(MatchMakingMenu_menuExit)->bgColor;
        s_mmButtonColor[kMmBtnRankings]   = entry_at(MatchMakingMenu_rankings)->bgColor;
        s_mmButtonColor[kMmBtnLeagues]    = entry_at(MatchMakingMenu_leagues)->bgColor;
        s_mmButtonColor[kMmBtnMatchLogs]  = entry_at(MatchMakingMenu_matchLogs)->bgColor;
    }
    for (row = 0; row < MatchMakingMenu_kGS_MaxRows; row++) {
        set_visible(MatchMakingMenu_host_00 + row, 0);
        set_visible(MatchMakingMenu_mode_00 + row, 0);
        set_visible(MatchMakingMenu_action_00 + row, 0);
        s_rowGame[row] = -1;
    }
    for (row = 0; row < MatchMakingMenu_kGS_MaxRows2; row++)
        set_visible(MatchMakingMenu_users_00 + row, 0);

    set_text(MatchMakingMenu_userName, username_shown());
    set_entry(MatchMakingMenu_menuExit, "EXIT", 1, kLightBrownWithRedFrame);
}

/* Runs every frame (the menu is flagged dos_redraw). This is also where the
 * client is pumped: there is no other per-frame hook while a menu is up, and
 * MmClient_Poll() is cheap when nothing has arrived. */
/* The open-games column's navigation. SWOS 2020 moves through this list in code, so
 * its .mnu gives the rows no neighbours at all, and every button below points UP at
 * the eighth row (action_07) -- hidden unless eight games are open, and with no links
 * of its own a dead end: a tester could see a game and not reach it (2026-09-24).
 * So the host rows are a column: each down to the next, the last down to the
 * buttons, and the buttons up into its bottom. A hidden row is passed over along its
 * own link (MenuProc), so UP from the buttons lands on the lowest game actually
 * listed, and with none listed it stays where it is. Every draw, because coming
 * back from SETTINGS restores the menu from its template. */
static void matchMaking_link_list(void)
{
    const int32_t last = MatchMakingMenu_host_00 + MatchMakingMenu_kGS_MaxRows - 1;
    int32_t row;
    for (row = 0; row < MatchMakingMenu_kGS_MaxRows; row++) {
        MenuEntry *e = entry_at(MatchMakingMenu_host_00 + row);
        e->leftEntry  = -1;
        e->rightEntry = -1;
        e->upEntry    = (int8_t)(row > 0 ? MatchMakingMenu_host_00 + row - 1 : -1);
        e->downEntry  = (int8_t)(row < MatchMakingMenu_kGS_MaxRows - 1
                                     ? MatchMakingMenu_host_00 + row + 1
                                     : MatchMakingMenu_openGame);
        e->directionLeft = e->directionRight = e->directionUp = e->directionDown = -1;
    }
    entry_at(MatchMakingMenu_menuSettings)->upEntry = (int8_t)last;
    entry_at(MatchMakingMenu_openGame)->upEntry     = (int8_t)last;
    entry_at(MatchMakingMenu_rankings)->upEntry     = (int8_t)last;
}

/* RANKINGS, LEAGUES, MATCH LOGS: only a service with them (online_account.h). Set on every
 * draw: coming back from SETTINGS restores the menu from its template.
 *
 * Where the entries stand is the menu's JSON (swos2020/matchMakingMenu.json), nothing here:
 * the nine buttons in three columns centred under the header (13, 110, 207; SWOS 2020's .mnu
 * had them hard against the right edge, from 34 to 312 -- ReportBot 0035), the line of help
 * above them, and "N PLAYERS" in a box ending 8 short of 312, the last pixel of the 336-wide
 * screen, where the font's trailing column fell off it and took the final letter with it. */
static void matchMaking_layout(void)
{
    entry_at(MatchMakingMenu_rankings)->isInvisible  = Account_Has(ACCOUNT_HAS_RANKINGS) ? 0 : 1;
    entry_at(MatchMakingMenu_leagues)->isInvisible   = Account_Has(ACCOUNT_HAS_LEAGUES) ? 0 : 1;
    entry_at(MatchMakingMenu_matchLogs)->isInvisible = Account_Has(ACCOUNT_HAS_MATCH_LOGS) ? 0 : 1;
}

static void matchMakingMenu_OnDraw(void)
{
    const MmUser *users;
    const MmGame *games;
    const MmGameInfo *gi;
    int32_t numUsers = 0, numGames = 0, row;
    MmState state;
    char who[MM_NAME_MAX];

    matchMaking_layout();

    /* Every row's text and visibility is rebuilt below each frame, but these two
     * were set only in onInit -- so coming back from SETTINGS, which restores this
     * menu from its template, left the player's name and the EXIT button blank.
     * Re-applied here, first, so the early return below cannot skip them. (A fork's own
     * MATCH MAKING lays them out itself.) */
    if (!FORK_HOOK(ownsMatchMaking)) {
        set_text(MatchMakingMenu_userName, username_shown());
        set_entry(MatchMakingMenu_menuExit, "EXIT", 1, kLightBrownWithRedFrame);
        matchMaking_link_list();
    }

    MmClient_Poll();
    state = MmClient_State();

    /* Someone is asking to join OUR game: ask, the way SWOS 2020 does, rather
     * than accepting for the player. One-shot, so the prompt opens once per
     * request however many frames it takes to answer. SWOS_MM_AUTO=host answers
     * it for a test -- there is nobody to press the button on either machine. */
    if (MmClient_TakeJoinRequest(who, sizeof who)) {
        const int32_t allowed = Account_JoinAllowed(who);
        snprintf(s_joinAsker, sizeof s_joinAsker, "%s", who);
        if (allowed && FORK_HOOK(joinRequested))
            online_menus_fork()->joinRequested(who);
        if (!allowed) {
            /* not this game's player (a league or cup match's opponent alone), or banned from it: refused */
            fprintf(stderr, "[mm] refusing '%s': not allowed in this game\n", s_joinAsker);
            MmClient_Eject(s_joinAsker);
            s_joinAsker[0] = '\0';
        } else if (s_openFor[0] && SDL_strcasecmp(who, s_openFor) == 0) {
            /* the player this game was opened for (an invitation) has accepted: no second question */
            fprintf(stderr, "[mm] the invited player has accepted\n");
            MmClient_Approve(s_joinAsker);
            s_joinAsker[0] = '\0';
        } else if (s_mmAuto == MM_AUTO_HOST) {
            if (mm_auto_is_peer(s_joinAsker))
                MmClient_Approve(s_joinAsker);
            else
                fprintf(stderr, "[mm-auto] not approving '%s': waiting for '%s'\n",
                        s_joinAsker, getenv("SWOS_MM_AUTO_PEER"));
            s_joinAsker[0] = '\0';
        } else if (FORK_HOOK(ownsMatchMaking)) {
            s_joinAsker[0] = '\0';     /* (a fork's MATCH MAKING shows the asker itself: SWOS 2020's table) */
        } else {
            OnlineMenus_Show(SWOS2020_MENU(hostGameMessageMenu));
            return;
        }
    }

    /* SWOS_MM_AUTO=host|join: press OPEN, or pick the first game on offer, as
     * soon as the server answers. Two machines, no hands -- this is how a match
     * gets played through real matchmaking without a player at each end
     * (docs/NETPLAY.md 7). It does nothing unless the variable is set. */
    if (state == MM_CONNECTED && s_mmAuto != MM_AUTO_OFF && !MmClient_GameInfo()) {
        int32_t n = 0;
        const MmGame *open = MmClient_OpenGames(&n);
        if (s_mmAuto == MM_AUTO_HOST) {
            if (!s_mmAutoDone) { mm_open_game(); s_mmAutoDone = 1; }
        } else {
            int32_t g;
            for (g = 0; g < n; g++)
                if (mm_auto_is_peer(open[g].owner)) {
                    if (FORK_HOOK(autoJoining))
                        online_menus_fork()->autoJoining(open[g].owner);
                    MmClient_JoinGame(open[g].owner);
                    break;
                }
        }
    }

    if (FORK_HOOK(ownsMatchMaking)) {            /* the rest of the menu is the fork's */
        if (FORK_HOOK(matchMakingDraw))
            online_menus_fork()->matchMakingDraw();
        if (MmClient_StartInfo())
            OnlineMenus_StartMatchFromMatchmaking();
        return;
    }
    if (MmClient_TakeRemoved())
        set_entry(MatchMakingMenu_desc, "THE HOST LEFT THE GAME", 0, 0);

    switch (state) {
    case MM_CONNECTING:
        snprintf(s_statusText, sizeof s_statusText, "CONNECTING");
        break;
    case MM_CONNECTED:
        snprintf(s_statusText, sizeof s_statusText, "ONLINE");
        break;
    case MM_FAILED:
        snprintf(s_statusText, sizeof s_statusText, "%s", MmClient_FailureText());
        break;
    default:
        snprintf(s_statusText, sizeof s_statusText, "OFFLINE");
        break;
    }
    set_text(MatchMakingMenu_connectionStatus, s_statusText);

    users = MmClient_Users(&numUsers);
    games = MmClient_OpenGames(&numGames);
    gi    = MmClient_GameInfo();

    snprintf(s_numUsersText, sizeof s_numUsersText, "%d ONLINE", numUsers);
    set_text(MatchMakingMenu_numOfUsers, state == MM_CONNECTED ? s_numUsersText : "");

    /* The open games, one per host row. */
    for (row = 0; row < MatchMakingMenu_kGS_MaxRows; row++) {
        int32_t hasGame = (state == MM_CONNECTED) && (row < numGames);
        s_rowGame[row] = hasGame ? row : -1;
        if (hasGame) {
            snprintf(s_hostRow[row], sizeof s_hostRow[row], "%s", games[row].owner);
            snprintf(s_modeRow[row], sizeof s_modeRow[row], "FRIENDLY");
            set_text(MatchMakingMenu_host_00 + row, s_hostRow[row]);
            set_text(MatchMakingMenu_mode_00 + row, s_modeRow[row]);
        }
        set_visible(MatchMakingMenu_host_00 + row, hasGame);
        set_visible(MatchMakingMenu_mode_00 + row, hasGame);
        set_visible(MatchMakingMenu_action_00 + row, 0);
    }

    /* Who else is on. */
    for (row = 0; row < MatchMakingMenu_kGS_MaxRows2; row++) {
        int32_t hasUser = (state == MM_CONNECTED) && (row < numUsers);
        if (hasUser) {
            snprintf(s_userRow[row], sizeof s_userRow[row], "%s", users[row].name);
            set_text(MatchMakingMenu_users_00 + row, s_userRow[row]);
        }
        set_visible(MatchMakingMenu_users_00 + row, hasUser);
    }

    /* The description line and what the two buttons can do, from where we are. */
    if (state != MM_CONNECTED) {
        set_entry(MatchMakingMenu_desc,
                  state == MM_CONNECTING ? "CONNECTING TO SERVER" : "SERVER NOT CONNECTED", 0, 0);
        mm_host_button("OPEN", 0, 0, kGray);
        mm_cancel_button("LEAVE", 0, 0, kGray);
    } else if (gi) {
        if (gi->numRequested > 0)
            snprintf(s_descText, sizeof s_descText, "%s WANTS TO JOIN", gi->requested[0].name);
        else if (gi->numJoined > 0)
            snprintf(s_descText, sizeof s_descText, "%s JOINED - STARTING", gi->joined[0].name);
        else
            snprintf(s_descText, sizeof s_descText, "WAITING FOR AN OPPONENT");
        set_entry(MatchMakingMenu_desc, s_descText, 0, 0);
        mm_host_button("OPEN", 0, 0, kGray);
        mm_cancel_button("LEAVE", 1, 1, kLightBrownWithRedFrame);
    } else {
        set_entry(MatchMakingMenu_desc,
                  numGames ? "PICK A GAME, OR OPEN YOUR OWN" : "OPEN A GAME AND WAIT", 0, 0);
        mm_host_button("OPEN", 1, 1, kLightBrownWithRedFrame);
        mm_cancel_button("LEAVE", 0, 0, kGray);
    }

    /* The server has paired us with somebody: hand over to the match. */
    if (MmClient_StartInfo())
        OnlineMenus_StartMatchFromMatchmaking();
}

/* ======================================================================
 * hostGameMessageMenu -- "X wants to play. Yes or no?"
 * ======================================================================
 * The host decides. Accepting sends APPROVE, which the server turns into the
 * START both peers need; refusing ejects them and leaves the game open for
 * somebody else. Either way the lobby is what we return to.
 * ====================================================================== */
static char s_joinPrompt[64];
/* The same two-button prompt asks the host's question too: which style the game it is
 * about to OPEN plays (matchMaking_openGame_onSelect). */
static int32_t s_askStyle;

static void lobby_nav(int32_t ordinal, int32_t left, int32_t right, int32_t up, int32_t down);

static int32_t s_openMode;          /* (what OPEN's game counts for: below) */

static void hostGameMessageMenu_OnInit(void)
{
    if (getenv("SWOS_INVITE_FAKE")) {   /* (the menu editor's scene: an invitation's style question) */
        s_askStyle = 1;
        s_openMode = LOBBY_MODE_RANKED;
        snprintf(s_openFor, sizeof s_openFor, "TESTPLAYER");
    }
    {   /* (a fork's CHOOSE GAMEPLAY puts icon wells on the buttons -- not for the other questions) */
        extern void ModApi_SetMenuIconWell(int32_t entry, int32_t on);
        extern void ModApi_SetMenuIconPixels(int32_t entry, const uint8_t *idx, int32_t w, int32_t h);
        static const int32_t buttons[3] = { HostGameMessageMenu_button1, HostGameMessageMenu_button2,
                                            HostGameMessageMenu_button3 };
        for (int32_t i = 0; i < 3; i++) {
            ModApi_SetMenuIconWell(buttons[i], 0);
            ModApi_SetMenuIconPixels(buttons[i], NULL, 0, 0);
        }
    }
    if (s_askStyle && FORK_HOOK(hostStyleLayout) && online_menus_fork()->hostStyleLayout()) {
        set_text(HostGameMessageMenu_exit,     "EXIT");
        return;                         /* (a fork's CHOOSE GAMEPLAY) */
    }
    if (s_askStyle) {
        set_text(HostGameMessageMenu_header,   "HOST A GAME");
        set_text(HostGameMessageMenu_message1, "WHICH GAMEPLAY?");
        set_text(HostGameMessageMenu_message2, "WHOEVER JOINS PLAYS IT TOO");
        set_text(HostGameMessageMenu_message3, "");
        set_entry(HostGameMessageMenu_button1, "AMIGA (50FPS)", 1, kLightBrownWithRedFrame);
        set_entry(HostGameMessageMenu_button2, "PC (70FPS)", 1, kLightBrownWithRedFrame);
        if (Gameplay_Offered(Gameplay_Hosted60())) {
            /* The third, OpenSWOS's own (scripts/import_swos2020_menus.py EXTRA_ENTRIES): the
             * 60 fps style a host can ask for. */
            set_entry(HostGameMessageMenu_button3, "XBLA (60FPS)", 1, kLightBrownWithRedFrame);
            set_visible(HostGameMessageMenu_button3, 1);
            lobby_nav(HostGameMessageMenu_button2, -1, -1, HostGameMessageMenu_button1, HostGameMessageMenu_button3);
            lobby_nav(HostGameMessageMenu_button3, -1, -1, HostGameMessageMenu_button2, HostGameMessageMenu_exit);
            lobby_nav(HostGameMessageMenu_exit, -1, -1, HostGameMessageMenu_button3, -1);
        } else {                        /* (no 60 fps style is offered: dos_mode.h) */
            set_visible(HostGameMessageMenu_button3, 0);
            lobby_nav(HostGameMessageMenu_button2, -1, -1, HostGameMessageMenu_button1, HostGameMessageMenu_exit);
            lobby_nav(HostGameMessageMenu_exit, -1, -1, HostGameMessageMenu_button2, -1);
        }
        set_text(HostGameMessageMenu_exit,     "EXIT");
        return;
    }
    set_visible(HostGameMessageMenu_button3, 0);
    lobby_nav(HostGameMessageMenu_button2, -1, -1, HostGameMessageMenu_button1, HostGameMessageMenu_exit);
    lobby_nav(HostGameMessageMenu_exit, -1, -1, HostGameMessageMenu_button2, -1);
    snprintf(s_joinPrompt, sizeof s_joinPrompt, "%s WANTS TO PLAY", s_joinAsker);
    set_text(HostGameMessageMenu_header,   "A CHALLENGER");
    set_text(HostGameMessageMenu_message1, s_joinPrompt);
    set_text(HostGameMessageMenu_message2, "");
    set_text(HostGameMessageMenu_message3, "");
    set_entry(HostGameMessageMenu_button1, "ACCEPT", 1, kLightBrownWithRedFrame);
    set_entry(HostGameMessageMenu_button2, "REFUSE", 1, kLightBrownWithRedFrame);
    set_text(HostGameMessageMenu_exit,     "EXIT");
}

/* The lobby is not being drawn while this prompt is up, and its OnDraw is what
 * pumps the client -- so this one has to, or the connection would time out
 * exactly while the player is deciding. */
/* OPEN's question answered: the style, as OPTIONS would set it (saved), then the game. */
static int32_t s_openMode;          /* (defined with OPEN's game below: what it counts for) */

/* The style question of an invitation to a ranked match: a style whose ranking has the two too far
 * apart is no answer -- its button grey, its handler locked. (XBLA opens a friendly: host_in_style.
 * Not known yet counts as allowed, as in the list; asked about meanwhile.) */
static int32_t style_fits(int style)
{
    extern int32_t Srn_MayPlay(const char *name, int32_t style);
    return !s_openFor[0] || s_openMode != LOBBY_MODE_RANKED || style == GAMEPLAY_XBLA ||
           Srn_MayPlay(s_openFor, style);
}

static void style_buttons_fit(void)
{
    extern void Srn_Frame(uint32_t styles);
    const uint16_t open = FORK_HOOK(hostStyleLayout) ? kGreen : kLightBrownWithRedFrame;
    if (!s_openFor[0] || s_openMode != LOBBY_MODE_RANKED)
        return;
    Srn_Frame(1u << GAMEPLAY_AMIGA | 1u << GAMEPLAY_DOS);
    entry_at(HostGameMessageMenu_button1)->bgColor = style_fits(GAMEPLAY_AMIGA) ? open : kGray;
    entry_at(HostGameMessageMenu_button2)->bgColor = style_fits(GAMEPLAY_DOS) ? open : kGray;
}

static void hostGameMessageMenu_OnDraw(void)
{
    MmClient_Poll();
    if (MmClient_State() != MM_CONNECTED)
        SetExitMenuFlag();          /* nothing left to accept */
    if (s_askStyle)
        style_buttons_fit();
}

/* Host a game on the matchmaker, with what it is for everyone's list (MODE):
 * "U1;<GAMEPLAY_*>;<LOBBY_MODE_*>", read back by online_menus_fork.inc game_mode. */
static void mm_open_game(void)
{
    char data[MM_GAME_DATA_MAX];
    const char *opp = s_openMode == LOBBY_MODE_LEAGUE ? Account_MatchOpponent() : s_openFor[0] ? s_openFor : NULL;
    if (opp && opp[0])                  /* (";<the one player it is for>": mm_may_join; cut at the data's end) */
        snprintf(data, sizeof data, "U1;%d;%d;%s", (int)_gGameplayStyle, (int)s_openMode, opp);
    else
        snprintf(data, sizeof data, "U1;%d;%d", (int)_gGameplayStyle, (int)s_openMode);
    MmClient_CreateGame(data);
}

/* Whether this player may ask to join a game (SWOS 2020's check at JOIN): a league or cup match
 * names the one player it is for ("U1;<style>;<mode>;<player>", mm_open_game), and anyone else is
 * not let in -- whatever the host's game would say. The name may have been cut at the data's
 * end: then as far as it goes. A game without one (any other, or an older host's): yes.
 * `allowed` gets the player it is for. */
static int32_t mm_may_join(const MmGame *g, char *allowed, uint32_t cap)
{
    const char *me = MmClient_UserName(), *p = g->data;
    int32_t semis = 0;
    uint32_t n;
    allowed[0] = '\0';
    if (strncmp(p, "U1;", 3) != 0)
        return 1;
    for (; *p && semis < 3; p++)
        semis += *p == ';';
    if (semis < 3 || !*p)
        return 1;
    snprintf(allowed, cap, "%s", p);
    n = (uint32_t)strlen(p);
    if (!me || SDL_strcasecmp(me, p) == 0)
        return 1;
    return strlen(g->data) >= MM_GAME_DATA_MAX - 1 && SDL_strncasecmp(me, p, n) == 0;
}

static void host_in_style(int style)
{
    extern void GameplayStyle_Set(int style, int persist);
    s_askStyle = 0;
    GameplayStyle_Set(style, 1);
    /* XBLA's ranking is 8 (SWOS 2020's XBOX ranking, united_matches.c asks and reports it), but
     * ranked XBLA matches are not open yet: until they are, XBLA hosts a friendly here. A league
     * or cup leg the site has in ranking 8 does not come through here (Account_ChosenStyle). */
    if (style == GAMEPLAY_XBLA && s_openMode != LOBBY_MODE_FRIENDLY) {
        fprintf(stderr, "[mm] XBLA: a friendly -- its ranking is not played for yet\n");
        s_openMode = LOBBY_MODE_FRIENDLY;
    }
    fprintf(stderr, "[mm] hosting a %s game\n", Gameplay_StyleName(style));
    mm_open_game();
    SetExitMenuFlag();
}

static void hostGameMessageMenu_button1_OnSelect(void)   /* ACCEPT */
{
    if (s_askStyle) {
        if (style_fits(GAMEPLAY_AMIGA))
            host_in_style(GAMEPLAY_AMIGA);
        return;
    }
    if (s_joinAsker[0])
        MmClient_Approve(s_joinAsker);
    s_joinAsker[0] = '\0';
    SetExitMenuFlag();
}

static void hostGameMessageMenu_button2_OnSelect(void)   /* REFUSE */
{
    if (s_askStyle) {
        if (style_fits(GAMEPLAY_DOS))
            host_in_style(GAMEPLAY_DOS);
        return;
    }
    if (s_joinAsker[0])
        MmClient_Eject(s_joinAsker);
    s_joinAsker[0] = '\0';
    SetExitMenuFlag();
}

static void hostGameMessageMenu_button3_OnSelect(void)   /* only for the style question */
{
    if (s_askStyle && Gameplay_Offered(Gameplay_Hosted60()))
        host_in_style(Gameplay_Hosted60());
}

/* ======================================================================
 * The handoff: matchmaking is over, connect to the peer
 * ======================================================================
 * The server has paired us and given us the other player's addresses. From here
 * the server is out of the loop and the two of us talk directly: both punch to all
 * of the other's addresses over p2p_link (docs/NETPLAY.md sections 6 and 7), then
 * the lobby (mpGameSetupMenu below) sets the match up and the match is played. */

static char s_matchStatus[64];
static char s_matchPeer[MM_NAME_MAX];   /* the opponent, for the status when the link falls back to the relay */
static int32_t s_matchPlayer;      /* 1 = we created the game, 2 = we joined */
static char    s_myName[MM_NAME_MAX];

void OnlineMenus_StartMatchFromMatchmaking(void)
{
    const MmStartInfo *st = MmClient_StartInfo();
    if (!st)
        return;

    /* Take it once: this runs from a per-frame draw, and without clearing it we
     * would try to connect again on every one of them. */
    MmClient_ClearStart();

    s_matchPlayer  = st->playerNumber;
    /* Our login name, for the lobby's player column: read it before the disconnect
     * below forgets it. */
    snprintf(s_myName, sizeof s_myName, "%s", MmClient_UserName());

    /* NAT traversal: BOTH peers punch to all of the other's candidates at once.
     * Neither hosts -- a peer that only listens is unreachable from behind a
     * router, because a NAT lets a datagram in only after one has gone out to
     * that address. The player number decides who is player 1 and nothing else.
     *
     * The local port is the one the matchmaker saw us on, so the mapping its own
     * traffic already opened is the one the peer's packets arrive through -- and
     * that is exactly why the matchmaker's OWN SOCKET HAS TO GO FIRST. It still
     * holds that port; binding it fails while it is open, and the link quietly
     * takes the next one instead (kJoinPortTries). The peer is then punching to
     * the port the server saw, one below the one we are listening on, and
     * NOTHING ever arrives -- on either side, since both do it. Measured across
     * two machines: Windows on :61166 punched at :51977 while the Mac sat on
     * :51978 punching at :61165.
     *
     * So: copy what is needed out of the client's state, close it, then punch. */
    /*
     * A RELAYED match (include/relay_proto.h) is the same thing with one candidate:
     * the server. Both players register there with the token and send it
     * everything; it forwards to the other. p2p_link and GGPO each see one peer at
     * one address, and never learn that the address is the server's. */
    {
        char  addrs[MM_MAX_PEER_ADDRS][MM_ADDR_TEXT_MAX];
        const char *list[MM_MAX_PEER_ADDRS];
        char  peerName[MM_NAME_MAX];
        uint16_t localPort = st->localPort;
        int32_t i, n = 0;
        int32_t relay = st->relay;

        if (relay) {
            snprintf(addrs[0], sizeof addrs[0], "%s", st->relayAddr);
            list[0] = addrs[0];
            n = 1;
            P2PLink_SetRelay(st->relayToken, st->playerNumber);
            P2PLink_SetRelayFallback(0, 0, NULL);
        } else {
#ifdef SWOS_WASM_BUILD
            /* A browser reaches nothing but the server (its datagrams are WebSocket
             * messages to it), so a match the server does not relay cannot be played:
             * n stays 0 and the waiting screen says why. */
            P2PLink_SetRelay(0, 0);
            snprintf(peerName, sizeof peerName, "%s", st->peerName);
            MmClient_Disconnect();
            st = NULL;
            snprintf(s_matchStatus, sizeof s_matchStatus, "THIS SERVER CANNOT RELAY A BROWSER GAME");
            OnlineMenus_Show(SWOS2020_MENU(mpWaitingMenu));
            return;
#endif
            for (i = 0; i < st->numAddrs && i < MM_MAX_PEER_ADDRS; i++) {
                snprintf(addrs[n], sizeof addrs[n], "%s", st->addrs[i]);
                list[n] = addrs[n];
                n++;
            }
            /* Not relayed -- but the link still needs to know which player it is: with
             * several candidate addresses the two sides settle on player 1's path. */
            P2PLink_SetRelay(0, st->playerNumber);
            /* And if the server made a session to fall back to (RELAYFB:), the link
             * moves to it when the direct punch gets no round trip (p2p_link.c). */
            P2PLink_SetRelayFallback(st->relayFallbackToken, st->playerNumber, st->serverAddr);
        }
        snprintf(peerName, sizeof peerName, "%s", st->peerName);
        snprintf(s_matchPeer, sizeof s_matchPeer, "%s", st->peerName);
        P2PLink_SetServer(st->serverAddr);  /* the lobby asks it about the two teams (team_proto.h) */
        /* ... and, with this key, for each match's random numbers (seed_proto.h, issue #28) */
        NetplayLobby_SetMatchKey(st->hasMatchKey ? st->matchKey : NULL);

        /* The lobby is done with; from here the two of us talk directly. */
        MmClient_Disconnect();
        MatchRecord_SetArrangedByServer(1);     /* [netplay] record = server records it */
        st = NULL;      /* it pointed into what that just cleared */

        if (n == 0 || P2PLink_Punch(list, n, localPort) != 0)
            snprintf(s_matchStatus, sizeof s_matchStatus, "NO WAY TO REACH %s", peerName);
        else if (relay)
            snprintf(s_matchStatus, sizeof s_matchStatus, "CONNECTING TO %s VIA THE SERVER",
                     peerName);
        else
            snprintf(s_matchStatus, sizeof s_matchStatus, "CONNECTING TO %s (%d route%s)",
                     peerName, n, n == 1 ? "" : "s");
    }

    OnlineMenus_Show(SWOS2020_MENU(mpWaitingMenu));

    /* Back on MATCH MAKING: the lobby was left, or the link never came. The connection to the server
     * went to make room for the link (above): log in again, or the player is left with a list
     * that says DISCONNECTED. */
    if (MmClient_State() == MM_IDLE && s_myName[0]) {
        MmClient_SetAccountToken(Account_MatchmakerToken(s_myName));
        MmClient_Connect(mm_host(), mm_port(), s_myName, NULL);
    }
}

const char *OnlineMenus_MatchStatus(void)
{
    return s_matchStatus;
}

/* ======================================================================
 * mpWaitingMenu -- until the two players are connected
 * ====================================================================== */
static char s_waitLine[80];

/* SWOS 2020's menu has ACCEPT and DENY and an empty header, all without a handler there too (its
 * own OnInit is empty): here they stood as two buttons nothing could press over a wait that
 * did not end, which read as a question nobody could answer (reported 2026-12-09). The header
 * says what the screen is; the two buttons are not shown. */
static char s_waitLine2[64];

static void mpWaitingMenu_OnInit(void)
{
    s_waitLine2[0] = '\0';
    set_text(MpWaitingMenu_message2, s_waitLine2);
    set_text(MpWaitingMenu_header, "CONNECTING");
    set_visible(MpWaitingMenu_mpAccept, 0);
    set_visible(MpWaitingMenu_mpDeny, 0);
    entry_at(MpWaitingMenu_mpAccept)->isDisabled = 1;
    entry_at(MpWaitingMenu_mpDeny)->isDisabled = 1;
}

/* Connected and the input delay agreed: into the lobby. It returns when the match has
 * been played or somebody has left, and either way this menu is done too. */
static void mpWaitingMenu_OnDraw(void)
{
    P2PLinkState st;

    P2PLink_Poll();
    st = P2PLink_State();

    if (st == P2P_CONNECTED && P2PLink_AgreedDelay() >= 0) {
        /* the lobby (its player column, the match chat, the other player's screen) shows the name as
         * the account spells it; the matchmaker's is in small letters (login_connect) */
        const char *shown = Account_ShownName();
        OnlineMenus_EnterLobby(s_matchPlayer,
                               shown && shown[0] && SDL_strcasecmp(shown, s_myName) == 0 ? shown : s_myName);
        SetExitMenuFlag();
        return;
    }

    switch (st) {
    case P2P_CONNECTED: {
        int32_t ping = P2PLink_PingMs();
        if (ping >= 0)
            snprintf(s_waitLine, sizeof s_waitLine, "CONNECTED TO %s - %d MS",
                     P2PLink_PeerText(), ping);
        else
            snprintf(s_waitLine, sizeof s_waitLine, "CONNECTED TO %s", P2PLink_PeerText());
        break;
    }
    case P2P_HOSTING:
    case P2P_JOINING:
        /* The direct punch failed and the link moved to the server (p2p_link.c,
         * relay_fallback): say so, rather than the route count it gave up on. */
        if (P2PLink_FellBackToRelay() && !strstr(s_matchStatus, "VIA THE SERVER"))
            snprintf(s_matchStatus, sizeof s_matchStatus, "CONNECTING TO %s VIA THE SERVER",
                     s_matchPeer);
        snprintf(s_waitLine, sizeof s_waitLine, "%s", s_matchStatus);
        break;
    case P2P_FAILED: {
        /* Why, not just that: a refused handshake (two gameplay styles) looked
         * exactly like a firewall here, and cost a morning's test run. */
        const char *line1, *line2;
        P2PLink_FailureText(P2PLink_Failure(), &line1, &line2);
        snprintf(s_waitLine, sizeof s_waitLine, "%s", line1[0] ? line1 : "CONNECTION FAILED");
        snprintf(s_waitLine2, sizeof s_waitLine2, "%s", line2);    /* (what to do about it) */
        break;
    }
    default:
        snprintf(s_waitLine, sizeof s_waitLine, "%s", s_matchStatus);
        break;
    }
    if (st != P2P_FAILED)
        s_waitLine2[0] = '\0';
    set_text(MpWaitingMenu_message1, s_waitLine);
    set_text(MpWaitingMenu_message2, s_waitLine2);
}

static void mpWaiting_menuExit_OnSelect(void)
{
    P2PLink_Close();
    SetExitMenuFlag();
}

/* ======================================================================
 * mpGameSetupMenu -- the lobby (swos-2020/src/menus/mpGameSetup.mnu)
 * ======================================================================
 * The protocol is src/netplay_lobby.c; this is only its face. Row 01 is player 1
 * (the host, the top team), row 02 player 2. A player can change their own row --
 * TEAMS opens the game's team list, TACTICS steps through the formations and the
 * USER tactics, GO says ready -- and the host the rules on the right. START needs
 * both GO lights on.
 *
 * Kept from SWOS 2020's screen: the columns, the rules, the latency, START and
 * CANCEL. Hidden until they exist here: the location flags, the ranked and
 * tournament modes, the team database choice, cup legs, the chat and the live
 * cast. */

/* The team list is a MENU of its own, modal, and while it is up nothing calls this
 * screen's onDraw -- so nothing would poll the link, and the other player would
 * see this one go quiet and drop the connection after six seconds. The frame hook
 * keeps it breathing: Platform_VBlank runs it on every frame of every menu. */
static void lobby_frame_hook(void)
{
    P2PLink_Poll();
    MatchReport_Poll();
    MatchPrediction_Poll();         /* the last match's report crosses while the lobby is up */
}

/* Test knobs for looking at the lobby without a pad (docs/NETPLAY.md, "The lobby"):
 * SWOS_LOBBY_TEAM=<file>:<ordinal> in hex picks a team as the lobby opens,
 * SWOS_LOBBY_READY=1 says ready -- as it opens, and again each time it comes back
 * after a match -- SWOS_LOBBY_START=1 has the host press START the moment it can, and
 * SWOS_LOBBY_MATCHES=N has both leave the game after N matches, the host once the lobby
 * is back up and the joiner when the host has gone. SWOS_LOBBY_SWITCHES=<hex> sets the
 * host's switches (NETPLAY_SW_*, netplay_match.h). */
static int32_t s_lobbyAgain;        /* run_live_match: show the lobby again, for a rematch */
static int32_t s_lobbyMatches;      /* matches played from this lobby */
static int32_t s_testReady;         /* SWOS_LOBBY_READY: say ready once the lobby is open */
static int32_t s_matchEndedEarly;   /* the last match was cut short: its notice says why */

static void lineup_test_swap(void);    /* SWOS_LOBBY_LINEUP_SWAP, beside the TACTICS screen */
static void lineup_test_kit(void);     /* SWOS_LOBBY_KIT, as the UNIFORM screen would choose */
static void lineup_screen(int32_t uniformFirst);   /* the team screen, from TEAMS and TACTICS */
static void custom_tactics_warning(void);   /* after the team screen, a ranked match (SWOS 2020) */

static void lobby_test_knobs(void)
{
    extern uint8_t _teamFileBuffer[];
    const char *team = getenv("SWOS_LOBBY_TEAM");
    const char *cup = getenv("SWOS_LOBBY_CUP");     /* host: <legs>:<1 ET+PEN | 2 PEN ONLY> */
    const char *sw = getenv("SWOS_LOBBY_SWITCHES"); /* host: NETPLAY_SW_* in hex */
    const char *say = getenv("SWOS_LOBBY_SAY");     /* a chat line, said as the lobby opens */
    const char *mode = getenv("SWOS_LOBBY_MODE");   /* host: what OPEN's choice would have been */
    unsigned file, ordinal, legs, tie, mask;

    if (say && say[0])
        (void)NetplayLobby_Say(say);
#if SWOS_LOBBY_CHAT_DYNAMIC_FONT
    if (getenv("SWOS_LOBBY_CHAT_OPEN")) {           /* the chat field open, for SWOS_KEY_SCRIPT to type */
        extern void OnlineMenus_LobbyChatOpen(void);
        OnlineMenus_LobbyChatOpen();
    }
#endif
    if (getenv("SWOS_LOBBY_EXTRA_DELAY"))           /* FRAME DELAY +: this player's extra frames */
        NetplayLobby_SetExtraDelay(atoi(getenv("SWOS_LOBBY_EXTRA_DELAY")));

    if (mode && NetplayLobby_IsHost()) {
        LobbyRules r = *NetplayLobby_Rules();
        r.mode = (uint16_t)(!strcmp(mode, "ranked") ? LOBBY_MODE_RANKED :
                            !strcmp(mode, "league") ? LOBBY_MODE_LEAGUE : LOBBY_MODE_FRIENDLY);
        NetplayLobby_SetRules(&r);
    }

    if (sw && NetplayLobby_IsHost() && sscanf(sw, "%x", &mask) == 1) {
        LobbyRules r = *NetplayLobby_Rules();
        r.switches = (uint16_t)mask;
        NetplayLobby_SetRules(&r);
    }

    if (cup && NetplayLobby_IsHost() && sscanf(cup, "%u:%u", &legs, &tie) == 2) {
        LobbyRules r = *NetplayLobby_Rules();
        r.legs = (uint16_t)legs;
        r.tieBreak = (uint16_t)tie;
        NetplayLobby_SetRules(&r);
    }

    if (team && sscanf(team, "%x:%x", &file, &ordinal) == 2 && LoadTeamFile((uint16_t)file) == 0) {
        uint16_t count = *(uint16_t *)_teamFileBuffer, i;     /* host-native count, then records */
        TeamFileEx *rec = (TeamFileEx *)(_teamFileBuffer + 2);
        for (i = 0; i < count; i++) {
            if (rec[i].team.countryNumber == file && rec[i].team.teamOrdinal == ordinal) {
                lobby_pick_team(&rec[i]);
                lineup_test_swap();
                lineup_test_kit();
                if (getenv("SWOS_LOBBY_KITS_WARNING")) {    /* (a test: the screen, this team on both sides) */
                    KitLook k[2];
                    KitArt_FromTeam(&rec[i].team, 0, &k[0]);
                    KitArt_FromTeam(&rec[i].team, 1, &k[1]);
                    (void)kits_warning(k);
                }
                break;
            }
        }
    }
    s_testReady = getenv("SWOS_LOBBY_READY") != NULL;
}

/* SWOS_LOBBY_READY and SWOS_LOBBY_MATCHES, from the lobby's draw. */
static void lobby_test_draw(LobbyState st)
{
    const char *matches = getenv("SWOS_LOBBY_MATCHES");

    if (s_testReady && st == LOBBY_OPEN) {     /* (until it takes: the joiner's before the host's rules
                                                 * have come is turned down, NetplayLobby_SetReady) */
        NetplayLobby_SetReady(1);
        if (getenv("SWOS_LOBBY_READY")[0] != 'k' &&      /* (keep: again whenever it is taken down) */
            NetplayLobby_Player(NetplayLobby_LocalPlayer())->ready)
            s_testReady = 0;
    }
    static uint32_t openSince;
    static int32_t openAfter = -1;      /* the matches played when openSince was taken */
    if (st != LOBBY_OPEN || openAfter != s_lobbyMatches) {
        openSince = 0;                  /* (a match is played without this draw: reset here) */
        openAfter = s_lobbyMatches;
    }
    if (st != LOBBY_OPEN)
        openSince = 0;
    else if (!openSince)
        openSince = SDL_GetTicks() | 1u;
    /* The host leaves once the lobby has been back up for three seconds -- long enough
     * for the joiner to be back too, and for a capture to see the screen -- and the last
     * match's report has crossed both ways. SWOS_LOBBY_LINGER_MS: longer (a service's
     * requests after the match: a fork's results to its site). */
    const char *linger = getenv("SWOS_LOBBY_LINGER_MS");
    const uint32_t stay = linger ? (uint32_t)atoi(linger) : 3000;
    if (matches && s_lobbyMatches >= atoi(matches) &&
        (st == LOBBY_FAILED ||
         (st == LOBBY_OPEN && NetplayLobby_IsHost() && SDL_GetTicks() - openSince > stay &&
          !MatchReport_Pending()))) {
        printf("[lobby] %d match%s played; leaving (%s)\n", s_lobbyMatches,
               s_lobbyMatches == 1 ? "" : "es", st == LOBBY_FAILED ? NetplayLobby_Notice() : "host");
        fflush(stdout);
        MatchReport_Flush(20000);
        Account_LobbyClosed();          /* (as leaving does: a service's last requests) */
        P2PLink_Close();
        exit(0);
    }
}

/* The lobby, for as long as the two players stay in it: after every match it comes
 * back, reconnecting to the same player (run_live_match), until one of them leaves. */
static int32_t s_peerTold;           /* Account_LobbyPeer has had the other player's name */
static int32_t s_openMode;          /* LOBBY_MODE_*: what OPEN's game counts for (online_account.h) */

void OnlineMenus_EnterLobby(int32_t player, const char *name)
{
    OnlineMenus_Init();
    if (FORK_HOOK(lobbyEntered))
        online_menus_fork()->lobbyEntered(player);
    NetplayLobby_Begin(player, name);
    if (player == 1 && s_openMode != LOBBY_MODE_FRIENDLY) {    /* what OPEN's game counts for */
        LobbyRules r = *NetplayLobby_Rules();
        r.mode = (uint16_t)s_openMode;
        NetplayLobby_SetRules(&r);
    }
    s_peerTold = 0;
    s_lastTeamTried = 0;
    Account_LobbyOpened(player == 1);
    lobby_test_knobs();
    s_lobbyMatches = 0;
    do {
        s_lobbyAgain = 0;
        OnlineMenus_Show(SWOS2020_MENU(mpGameSetupMenu));
    } while (s_lobbyAgain);
    MatchReport_Poll();
    MatchPrediction_Poll();
    MatchReport_Finish();       /* the other player's half, if it came, before the link goes */
    Account_LobbyClosed();      /* (a service's last word on this lobby's matches) */
    if (FORK_HOOK(lobbyLeft))
        online_menus_fork()->lobbyLeft();
    NetplayLobby_End();
    P2PLink_Close();
    Platform_SetFrameHook(NULL);
    {
        /* Back to this player's own style, if the game was the other player's
         * (p2p_link.c link_connected). Only here, where the lobby is left: the link
         * also closes before every match, and switching back then would play the
         * match in a different style from the host's. */
        extern void GameplayStyle_GiveBack(void);
        GameplayStyle_GiveBack();
    }
}

static char s_lobbyHeader[40], s_lobbyStyle[24], s_lobbyConn[24], s_lobbyPing[16];
static char s_lobbyActivity[64];
static char s_rowName[2][LOBBY_NAME_MAX + 1];
static char s_rowTeam[2][18];
static char s_rowTactic[2][10];
static char s_ruleMin[8], s_ruleMax[8], s_ruleDelay[12];

/* The ordinal of this machine's entry in the column whose header row is `column00`. */
static int32_t my_row(int32_t column00)    { return column00 + NetplayLobby_LocalPlayer(); }

static void lobby_hide(int32_t ordinal)    { set_visible(ordinal, 0); }

static const char *tactic_name(const LobbyPlayer *p, char *buf, uint32_t cap)
{
    extern void *_tacticsStringTable[];
    extern uint8_t _teamTacticsUSERA[], _teamTacticsUSERB[], _teamTacticsUSERC[];
    extern uint8_t _teamTacticsUSERD[], _teamTacticsUSERE[], _teamTacticsUSERF[];
    static uint8_t *const slots[6] = {
        _teamTacticsUSERA, _teamTacticsUSERB, _teamTacticsUSERC,
        _teamTacticsUSERD, _teamTacticsUSERE, _teamTacticsUSERF,
    };
    const char *name;

    if (!p->hasTeam)
        return "-";
    if (p->tactic < TACTIC_USER_A)
        name = (const char *)_tacticsStringTable[p->tactic];
    else if (p == NetplayLobby_Player(NetplayLobby_LocalPlayer()))
        name = (const char *)slots[p->tactic - TACTIC_USER_A];     /* our own slot, as it is */
    else
        name = (const char *)p->userTactic.name;                   /* theirs, as sent */
    snprintf(buf, cap, "%.9s", name);
    return buf;
}

static const char *pitch_name(uint16_t pitch)
{
    extern const char _aRandom[], _aFrozen[], _aMuddy[], _aWet[], _aSoft[];
    extern const char _aNormal[], _aDry[], _aHard[];
    static const char *const names[7] = { _aFrozen, _aMuddy, _aWet, _aSoft, _aNormal, _aDry, _aHard };
    return pitch < 7 ? names[pitch] : _aRandom;
}

/* The CUP row: SWOS 2020's legOptStr / etPenStr, with the leg a two-leg tie is on. */
static const char *legs_name(const LobbyRules *r)
{
    if (r->legs == 1)
        return "1 LEG";
    if (r->legs == 2)
        return r->leg == 2 ? "2ND LEG" : "2 LEGS";
    return "OFF";
}

static const char *tie_name(const LobbyRules *r)
{
    if (r->legs == 0)
        return "-";
    return r->tieBreak == LOBBY_TIE_PEN_ONLY ? "PEN ONLY" : "ET + PEN";
}

static const char *length_name(uint16_t length)
{
    extern const char _a3Mins[], _a5Mins[], _a7Mins[], _a10Mins[];
    static const char *const names[4] = { _a3Mins, _a5Mins, _a7Mins, _a10Mins };
    return names[length < 4 ? length : 0];
}

/* Where the cursor goes from an entry. SWOS 2020 wires this screen in code too
 * (setEntry in mpGameSetupMenu_OnDraw): the .mnu gives most of these entries no
 * neighbours at all, and a direction with none goes nowhere. A disabled or hidden
 * neighbour is passed over along ITS link in the same direction (MenuProc), so one
 * layout serves both players: the joiner's DOWN runs through the host's rules to
 * CANCEL. */
/* The host's switches (netplay_match.h) are not shown: the host always plays with all of them
 * on (NetplayLobby_Begin), so the rows SWOS 2020's screen got for them (scripts/import_swos2020_menus.py)
 * and SWOS 2020's LIVE CAST URL button stay hidden, and the CHAT title runs across both (the
 * menu's JSON). */
static const int32_t s_hiddenSwitchRows[] = {
    MpGameSetupMenu_switchShortPressesLabel,  MpGameSetupMenu_switchShortPresses,
    MpGameSetupMenu_switchKickoffSyncLabel,   MpGameSetupMenu_switchKickoffSync,
    MpGameSetupMenu_switchCardsInjuriesLabel, MpGameSetupMenu_switchCardsInjuries,
};

/* The left half under the players is the CHAT (SWOS 2020's lobby chat). */
enum { CHAT_ROWS = 12 };                /* chatMsg00..11: a line is two rows, its name and its text */
static int32_t  s_chatScroll;           /* lines back from the newest */
static int32_t  s_chatMore;             /* older ones above the rows: UP has somewhere to go */
static uint32_t s_chatSeen;             /* NetplayLobby_ChatSerial when last drawn */
#if !SWOS_LOBBY_CHAT_DYNAMIC_FONT
static char     s_chatRow[CHAT_ROWS][LOBBY_CHAT_TEXT + 1];     /* (the game's font: chat_style.h) */
/* The line typed in the game's font, with the game's editor (InputText): SWOS 2020's field, 28
 * characters. Not LOBBY_CHAT_TEXT -- with the chat font on elsewhere that is 100, and InputText
 * takes at most 98: firing on the chat bar halted the game (panic 0x1197, Redhair's lobby,
 * 2026-11-21). */
enum { LOBBY_TYPED_CHARS = 28 };
static char     s_chatInput[LOBBY_TYPED_CHARS + 1];
#endif


static void lobby_nav(int32_t ordinal, int32_t left, int32_t right, int32_t up, int32_t down)
{
    MenuEntry *e = entry_at(ordinal);
    e->leftEntry  = (int8_t)left;
    e->rightEntry = (int8_t)right;
    e->upEntry    = (int8_t)up;
    e->downEntry  = (int8_t)down;
    e->directionLeft = e->directionRight = e->directionUp = e->directionDown = -1;
}

/* What this screen hides, labels and links. Applied on EVERY draw, not once in onInit:
 * coming back from the team list restores the menu from its template -- every entry
 * visible again, the column headers blank -- and there is no onReturn to redo it in. */
/* The table's colours are the menu's JSON (swos2020/mpGameSetupMenu.json): each cell's own colour,
 * read once from the menu as loaded -- LOC. and a name, TEAMS and TACTICS with a team, GO not ready;
 * the header row's five -- and the cell's "state_colors" for the rest (MenuExtras_StateColor):
 *   LOC. / PLAYERS  "empty" nobody in the row yet, or gone; "own" this player's row
 *   TEAMS / TACTICS "noteam" no team yet; "other" the other player's row (grey); "empty" as above (grey);
 *                   TEAMS flat or a button by "state_flat" too: "noteam", "team", "other", "empty"
 *   GO              "ready"; "other" / "otherready" the other player's (grey); "empty" as above (grey)
 *   START           its own colour when it can be pressed; "inactive" when not (grey)
 * A state the JSON does not give: as before (the cell's own colour; grey, green). The first player row's
 * cells (_01) are the rules for both rows. */
static struct {
    uint16_t head[5];                   /* LOC., PLAYERS, TEAMS, TACTICS, GO */
    uint16_t loc[2], player[2], team[2], tactic[2], go[2];
    uint16_t start;                     /* START when it can be pressed ("inactive": grey) */
} s_lobbyCol = { { kGray, kGray, kGray, kGray, kGray }, { kPurple, kPurple }, { kPurple, kPurple },
                 { kLightBrownWithYellowFrame, kLightBrownWithYellowFrame },
                 { kLightBrownWithYellowFrame, kLightBrownWithYellowFrame }, { kRed, kRed }, kRed };

/* Every other entry the code colours: its colour is the JSON's too (read once with the table's),
 * and one that cannot be used now -- a rule only the host may change, FRAME DELAY at its limit --
 * its "inactive" state (grey). */
static uint16_t s_lobbyBase[MpGameSetupMenu_numEntries];

static int32_t s_lobbyTeamFlat;         /* TEAMS' own flat (the menu's), for a state "state_flat" does not give */

static void lobby_read_colours(void)
{
    static int32_t s_read;
    static const int32_t head[5] = { MpGameSetupMenu_location_00, MpGameSetupMenu_cPlayers_00,
        MpGameSetupMenu_teams_00, MpGameSetupMenu_tactics_00, MpGameSetupMenu_go_00 };
    int32_t i;
    if (s_read)
        return;
    s_read = 1;
    for (i = 0; i < 5; i++)
        s_lobbyCol.head[i] = entry_at(head[i])->bgColor;
    for (i = 0; i < 2; i++) {
        s_lobbyCol.loc[i]    = entry_at(MpGameSetupMenu_location_01 + i)->bgColor;
        s_lobbyCol.player[i] = entry_at(MpGameSetupMenu_cPlayers_01 + i)->bgColor;
        s_lobbyCol.team[i]   = entry_at(MpGameSetupMenu_teams_01 + i)->bgColor;
        s_lobbyCol.tactic[i] = entry_at(MpGameSetupMenu_tactics_01 + i)->bgColor;
        s_lobbyCol.go[i]     = entry_at(MpGameSetupMenu_go_01 + i)->bgColor;
    }
    s_lobbyCol.start = entry_at(MpGameSetupMenu_start)->bgColor;
    {
        extern int32_t MenuExtras_Flat(const MenuEntry *ent);
        s_lobbyTeamFlat = MenuExtras_Flat(entry_at(MpGameSetupMenu_teams_01));
    }
    for (i = 0; i < MpGameSetupMenu_numEntries; i++)
        s_lobbyBase[i] = entry_at(i)->bgColor;
}

/* A cell's colour in a state: its "state_colors" entry, else `fallback`. */
static uint16_t lobby_state_colour(int32_t ordinal, const char *state, uint16_t fallback)
{
    extern int32_t MenuExtras_StateColor(int32_t ordinal, const char *state, int32_t fallback);
    return (uint16_t)MenuExtras_StateColor(ordinal, state, fallback);
}

/* An entry's colour: the JSON's when it can be used, else its "inactive" one. */
static uint16_t lobby_colour(int32_t ordinal, int32_t active)
{
    return active ? s_lobbyBase[ordinal] : lobby_state_colour(ordinal, "inactive", kGray);
}

/* DOWN from the player's row (and from KICK-OFF) goes through the rules, and where those are locked --
 * the joiner's, a league match's -- it ended on nothing: only the name led down. Then to the player's
 * own FRAME DELAY, or with that at rest to the chat (not CANCEL: lobby_layout). Once every entry's
 * state is set. */
static void lobby_ways_down(int32_t row)
{
    extern int32_t MenuSystem_Way(int32_t ordinal, int32_t d);
    static const int32_t to[] = { MpGameSetupMenu_ggpoFrameDelayInc, MpGameSetupMenu_ggpoFrameDelayDec,
                                  MpGameSetupMenu_scrollUp, MpGameSetupMenu_inputChatMsg };
    const int32_t from[] = { MpGameSetupMenu_teams_00 + row, MpGameSetupMenu_tactics_00 + row,
                             MpGameSetupMenu_go_00 + row, MpGameSetupMenu_kickOffBack1 };
    for (size_t i = 0; i < sizeof from / sizeof from[0]; i++)
        for (size_t k = 0; MenuSystem_Way(from[i], 2) < 0 && k < sizeof to / sizeof to[0]; k++)
            if (!entry_at(to[k])->isInvisible && !entry_at(to[k])->isDisabled)
                entry_at(from[i])->downEntry = (int8_t)to[k];
    /* (and up from GAME LENGTH, with no team yet: past CUP's right half and TACTICS, both locked) */
    if (MenuSystem_Way(MpGameSetupMenu_gameLength1, 0) < 0)
        entry_at(MpGameSetupMenu_gameLength1)->upEntry = (int8_t)MpGameSetupMenu_legOpt1;
    /* RIGHT while the other player is on the way back after a match, or the link is gone: this
     * player's row is locked, and the way through it ended in nothing. To the chat's line, from
     * there on to CANCEL, and round. */
    {
        const LobbyState st = NetplayLobby_State();
        const int32_t across[] = { from[0], from[1], from[2], MpGameSetupMenu_cancel };
        if (st == LOBBY_RECONNECTING || st == LOBBY_FAILED)
            for (size_t i = 0; i < sizeof across / sizeof across[0]; i++)
                if (MenuSystem_Way(across[i], 1) < 0)
                    entry_at(across[i])->rightEntry = (int8_t)MpGameSetupMenu_inputChatMsg;
    }
}

static int32_t lobby_can_start(void);

static void lobby_layout(void)
{
    int32_t i;
    int32_t row = NetplayLobby_LocalPlayer();       /* 1 or 2: our row */
    int32_t teams = MpGameSetupMenu_teams_00 + row;
    int32_t tactics = MpGameSetupMenu_tactics_00 + row;
    int32_t go = MpGameSetupMenu_go_00 + row;

    lobby_nav(teams,   -1,      tactics, -1, MpGameSetupMenu_legOpt1);
    lobby_nav(tactics, teams,   go,      -1, MpGameSetupMenu_etPen1);
    lobby_nav(go,      tactics, -1,      -1, MpGameSetupMenu_etPen1);
    /* DOWN from GO: the host, once START can be pressed, straight to it; the joiner (no START) to
     * his own FRAME DELAY +, and on from there to nothing -- never CANCEL. The way through the rules
     * the joiner cannot change ended on CANCEL, and one more fire called the match off. */
    if (NetplayLobby_IsHost()) {
        if (lobby_can_start())
            entry_at(go)->downEntry = (int8_t)MpGameSetupMenu_start;
    } else {
        entry_at(go)->downEntry = (int8_t)MpGameSetupMenu_ggpoFrameDelayInc;
    }
    lobby_nav(MpGameSetupMenu_legOpt1, -1, MpGameSetupMenu_etPen1, teams, MpGameSetupMenu_gameLength1);
    lobby_nav(MpGameSetupMenu_etPen1, MpGameSetupMenu_legOpt1, -1, tactics, MpGameSetupMenu_gameLength1);
    lobby_nav(MpGameSetupMenu_gameLength1, -1, -1, MpGameSetupMenu_etPen1, MpGameSetupMenu_pitchType1);
    lobby_nav(MpGameSetupMenu_pitchType1,  -1, -1, MpGameSetupMenu_gameLength1, MpGameSetupMenu_minSubs1);
    lobby_nav(MpGameSetupMenu_minSubs1, -1, MpGameSetupMenu_maxSubs1,
              MpGameSetupMenu_pitchType1, MpGameSetupMenu_kickOffBack1);
    lobby_nav(MpGameSetupMenu_maxSubs1, MpGameSetupMenu_minSubs1, -1,
              MpGameSetupMenu_pitchType1, MpGameSetupMenu_kickOffBack1);
    /* KICK-OFF (its label, then the button), between SUBSTITUTES and FRAME DELAY */
    lobby_nav(MpGameSetupMenu_kickOffBack1, -1, -1, MpGameSetupMenu_minSubs1, MpGameSetupMenu_ggpoFrameDelay_);
    /* FRAME DELAY: each player's own - and + (the value between puts it back to AUTO). */
    lobby_nav(MpGameSetupMenu_ggpoFrameDelayDec, -1, MpGameSetupMenu_ggpoFrameDelay_,
              MpGameSetupMenu_kickOffBack1, MpGameSetupMenu_cancel);
    lobby_nav(MpGameSetupMenu_ggpoFrameDelay_, MpGameSetupMenu_ggpoFrameDelayDec,
              MpGameSetupMenu_ggpoFrameDelayInc, MpGameSetupMenu_kickOffBack1, MpGameSetupMenu_start);
    lobby_nav(MpGameSetupMenu_ggpoFrameDelayInc, MpGameSetupMenu_ggpoFrameDelay_, -1,
              MpGameSetupMenu_kickOffBack1, MpGameSetupMenu_start);
    lobby_nav(MpGameSetupMenu_cancel, -1, MpGameSetupMenu_start, MpGameSetupMenu_ggpoFrameDelayDec, -1);
    lobby_nav(MpGameSetupMenu_start, MpGameSetupMenu_cancel, -1, MpGameSetupMenu_ggpoFrameDelayInc, -1);

    /* The chat under our row: the two arrows down its right edge, then the line to type in;
     * the rules' LEFT comes back to them. */
    lobby_nav(MpGameSetupMenu_scrollUp, -1, MpGameSetupMenu_gameLength1,
              teams, MpGameSetupMenu_scrollDown);
    lobby_nav(MpGameSetupMenu_scrollDown, -1, MpGameSetupMenu_minSubs1,
              MpGameSetupMenu_scrollUp, MpGameSetupMenu_inputChatMsg);
    lobby_nav(MpGameSetupMenu_inputChatMsg, -1, MpGameSetupMenu_cancel,
              MpGameSetupMenu_scrollDown, -1);
    entry_at(MpGameSetupMenu_legOpt1)->leftEntry = -1;
    entry_at(MpGameSetupMenu_gameLength1)->leftEntry = (int8_t)MpGameSetupMenu_scrollUp;
    entry_at(MpGameSetupMenu_pitchType1)->leftEntry = (int8_t)MpGameSetupMenu_scrollUp;
    entry_at(MpGameSetupMenu_minSubs1)->leftEntry = (int8_t)MpGameSetupMenu_scrollDown;
    entry_at(MpGameSetupMenu_kickOffBack1)->leftEntry = (int8_t)MpGameSetupMenu_scrollDown;
    entry_at(MpGameSetupMenu_cancel)->leftEntry = (int8_t)MpGameSetupMenu_inputChatMsg;
    for (i = 0; i < (int32_t)(sizeof s_hiddenSwitchRows / sizeof s_hiddenSwitchRows[0]); i++)
        lobby_hide(s_hiddenSwitchRows[i]);
    lobby_hide(MpGameSetupMenu_liveCastUrlBtn);

    lobby_hide(MpGameSetupMenu_teamDB);
    lobby_hide(MpGameSetupMenu_latency);
    lobby_hide(MpGameSetupMenu_latencyPercent);
    for (i = 0; i < MpGameSetupMenu_kGS_MaxRows; i++)
        lobby_hide(MpGameSetupMenu_location_00 + i);
    lobby_hide(MpGameSetupMenu_rankedMode1Label);
    lobby_hide(MpGameSetupMenu_rankedModeOption1);
    lobby_hide(MpGameSetupMenu_teamDB1Label);
    lobby_hide(MpGameSetupMenu_teamDB1);
    lobby_hide(MpGameSetupMenu_matchInfo);
    set_entry(MpGameSetupMenu_chatLabel, "CHAT", 0, s_lobbyBase[MpGameSetupMenu_chatLabel]);
    /* The arrows: SWOS 2020 draws its own; here, small boxes with the direction in them. */
    entry_at(MpGameSetupMenu_scrollUp)->background = ENTRY_FRAME_AND_BACK_COLOR;
    entry_at(MpGameSetupMenu_scrollDown)->background = ENTRY_FRAME_AND_BACK_COLOR;
    set_entry(MpGameSetupMenu_scrollUp, "+", 1, kRed);
    set_entry(MpGameSetupMenu_scrollDown, "-", 1, kRed);
#if SWOS_LOBBY_CHAT_DYNAMIC_FONT
    set_text(MpGameSetupMenu_inputChatMsg, "");     /* (drawn in the chat font: OnlineMenus_DrawOverlay) */
#else
    set_text(MpGameSetupMenu_inputChatMsg, s_chatInput);
#endif

    set_entry(MpGameSetupMenu_cPlayers_00, "PLAYERS", 0, s_lobbyCol.head[1]);
    set_entry(MpGameSetupMenu_teams_00,    "TEAMS",   0, s_lobbyCol.head[2]);
    set_entry(MpGameSetupMenu_tactics_00,  "TACTICS", 0, s_lobbyCol.head[3]);
    set_entry(MpGameSetupMenu_go_00,       "GO",      0, s_lobbyCol.head[4]);
    set_text(MpGameSetupMenu_latencyLabel, "LATENCY:");
    set_entry(MpGameSetupMenu_gameStyle1, "", 0, s_lobbyBase[MpGameSetupMenu_gameStyle1]);   /* the link already made both agree */
}

/* ---- the chat ---- */

enum { kWhiteText2 = 2, kGreenText = 14, kYellowText = 15, kLeftAligned = 1 << 15 };

/* The chat's two arrows: each there only while it does something. One that goes from under the cursor
 * hands it to the other. (Hidden, the ways through them lead on: lobby_layout.) */
static void chat_arrows(void)
{
    extern uint8_t _currentMenu[];
    Menu *menu = (Menu *)_currentMenu;
    MenuEntry *up = entry_at(MpGameSetupMenu_scrollUp), *down = entry_at(MpGameSetupMenu_scrollDown);
    set_visible(MpGameSetupMenu_scrollUp, s_chatMore);
    set_visible(MpGameSetupMenu_scrollDown, s_chatScroll > 0);
    /* (LEFT from the rules: the arrow beside them, else the other, else the line to type in) */
    const int32_t line = MpGameSetupMenu_inputChatMsg;
    const int32_t high = !up->isInvisible ? MpGameSetupMenu_scrollUp : !down->isInvisible ? MpGameSetupMenu_scrollDown : line;
    const int32_t low  = !down->isInvisible ? MpGameSetupMenu_scrollDown : high;
    entry_at(MpGameSetupMenu_gameLength1)->leftEntry  = entry_at(MpGameSetupMenu_pitchType1)->leftEntry   = (int8_t)high;
    entry_at(MpGameSetupMenu_minSubs1)->leftEntry     = entry_at(MpGameSetupMenu_kickOffBack1)->leftEntry = (int8_t)low;
    if ((menu->selectedEntry == up && up->isInvisible) || (menu->selectedEntry == down && down->isInvisible))
        menu->selectedEntry = entry_at(high);
}

#if SWOS_LOBBY_CHAT_DYNAMIC_FONT
/* The chat's rows (chatMsg00..11) and its field (inputChatMsg) keep their boxes but draw no
 * text of the game's font: lobby_chat_overlay draws the lines over them in the chat font --
 * small letters, accents, sharp at the window's size (chat_font.h). */
static void chat_draw(void)
{
    int32_t i;
    if (NetplayLobby_ChatSerial() != s_chatSeen) {      /* a new line: back to the newest */
        s_chatSeen = NetplayLobby_ChatSerial();
        s_chatScroll = 0;
    }
    if (s_chatScroll > NetplayLobby_ChatCount() - 1)
        s_chatScroll = NetplayLobby_ChatCount() > 1 ? NetplayLobby_ChatCount() - 1 : 0;
    for (i = MpGameSetupMenu_chatMsg00; i <= MpGameSetupMenu_chatMsg11; i++)
        entry_at(i)->fg = (uintptr_t)"";
    chat_arrows();
}

static int32_t lobby_on_screen(void);
static void mpGameSetupMenu_OnInit(void);

/* "<name>: " -- a player's name, or "Player N" while theirs has not arrived yet. */
static void lobby_chat_name(char *out, uint32_t cap, int32_t who)
{
    const int32_t player = who == LOBBY_CHAT_ME ? NetplayLobby_LocalPlayer() : 3 - NetplayLobby_LocalPlayer();
    const LobbyPlayer *p = (player == 1 || player == 2) ? NetplayLobby_Player(player) : NULL;
    if (p && p->name[0])
        snprintf(out, cap, "%s: ", p->name);
    else
        snprintf(out, cap, "Player %d: ", (int)player);
}

/* The chat over the lobby: the lines in the rows' box, newest at the bottom (UP goes back),
 * wrapped, each its sayer then what they said -- the bot's yellow when someone arrives, green
 * otherwise (SWOS 2020's colours); and the field: the line being typed, with its caret. */
void OnlineMenus_DrawOverlay(void)
{
    if (!Gfx_InFrame() || !lobby_on_screen())
        return;
    const MenuEntry *top = entry_at(MpGameSetupMenu_chatMsg00), *bot = entry_at(MpGameSetupMenu_chatMsg11);
    const MenuEntry *field = entry_at(MpGameSetupMenu_inputChatMsg);
    float px, py, pw, ph;
    Gfx_PictureRect(&px, &py, &pw, &ph);
    if (pw <= 0.0f || ph <= 0.0f || _screen_width <= 0 || _screen_height <= 0)
        return;
    const float sx = pw / _screen_width, sy = ph / _screen_height;
    int32_t size = (int32_t)(sy * 7.0f + 0.5f);          /* the game's small text's size, sharp */
    if (size < 10) size = 10;
    if (size > 64) size = 64;
    const GfxSpace space = Gfx_Space();
    const GfxBlend blend = Gfx_Blend();
    Gfx_SetSpace(GFX_SPACE_OUTPUT);
    Gfx_SetBlend(GFX_BLEND_ALPHA);
    if (ChatFont_Prepare(size) != 0) {
        Gfx_SetBlend(blend);
        Gfx_SetSpace(space);
        return;
    }
    const float lh = (float)ChatFont_LineHeight(), pad = SDL_floorf(size * 0.3f);
    const float ax = px + (_menu_draw_x_offset + top->x) * sx + pad, ay = py + top->y * sy;
    const float aw = top->dwWidth * sx - 2 * pad, ah = (bot->y + bot->dwHeight - top->y) * sy;
    const SDL_Color white = { 255, 255, 255, 255 }, meCol = { 120, 200, 255, 255 }, themCol = { 255, 214, 90, 255 },
                    botName = { 190, 190, 190, 255 }, green = { 110, 230, 110, 255 }, yellow = { 255, 230, 80, 255 },
                    shadow = { 0, 0, 0, 200 };
    const float sh = size >= 24 ? 2.0f : 1.0f;

    /* Rows, from the newest line up, s_chatScroll lines back. */
    enum { MAX_ROWS = 24 };
    struct { const LobbyChatLine *l; int32_t first, from, to; } rows[MAX_ROWS];
    int32_t nrows = 0, more = 0, maxRows = (int32_t)(ah / lh);
    if (maxRows > MAX_ROWS) maxRows = MAX_ROWS;
    for (int32_t li = NetplayLobby_ChatCount() - 1 - s_chatScroll; li >= 0 && nrows < maxRows; li--) {
        const LobbyChatLine *l = NetplayLobby_ChatLine(li);
        char who[LOBBY_NAME_MAX + 16];
        int32_t starts[8], ends[8], nw = 0, at = 0;
        const int32_t len = (int32_t)strlen(l->text);
        if (l->who == LOBBY_CHAT_BOT)
            snprintf(who, sizeof who, "Jon Hare (bot): ");
        else
            lobby_chat_name(who, sizeof who, l->who);
        const float nameW = ChatFont_Measure(who, -1);
        while (at < len && nw < 8) {                    /* wrapped at a space when it can be */
            const float room = aw - (nw == 0 ? nameW : 0.0f);
            int32_t i = at, lastSpace = -1;
            while (i < len) {
                int32_t used;
                ChatFont_NextChar(l->text + i, len - i, &used);
                if (ChatFont_Measure(l->text + at, i + used - at) > room)
                    break;
                if (l->text[i] == ' ')
                    lastSpace = i;
                i += used;
            }
            if (i < len && lastSpace > at)
                i = lastSpace;
            if (i == at) {
                int32_t used;
                ChatFont_NextChar(l->text + at, len - at, &used);
                i = at + used;
            }
            starts[nw] = at;
            ends[nw++] = i;
            at = i;
            while (at < len && l->text[at] == ' ')
                at++;
        }
        if (nw == 0) {                                   /* (an empty line still has its name) */
            starts[0] = ends[0] = 0;
            nw = 1;
        }
        for (int32_t w = nw - 1; w >= 0 && nrows < maxRows; w--) {
            rows[nrows].l = l;
            rows[nrows].first = w == 0;
            rows[nrows].from = starts[w];
            rows[nrows].to = ends[w];
            nrows++;
            more = w > 0 || li > 0;
        }
    }
    s_chatMore = nrows == maxRows && more;
    float y = ay + ah - lh;
    for (int32_t r = 0; r < nrows; r++, y -= lh) {
        const LobbyChatLine *l = rows[r].l;
        float x = ax;
        if (rows[r].first) {
            char who[LOBBY_NAME_MAX + 16];
            if (l->who == LOBBY_CHAT_BOT)
                snprintf(who, sizeof who, "Jon Hare (bot): ");
            else
                lobby_chat_name(who, sizeof who, l->who);
            ChatFont_Draw(x + sh, y + sh, who, -1, shadow);
            ChatFont_Draw(x, y, who, -1, l->who == LOBBY_CHAT_BOT ? botName :
                                         l->who == LOBBY_CHAT_ME ? meCol : themCol);
            x += ChatFont_Measure(who, -1);
        }
        const SDL_Color col = l->who != LOBBY_CHAT_BOT ? white : strstr(l->text, "CONNECTED") ? yellow : green;
        ChatFont_Draw(x + sh, y + sh, l->text + rows[r].from, rows[r].to - rows[r].from, shadow);
        ChatFont_Draw(x, y, l->text + rows[r].from, rows[r].to - rows[r].from, col);
    }

    /* The field: what is being typed (its end, when longer than the box), and the caret. */
    if (ChatLine_IsOpen()) {
        const float fx = px + (_menu_draw_x_offset + field->x) * sx + pad, fw = field->dwWidth * sx - 2 * pad;
        const float fy = py + field->y * sy + (field->dwHeight * sy - lh) / 2;
        const char *t = ChatLine_Text();
        while (*t && ChatFont_Measure(t, -1) > fw - size * 0.5f) {
            int32_t used;
            ChatFont_NextChar(t, -1, &used);
            t += used;
        }
        ChatFont_Draw(fx + sh, fy + sh, t, -1, shadow);
        ChatFont_Draw(fx, fy, t, -1, white);
        if ((SDL_GetTicks() / 500) & 1) {
            const SDL_FRect caret = { fx + ChatFont_Measure(t, -1) + 1.0f, fy + lh * 0.1f, sh, lh * 0.8f };
            Gfx_FillRect(&caret, white);
        }
    }
    Gfx_SetBlend(blend);
    Gfx_SetSpace(space);
}
#else   /* the game's own font (chat_style.h): the rows hold the text, two to a line */

static void chat_row_n(int32_t row, const char *text, int32_t len, uint16_t color)
{
    MenuEntry *e = entry_at(MpGameSetupMenu_chatMsg00 + row);
    snprintf(s_chatRow[row], sizeof s_chatRow[row], "%.*s", (int)len, text);
    e->fg = (uintptr_t)s_chatRow[row];
    e->stringFlags = (uint16_t)(kLeftAligned | color);
}

static void chat_row(int32_t row, const char *text, uint16_t color)
{
    chat_row_n(row, text, (int32_t)strlen(text), color);
}

/* How much of a line one row takes. The font's letters are not one width, and a line's length is
 * counted in letters: 28 wide ones (a controller's name in USING ..., from this game or the other
 * player's) ran out of the chat's column into MATCH's. Cut at a space where one is; the rest goes
 * onto the next row. */
static int32_t chat_fits(const char *text)
{
    extern int32_t ModApi_TextWidth(const char *text, int32_t small);
    const int32_t room = (int32_t)entry_at(MpGameSetupMenu_chatMsg00)->dwWidth - 3, len = (int32_t)strlen(text);
    char part[LOBBY_CHAT_TEXT + 1];
    int32_t k, s;
    for (k = len < LOBBY_CHAT_TEXT ? len : LOBBY_CHAT_TEXT; k > 1; k--) {
        snprintf(part, sizeof part, "%.*s", (int)k, text);
        if (ModApi_TextWidth(part, 1) <= room)
            break;
    }
    if (k >= len)
        return len;
    for (s = k; s > 0; s--)
        if (text[s] == ' ')
            return s;
    return k;
}

/* A line's colour: the bot's in yellow when someone arrives, green otherwise (SWOS 2020's colours);
 * a fork's own where it says (OnlineMenusFork.chatColor). */
static uint16_t chat_color(const LobbyChatLine *l)
{
    const int32_t fork = FORK_HOOK(chatColor) ? online_menus_fork()->chatColor(l) : -1;
    if (fork >= 0)
        return (uint16_t)fork;
    return l->who != LOBBY_CHAT_BOT ? kWhiteText2 : strstr(l->text, "CONNECTED") ? kYellowText : kGreenText;
}

/* The rows from the bottom up, newest first: each line its text and, over it, its sayer's name --
 * once for a bot line wrapped onto more (LobbyChatLine.cont). UP goes back a line at a time. */
static void chat_draw(void)
{
    const int32_t n = NetplayLobby_ChatCount();
    int32_t i, r = CHAT_ROWS, more = 0;             /* (more: something above the last row filled) */
    if (NetplayLobby_ChatSerial() != s_chatSeen) {      /* a new line: back to the newest */
        s_chatSeen = NetplayLobby_ChatSerial();
        s_chatScroll = 0;
    }
    if (s_chatScroll > n - 1)
        s_chatScroll = n - 1 > 0 ? n - 1 : 0;
    for (i = n - 1 - s_chatScroll; i >= 0 && r > 0; i--) {
        const LobbyChatLine *l = NetplayLobby_ChatLine(i);
        char name[LOBBY_NAME_MAX + 2];
        if (!l)
            break;
        {   /* (its rows, the last first: the rows fill from the bottom) */
            enum { kParts = 4 };
            int32_t from[kParts], to[kParts], parts = 0, at = 0;
            const int32_t len = (int32_t)strlen(l->text);
            do {
                from[parts] = at;
                at += parts == kParts - 1 ? len - at : chat_fits(l->text + at);
                to[parts++] = at;
                while (l->text[at] == ' ')
                    at++;
            } while (at < len && parts < kParts);
            while (parts > 0 && r > 0) {
                parts--;
                chat_row_n(--r, l->text + from[parts], to[parts] - from[parts], chat_color(l));
            }
            more = parts > 0 || i > 0 || !l->cont;
        }
        if (l->cont || r == 0)
            continue;
        if (l->who == LOBBY_CHAT_BOT)
            snprintf(name, sizeof name, "JON HARE (BOT):");
        else
            snprintf(name, sizeof name, "%s:",
                     NetplayLobby_Player(l->who == LOBBY_CHAT_ME ? NetplayLobby_LocalPlayer()
                                                                 : 3 - NetplayLobby_LocalPlayer())->name);
        chat_row(--r, name, kWhiteText2);
        more = i > 0;
    }
    s_chatMore = r == 0 && more;
    while (r > 0)
        chat_row(--r, "", kWhiteText2);
    chat_arrows();
}

void OnlineMenus_DrawOverlay(void) {}
#endif

/* SELECT MATCH: the service's (online_account.h). */
static void selectRankedModeOption1(void)
{
    Account_SelectMatch();
}

/* FRAME DELAY: this player's extra frames, never below AUTO (netplay_lobby.h). */
static void selectGgpoFrameDelayDec(void)
{
    NetplayLobby_SetExtraDelay(NetplayLobby_Player(NetplayLobby_LocalPlayer())->extraDelay - 1);
}

static void selectGgpoFrameDelayInc(void)
{
    NetplayLobby_SetExtraDelay(NetplayLobby_Player(NetplayLobby_LocalPlayer())->extraDelay + 1);
}

static void selectGGPOFrameDelay(void)
{
    NetplayLobby_SetExtraDelay(0);
}

static void matchMaking_chat_scrollUp_onSelect(void)
{
    if (s_chatMore)
        s_chatScroll++;                 /* (chat_draw keeps it in range) */
}

static void matchMaking_chat_scrollDown_onSelect(void)
{
    if (s_chatScroll > 0)
        s_chatScroll--;
}

#if SWOS_LOBBY_CHAT_DYNAMIC_FONT
/* The line to type in (the chat's shared line, match_chat.h): ENTER says it, ESC drops it.
 * Typed in the chat font -- small letters, accents -- with the phone's keyboard on a phone. */
static void lobby_say(const char *utf8)
{
    (void)NetplayLobby_Say(utf8);
}

static void selectInputChatMsg(void)
{
    if (ChatLine_IsOpen())
        ChatLine_Close();
    else
        ChatLine_Open(lobby_say);
}

void OnlineMenus_LobbyChatOpen(void) { ChatLine_Open(lobby_say); }
#else
/* The line to type in: Enter says it, Esc leaves it as it was. */
static void selectInputChatMsg(void)
{
    if (InputText(sizeof s_chatInput, (uint8_t *)entry_at(MpGameSetupMenu_inputChatMsg)) == 0 &&
        !InputText_EndedByTab() &&      /* (TAB: closed, the line kept unsaid -- as in a match) */
        NetplayLobby_Say(s_chatInput) == 0)
        s_chatInput[0] = 0;
}
#endif

static void mpGameSetupMenu_OnInit(void);

/* The lobby is the menu on screen (not one of its own screens, TEAMS, TACTICS...). */
static uint32_t s_lobbyDrawnAt;         /* SDL_GetTicks of the lobby's last own frame */

static __attribute__((unused)) int32_t lobby_on_screen(void)
{
    extern uint8_t _currentMenu[];
    const Menu *menu = (const Menu *)_currentMenu;
    /* ... and drawing itself: the kick-off's screens (the line-ups, the match) are shown with
     * the lobby still the menu, from inside its own onDraw (run_live_match). */
    return menu->onInit == (MenuVoidFn)mpGameSetupMenu_OnInit && s_lobbyDrawnAt &&
           SDL_GetTicks() - s_lobbyDrawnAt < 100;
}

static void mpGameSetupMenu_OnInit(void)
{
    (void)NetplayLobby_Fake();          /* (SWOS_LOBBY_FAKE: sets up a made-up lobby, the menu editor's) */
    lobby_read_colours();               /* (before lobby_layout paints over them) */
    Platform_SetFrameHook(lobby_frame_hook);
    NetplayLobby_SetKitsHook(my_kits);
    s_chatScroll = 0;
    lobby_layout();

    /* Start on this player's TEAMS button: the first thing to do. */
    {
        extern uint8_t _currentMenu[];
        ((Menu *)_currentMenu)->selectedEntry = entry_at(my_row(MpGameSetupMenu_teams_00));
    }
}

static void run_live_match(void);
static int32_t current_ordinal(void);

/* START: the lobby's two players ready on the same rules, and the service (if any) done. */
static int32_t lobby_can_start(void)
{
    return NetplayLobby_CanStart() && Account_LobbyCanStart();
}

static int32_t s_tabChat;            /* TAB pressed: the chat field opens (lobby_tab_chat) */

static void mpGameSetupMenu_OnDraw(void)
{
    if (getenv("SWOS_LOBBY_TEST_LINEUP") && NetplayLobby_Player(NetplayLobby_LocalPlayer())->hasTeam) {
        static int32_t opened;          /* (a test: TACTICS pressed once -- the team screen, to look at) */
        if (!opened++)
            lineup_screen(0);
    }
    extern int _gDosGameplay;
    const LobbyPlayer *players[2];
    const LobbyRules *rules;
    LobbyState st;
    int32_t me, host, open, row;

    NetplayLobby_Poll();
    lobby_test_draw(NetplayLobby_State());
    if (getenv("SWOS_LOBBY_START") && lobby_can_start() &&
        !(getenv("SWOS_LOBBY_MATCHES") && s_lobbyMatches >= atoi(getenv("SWOS_LOBBY_MATCHES"))))
        (void)NetplayLobby_Start();
    st = NetplayLobby_State();
    if (st == LOBBY_KICKOFF) {
        run_live_match();
        return;
    }
    if (s_tabChat) {                    /* TAB: the chat field (lobby_tab_chat) */
        extern uint8_t _currentMenu[];
        s_tabChat = 0;
        if (st == LOBBY_OPEN) {
            /* chosen and pressed, as fire on it does: the menu opens it once all of it is drawn
             * (opened here, mid-draw, the rest of the lobby was not on the screen while typing) */
            ((Menu *)_currentMenu)->selectedEntry = entry_at(MpGameSetupMenu_inputChatMsg);
            Menu_PressSelected();
        }
    }

    restore_last_team();
    lobby_layout();
    if (FORK_HOOK(lobbyLayout))
        online_menus_fork()->lobbyLayout();
    {
        /* The link is gone for good: nothing is left to do here but leave, and CANCEL is where the
         * cursor goes -- once, as it happens. The player's own row is locked then, and DOWN from it
         * ran through the locked rules into START, which a joiner does not have: no way to CANCEL
         * without the mouse. While the lobby is open that way stays as it is (never onto CANCEL by
         * one press too many: lobby_layout). */
        static int32_t wasFailed;
        extern uint8_t _currentMenu[];
        if (st == LOBBY_FAILED) {
            entry_at(my_row(MpGameSetupMenu_teams_00))->downEntry   = (int8_t)MpGameSetupMenu_cancel;
            entry_at(my_row(MpGameSetupMenu_tactics_00))->downEntry = (int8_t)MpGameSetupMenu_cancel;
            entry_at(my_row(MpGameSetupMenu_go_00))->downEntry      = (int8_t)MpGameSetupMenu_cancel;
            if (!wasFailed)
                ((Menu *)_currentMenu)->selectedEntry = entry_at(MpGameSetupMenu_cancel);
        }
        wasFailed = st == LOBBY_FAILED;
    }
    chat_draw();
    s_lobbyDrawnAt = SDL_GetTicks();
    me    = NetplayLobby_LocalPlayer();
    host  = NetplayLobby_IsHost();
    open  = st == LOBBY_OPEN;
    rules = NetplayLobby_Rules();
    players[0] = NetplayLobby_Player(1);
    players[1] = NetplayLobby_Player(2);

    snprintf(s_lobbyHeader, sizeof s_lobbyHeader, "%s - LOBBY (%s)",
             rules->mode == LOBBY_MODE_RANKED ? "RANKED MATCH" : rules->mode == LOBBY_MODE_LEAGUE ? "LEAGUE / CUP"
                                                                                               : "FRIENDLY GAME",
             host ? "HOST" : "CLIENT");
    /* A service with ranked and league / cup matches (online_account.h): its lines, the other
     * player's arrival, and the MATCH row -- what this match is for, SELECT MATCH the host's. */
    Account_LobbyPoll();
    if (!s_peerTold && players[1 - (me - 1)]->known && players[1 - (me - 1)]->name[0]) {
        s_peerTold = 1;
        Account_LobbyPeer(players[1 - (me - 1)]->name);
    }
    {
        const char *matchText = Account_MatchText();
        set_visible(MpGameSetupMenu_matchInfo, matchText != NULL);
        set_visible(MpGameSetupMenu_rankedMode1Label, matchText != NULL);
        set_visible(MpGameSetupMenu_rankedModeOption1, matchText != NULL && rules->mode == LOBBY_MODE_LEAGUE);
        if (matchText) {
            set_entry(MpGameSetupMenu_matchInfo, matchText, 0, s_lobbyBase[MpGameSetupMenu_matchInfo]);
            /* (a match is selected, or there is none to select: greyed) */
            set_entry(MpGameSetupMenu_rankedModeOption1, "SELECT", host && open && Account_CanSelectMatch(),
                      lobby_colour(MpGameSetupMenu_rankedModeOption1, host && open && Account_CanSelectMatch()));
        }
    }
    set_text(MpGameSetupMenu_header, s_lobbyHeader);
    snprintf(s_lobbyStyle, sizeof s_lobbyStyle, "%s",
             FORK_HOOK(styleName) && online_menus_fork()->styleName(_gGameplayStyle)
                 ? online_menus_fork()->styleName(_gGameplayStyle)
             : _gGameplayStyle == GAMEPLAY_DOS ? "PC (70FPS)"
             : _gGameplayStyle == GAMEPLAY_XBLA ? "XBLA (60FPS)"
             : _gGameplayStyle == GAMEPLAY_AMIGA60 ? "AMIGA (60FPS)"     /* (SWOS 2020's names) */
             : _gGameplayStyle == GAMEPLAY_MOON ? "MOON SOCCER" : "AMIGA (50FPS)");
    set_text(MpGameSetupMenu_gameStyle, s_lobbyStyle);
    set_text(MpGameSetupMenu_gameStyle1, s_lobbyStyle);
    snprintf(s_lobbyConn, sizeof s_lobbyConn, "%s",
             st == LOBBY_FAILED ? "DISCONNECTED" : st == LOBBY_RECONNECTING ? "RECONNECTING" : "CONNECTED");
    set_text(MpGameSetupMenu_connectionStatus, s_lobbyConn);
    if (FORK_HOOK(lobbyStatus))
        online_menus_fork()->lobbyStatus((int32_t)st);
    if (NetplayLobby_FakePingMs() >= 0)         /* (SWOS_LOBBY_FAKE: the made-up lobby's) */
        snprintf(s_lobbyPing, sizeof s_lobbyPing, "%dMS", NetplayLobby_FakePingMs());
    else if (P2PLink_PingMs() >= 0)
        snprintf(s_lobbyPing, sizeof s_lobbyPing, "%dMS", P2PLink_PingMs());
    else
        snprintf(s_lobbyPing, sizeof s_lobbyPing, "...");
    set_text(MpGameSetupMenu_latencyPing, s_lobbyPing);

    for (row = 0; row < 2; row++) {
        const LobbyPlayer *p = players[row];
        int32_t mine = (row + 1 == me);
        int32_t canEdit = mine && open;

        if (p->known)
            snprintf(s_rowName[row], sizeof s_rowName[row], "%s", p->name);
        else
            snprintf(s_rowName[row], sizeof s_rowName[row], "WAITING...");
        set_entry(MpGameSetupMenu_cPlayers_01 + row, s_rowName[row], 0, s_lobbyCol.player[0]);

        if (p->hasTeam) {
            /* (the name trimmed for the row only: the team record is sent and checked as it is) */
            snprintf(s_rowTeam[row], sizeof s_rowTeam[row], "%.17s", (char *)p->team.team.teamName);
            StringTrimSpaces((uint8_t *)s_rowTeam[row]);
        } else
            snprintf(s_rowTeam[row], sizeof s_rowTeam[row], "%s", mine ? "SELECT TEAM" : "-");
        set_entry(MpGameSetupMenu_teams_01 + row, s_rowTeam[row], canEdit,
                  canEdit ? s_lobbyCol.team[0] : kGray);

        set_entry(MpGameSetupMenu_tactics_01 + row,
                  tactic_name(p, s_rowTactic[row], sizeof s_rowTactic[row]),
                  canEdit && p->hasTeam, canEdit && p->hasTeam ? s_lobbyCol.tactic[0] : kGray);

        set_entry(MpGameSetupMenu_go_01 + row, p->ready ? "READY" : "-",
                  canEdit && p->hasTeam, p->ready ? kGreen : (canEdit && p->hasTeam ? s_lobbyCol.go[0] : kGray));
        if (FORK_HOOK(lobbyRow))
            online_menus_fork()->lobbyRow(row, p, canEdit);
    }

    /* The rules: the host's to change, everyone's to read. A tournament's match has its own
     * (Account_RulesFixed): nothing that cannot be changed is shown as if it could. */
    {
    const int32_t hostRule = host && open && !Account_RulesFixed() && Account_KickoffRule() < 0;
    if (Account_CupLocked())                    /* (a group match: no cup, and no choosing one) */
        set_entry(MpGameSetupMenu_legOpt1, "OFF", 0, lobby_colour(MpGameSetupMenu_legOpt1, 0));
    else
        set_entry(MpGameSetupMenu_legOpt1, legs_name(rules), host && open && !Account_CupFixed(),
                  lobby_colour(MpGameSetupMenu_legOpt1, host && open && !Account_CupFixed()));
    /* (a knockout match from the site: its legs and tie-break are the round's -- shown, greyed) */
    set_entry(MpGameSetupMenu_etPen1, tie_name(rules), host && open && rules->legs > 0 && !Account_CupFixed(),
              lobby_colour(MpGameSetupMenu_etPen1, host && open && rules->legs > 0 && !Account_CupFixed()));
    set_entry(MpGameSetupMenu_gameLength1, length_name(rules->gameLength), hostRule,
              lobby_colour(MpGameSetupMenu_gameLength1, hostRule));
    /* KICK-OFF BACK (the host's switch, netplay_match.h): FIRE on the button switches it */
    set_entry(MpGameSetupMenu_kickOffBack1, (rules->switches & NETPLAY_SW_KICKOFF_BACK) ?
              "ANY WAY" : "FORWARDS",
              hostRule,                    /* (a competition's rule: greyed) */
              lobby_colour(MpGameSetupMenu_kickOffBack1, hostRule));
    set_entry(MpGameSetupMenu_pitchType1, pitch_name(rules->pitchType), hostRule,
              lobby_colour(MpGameSetupMenu_pitchType1, hostRule));
    snprintf(s_ruleMin, sizeof s_ruleMin, "%u", (unsigned)rules->minSubs);
    snprintf(s_ruleMax, sizeof s_ruleMax, "%u", (unsigned)rules->maxSubs);
    set_entry(MpGameSetupMenu_minSubs1, s_ruleMin, hostRule && rules->maxSubs > 0,
              lobby_colour(MpGameSetupMenu_minSubs1, hostRule && rules->maxSubs > 0));
    set_entry(MpGameSetupMenu_maxSubs1, s_ruleMax, hostRule, lobby_colour(MpGameSetupMenu_maxSubs1, hostRule));
    }
    {
        int32_t delay;
        NetplayLobby_Peer(NULL, 0, NULL, NULL, &delay, NULL);
        if (delay > NetplayLobby_AutoDelay())
            snprintf(s_ruleDelay, sizeof s_ruleDelay, "%d+%d", NetplayLobby_AutoDelay(),
                     delay - NetplayLobby_AutoDelay());
        else
            snprintf(s_ruleDelay, sizeof s_ruleDelay, "AUTO (%d)", delay);
        /* (at AUTO there is nothing to take back: greyed, as every row that cannot be changed) */
        set_entry(MpGameSetupMenu_ggpoFrameDelay_, s_ruleDelay, open && players[me - 1]->extraDelay > 0,
                  lobby_colour(MpGameSetupMenu_ggpoFrameDelay_, open && players[me - 1]->extraDelay > 0));
        set_entry(MpGameSetupMenu_ggpoFrameDelayDec, "-", open && players[me - 1]->extraDelay > 0,
                  lobby_colour(MpGameSetupMenu_ggpoFrameDelayDec, open && players[me - 1]->extraDelay > 0));
        set_entry(MpGameSetupMenu_ggpoFrameDelayInc, "+",
                  open && players[me - 1]->extraDelay < LOBBY_EXTRA_DELAY_MAX,
                  lobby_colour(MpGameSetupMenu_ggpoFrameDelayInc, open && players[me - 1]->extraDelay < LOBBY_EXTRA_DELAY_MAX));
    }

    if (host) {
        int32_t can = lobby_can_start();
        set_entry(MpGameSetupMenu_start, "START", can,
                  can ? s_lobbyCol.start : lobby_state_colour(MpGameSetupMenu_start, "inactive", kGray));
    } else {
        set_visible(MpGameSetupMenu_start, 0);
    }
    lobby_ways_down(me);

    /* One line: what went wrong, what the other player is doing, or what to do next. */
    {
        const LobbyPlayer *other = players[2 - me];
        const LobbyPlayer *self  = players[me - 1];
        const char *line = NetplayLobby_Notice();
        if (st == LOBBY_RECONNECTING) {
            /* A match cut short says why (the header already says RECONNECTING); a
             * finished one says what is happening, or a slow reconnect looks like a
             * hang. The full-time notice shows once the lobby is open again. */
            if (!s_matchEndedEarly)
                line = "FINDING YOUR OPPONENT AGAIN...";
        } else if (!line[0]) {
            if (st == LOBBY_STARTING)
                line = "STARTING...";
            else if (other->known && other->activity == LOBBY_ACTIVITY_CHOOSING_TEAM)
                line = "YOUR OPPONENT IS CHOOSING A TEAM";
            else if (other->known && other->activity == LOBBY_ACTIVITY_ARRANGING_TEAM)
                line = "YOUR OPPONENT IS ARRANGING THEIR TEAM";
            else if (other->known && other->refused)
                line = "YOUR OPPONENT'S TEAM IS NOT A DATABASE TEAM";
            else if (self->verified == LOBBY_TEAM_REFUSED_UNKNOWN || self->verified == LOBBY_TEAM_REFUSED_CHANGED)
                line = "THE SERVER DOES NOT KNOW YOUR TEAM - CHOOSE ANOTHER";
            else if (other->verified == LOBBY_TEAM_REFUSED_UNKNOWN || other->verified == LOBBY_TEAM_REFUSED_CHANGED)
                line = "THE SERVER DOES NOT KNOW YOUR OPPONENT'S TEAM";
            else if (!self->hasTeam)
                line = "CHOOSE YOUR TEAM";
            else if (!self->ready)
                line = "PRESS GO WHEN YOU ARE READY";
            else if (!other->ready)
                line = "WAITING FOR YOUR OPPONENT";
            else
                line = host ? "BOTH READY - PRESS START" : "BOTH READY - THE HOST STARTS";
        }
        snprintf(s_lobbyActivity, sizeof s_lobbyActivity, "%s", line);
        set_text(MpGameSetupMenu_oppoActivity, s_lobbyActivity);
    }
}

/* Whether the entry just selected is on this player's row of `column00`'s column. */
static int32_t on_my_row(int32_t column00)
{
    return current_ordinal() == my_row(column00) && NetplayLobby_State() == LOBBY_OPEN;
}

/* A fork's own screen of teams to choose from (include/online_menus.h). */
static int32_t (*s_teamChooser)(TeamFileEx *out);
void OnlineMenus_SetTeamChooser(int32_t (*choose)(TeamFileEx *out)) { s_teamChooser = choose; }

/* TEAMS: the game's own team list -- clubs, national sides and custom teams -- the
 * way IMPORT TEAM uses it (edit_tactics.c). */
static void mpGameSetup_teams_onSelect(void)
{
    extern void ChooseTeamsDialog(uint16_t showClub, uint16_t showNational, uint16_t showOrigCustom,
                                  uint8_t *title, void *onSelect);
    extern uint16_t    _selectedTeamCountryNumber;
    extern TeamFileEx *_selectedTeamPtr;
    static char title[] = "CHOOSE YOUR TEAM";

    if (!on_my_row(MpGameSetupMenu_teams_00))
        return;
    /* The tie is one team's: another now would leave the first leg's injuries behind it. */
    if (NetplayLobby_SecondLeg()) {
        NetplayLobby_ChatNotice("YOUR TEAM STAYS FOR THE SECOND LEG");
        return;
    }

    /* Tell the other player first -- and take ready down, so a start cannot be
     * offered while this player is away in the list. */
    NetplayLobby_SetReady(0);
    NetplayLobby_SetActivity(LOBBY_ACTIVITY_CHOOSING_TEAM);
    NetplayLobby_Poll();

    if (s_teamChooser) {
        static TeamFileEx chosen;
        int32_t r;
        CustomTeam_ClearPicked();       /* (its MY CUSTOM TEAM row picks a slot: CustomTeam_Pick) */
        r = s_teamChooser(&chosen);
        if (r >= 0) {
            if (r && lobby_pick_team(&chosen)) {
                remember_team(CustomTeam_PickedSlot());
                lineup_screen(0);
            }
            NetplayLobby_SetActivity(LOBBY_ACTIVITY_NONE);
            return;
        }
    }

    /* A player with custom teams is offered those first (MY CUSTOM TEAM, src/
     * custom_team.c), with OTHER TEAMS for the game's own list; one without goes
     * straight to the list, as before. */
    {
        static TeamFileEx custom;
        CustomTeam_ClearPicked();
        if (CustomTeam_Pick(&custom) > 0) {
            if (lobby_pick_team(&custom)) {
                remember_team(CustomTeam_PickedSlot());
                lineup_screen(0);
            }
            NetplayLobby_SetActivity(LOBBY_ACTIVITY_NONE);
            return;
        }
    }
    ChooseTeamsDialog(1, 1, 1, (uint8_t *)title, (void *)0);

    if ((int16_t)_selectedTeamCountryNumber != -1 && _selectedTeamPtr && lobby_pick_team(_selectedTeamPtr)) {
        remember_team(-1);
        lineup_screen(0);               /* straight on to the line-up, then CONFIRM = ready */
    }
    NetplayLobby_SetActivity(LOBBY_ACTIVITY_NONE);
}

/* TACTICS: the game's own team screen, the one a friendly shows before kick-off -- the
 * line-up (FIRE on two players swaps them, a starter for a substitute too) and the
 * formation, and VIEW OPPONENTS. Then the arranged team goes to the other player.
 *
 * It matters more than it looks (ReportBot 0014): SWOS scales each human player's skills
 * by how well he suits the slot he is in, down to 75% (AdjustPlayerSkills), so a team
 * played in its file's order with a misplaced defender plays him a quarter weaker at
 * everything. Offline a player fixes that on this screen; the lobby had no way to.
 *
 * The screen finds a team by its number among the cached teams (GetTeamPointer: the
 * selected teams among them), and a swap edits the copy it finds -- so the two sides go
 * where a friendly puts them, _selectedTeams[0] and [1], for as long as it is open. The
 * host's START fills those slots afresh anyway (netplay_lobby.c assemble_match). */
static struct {
    TeamFileEx keep[2];
    TeamFileEx before;                  /* this player's side as the screen opened */
    uint16_t   numSel, curNo, selNo, gameType, isCareer, training, twoPlayers;
    uint16_t   marked[2];
    uint8_t    controls;
} s_lineup;

enum { kLineupControls = 2 };           /* TEAM_PLAYER_COACH: what the lobby plays a side as */
enum { kLineupOtherCountry = 0xFE, kLineupOtherOrdinal = 0xFF };  /* (no team file's: lineup_begin) */

/* The team screen's other side is this player's own team when the other player has none yet
 * (lineup_begin): VIEW OPPO would show it as theirs, so it is not there then. Asked as the screen
 * opens; a team the other player picks meanwhile is there the next time it is opened. */
static int32_t s_lineupNoOpponent;
static int32_t lineup_no_opponent(void) { return s_lineupNoOpponent; }

/* The other player's own tactic when theirs is a USER one, as the lobby has it from them: the
 * team screen's USER slots are this player's (play_match_menu.c g_playMatchOtherTactic). */
static TeamTactics s_lineupOtherTactic;
static int32_t     s_lineupOtherUser;
static const TeamTactics *lineup_other_tactic(void) { return s_lineupOtherUser ? &s_lineupOtherTactic : NULL; }

/* The two sides where the team screen looks for them; the lobby's own state kept. */
static void lineup_begin(void)
{
    extern TeamFileEx _selectedTeams[SELECTED_TEAMS_MAX];
    extern uint16_t   _numSelectedTeams, _currentTeamNumber, _selTeamNumber;
    extern uint16_t   _gameType, _isCareer, _trainingGame, _twoPlayers;
    extern uint16_t   _team1SelectedPlayerIndex, _team2SelectedPlayerIndex;
    const LobbyPlayer *p = NetplayLobby_Player(NetplayLobby_LocalPlayer());
    const LobbyPlayer *other = NetplayLobby_Player(3 - NetplayLobby_LocalPlayer());

    /* No player is marked as the one to play as. A friendly sets these to "nobody"
     * before it opens this screen (game_init.c); here nothing had, and they start the
     * program as 0 -- the goalkeeper -- so his row carried the blinking marker
     * (ReportBot 0022). */
    s_lineup.marked[0] = _team1SelectedPlayerIndex;
    s_lineup.marked[1] = _team2SelectedPlayerIndex;
    _team1SelectedPlayerIndex = 0xFFFF;
    _team2SelectedPlayerIndex = 0xFFFF;

    /* ONE player sits at this screen, whatever the last match was. A live match sets
     * _twoPlayers (SetupPlayers) and nothing clears it before the lobby comes back; with
     * it set and one controller plugged in, input_sdl.c makes the controller PLAYER 2
     * and the keyboard player 1 -- and this screen is opened for player 1 alone
     * (controlFlags 1), so the controller did nothing on it and the keyboard did
     * (ReportBot 0020). */
    s_lineup.twoPlayers = _twoPlayers;
    _twoPlayers = 0;

    s_lineup.keep[0] = _selectedTeams[0];
    s_lineup.keep[1] = _selectedTeams[1];
    s_lineup.numSel = _numSelectedTeams; s_lineup.curNo = _currentTeamNumber;
    s_lineup.selNo = _selTeamNumber; s_lineup.gameType = _gameType;
    s_lineup.isCareer = _isCareer; s_lineup.training = _trainingGame;

    _selectedTeams[0] = p->team;
    _selectedTeams[1] = other && other->hasTeam ? other->team : p->team;
    s_lineupNoOpponent = !(other && other->hasTeam);
    /* The other side in the tactic the lobby has for it (its team record's is the team file's). */
    s_lineupOtherUser = 0;
    if (other && other->hasTeam) {
        _selectedTeams[1].team.tactics = (uint8_t)other->tactic;
        if (other->tactic >= TACTIC_USER_A) {
            s_lineupOtherTactic = other->userTactic;
            s_lineupOtherTactic.name[sizeof s_lineupOtherTactic.name - 1] = 0;
            s_lineupOtherUser = 1;
        }
    }
    /* The screen finds a side's players by its team NUMBER (GetPlayerAtIndex -> GetTeamPointer,
     * the first of _selectedTeams with it). Online both sides can be one team -- the same club, a
     * custom team and the team it was made from, 96/97's BRAZIL and World 26/27's (both 82/2) --
     * and then VIEW OPPO drew the other side's name over THIS side's players (Playa, 2026-12-10).
     * The other side's copy gets a number of its own while the screen is open: it is never sent
     * (lineup_end sends _selectedTeams[0] and puts both slots back), and no team file has it. */
    if (PACK_BE_U16(_selectedTeams[1].team.countryNumber, _selectedTeams[1].team.teamOrdinal) ==
        PACK_BE_U16(_selectedTeams[0].team.countryNumber, _selectedTeams[0].team.teamOrdinal)) {
        _selectedTeams[1].team.countryNumber = kLineupOtherCountry;
        _selectedTeams[1].team.teamOrdinal = kLineupOtherOrdinal;
    }
    Uniform_Clear();
    lobby_unbake_kit(&_selectedTeams[0]);   /* its own kits back; what it was sent in is a choice */
    UniformMenu_SetOnline(other && other->hasTeam, NetplayLobby_LocalPlayer() == 1,
                          other && other->hasTeam && other->kitChosen, NetplayLobby_KitRule());
    UniformMenu_SetOnlineHooks(uniform_other, uniform_closed);
    s_lineup.before = p->team;
    s_lineup.before.team.tactics = (uint8_t)p->tactic;
    s_lineup.controls = p->team.team.teamControls;
    _selectedTeams[0].team.teamControls = kLineupControls;   /* a CPU team cannot swap */
    _selectedTeams[1].team.teamControls = kLineupControls;
    _selectedTeams[0].team.tactics = (uint8_t)p->tactic;
    _numSelectedTeams = 2;
    _currentTeamNumber = 0xFFFF;        /* neither the edit team nor a career team */
    _selTeamNumber = 0xFFFF;
    _gameType = 0;                      /* a friendly's screen */
    _isCareer = 0;
    _trainingGame = 0;
}

/* What the team screen changed, in SWOS.log -- a match report then says whether a
 * player arranged their side before kick-off (docs/NETPLAY_GHOSTING.md: a misplaced
 * player plays at 75%). */
static void lineup_log(const TeamFileEx *before, const TeamFileEx *after)
{
    extern void *_tacticsStringTable[];
    int32_t slot, changed = 0;

    if (before->team.tactics != after->team.tactics) {
        const char *was = before->team.tactics < 12 ? (const char *)_tacticsStringTable[before->team.tactics] : "USER";
        const char *now = after->team.tactics < 12 ? (const char *)_tacticsStringTable[after->team.tactics] : "USER";
        fprintf(stderr, "[lobby] team screen: formation %s -> %s\n", was, now);
        changed = 1;
    }
    for (slot = 0; slot < 16; slot++) {
        uint8_t a = before->team.playerNumbers[slot], b = after->team.playerNumbers[slot];
        if (a == b || a >= 16 || b >= 16)
            continue;
        fprintf(stderr, "[lobby] team screen: %s %d: %.22s -> %.22s\n", slot < 11 ? "slot" : "sub",
                (int)slot + 1, (const char *)before->players[a].playerName,
                (const char *)after->players[b].playerName);
        changed = 1;
    }
    if (!changed)
        fprintf(stderr, "[lobby] team screen: opened, nothing changed\n");
}

/* Everything put back, and the arranged team -- formation with it (team.tactics) --
 * sent to the other player. */
static void lineup_end(void)
{
    extern TeamFileEx _selectedTeams[SELECTED_TEAMS_MAX];
    extern uint16_t   _numSelectedTeams, _currentTeamNumber, _selTeamNumber;
    extern uint16_t   _gameType, _isCareer, _trainingGame, _twoPlayers;
    extern uint16_t   _team1SelectedPlayerIndex, _team2SelectedPlayerIndex;
    TeamFileEx arranged = _selectedTeams[0];
    KitLook kit;
    int32_t chosen;

    _team1SelectedPlayerIndex = s_lineup.marked[0];
    _team2SelectedPlayerIndex = s_lineup.marked[1];

    /* A kit chosen on the UNIFORM screen: both of the team's kits become it, so SWOS's
     * own kit rule, run on each machine at kick-off, can only dress this side in it. */
    chosen = Uniform_Take(&_selectedTeams[0].team, &kit);
    if (chosen) {
        KitArt_ToTeam(&kit, 0, &arranged.team);
        KitArt_ToTeam(&kit, 1, &arranged.team);
        fprintf(stderr, "[lobby] team screen: a kit was chosen (type %d, colours %d/%d/%d/%d)\n",
                kit.type, kit.stripes, kit.basic, kit.shorts, kit.socks);
    }
    UniformMenu_SetOnline(-1, 0, 0, KIT_RULE_EXTENDED);
    UniformMenu_SetOnlineHooks(NULL, NULL);
    lineup_log(&s_lineup.before, &arranged);
    arranged.team.teamControls = s_lineup.controls;
    _selectedTeams[0] = s_lineup.keep[0];
    _selectedTeams[1] = s_lineup.keep[1];
    _numSelectedTeams = s_lineup.numSel; _currentTeamNumber = s_lineup.curNo;
    _selTeamNumber = s_lineup.selNo; _gameType = s_lineup.gameType;
    _isCareer = s_lineup.isCareer; _trainingGame = s_lineup.training;
    _twoPlayers = s_lineup.twoPlayers;
    NetplayLobby_SetTeam(&arranged);
    NetplayLobby_SetKitChosen(chosen);      /* (how both games dress the match: game_init.c) */
}

/* The team screen, from the lobby: straight after TEAMS picks a team, and from TACTICS
 * whenever a player wants to change their mind. Its PLAY button reads CONFIRM there, and
 * CONFIRM means ready -- the player's row goes green -- as in SWOS 2020's lobby. EXIT
 * keeps what was changed but leaves them not ready. The confirmed side is the lobby's to
 * keep: a rematch starts from it (netplay_lobby.c keeps each side across a match). */
/* Ready: from GO, or from the team screen's CONFIRM that GO opened when the kits clash.
 * Both say what this player plays with (the fork's "USING ..."). */
static void become_ready(void)
{
    if (Account_ResultPending()) {      /* (the last match's score first: united_matches.c) */
        NetplayLobby_ChatNotice("NO NEW MATCH UNTIL THE LAST SCORE IS CONFIRMED");
        return;
    }
#ifdef SWOS_OGXBOX_BUILD
    {   /* The pad that pressed GO or CONFIRM is the one this player plays with: an online match
         * reads player 1's alone (InputSDL_LocalMatchControls). */
        extern int      Menu_LastFirePlayer(void);
        extern int      InputSDL_Player2PadToPlayer1(void);
        extern uint16_t _fireResetFlag;
        if (Menu_LastFirePlayer() == 2 && InputSDL_Player2PadToPlayer1())
            _fireResetFlag = 1;         /* (its fire, still held, is player 1's now: not a new press) */
    }
#endif
    if (FORK_HOOK(readying))
        online_menus_fork()->readying();
    NetplayLobby_SetReady(1);
}

static void lineup_screen(int32_t uniformFirst)
{
    extern int16_t ShowPlayMatchMenu(int16_t controlFlags, int16_t maxSubstitutes, int16_t excludeFlags,
                                     int16_t isFirstPlayer, int16_t squadChanges,
                                     TeamFileEx *team1, TeamFileEx *team2);
    extern const char *g_playMatchStartLabel;
    extern int32_t (*g_playMatchStartRefused)(const TeamFileEx *team);
    extern int32_t (*g_playMatchNoOpponent)(void);
    extern const TeamTactics *(*g_playMatchOtherTactic)(void);
    extern TeamFileEx _selectedTeams[SELECTED_TEAMS_MAX];
    extern uint16_t   _exitGameFlag;
    static char confirm[] = "CONFIRM";
    int32_t confirmed;

    NetplayLobby_SetReady(0);
    NetplayLobby_SetActivity(LOBBY_ACTIVITY_ARRANGING_TEAM);
    NetplayLobby_Poll();
    lineup_begin();
    _exitGameFlag = 0;
    g_playMatchStartLabel = confirm;
    g_playMatchStartRefused = NetplayLobby_LegBlocked;     /* (a second leg: no CONFIRM while the
                                                             * first's injured or sent off play) */
    g_playMatchNoOpponent = lineup_no_opponent;            /* (no VIEW OPPO of this player's own team) */
    g_playMatchOtherTactic = lineup_other_tactic;          /* (their USER tactic, not this player's slot) */
    /* UNIFORM from THE KITS LOOK ALIKE: that screen first, then this one to CONFIRM. A CONFIRM
     * with kits still too alike asks again: PLAY ANYWAY confirms, UNIFORM goes round. */
    for (;;) {
        TeamFile kits;
        KitLook worn[2];
        int32_t chosen;
        if (uniformFirst)
            UniformMenu_Open(&_selectedTeams[0], &_selectedTeams[1], NetplayLobby_LocalPlayer() == 1);
        uniformFirst = 0;
        ShowPlayMatchMenu(1, (int16_t)NetplayLobby_Rules()->maxSubs, 0, 1, 1,
                          &_selectedTeams[0], &_selectedTeams[1]);
        confirmed = _exitGameFlag == 0; /* EXIT sets it; CONFIRM (the PLAY button) does not */
        _exitGameFlag = 0;
        chosen = Uniform_Chosen(&_selectedTeams[0].team, &kits);
        if (!confirmed || !kits_alike_for_me(&kits, chosen, worn) || kits_warning(worn))
            break;
        uniformFirst = 1;
    }
    g_playMatchStartLabel = NULL;
    g_playMatchStartRefused = NULL;
    g_playMatchNoOpponent = NULL;
    g_playMatchOtherTactic = NULL;
    lineup_end();
    NetplayLobby_SetActivity(LOBBY_ACTIVITY_NONE);
    if (confirmed)
        become_ready();
    fprintf(stderr, "[lobby] team screen: %s\n", confirmed ? "confirmed, ready" : "left with EXIT, not ready");
    if (confirmed)
        custom_tactics_warning();
}

/* ---- the custom-tactics warning (SWOS 2020 port, agent D) ----
 * SWOS 2020's customTacticsWarningMenu (game.cpp, after the team screen of startMultiplayTest):
 * in a RANKED match not played in the PC style, when the other player's team plays a USER
 * tactic (12 and up), the player is told so on leaving the team screen -- "only proceed if you
 * agree ... otherwise, cancel and leave lobby". Only a warning: nothing is refused. */
static void customTacticsWarningMenu_OnInit(void)
{
    set_text(CustomTacticsWarningMenu_header, _gGameplayStyle == GAMEPLAY_XBLA
             ? "WARNING FOR RANKED MATCH XBLA" : "WARNING FOR RANKED MATCH AMIGA");
}

/* The lobby is not drawn while this is up and its OnDraw is what keeps the link going. */
static void customTacticsWarningMenu_OnDraw(void)
{
    NetplayLobby_Poll();
}

static void custom_tactics_warning(void)
{
    const LobbyPlayer *other = NetplayLobby_Player(3 - NetplayLobby_LocalPlayer());
    const int32_t test = getenv("SWOS_LOBBY_TACTICS_WARNING") != NULL;   /* (a test: shown always) */
    if (!test && (NetplayLobby_Rules()->mode != LOBBY_MODE_RANKED || _gGameplayStyle == GAMEPLAY_DOS ||
                  !other || !other->hasTeam || other->tactic < TACTIC_USER_A))
        return;
    fprintf(stderr, "[lobby] the other player plays a custom tactic: the ranked match's warning\n");
    if (test && getenv("SWOS_LOBBY_TACTICS_WARNING")[0] == '1')
        return;     /* (=1: say it, show nothing -- a headless run) */
    OnlineMenus_Show(SWOS2020_MENU(customTacticsWarningMenu));
}

/* ---- THE KITS LOOK ALIKE (openswos/kitsAlikeMenu.json) ----
 * Before a player is ready online, when the two kits the match would be played in are too
 * alike (kits_alike_for_me): each player with his team, and the kit it would wear drawn as the
 * UNIFORM screen draws it -- the host's on the left, as the match has him first. */
enum { KA_player1 = 1, KA_team1 = 3, KA_shirt1 = 5, KA_vs = 11, KA_line1 = 12, KA_line2 = 13 };
static KitLook s_kaKit[2];
static char    s_kaPlayer[2][LOBBY_NAME_MAX + 1], s_kaTeam[2][18];
static int32_t s_kaPlay;

static int32_t ka_side(const MenuEntry *e) { return e->ordinal >= KA_shirt1 + 3; }
static void ka_shirt(MenuEntry *e)
{
    int32_t w, h;
    KitArt_Draw(KIT_ART_SHIRT, &s_kaKit[ka_side(e)], e->x, e->y, e->dwWidth, e->dwHeight);
    KitArt_Size(KIT_ART_PLAYER, &w, &h);    /* (above it the little player wearing the lot) */
    KitArt_Draw(KIT_ART_PLAYER, &s_kaKit[ka_side(e)], e->x, e->y - h - 3, e->dwWidth, h);
}
static void ka_shorts(MenuEntry *e) { KitArt_Draw(KIT_ART_SHORTS, &s_kaKit[ka_side(e)], e->x, e->y, e->dwWidth, e->dwHeight); }
static void ka_socks(MenuEntry *e)  { KitArt_Draw(KIT_ART_SOCKS, &s_kaKit[ka_side(e)], e->x, e->y, e->dwWidth, e->dwHeight); }

static void kitsAlike_OnInit(void)
{
    static const MenuEntryFn draw[3] = { ka_shirt, ka_shorts, ka_socks };
    int32_t side, part;
    for (side = 0; side < 2; side++) {
        entry_at(KA_player1 + side)->fg = (uintptr_t)s_kaPlayer[side];
        entry_at(KA_team1 + side)->fg = (uintptr_t)s_kaTeam[side];
        for (part = 0; part < 3; part++) {
            MenuEntry *e = entry_at(KA_shirt1 + side * 3 + part);
            e->background = ENTRY_FRAME_AND_BACK_COLOR;
            e->bgColor = 7;             /* (grey: what the UNIFORM screen's kits sit on) */
            e->content = 0;
            e->afterDrawCb = draw[part];
        }
    }
    entry_at(KA_vs)->fg = (uintptr_t)"VS";
    entry_at(KA_line1)->fg = (uintptr_t)"THE GAME WILL NOT CHANGE THESE KITS.";
    entry_at(KA_line2)->fg = (uintptr_t)"PLAY IN THEM ONLY IF BOTH OF YOU AGREE.";
}

static void kitsAlike_OnDraw(void)
{
    KitArt_Lend();
}

static void kitsAlike_play_OnSelect(void)    { s_kaPlay = 1; SetExitMenuFlag(); }
static void kitsAlike_uniform_OnSelect(void) { s_kaPlay = 0; SetExitMenuFlag(); }

static int32_t kits_warning(const KitLook kits[2])
{
    int32_t side;
    for (side = 0; side < 2; side++) {
        const LobbyPlayer *p = NetplayLobby_Player(side + 1);
        s_kaKit[side] = kits[side];
        snprintf(s_kaPlayer[side], sizeof s_kaPlayer[side], "%s", p && p->name[0] ? p->name : "");
        snprintf(s_kaTeam[side], sizeof s_kaTeam[side], "%.16s",
                 p && p->hasTeam ? (const char *)p->team.team.teamName : "");
    }
    s_kaPlay = 0;                       /* (ESC: not agreed -- the UNIFORM screen) */
    fprintf(stderr, "[lobby] the two kits look alike: the warning\n");
    if (!MenuJson_Load("openswos/kitsAlikeMenu")) {
        /* The screen's file missing (a SWOS.exe put in place without its data_json): the plain
         * dialog instead. Not showing anything read as UNIFORM, and the team screen and this
         * went round and round. */
        static const char *const kButtons[2] = { "PLAY ANYWAY", "UNIFORM" };
        s_kaPlay = MenuDialog_Show("KIT CLASH",
                                   "THE GAME WILL NOT CHANGE THESE KITS.|PLAY IN THEM ONLY IF BOTH OF YOU AGREE.",
                                   kButtons, 2, 0) == 0;
    } else {
        OnlineMenus_Show("openswos/kitsAlikeMenu");
    }
    KitArt_Return();
    fprintf(stderr, "[lobby] the two kits look alike: %s\n", s_kaPlay ? "play anyway" : "uniform");
    return s_kaPlay;
}

static void mpGameSetup_tactics_onSelect(void)
{
    const LobbyPlayer *p = NetplayLobby_Player(NetplayLobby_LocalPlayer());
    if (!on_my_row(MpGameSetupMenu_tactics_00) || !p->hasTeam)
        return;
    lineup_screen(0);
}

/* SWOS_LOBBY_LINEUP_SWAP=a:b -- for a test, the same arranging with one swap made by the
 * team screen's own swap (slots 0..15, as PlayMatchMenuSwapPlayers numbers them), and no
 * screen: that the arranged team reaches the match on both machines. */
static void lineup_test_swap(void)
{
    extern TeamFileEx _selectedTeams[SELECTED_TEAMS_MAX];
    extern void PlayMatchMenuSwapPlayers(TeamFileEx *team, int16_t d3, int16_t d4);
    const char *v = getenv("SWOS_LOBBY_LINEUP_SWAP");
    int a, b;
    if (!v || sscanf(v, "%d:%d", &a, &b) != 2 || !NetplayLobby_Player(NetplayLobby_LocalPlayer())->hasTeam)
        return;
    lineup_begin();
    PlayMatchMenuSwapPlayers(&_selectedTeams[0], (int16_t)a, (int16_t)b);
    lineup_end();
    fprintf(stderr, "[lobby] test: swapped line-up slots %d and %d\n", a, b);
}

/* SWOS_LOBBY_KIT=<type>,<shirt>,<second>,<shorts>,<socks> -- for a test, the kit chosen as
 * the UNIFORM screen would choose it (KitLook, include/kit_art.h), and no screen: how both
 * machines dress the match by who chose (SetInGameTeamsOnlineKits). */
static void lineup_test_kit(void)
{
    extern TeamFileEx _selectedTeams[SELECTED_TEAMS_MAX];
    const char *v = getenv("SWOS_LOBBY_KIT");
    unsigned t, a, b, c, d;
    KitLook kit;
    if (!v || sscanf(v, "%u,%u,%u,%u,%u", &t, &a, &b, &c, &d) != 5 ||
        !NetplayLobby_Player(NetplayLobby_LocalPlayer())->hasTeam)
        return;
    lineup_begin();
    kit.type = (uint8_t)t; kit.stripes = (uint8_t)a; kit.basic = (uint8_t)b;
    kit.shorts = (uint8_t)c; kit.socks = (uint8_t)d;
    Uniform_Choose(&_selectedTeams[0].team, &kit);
    lineup_end();
    fprintf(stderr, "[lobby] test: kit chosen %u,%u,%u,%u,%u\n", t, a, b, c, d);
}

/* GO: ready, or not. */
static void mpGameSetup_go_onSelect(void)
{
    const LobbyPlayer *p = NetplayLobby_Player(NetplayLobby_LocalPlayer());
    if (!on_my_row(MpGameSetupMenu_go_00))
        return;
    KitLook worn[2];
    if (!p->ready && p->hasTeam && kits_alike_for_me(&p->team.team, p->kitChosen, worn) && !kits_warning(worn)) {
        lineup_screen(1);               /* UNIFORM: that screen, then the team screen to CONFIRM */
        return;
    }
    if (p->ready)
        NetplayLobby_SetReady(0);
    else
        become_ready();
}

static void change_rules(void (*edit)(LobbyRules *r))
{
    LobbyRules r;
    if (!NetplayLobby_IsHost() || NetplayLobby_State() != LOBBY_OPEN)
        return;
    r = *NetplayLobby_Rules();
    edit(&r);
    NetplayLobby_SetRules(&r);
}

static void next_length(LobbyRules *r) { r->gameLength = (uint16_t)((r->gameLength + 1) % 4); }

/* RANDOM, FROZEN .. HARD, RANDOM: the friendly menu's order (FriendlyPitchTypeProc). */
static void next_pitch(LobbyRules *r)
{
    r->pitchType = r->pitchType == 0xFFFF ? 0 : r->pitchType >= 6 ? 0xFFFF : (uint16_t)(r->pitchType + 1);
}

/* The friendly menu's substitutes rules (MinSubstitutes / MaxSubstitutes, menus.c). */
static void next_min_subs(LobbyRules *r)
{
    if (r->maxSubs == 0)
        return;
    r->minSubs = (uint16_t)(r->minSubs >= r->maxSubs ? 1 : r->minSubs + 1);
}

static void next_max_subs(LobbyRules *r)
{
    r->maxSubs = (uint16_t)(r->maxSubs >= 5 ? 0 : r->maxSubs + 1);
    if (r->maxSubs == 0)
        r->minSubs = 0;
    else if (r->minSubs == 0 || r->minSubs > r->maxSubs)
        r->minSubs = 1;
}

/* OFF, 1 LEG, 2 LEGS; a cup starts with extra time and penalties. */
static void next_legs(LobbyRules *r)
{
    r->legs = (uint16_t)((r->legs + 1) % 3);
    if (r->legs && !r->tieBreak)
        r->tieBreak = LOBBY_TIE_ET_PEN;
}

static void next_tie_break(LobbyRules *r)
{
    if (r->legs)
        r->tieBreak = r->tieBreak == LOBBY_TIE_ET_PEN ? LOBBY_TIE_PEN_ONLY : LOBBY_TIE_ET_PEN;
}

static void selectLegOpt1(void)
{
    if (!Account_CupLocked() && !Account_CupFixed())
        change_rules(next_legs);
}
static void selectEtPen1(void)      { if (!Account_CupFixed()) change_rules(next_tie_break); }
static void toggle_kickoff_back(LobbyRules *r) { r->switches ^= NETPLAY_SW_KICKOFF_BACK; }
static void free_rule(void (*change)(LobbyRules *))
{
    if (!Account_RulesFixed() && Account_KickoffRule() < 0)
        change_rules(change);
}
static void selectKickOffBack1(void) { free_rule(toggle_kickoff_back); }
static void selectGameLength1(void) { free_rule(next_length); }
static void selectPitchType1(void)  { free_rule(next_pitch); }
static void selectMinSubs1(void)    { free_rule(next_min_subs); }
static void selectMaxSubs1(void)    { free_rule(next_max_subs); }

static void selectMPSettingStart(void)
{
    if (lobby_can_start())
        (void)NetplayLobby_Start();
}

static void selectMPSettingExit(void)
{
    Platform_SetFrameHook(NULL);
    SetExitMenuFlag();              /* OnlineMenus_EnterLobby closes the link behind us */
}

/* ======================================================================
 * HOW WAS THE MATCH? (p2p/rateMatchMenu.json) -- after every online match.
 *
 * Five stars in a row: LEFT and RIGHT move along them and every star up to the cursor
 * lights, FIRE chooses and moves on to SEND -- so a quick rating is two presses. Below
 * them an optional line about any problems, typed as the log-in screen's NAME is, then
 * SEND, and SKIP for neither. Away from the stars they show the rating chosen. The stars
 * are SWOS 2020's own (its starsMap: a 7x8 star in one colour with its lower right in a
 * second), drawn three times the size. The answer goes to SWOS.log, and with both
 * players' logs into the match report (src/match_report.c, docs/NETPLAY_REPORT.md).
 * ====================================================================== */
#define RATE_MATCH_MENU   "p2p/rateMatchMenu"
extern volatile uintptr_t _frontbufferBasePtr;
extern int      _menu_draw_x_offset;
enum {
    RateMatch_header = 0, RateMatch_against, RateMatch_result,
    RateMatch_star1, RateMatch_star2, RateMatch_star3, RateMatch_star4, RateMatch_star5,
    RateMatch_hint, RateMatch_issuesLabel, RateMatch_issues, RateMatch_send, RateMatch_skip,
    RateMatch_numEntries
};

/* SWOS 2020's full star (PixelmapAndStrings.h starsMap, rows 10..17): 'C' the star,
 * '8' its shaded lower right. */
static const char *const k_starShape[8] = {
    "...C...", "...C8..", "CCCCCCC", ".CCCCC8", "..CCC88", ".CCCCC.", ".C888C8", "..8...8",
};
enum { kStarScale = 3, kStarLit = 15, kStarLitShade = 5, kStarDim = 9, kStarDimShade = 8 };

static char    s_rateAgainst[64], s_rateResult[64];
static char    s_rateIssues[51];        /* the optional line: 50 characters */
static int32_t s_rating;                /* 1..5 chosen; 3 until one is */
static int32_t s_rateSent;              /* 1 SEND, 0 SKIP */

static void select_entry(int32_t ordinal)
{
    extern uint8_t _currentMenu[];
    ((Menu *)_currentMenu)->selectedEntry = entry_at(ordinal);
}

static void rateMatch_OnInit(void)
{
    set_text(RateMatch_against, s_rateAgainst);
    set_text(RateMatch_result, s_rateResult);
    set_text(RateMatch_hint, "LEFT AND RIGHT TO RATE, FIRE TO CHOOSE");
    set_text(RateMatch_issues, s_rateIssues);
    /* UP from the comment box goes back to the star chosen. */
    entry_at(RateMatch_issues)->upEntry = (int8_t)(RateMatch_star1 + s_rating - 1);
}

static void rateMatch_OnDraw(void)
{
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr + _menu_draw_x_offset;
    int32_t on = current_ordinal() - RateMatch_star1 + 1;   /* 1..5 on a star */
    int32_t lit = (on >= 1 && on <= 5) ? on : s_rating;
    int32_t star, x, y, dy;

    rateMatch_OnInit();                 /* coming back restores the template */
    for (star = 0; star < 5; star++) {
        const MenuEntry *e = entry_at(RateMatch_star1 + star);
        /* Centred in its entry, whose frame is the cursor. */
        int32_t ox = e->x + (e->dwWidth - 7 * kStarScale) / 2;
        int32_t oy = e->y + (e->dwHeight - 8 * kStarScale) / 2;
        for (y = 0; y < 8; y++)
            for (x = 0; x < 7; x++) {
                char c = k_starShape[y][x];
                uint8_t col;
                if (c == '.')
                    continue;
                col = star < lit ? (c == 'C' ? kStarLit : kStarLitShade)
                                 : (c == 'C' ? kStarDim : kStarDimShade);
                for (dy = 0; dy < kStarScale; dy++)
                    memset(fb + (uint32_t)(oy + y * kStarScale + dy) * FRONTBUFFER_ROW_STRIDE_BYTES +
                           ox + x * kStarScale, col, kStarScale);
            }
    }
}

static void rateMatch_star_OnSelect(void)
{
    s_rating = current_ordinal() - RateMatch_star1 + 1;
    select_entry(RateMatch_send);
}

static void rateMatch_issues_OnSelect(void)
{
    InputText(sizeof s_rateIssues, (uint8_t *)entry_at(RateMatch_issues));
}

static void rateMatch_send_OnSelect(void)
{
    s_rateSent = 1;
    SetExitMenuFlag();
}

static void rateMatch_skip_OnSelect(void)
{
    s_rateSent = 0;
    SetExitMenuFlag();
}

/* After an online match (run_live_match). Not in the automated tests, which play
 * match after match with nobody at the keyboard -- unless SWOS_RATE_MATCH=1 asks for
 * it, to test the screen itself; SWOS_NO_RATING=1 skips it anywhere. Answered or
 * not, the match report goes on its way (src/match_report.c), without a rating. */
static void rate_match(const char *opponent, int32_t outcome, const char *why)
{
    extern uint16_t _statsTeam1Goals, _statsTeam2Goals;
    snprintf(s_rateAgainst, sizeof s_rateAgainst, "AGAINST %s", opponent && opponent[0] ? opponent : "YOUR OPPONENT");
    if (outcome == NETPLAY_LIVE_ENDED_EARLY)
        snprintf(s_rateResult, sizeof s_rateResult, "%s", why && why[0] ? why : "THE MATCH ENDED EARLY");
    else
        snprintf(s_rateResult, sizeof s_rateResult, "FULL TIME  %u-%u",
                 (unsigned)_statsTeam1Goals, (unsigned)_statsTeam2Goals);
    s_rating = 3;
    s_rateSent = 0;
    s_rateIssues[0] = '\0';
    /* SWOS United: the screen is OFF -- the test phase is over (Playa, 2026-12-03); the match
     * report still goes, without a rating. SWOS_RATE_MATCH=1 shows it, to test the screen. */
    if (getenv("SWOS_NO_RATING") || !getenv("SWOS_RATE_MATCH")) {
        MatchReport_Submit(0, "", s_rateResult);
        return;
    }
    OnlineMenus_Show(RATE_MATCH_MENU);
    if (!s_rateSent)
        fprintf(stderr, "[netplay] rating: skipped, %s (%s)\n", s_rateAgainst, s_rateResult);
    else if (s_rateIssues[0])
        fprintf(stderr, "[netplay] rating: %d of 5 stars, %s (%s): \"%s\"\n", (int)s_rating,
                s_rateAgainst, s_rateResult, s_rateIssues);
    else
        fprintf(stderr, "[netplay] rating: %d of 5 stars, %s (%s)\n", (int)s_rating,
                s_rateAgainst, s_rateResult);
    MatchReport_Submit(s_rateSent ? s_rating : 0, s_rateSent ? s_rateIssues : "", s_rateResult);
}

/* Both sides agreed: play.
 *
 * The link is CLOSED before the session opens: GGPO wants its own socket, on the same
 * local port, which is also what keeps a NAT mapping open across the handover. The
 * lobby took the peer's address while the link was up.
 *
 * InitAndPlayGame runs the whole match and returns when it is over, exactly as it
 * does for the friendly menu and for arcade mode. */
/* Goals a side scored in extra time: the scorers list keeps each goal's minute (three digits
 * after a byte that is not one; goal_scored.c), and a shoot-out's are not in it. */
static int32_t extra_time_goals(const ScorerInfo *list)
{
    int32_t n = 0, s, g;
    for (s = 0; s < 8; s++)
        for (g = 0; g < list[s].numGoals && g < 10; g++) {
            const int8_t *t = list[s].goals[g].time;
            const int32_t minute = (t[1] - '0') * 100 + (t[2] - '0') * 10 + (t[3] - '0');
            if (minute > 90)
                n++;
        }
    return n;
}

/* A match is over: how it ended, from this player's side, to the service (online_account.h). */
static void tell_service(int32_t completed)
{
    extern uint16_t _statsTeam1Goals, _statsTeam2Goals, _team1PenaltyGoals, _team2PenaltyGoals, _penaltiesState;
    extern ScorerInfo _team1Scorers[], _team2Scorers[];
    /* (the shoot-out's goals stay from an earlier match: this one's only when it had one) */
    const int32_t shootout = (int16_t)_penaltiesState == -1;
    const LobbyRules *rules = NetplayLobby_Rules();
    const int32_t me = NetplayLobby_LocalPlayer();
    const LobbyPlayer *other = NetplayLobby_Player(3 - me);
    int32_t goals[2][3];
    AccountResult r;

    goals[0][2] = shootout ? _team1PenaltyGoals : 0;
    goals[1][2] = shootout ? _team2PenaltyGoals : 0;
    goals[0][1] = extra_time_goals(_team1Scorers);
    goals[1][1] = extra_time_goals(_team2Scorers);
    /* (the score after a shoot-out is the one before it again: goalkeeper.c end_shootout) */
    goals[0][0] = (int32_t)_statsTeam1Goals - goals[0][1];
    goals[1][0] = (int32_t)_statsTeam2Goals - goals[1][1];
    memset(&r, 0, sizeof r);
    r.mode      = rules->mode;
    r.matchId   = rules->matchId;
    r.legId     = rules->legId;
    r.host      = me == 1;
    r.completed = completed;
    r.style     = _gGameplayStyle;
    memcpy(r.mine, goals[me - 1], sizeof r.mine);       /* (player 1 is the top team, team 1) */
    memcpy(r.theirs, goals[2 - me], sizeof r.theirs);
    snprintf(r.opponent, sizeof r.opponent, "%s", other ? other->name : "");
    Account_MatchPlayed(&r);
}

/* Under the bot's FULL TIME: how a level match was settled, as the game's own result screen
 * words it (match_sim.c: "%a WIN %0-%1 ON PENS A.E.T.", "A.E.T. 90 MINS %2-%3") -- the score alone
 * said 0-0 of a final won on penalties. Both machines say it, each from its own match. */
static void how_it_was_settled(void)
{
    extern uint16_t _statsTeam1Goals, _statsTeam2Goals, _team1PenaltyGoals, _team2PenaltyGoals, _penaltiesState;
    extern ScorerInfo _team1Scorers[], _team2Scorers[];
    const LobbyRules *rules = NetplayLobby_Rules();
    const int32_t extra1 = extra_time_goals(_team1Scorers), extra2 = extra_time_goals(_team2Scorers);
    char line[96], name[20];
    if ((int16_t)_penaltiesState == -1 && _team1PenaltyGoals != _team2PenaltyGoals) {
        const int32_t first = _team1PenaltyGoals > _team2PenaltyGoals;      /* (player 1 is team 1) */
        const LobbyPlayer *p = NetplayLobby_Player(first ? 1 : 2);
        snprintf(name, sizeof name, "%.16s", p ? (const char *)p->team.team.teamName : "");
        StringTrimSpaces((uint8_t *)name);
        snprintf(line, sizeof line, "%s WIN %u-%u ON PENS%s", name,
                 (unsigned)(first ? _team1PenaltyGoals : _team2PenaltyGoals),
                 (unsigned)(first ? _team2PenaltyGoals : _team1PenaltyGoals),
                 rules->tieBreak == LOBBY_TIE_ET_PEN ? " A.E.T." : "");
    } else if (extra1 || extra2) {
        snprintf(line, sizeof line, "A.E.T. 90 MINS %d-%d", (int)_statsTeam1Goals - extra1, (int)_statsTeam2Goals - extra2);
    } else {
        return;
    }
    NetplayLobby_ChatNotice(line);
}

static void run_live_match(void)
{
    extern TeamFileEx  _selectedTeams[SELECTED_TEAMS_MAX];
    extern void        InitAndPlayGame(TeamFileEx *team1, TeamFileEx *team2);

    char ip[24];
    uint16_t peerPort, localPort;
    int32_t delay, simWidth;

    Platform_SetFrameHook(NULL);
    MatchReport_Poll();
    MatchPrediction_Poll();
    MatchReport_Finish();               /* the last match's, with what there is */
    NetplayLobby_Peer(ip, sizeof ip, &peerPort, &localPort, &delay, &simWidth);
    NetplayLobby_End();
    P2PLink_Close();

    if (!ip[0] || NetplayLobby_ApplyMatch() != 0 ||
        NetplayMatch_StartLive(NetplayLobby_LocalPlayer(), ip, peerPort, localPort, delay,
                               simWidth) != 0) {
        snprintf(s_matchStatus, sizeof s_matchStatus, "COULD NOT START THE MATCH");
        NetplaySetup_ArmTieRules(0);
        NetplayLobby_RestoreTactics();
        SetExitMenuFlag();
        return;
    }

    snprintf(s_matchStatus, sizeof s_matchStatus, "PLAYING");
    _gFrameStepInput = 1;               /* one frame of input at a time (game_loop.h) */
    if (FORK_HOOK(liveMatchStart))
        online_menus_fork()->liveMatchStart();
    InitAndPlayGame(&_selectedTeams[0], &_selectedTeams[1]);
    s_lobbyMatches++;
    {   /* The match is over and the menus have the screen. A live match comes back with
         * _playGame still set -- it ends on the session's last frame, not through the game's
         * own end of match, which is what clears it (game_timers.c) -- and while it is set,
         * the DOS graphics draw every screen in the pitch's palette (platform_sdl.c): HOW
         * WAS THE MATCH? and the lobby after it came up with olive buttons. */
        extern volatile uint16_t _playGame;
        _playGame = 0;
    }
    {   /* One player sits at the menus again. The match set _twoPlayers (netplay_setup.c); left on, a
         * lone pad is player 2's (input_sdl.c, split_pad) and does nothing in the lobby and the
         * menus after it. The next match sets it again. (From tommysammy1976's Vampire V4 port.) */
        extern uint16_t _twoPlayers;
        _twoPlayers = 0;
    }

    /* Back to the lobby with the same player: a rematch is two GOs and a START, as it
     * is in SWOS 2020. The menu is shown afresh (OnlineMenus_EnterLobby) rather than
     * carried on with, since the match has had the screen. */
    {
        extern uint16_t _statsTeam1Goals, _statsTeam2Goals;
        const char *why;
        int32_t outcome = NetplayMatch_LiveOutcome(&why);
        const LobbyRules *rules = NetplayLobby_Rules();
        char notice[64];
        s_matchEndedEarly = outcome == NETPLAY_LIVE_ENDED_EARLY;
        if (s_matchEndedEarly && why[0])
            snprintf(notice, sizeof notice, "%s", why);
        else if (!s_matchEndedEarly && rules->legs == 2 && rules->leg == 1)
            snprintf(notice, sizeof notice, "FIRST LEG %u-%u - GO FOR THE SECOND LEG",
                     (unsigned)_statsTeam1Goals, (unsigned)_statsTeam2Goals);
        else
            snprintf(notice, sizeof notice, rules->mode == LOBBY_MODE_LEAGUE ? "FULL TIME" :   /* (its leg is played) */
                     "FULL TIME - PRESS GO FOR A REMATCH");
        if (FORK_HOOK(liveMatchEnd))
            online_menus_fork()->liveMatchEnd(!s_matchEndedEarly, why);
        tell_service(!s_matchEndedEarly);       /* (before the rules move on: the leg it was) */
        /* A two-leg tie moves on (the host's rules; the joiner hears of it). */
        NetplayLobby_MatchPlayed(!s_matchEndedEarly, _statsTeam1Goals, _statsTeam2Goals);
        if (!s_matchEndedEarly)
            how_it_was_settled();
        NetplayMatch_Finish();
        (void)NetplayLobby_Rematch(notice);     /* on failure the lobby says why */
        /* HOW WAS THE MATCH? -- with the link to the other player kept polled, so a
         * player can take their time without the rematch connection timing out. */
        Platform_SetFrameHook(lobby_frame_hook);
        {
            const LobbyPlayer *other = NetplayLobby_Player(3 - NetplayLobby_LocalPlayer());
            rate_match(other ? other->name : NULL, outcome, why);
        }
    }
    s_testReady = getenv("SWOS_LOBBY_READY") != NULL;
    s_lobbyAgain = 1;
    SetExitMenuFlag();
}

/* OPEN: which style (hostGameMessageMenu), then advertise a game and wait. The game is
 * played in the HOST's style: whoever joins takes it for that game (p2p_link.c). */
static void open_game_for(const char *who);
static void matchMaking_openGame_onSelect(void) { open_game_for(NULL); }

/* (who: an invitation -- the game is for that player alone; a league or cup match picked instead
 *  is its opponent's, as ever) */
static void open_game_for(const char *who)
{
    if (!s_mmCanHost)
        return;                         /* (not now; the box is grey, as SWOS 2020's) */
    snprintf(s_openFor, sizeof s_openFor, "%s", who ? who : "");
    /* A service with ranked and league / cup matches asks what this one is for first. */
    s_openMode = Account_Has(ACCOUNT_HAS_RANKED) ? Account_ChooseMode() : LOBBY_MODE_FRIENDLY;
    if (s_openMode < 0) {
        s_openMode = LOBBY_MODE_FRIENDLY;
        s_openFor[0] = '\0';
        return;
    }
    if (s_openMode == LOBBY_MODE_LEAGUE)
        s_openFor[0] = '\0';
    /* A match picked with its own style (a league or cup match's ranking): no question. */
    if (Account_Has(ACCOUNT_HAS_RANKED) && Account_ChosenStyle() >= 0) {
        extern void GameplayStyle_Set(int dos, int persist);
        GameplayStyle_Set(Account_ChosenStyle(), 1);
        fprintf(stderr, "[mm] hosting a %s game (the match's)\n", Gameplay_StyleName(Account_ChosenStyle()));
        mm_open_game();
        return;
    }
    s_askStyle = 1;
    OnlineMenus_Show(SWOS2020_MENU(hostGameMessageMenu));
    s_askStyle = 0;                 /* EXIT, or the answer (which cleared it already) */
}

/* LEAVE: stop advertising, or withdraw a join request. */
static void matchMaking_cancelGame_onSelect(void)
{
    if (!s_mmCanCancel)
        return;
    MmClient_LeaveGame();
}

/* A host row: ask to join that game. Which row was clicked is recovered from the
 * menu's selected entry -- CalcMenuEntryAddress is ordinal -> address, so this
 * is the inverse. */
static int32_t current_ordinal(void)
{
    /* The live menu's backing buffer. Declared as a byte array to match its real
     * storage in swos_globals.c (`currentMenu: ds.b $16` + the adjacent
     * menuEntries) -- the same spelling animated_patterns.c and
     * highlights_menu.c use. */
    extern uint8_t _currentMenu[];
    const Menu *menu = (const Menu *)_currentMenu;
    const uint8_t *base = _currentMenu + MENU_HEADER_SIZE;
    const uint8_t *sel  = (const uint8_t *)menu->selectedEntry;
    if (!sel || sel < base)
        return -1;
    return (int32_t)((size_t)(sel - base) / MENUENTRY_STRIDE);
}

static void matchMaking_host_onSelect(void)
{
    int32_t ord = current_ordinal();
    int32_t row = ord - MatchMakingMenu_host_00;
    int32_t numGames = 0;
    const MmGame *games = MmClient_OpenGames(&numGames);

    if (row < 0 || row >= MatchMakingMenu_kGS_MaxRows)
        return;
    if (s_rowGame[row] < 0 || s_rowGame[row] >= numGames)
        return;
    {
        char allowed[MM_GAME_DATA_MAX];
        if (!mm_may_join(&games[s_rowGame[row]], allowed, sizeof allowed)) {
            fprintf(stderr, "[mm] not joining %s's game: a league or cup match for %s\n",
                    games[s_rowGame[row]].owner, allowed);
            set_entry(MatchMakingMenu_desc, "YOU ARE NOT ALLOWED TO JOIN", 0, 0);
            return;
        }
    }
    MmClient_JoinGame(games[s_rowGame[row]].owner);
}

/* A user row. Upstream opens playerInfoMenu here: the account service's to show
 * (Account_UserSelected; OpenSWOS's has nothing to show yet). */
static void matchMaking_users_onSelect(void)
{
    const int32_t row = current_ordinal() - MatchMakingMenu_users_00;
    const OnlineMenusFork *f = online_menus_fork();
    if (row < 0 || row >= MatchMakingMenu_kGS_MaxRows2)
        return;
    if (f && f->ownsMatchMaking && f->userAt) {
        /* (the fork's table has its own list, paged: until 2026-12-09 this read s_userRow, which
         *  only OpenSWOS's table fills, and a click on a name did nothing -- Playa) */
        const char *name = f->userAt(row);
        if (name && name[0]) {
            Account_HostFromInfo(s_mmCanHost);
            Account_UserSelected(name);
            Account_HostFromInfo(0);
            if (Account_HostWanted()) {
                /* (there: one of their matches against this player picked, or an invitation) */
                char who[32];
                const int32_t mode = Account_InviteTaken(who, sizeof who);
                if (mode >= 0)
                    fprintf(stderr, "[mm] an invitation: the game opened next is for one player\n");
                open_game_for(mode >= 0 ? who : NULL);    /* (what for and the style: asked as ever) */
            }
        }
        return;
    }
    if (s_userRow[row][0])
        Account_UserSelected(s_userRow[row]);
}

/* EXIT: leave the lobby properly rather than abandoning a socket -- otherwise
 * the server keeps advertising a game nobody is behind until the ENET timeout. */
static void matchMaking_exit_onSelect(void)
{
    extern void GameplayStyle_GiveBack(void);
    GameplayStyle_GiveBack();       /* a game joined and left before its lobby */
    MmClient_Disconnect();
    SetExitMenuFlag();
}

/* MY CUSTOM TEAM: the player's three teams for online play (src/custom_team.c). */
static void matchMaking_menuCustomTeam_onSelect(void)
{
    CustomTeam_Manage();
}

static void matchMaking_menuSettings_onSelect(void)
{
    OnlineMenus_Show(SWOS2020_MENU(mmSettingsMenu));
}

/* ======================================================================
 * mmSettingsMenu -- MULTIPLAYER SETTINGS
 *
 * SWOS 2020's rows here (pitch set, sound, commentary, the chat options) set
 * things OpenSWOS does not have, and none of them was ever bound -- the
 * loader maps a handler nobody lists to a no-op. The first two pairs are taken
 * over for multiplayer settings a player would otherwise edit SWOS.ini for:
 * streaming each match to a recorder (docs/NETPLAY.md 7 "The recorder",
 * docs/NETPLAY_SETUP.md 7), and sending match reports (docs/NETPLAY_REPORT.md).
 * Same move as logInMenu_OnInit turning the password row into SERVER.
 * ====================================================================== */

/* What ON means. "server" -- the matchmaker the player logged in to -- is what
 * nearly everyone wants. But if SWOS.ini already names a recorder of its own
 * (host[:port]), THAT is what ON restores, so switching the row off and back on
 * never throws away an address someone typed by hand. */
static char s_recordOn[64];
static char s_recordShown[64];   /* set_text keeps the pointer, so it must outlive the call */

static const char *record_current(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    return g_arcadeOpts ? g_arcadeOpts->record : "";
}

/* The same test match_record.c's resolve_target() makes: "", "off" and
 * "false" are off, anything else names a recorder. */
static int32_t record_is_on(const char *spec)
{
    return spec && spec[0] &&
           SDL_strcasecmp(spec, "off") != 0 && SDL_strcasecmp(spec, "false") != 0;
}

/* ---- SWOS 2020's MULTIPLAYER SETTINGS chat and match rows (SWOS 2020 port, agent A) ----
 * COMMENTARY ([audio] commentary), AUTO CLOSE CHATBOX ([chat] close_after), ESC PRESSING TO QUIT
 * ([netplay] esc_presses), DISABLE CONTROLLER IN CHAT ([chat] controller_off), CHAT WINDOW SCALE
 * ([chat] scale): each this player's own -- the other game is told nothing. SWOS 2020's VIDEO
 * VSYNC row is commented out in its own menu (vsync is on SETTINGS -> VIDEO); DLC SETTING and
 * PITCH SET are its DLC's (those two rows are RECORD MATCHES and SEND MATCH REPORTS here). */
extern void    InputSDL_SetChatPadOff(int on);
extern int     InputSDL_ChatPadOff(void);
extern void    InputSDL_SetEscPresses(int n);
extern int     InputSDL_EscPresses(void);
extern void    DosSound_SetCommentary(int32_t on);
static char s_mmsChatbox[24], s_mmsEsc[16], s_mmsScale[16];

static void mms_save(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    extern const char *g_arcadeIniPath;
    if (g_arcadeOpts && g_arcadeIniPath)
        Settings_Save(g_arcadeOpts, g_arcadeIniPath);
}

static void mms_chat_rows_draw(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    static const char *const k_comm[3] = { "OFF", "ON", "AUTO" };
    const int32_t comm = g_arcadeOpts ? g_arcadeOpts->commentary : 2;
    const int32_t secs = MatchChat_AutoClose(), esc = InputSDL_EscPresses(), sc = MatchChat_Scale();
    set_text(MmSettingsMenu_commentary, k_comm[comm >= 0 && comm <= 2 ? comm : 2]);
    if (secs <= 0)
        snprintf(s_mmsChatbox, sizeof s_mmsChatbox, "NEVER");
    else
        snprintf(s_mmsChatbox, sizeof s_mmsChatbox, "AFTER %d SECOND%s", (int)secs, secs > 1 ? "S" : "");
    set_text(MmSettingsMenu_chatboxTimeout, s_mmsChatbox);
    snprintf(s_mmsEsc, sizeof s_mmsEsc, "%d TIME%s", (int)esc, esc > 1 ? "S" : "");
    set_text(MmSettingsMenu_escPressingMax, s_mmsEsc);
    set_text(MmSettingsMenu_disableControllerInChatbox, InputSDL_ChatPadOff() ? "ON" : "OFF");
    snprintf(s_mmsScale, sizeof s_mmsScale, "%d%sX", (int)(1 + sc / 2), sc % 2 ? ".5" : "");   /* (0..8: 1x .. 5x) */
    set_text(MmSettingsMenu_chatWindowScale, s_mmsScale);
}

static void mmsSelectCommentary(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    if (!g_arcadeOpts)
        return;
    g_arcadeOpts->commentary = (g_arcadeOpts->commentary + 1) % 3;     /* OFF -> ON -> AUTO */
    DosSound_SetCommentary(g_arcadeOpts->commentary);
    mms_save();
}

static void mmsSelectChatboxTimeout(void)       /* (SWOS 2020 counts down: 5, 4 ... 1, 5; here NEVER first) */
{
    extern PlatformInitOptions *g_arcadeOpts;
    const int32_t secs = MatchChat_AutoClose();
    MatchChat_SetAutoClose(secs == 0 ? 5 : secs - 1);   /* (NEVER, 5, 4 ... 1, NEVER) */
    if (g_arcadeOpts)
        g_arcadeOpts->chat_auto_close = MatchChat_AutoClose();
    mms_save();
}

static void mmsSelectEscPressingMax(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    InputSDL_SetEscPresses(InputSDL_EscPresses() % 3 + 1);
    if (g_arcadeOpts)
        g_arcadeOpts->esc_presses = InputSDL_EscPresses();
    mms_save();
}

static void mmsDisableControllerInChatbox(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    InputSDL_SetChatPadOff(!InputSDL_ChatPadOff());
    if (g_arcadeOpts)
        g_arcadeOpts->chat_controller_off = InputSDL_ChatPadOff();
    mms_save();
}

static void mmsChangeChatWindowScale(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    int32_t sc = MatchChat_Scale() + 1;
    MatchChat_SetScale(sc > MATCHCHAT_SCALE_MAX ? 0 : sc);
    if (g_arcadeOpts)
        g_arcadeOpts->chat_scale = MatchChat_Scale();
    mms_save();
}

static void mmsOnInit(void)
{
    const char *cur = record_current();
    if (!s_recordOn[0])
        snprintf(s_recordOn, sizeof s_recordOn, "%s", record_is_on(cur) ? cur : "server");
}

/* Every frame, so the row just follows the setting: ON for the matchmaker, the
 * address itself for a recorder of the player's own so it is not hidden. */
static void mmsOnDraw(void)
{
    const char *cur = record_current();
    /* The label on every draw, not once: a menu is restored from its template
     * when one opened from it closes (see logInMenu_layout). */
    set_text(MmSettingsMenu_pitchSetLabel, "RECORD MATCHES");
    if (!record_is_on(cur)) {
        set_text(MmSettingsMenu_pitchSet, "OFF");
    } else if (SDL_strcasecmp(cur, "server") == 0) {
        set_text(MmSettingsMenu_pitchSet, "ON");
    } else {
        char *c;
        snprintf(s_recordShown, sizeof s_recordShown, "%s", cur);
        for (c = s_recordShown; *c; c++)          /* menu text is upper case */
            if (*c >= 'a' && *c <= 'z')
                *c = (char)(*c - 'a' + 'A');
        set_text(MmSettingsMenu_pitchSet, s_recordShown);
    }
    /* After an online match, both players' logs and ratings, zipped, to the server
     * (include/match_report.h). */
    set_text(MmSettingsMenu_soundFxLabel, "SEND MATCH REPORTS");
    set_text(MmSettingsMenu_soundFx, MatchReport_Enabled() ? "ON" : "OFF");
#ifndef SWOS_TEST_RULES
    set_visible(MmSettingsMenu_soundFxLabel, 0);   /* (a public release sends none: match_report.c) */
    set_visible(MmSettingsMenu_soundFx, 0);
#endif
    mms_chat_rows_draw();
    if (FORK_HOOK(settingsDraw))
        online_menus_fork()->settingsDraw();
    /* SWOS 2020's other rows -- ACCEPT SOUND, JOIN AMIGA SUPER LEAGUE, JOIN DISCORD, HELP DESK --
     * are a fork's (United's), not this project's: hidden (the cursor passes over a hidden entry
     * to the next one its way), CHAT WINDOW SCALE moved up into ACCEPT SOUND's place and MY CUSTOM
     * TEAM under it. A fork that builds them keeps them (PROJECT_HIDE_SWOS2020_EXTRAS). */
    if (PROJECT_HIDE_SWOS2020_EXTRAS) {
        set_visible(MmSettingsMenu_acceptSoundLabel, 0);
        set_visible(MmSettingsMenu_acceptSound, 0);
        entry_at(MmSettingsMenu_chatWindowScaleLabel)->y = entry_at(MmSettingsMenu_acceptSoundLabel)->y;
        entry_at(MmSettingsMenu_chatWindowScale)->y = entry_at(MmSettingsMenu_acceptSound)->y;
        set_visible(MmSettingsMenu_joinASL, 0);
        set_visible(MmSettingsMenu_joinDiscord, 0);
        set_visible(MmSettingsMenu_helpDesk, 0);
        entry_at(MmSettingsMenu_createOwnCustom)->y = (uint16_t)(entry_at(MmSettingsMenu_chatWindowScale)->y + 12);
    }
}

/* MY CUSTOM TEAM: the slots, as MATCH MAKING's button opens them. */
static void mmsSelectCreateOwnCustom(void)
{
    CustomTeam_Manage();
}

/* Toggle and keep it, both places it lives: SWOS.ini, the way the SERVER row
 * writes it, and the live value match_record.c reads as each match starts --
 * so it applies to the very next match with no restart. */
static void mmsSelectPitchSet(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    extern const char *g_arcadeIniPath;

    if (!g_arcadeOpts)
        return;
    if (!s_recordOn[0])
        snprintf(s_recordOn, sizeof s_recordOn, "server");

    /* "off", not "": an empty record= is the default, which records (main.c). */
    if (record_is_on(g_arcadeOpts->record))
        snprintf(g_arcadeOpts->record, sizeof g_arcadeOpts->record, "off");
    else
        snprintf(g_arcadeOpts->record, sizeof g_arcadeOpts->record, "%s", s_recordOn);

    MatchRecord_SetConfigured(g_arcadeOpts->record);
    if (g_arcadeIniPath)
        Settings_Save(g_arcadeOpts, g_arcadeIniPath);
}

/* SEND MATCH REPORTS, on the SOUND FX row: the same two places as RECORD MATCHES. */
static void mmsSelectSoundFx(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    extern const char *g_arcadeIniPath;

    if (!g_arcadeOpts)
        return;
    g_arcadeOpts->reports = !g_arcadeOpts->reports;
    MatchReport_SetEnabled(g_arcadeOpts->reports);
    if (g_arcadeIniPath)
        Settings_Save(g_arcadeOpts, g_arcadeIniPath);
}

static void matchMaking_rankings_onSelect(void)
{
    OnlineMenus_Show(SWOS2020_MENU(rankingsMenu));
}

/* ======================================================================
 * Handler table. Unlisted names are bound to a no-op by the loader.
 * ====================================================================== */
#define HANDLER(fn)            { #fn, (void *)fn, SYM_FUNC }
#define HANDLER_AS(name, fn)   { name, (void *)fn, SYM_FUNC }

static const MenuSymbol k_handlers[] = {
    /* ~SetExitMenuFlag in the .mnu files is the SWOS routine of the same name. */
    HANDLER(SetExitMenuFlag),

    HANDLER(rateMatch_OnInit),
    HANDLER(rateMatch_OnDraw),
    HANDLER(rateMatch_star_OnSelect),
    HANDLER(rateMatch_issues_OnSelect),
    HANDLER(rateMatch_send_OnSelect),
    HANDLER(rateMatch_skip_OnSelect),

    HANDLER(logInMenu_OnInit),
    HANDLER(logInMenu_OnDraw),
    HANDLER(usernameInput_OnSelect),
    /* The .mnu calls it the password input; it is the SERVER address here. */
    HANDLER(passwordInput_OnSelect),
    HANDLER(showPassword_OnSelect),
    HANDLER(registerUserMenuNews_OnSelect),
    HANDLER(registerUserMenuNews2_OnSelect),
    HANDLER(registerUserMenuNews3_OnSelect),
    HANDLER(rememberLogInInfo_OnSelect),
    /* SHOW PASSWORD has nothing left to show -- the row is hidden in OnInit. */
    HANDLER_AS("showPassword_OnSelect", SetExitMenuFlag),
    HANDLER(liveCast_OnSelect),
    HANDLER(logInMenuLogInContinue_OnSelect),
    HANDLER(logInMenuNews_OnSelect),

    HANDLER(matchMakingMenu_OnInit),
    HANDLER(matchMakingMenu_OnDraw),
    HANDLER(matchMaking_menuSettings_onSelect),
    HANDLER(matchMaking_menuCustomTeam_onSelect),
    HANDLER(mmsSelectCreateOwnCustom),
    /* MULTIPLAYER SETTINGS: its first row is RECORD MATCHES. */
    HANDLER(mmsOnInit),
    HANDLER(mmsOnDraw),
    HANDLER(mmsSelectPitchSet),
    HANDLER(mmsSelectSoundFx),
    HANDLER(mmsSelectCommentary),
    HANDLER(mmsSelectChatboxTimeout),
    HANDLER(mmsSelectEscPressingMax),
    HANDLER(mmsDisableControllerInChatbox),
    HANDLER(mmsChangeChatWindowScale),
    HANDLER(matchMaking_rankings_onSelect),
    HANDLER(matchMaking_openGame_onSelect),
    HANDLER(matchMaking_cancelGame_onSelect),
    HANDLER(matchMaking_host_onSelect),
    HANDLER(matchMaking_users_onSelect),
    HANDLER(matchMaking_exit_onSelect),

    HANDLER(hostGameMessageMenu_OnInit),
    HANDLER(hostGameMessageMenu_OnDraw),
    HANDLER(hostGameMessageMenu_button1_OnSelect),
    HANDLER(hostGameMessageMenu_button2_OnSelect),
    HANDLER(hostGameMessageMenu_button3_OnSelect),

    HANDLER(mpWaitingMenu_OnInit),
    HANDLER(mpWaitingMenu_OnDraw),
    HANDLER(mpWaiting_menuExit_OnSelect),

    HANDLER(mpGameSetupMenu_OnInit),
    HANDLER(mpGameSetupMenu_OnDraw),
    HANDLER(mpGameSetup_teams_onSelect),
    HANDLER(mpGameSetup_tactics_onSelect),
    HANDLER(customTacticsWarningMenu_OnInit),
    HANDLER(customTacticsWarningMenu_OnDraw),
    HANDLER(kitsAlike_OnInit),
    HANDLER(kitsAlike_OnDraw),
    HANDLER(kitsAlike_play_OnSelect),
    HANDLER(kitsAlike_uniform_OnSelect),
    HANDLER(mpGameSetup_go_onSelect),
    HANDLER(selectLegOpt1),
    HANDLER(selectEtPen1),
    HANDLER(selectKickOffBack1),
    HANDLER(selectGameLength1),
    HANDLER(selectPitchType1),
    HANDLER(selectMinSubs1),
    HANDLER(selectMaxSubs1),
    HANDLER(selectRankedModeOption1),
    HANDLER(selectGgpoFrameDelayDec),
    HANDLER(selectGgpoFrameDelayInc),
    HANDLER(selectGGPOFrameDelay),
    HANDLER(matchMaking_chat_scrollUp_onSelect),
    HANDLER(matchMaking_chat_scrollDown_onSelect),
    HANDLER(selectInputChatMsg),
    HANDLER(selectMPSettingStart),
    HANDLER(selectMPSettingExit),

    /* Exit and cancel buttons. Offline there is nothing to cancel or leave on a
     * server, so all of them just close their menu. */
    HANDLER_AS("cupMatchView_exit_onSelect",         SetExitMenuFlag),
    HANDLER_AS("exitNewsMenu_OnSelect",              SetExitMenuFlag),
    HANDLER_AS("exitRankingMenu_OnSelect",           SetExitMenuFlag),
    HANDLER_AS("hostGameMessageMenu_exit_OnSelect",  SetExitMenuFlag),
    HANDLER_AS("leagueInfo1_exit_onSelect",          SetExitMenuFlag),
    HANDLER_AS("leagueInfo2_exit_onSelect",          SetExitMenuFlag),
    HANDLER_AS("leagueInfoMain_exit_onSelect",       SetExitMenuFlag),
    HANDLER_AS("leagueInfoView_exit_onSelect",       SetExitMenuFlag),
    HANDLER_AS("logInMenuCancel_OnSelect",           SetExitMenuFlag),
    HANDLER_AS("logInMenuOfflinelogOut_OnSelect",    logInMenuAbout_OnSelect),
    HANDLER_AS("mLogReaderMenu_exit_onSelect",       SetExitMenuFlag),
    HANDLER_AS("mLogStatsMenu_exit_onSelect",        SetExitMenuFlag),
    HANDLER_AS("mLogTickerMenu_exit_onSelect",       SetExitMenuFlag),
    HANDLER_AS("matchView_exit_onSelect",            SetExitMenuFlag),
    HANDLER_AS("messageMenu_no_OnSelect",            SetExitMenuFlag),
    HANDLER_AS("messageMenu_yes_OnSelect",           SetExitMenuFlag),
    HANDLER_AS("myFriendlyStatsMenu_exit_OnSelect",  SetExitMenuFlag),
    HANDLER_AS("myRankedStatsMenu_exit_OnSelect",    SetExitMenuFlag),
    HANDLER_AS("selectExitOpenLobby",                SetExitMenuFlag),
};

#undef HANDLER
#undef HANDLER_AS

static const void *find_handler(const char *name)
{
    for (size_t i = 0; i < sizeof k_handlers / sizeof k_handlers[0]; i++)
        if (strcmp(k_handlers[i].name, name) == 0)
            return k_handlers[i].ptr;
    return NULL;
}

/* TAB in the lobby opens its chat field, as TAB opens the chat in a match (ChatLine_SetTabOpener);
 * a TAB in the field closes it again, unsaid (selectInputChatMsg). Only with the lobby itself the
 * screen, open, and no field being typed in. The field is opened from the lobby's draw, not from
 * the event that brought the TAB (s_tabChat): typing in it runs the menu's own loop. */
static int32_t lobby_tab_chat(void)
{
    extern uint8_t _currentMenu[];
    extern volatile uint16_t _gTextInputActive;
    if (_gTextInputActive || ((Menu *)_currentMenu)->onDraw != (MenuVoidFn)mpGameSetupMenu_OnDraw ||
        NetplayLobby_State() != LOBBY_OPEN)
        return 0;
    s_tabChat = 1;
    return 1;
}

void OnlineMenus_Init(void)
{
    static int32_t registered;
    if (registered)
        return;
    registered = 1;
    ChatLine_SetTabOpener(lobby_tab_chat);
    MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    if (FORK_HOOK(init))
        online_menus_fork()->init();
    Account_Init();             /* (a fork's own screens: online_account.h) */
}

/* ======================================================================
 * --menu=<name>, --matchmaker-menu[=name]
 * ====================================================================== */
static char s_startMenu[64];
static char s_autoLogin[MM_NAME_MAX];

void OnlineMenus_SetAutoLogin(const char *name)
{
    snprintf(s_autoLogin, sizeof s_autoLogin, "%s", (name && name[0]) ? name : "PLAYER");
    snprintf(s_username, sizeof s_username, "%s", s_autoLogin);
    name_small(s_username);
    OnlineMenus_SetStartMenu("swos2020/matchMakingMenu");
}

static int32_t s_quitAfterStart;

void OnlineMenus_SetStartMenu(const char *name)
{
    snprintf(s_startMenu, sizeof s_startMenu, "%s", name);
    s_quitAfterStart = 0;               /* (another start menu: the main menu after it) */
}

/* --online, and the online client (make ONLINE_CLIENT=1): the multiplayer log-in first --
 * with quitAfter, leaving it quits the game. */

void OnlineMenus_StartOnline(int32_t quitAfter)
{
    OnlineMenus_SetStartMenu("swos2020/logInMenu");
    s_quitAfterStart = quitAfter;
}

int32_t OnlineMenus_QuitAfterStartMenu(void)
{
    return s_quitAfterStart;
}

/* --netplay-lobby=host|join: two instances on one machine meet over loopback and open
 * the lobby, the way a matchmaking handoff would -- how the lobby menu gets tried
 * without a server or a second computer. */
static int32_t s_loopbackLobby;     /* 0 off, 1 host, 2 join */

int32_t OnlineMenus_SetLoopbackLobby(const char *role)
{
    if (role && strcmp(role, "host") == 0)      s_loopbackLobby = 1;
    else if (role && strcmp(role, "join") == 0) s_loopbackLobby = 2;
    else                                        return 1;
    return 0;
}

int32_t OnlineMenus_ShowStartMenu(void)
{
    if (s_loopbackLobby) {
        enum { kHostPort = 23921, kJoinPort = 23922 };
        char peer[24];
        const char *list[1] = { peer };
        int32_t player = s_loopbackLobby;

        s_loopbackLobby = 0;        /* once, like --menu */
        OnlineMenus_Init();
        snprintf(peer, sizeof peer, "127.0.0.1:%d", player == 1 ? kJoinPort : kHostPort);
        s_matchPlayer = player;
        snprintf(s_myName, sizeof s_myName, "%s", player == 1 ? "HOST" : "JOIN");
        snprintf(s_matchStatus, sizeof s_matchStatus, "CONNECTING OVER LOOPBACK");
        P2PLink_SetPlayer(player);      /* as the matchmaker's games are: whose style is played */
        if (P2PLink_Punch(list, 1, (uint16_t)(player == 1 ? kHostPort : kJoinPort)) != 0)
            return 0;
        OnlineMenus_Show(SWOS2020_MENU(mpWaitingMenu));
        return 1;
    }
    if (!s_startMenu[0])
        return 0;
    char name[sizeof s_startMenu];
    memcpy(name, s_startMenu, sizeof name);
    s_startMenu[0] = '\0';      /* once: the front end can be re-entered after a match */
    OnlineMenus_Init();
    /* --matchmaker-menu: log in before the menu opens, so it comes up live.
     * Driving the lobby under gdb does not work -- a process stopped at a
     * breakpoint sends no ENET keepalives and the server times it out -- so this
     * is how the real menu gets looked at. */
    const int32_t online = s_autoLogin[0] != 0;
    if (online) {
        const char *au = getenv("SWOS_MM_AUTO");
        s_mmAuto = (au && !strcmp(au, "host")) ? MM_AUTO_HOST :
                   (au && !strcmp(au, "join")) ? MM_AUTO_JOIN : MM_AUTO_OFF;
        World_OnlineEnter();        /* (96/97 before the log-in: the server's tag is taken there) */
        MmClient_SetAccountToken(Account_MatchmakerToken(s_autoLogin));
        MmClient_Connect(mm_host(), mm_port(), s_autoLogin, NULL);
        s_autoLogin[0] = '\0';
    }
    P2PMenu_Init();             /* --menu=p2p/p2pMenu wants its handlers too */
    ControlsMenu_Init();
    { extern void SettingsMenus_Init(void); SettingsMenus_Init(); }   /* (--menu=openswos/settingsMenu) */
    CreditsMenu_Init();              /* (--menu=openswos/creditsMenu, openswos/fullCreditsMenu) */
    ModsMenu_Init();            /* (--menu=openswos/modsMenu) */
    ContiView_Init();           /* (--menu=openswos/contiConfsMenu, ...) */
    NatRankView_Init();         /* (--menu=openswos/natRankingMenu) */
    PlayerRecords_Init();       /* (--menu=openswos/playerRecordsMenu) */
    TrophyRoom_Init();          /* (--menu=openswos/trophyRoomMenu) */
    TopScorers_Init();
    { extern void ModEntries_Init(void); ModEntries_Init(); }   /* (--menu=openswos/modEntriesMenu) */
    { extern void TeamPacksMenu_Init(void); TeamPacksMenu_Init(); }   /* (--menu=openswos/teamPacksMenu) */
    if (!strcmp(name, CREDITS_MENU_NAME))
        CreditsMenu_Show();         /* with its photos' palette, as the button opens it */
    else if (!strcmp(name, SWOS2020_MENU(selectMyCustomTeams)))
        CustomTeam_Manage();        /* the slots AND what choosing one does, as its button */
    else if (!strncmp(name, CHOICE_MENU_NAME ":", sizeof CHOICE_MENU_NAME)) {   /* (<slug>:<key>) */
        char slug[64];
        const char *rest = name + sizeof CHOICE_MENU_NAME, *colon = strchr(rest, ':');
        snprintf(slug, sizeof slug, "%.*s", colon ? (int)(colon - rest) : 0, rest);
        if (!colon || !ModsMenu_ShowChoices(slug, colon + 1))
            OnlineMenus_Show(MODS_MENU_NAME);
    }
    else if (!strcmp(name, "openswos/settingsPage")) {   /* (as one of its screens: settings_menus.c) */
        extern void SettingsMenus_ShowPageFor(const char *which);
        SettingsMenus_ShowPageFor(getenv("SWOS_SETTINGS_FAKE"));
    }
#if defined(SWOS_SDL_BUILD) && SWOS_WORLDS
    else if (!strcmp(name, "openswos/worldMenu")) {      /* (its list is filled by world_menu.c) */
        extern void WorldMenu_ShowFor(const char *scene);
        WorldMenu_ShowFor(getenv("SWOS_WORLD_FAKE"));
    }
#endif
    else
        OnlineMenus_Show(name);
    if (online)
        World_OnlineLeave();
    return 1;
}

/* ======================================================================
 * --menu-selftest
 * ====================================================================== */
int32_t OnlineMenus_SelfTest(void)
{
    OnlineMenus_Init();
    printf("[online-menus] self-test: the JSON-only menus\n");

    int32_t menus = 0, entries = 0, failed = 0;
#define VERIFY_MENU(menu, key, prefix, count)                                        \
    do {                                                                             \
        int bad = MenuJson_VerifyDynamic(key, count);                                \
        menus++;                                                                     \
        entries += count;                                                            \
        if (bad) {                                                                   \
            failed++;                                                                \
            printf("  FAIL %-26s %s\n", #menu, bad < 0 ? "did not load" : "mismatch (see log)"); \
        }                                                                            \
    } while (0);
    SWOS2020_MENUS(VERIFY_MENU)
#undef VERIFY_MENU

    /* OpenSWOS's own, checked the same way (src/p2p_menu.c, and HOW WAS THE MATCH?). */
    {
        int bad = MenuJson_VerifyDynamic(RATE_MATCH_MENU, RateMatch_numEntries);
        menus++;
        entries += RateMatch_numEntries;
        if (bad) {
            failed++;
            printf("  FAIL %-26s %s\n", "rateMatchMenu", bad < 0 ? "did not load" : "mismatch (see log)");
        }
    }
    P2PMenu_Init();
    {
        int bad = MenuJson_VerifyDynamic(P2P_MENU_NAME, P2P_MENU_ENTRIES);
        menus++;
        entries += P2P_MENU_ENTRIES;
        if (bad) {
            failed++;
            printf("  FAIL %-26s %s\n", "p2pMenu", bad < 0 ? "did not load" : "mismatch (see log)");
        }
    }
    ControlsMenu_Init();
    {
        int bad = MenuJson_VerifyDynamic(CONTROLS_MENU_NAME, CONTROLS_MENU_ENTRIES);
        menus++;
        entries += CONTROLS_MENU_ENTRIES;
        if (bad) {
            failed++;
            printf("  FAIL %-26s %s\n", "controlsMenu", bad < 0 ? "did not load" : "mismatch (see log)");
        }
    }
    {   /* SWOS 2020's OPTIONS screens and CONTROLLER SETUP (src/settings_menus.c) */
        static const struct { const char *name; int entries; } k_settings[] = {
            { "openswos/settingsMenu", 12 }, { "openswos/settingsPage", 52 }, { "openswos/joypadConfigMenu", 44 },
        };
        extern void SettingsMenus_Init(void);
        SettingsMenus_Init();
        for (size_t si = 0; si < sizeof k_settings / sizeof k_settings[0]; si++) {
            int bad = MenuJson_VerifyDynamic(k_settings[si].name, k_settings[si].entries);
            menus++;
            entries += k_settings[si].entries;
            if (bad) {
                failed++;
                printf("  FAIL %-26s %s\n", k_settings[si].name + 9, bad < 0 ? "did not load" : "mismatch (see log)");
            }
        }
    }
    ModsMenu_Init();
    {
        int bad = MenuJson_VerifyDynamic(MODS_MENU_NAME, MODS_MENU_ENTRIES);
        menus++;
        entries += MODS_MENU_ENTRIES;
        if (bad) {
            failed++;
            printf("  FAIL %-26s %s\n", "modsMenu", bad < 0 ? "did not load" : "mismatch (see log)");
        }
        { extern void ModEntries_Init(void); ModEntries_Init(); }
        bad = MenuJson_VerifyDynamic("openswos/modEntriesMenu", 12);
        menus++;
        entries += 12;
        if (bad) {
            failed++;
            printf("  FAIL %-26s %s\n", "modEntriesMenu", bad < 0 ? "did not load" : "mismatch (see log)");
        }
        bad = MenuJson_VerifyDynamic(MOD_PAGE_MENU_NAME, MOD_PAGE_MENU_ENTRIES);
        menus++;
        entries += MOD_PAGE_MENU_ENTRIES;
        if (bad) {
            failed++;
            printf("  FAIL %-26s %s\n", "modPageMenu", bad < 0 ? "did not load" : "mismatch (see log)");
        }
        bad = MenuJson_VerifyDynamic(CHOICE_MENU_NAME, CHOICE_MENU_ENTRIES);
        menus++;
        entries += CHOICE_MENU_ENTRIES;
        if (bad) {
            failed++;
            printf("  FAIL %-26s %s\n", "choiceMenu", bad < 0 ? "did not load" : "mismatch (see log)");
        }
    }
    {   /* a world career's CONTINENTAL CUPS (src/conti_view.c) */
        static const struct { const char *name; int entries; } k_conti[] = {
            { CONTI_CONFS_MENU_NAME, CONTI_CONFS_MENU_ENTRIES }, { CONTI_ROUNDS_MENU_NAME, CONTI_ROUNDS_MENU_ENTRIES },
            { CONTI_ROUND_MENU_NAME, CONTI_ROUND_MENU_ENTRIES },
            { NAT_RANKING_MENU_NAME, NAT_RANKING_MENU_ENTRIES },   /* (FIFA RANKING: nat_rank_view.c) */
            { TROPHY_ROOM_MENU_NAME, TROPHY_ROOM_MENU_ENTRIES },   /* (TROPHY ROOM: trophy_room.c) */
            { TOP_SCORERS_MENU_NAME, TOP_SCORERS_MENU_ENTRIES },   /* (TOP SCORERS: career_scorers.c) */
            { PLAYER_RECORDS_MENU_NAME, PLAYER_RECORDS_MENU_ENTRIES }, /* (PLAYER RECORDS: player_records.c) */
        };
        ContiView_Init();
        NatRankView_Init();
        TrophyRoom_Init();
        TopScorers_Init();
        PlayerRecords_Init();
        for (size_t ci = 0; ci < sizeof k_conti / sizeof k_conti[0]; ci++) {
            int bad = MenuJson_VerifyDynamic(k_conti[ci].name, k_conti[ci].entries);
            menus++;
            entries += k_conti[ci].entries;
            if (bad) {
                failed++;
                printf("  FAIL %-26s %s\n", k_conti[ci].name + 9, bad < 0 ? "did not load" : "mismatch (see log)");
            }
        }
    }
    CreditsMenu_Init();
    {
        int bad = MenuJson_VerifyDynamic(CREDITS_MENU_NAME, CREDITS_MENU_ENTRIES);
        menus++;
        entries += CREDITS_MENU_ENTRIES;
        if (bad) {
            failed++;
            printf("  FAIL %-26s %s\n", "creditsMenu", bad < 0 ? "did not load" : "mismatch (see log)");
        }
    }
    {
        int bad = MenuJson_VerifyDynamic(FULL_CREDITS_MENU_NAME, 1);
        menus++;
        entries += 1;
        if (bad || CreditsMenu_FullCreditsLines() <= 0) {
            failed++;
            printf("  FAIL %-26s %s\n", "fullCreditsMenu", bad < 0 ? "did not load" : bad ? "mismatch (see log)" :
                   "data/CREDITS.txt did not load");
        }
    }

#define NAME_STRING(fn) #fn,
    static const char *const handlers[] = { SWOS2020_MENU_CALLBACKS(NAME_STRING) };
#undef NAME_STRING
    int32_t numHandlers = (int32_t)(sizeof handlers / sizeof handlers[0]), ported = 0;
    for (int32_t i = 0; i < numHandlers; i++)
        if (find_handler(handlers[i]) || menu_resolve(handlers[i]))
            ported++;

    printf("  %d menus, %d entries unpacked and checked against their JSON: %d failed\n",
           menus, entries, failed);
    printf("  handlers: %d of %d ported, the rest run as no-ops\n", ported, numHandlers);
    printf("[online-menus] self-test %s\n", failed ? "FAILED" : "passed");
    fflush(stdout);
    return failed != 0;
}

/* ---- a fork's own online screens (the table at the top) ---- */
#if defined(__has_include)
#if __has_include("online_menus_fork.inc")
#define ONLINE_MENUS_FORK 1
#include "online_menus_fork.inc"        /* defines online_menus_fork() */
#endif
#endif
#ifndef ONLINE_MENUS_FORK
static const OnlineMenusFork *online_menus_fork(void) { return NULL; }
#endif
