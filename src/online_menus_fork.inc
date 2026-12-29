/*
 * online_menus_fork.inc -- SWOS United's own online screens: SWOS 2020's MATCH MAKING table, its
 * lobby (LOCATIONS, the stars, GO's tick and cross, TEAM DB), CHOOSE GAMEPLAY's buttons, the join
 * and accept sounds, "USING <pad>", the Discord match's start and end (Playaveli's, and United's
 * own). OpenSWOS's src/online_menus.c includes this file at its END when it exists (OpenSWOS has
 * none) and asks online_menus_fork() for these hooks (its OnlineMenusFork table) -- so a merge of
 * OpenSWOS never meets United's screens. Same translation unit: this code sees that file's helpers.
 */
#include "live_ticker.h"        /* the match on Discord (the discord2020 mod) */
#include "swos_io.h"            /* swos_data_path: the online sounds */
#include "kit_art.h"            /* KitArt_Return */
#include "mod_api.h"            /* ModApi_SettingInt: [mod.menus2020] accept_sound */

extern void United_StyleIconPixels(int32_t icon, uint8_t out[16 * 16]);   /* (united_ui.h) */
extern int32_t United_ButtonIcons(void);

#ifndef PROJECT_SWOS2020_MATCHMAKING
#define PROJECT_SWOS2020_MATCHMAKING 0
#endif

/* Which server to talk to. There is no account service -- the matchmaker has no
 * notion of a password, it takes a name and hands out introductions -- so LOGIN
 * connects with the username typed above and the password is not sent anywhere.
 *
 * Default is a matchmaker on this machine (scripts/run_matchmaker.sh), which is
 * what the whole local setup exists for. SWOS_MM_HOST / SWOS_MM_PORT point it
 * somewhere else without a rebuild. */
/* SWOS 2020's two online sounds (bin/sound_dos), through the one-shot sample. */
/* Both read and converted while MATCH MAKING opens (its first frame), so that a join or an
 * accept -- the moment the link to the other player is measured -- plays them from memory. */
static void online_sounds_preload(void)
{
    extern int AudioSDL_PreloadOverlaySample(const char *path);
    static int32_t done;
    char path[512];
    if (done)
        return;
    done = 1;
    AudioSDL_PreloadOverlaySample(swos_data_path("sound_dos/join.wav", path, sizeof path));
    AudioSDL_PreloadOverlaySample(swos_data_path("sound_dos/accept_1.wav", path, sizeof path));
}

static void online_sound(const char *rel)
{
    extern int  AudioSDL_LoadOverlaySample(const char *path);
    extern void AudioSDL_PlayOverlaySample(void);
    char path[512];
    if (AudioSDL_LoadOverlaySample(swos_data_path(rel, path, sizeof path)) == 0) {
        AudioSDL_PlayOverlaySample();
        fprintf(stderr, "[mm] played %s\n", rel);
    }
}

/* ACCEPT SOUND (MULTIPLAYER SETTINGS): [mod.menus2020] accept_sound, on by default (was
 * [netplay] accept_sound). */
static int32_t accept_sound_on(void) { return ModApi_SettingInt("menus2020", "accept_sound", 1); }

static void mmsAcceptSound(void)
{
    ModApi_SetSetting("menus2020", "accept_sound", accept_sound_on() ? "off" : "on");
}

/* ======================================================================
 * MATCH MAKING as SWOS 2020 draws it (PROJECT_SWOS2020_MATCHMAKING: SWOS United)
 * ======================================================================
 * swos-2020's matchMakingMenu_OnDraw_New / setMatchMakingMenu_New / matchMaking_*_New
 * (src/mpgame.cpp, NEW_ACCEPT_MENU): row 0 of the table is its header (OPEN GAMES (n),
 * MODE, ACTION), the seven rows under it are always drawn (blank when empty), a page of
 * games or of players turns with the red arrows beside each list, and a host with
 * players asking to join sees them in the table, each with ACCEPT -- no prompt. The
 * menu's five states are SWOS 2020's menuMode: not connected, the lobby, hosting
 * (waiting), asked to join someone's game, hosting with players asking.
 *
 * MODE: each game's host sends its style and mode with it (online_menus.c mm_open_game), the
 * matchmaker lists them with the game (Server/User.cpp, Connections.cpp); a game from a
 * build or server without them shows "-". */
#ifndef PROJECT_SWOS2020_MATCHMAKING
#define PROJECT_SWOS2020_MATCHMAKING 0
#endif
#if PROJECT_SWOS2020_MATCHMAKING
#include "text_render.h"        /* GetTextWidth: a name too wide for its column */
#include "united_srn.h"         /* ... and who is too far away for a ranked one */
#include "united_opponents.h"   /* who there is a league or cup match to play against */

static int32_t s_openMode;          /* (defined with the lobby below: what OPEN's game is for) */

enum { MM_ROWS = MatchMakingMenu_kGS_MaxRows - 1, MM_USERS = MatchMakingMenu_kGS_MaxRows2,
       kMmWhiteText = 2, kMmYellowText = 15, kTextLeft = 1 << 15 };
typedef enum { MMM_X, MMM_0_DEFAULT, MMM_1_WAIT, MMM_2_REQUESTED, MMM_3_ACCEPT } MmMenuMode;

static int32_t s_gamesPage, s_usersPage, s_joinersPage;
static char    s_mm2Host[MM_ROWS][MM_NAME_MAX + 8], s_mm2Mode[MM_ROWS][24], s_mm2Action[MM_ROWS][12];
static char    s_mm2User[MM_USERS][MM_NAME_MAX + 4];
static char    s_mm2Head[40], s_mm2Page[24], s_mm2Page2[24], s_mm2Name[MM_NAME_MAX + 8], s_mm2Players[24];

static int32_t is_me(const char *name)
{
    return name && SDL_strcasecmp(name, MmClient_UserName()[0] ? MmClient_UserName() : s_username) == 0;
}

/* This player's own game is in the open list. */
static int32_t mm2_hosting_listed(void)
{
    int32_t i, n = 0;
    const MmGame *games = MmClient_OpenGames(&n);
    for (i = 0; i < n; i++)
        if (is_me(games[i].owner))
            return 1;
    return 0;
}

static MmMenuMode mm2_mode(void)
{
    const MmGameInfo *gi;
    if (MmClient_State() != MM_CONNECTED)
        return MMM_X;
    gi = MmClient_GameInfo();
    if (!gi)
        return MMM_0_DEFAULT;
    if (is_me(gi->owner) || (!gi->owner[0] && mm2_hosting_listed()))   /* (the owner can come a poll late) */
        return gi->numRequested > 0 ? MMM_3_ACCEPT : MMM_1_WAIT;
    return MMM_2_REQUESTED;
}

static int32_t mm2_pages(int32_t n, int32_t per) { return n > 0 ? (n + per - 1) / per : 1; }

/* The players asking to join this host's game that may (Account_JoinAllowed): their indices in
 * gi->requested. Anyone else is refused, once -- a request can arrive in the same poll as
 * another, past the one-shot event. */
static int32_t s_mm2NumRefused;         /* (0 again once nobody asks: the same player may ask again) */
static int32_t mm2_allowed(const MmGameInfo *gi, int32_t *idx)
{
    static char refused[8][MM_NAME_MAX];
    int32_t numRefused = s_mm2NumRefused;
    int32_t i, j, n = 0;
    for (i = 0; gi && i < gi->numRequested; i++) {
        const char *name = gi->requested[i].name;
        if (Account_JoinAllowed(name)) {
            idx[n++] = i;
            continue;
        }
        for (j = 0; j < numRefused; j++)
            if (strcmp(refused[j], name) == 0)
                break;
        if (j == numRefused) {
            snprintf(refused[numRefused % 8], sizeof refused[0], "%s", name);
            s_mm2NumRefused = numRefused = numRefused < 8 ? numRefused + 1 : 8;
            fprintf(stderr, "[mm] refusing '%s': not allowed in this game\n", name);
            MmClient_Eject(name);
        }
    }
    return n;
}

/* The game this player asked to join, while waiting: told apart when it ends, the host's game
 * still open (refused: SWOS 2020's YOU ARE NOT ALLOWED TO JOIN) or gone (THE HOST LEFT). */
static char s_mm2AskedOwner[MM_NAME_MAX];
static char s_mm2NotAllowed[64];        /* (a league or cup match for another: mm_may_join) */
static uint32_t s_mm2NotAllowedUntil;

static int32_t mm2_still_open(const char *owner)
{
    int32_t i, n = 0;
    const MmGame *games = MmClient_OpenGames(&n);
    for (i = 0; owner[0] && i < n; i++)
        if (SDL_strcasecmp(games[i].owner, owner) == 0)
            return 1;
    return 0;
}

/* The text colour and alignment of an entry (SWOS 2020's e->textColor = colour | flags). */
static void text_style(int32_t ordinal, uint16_t color, uint16_t align)
{
    MenuEntry *e = entry_at(ordinal);
    e->stringFlags = (uint16_t)((e->stringFlags & ~(STR_COLOR_MASK | (1u << 15) | (1u << 14))) | color | align);
}

/* SWOS 2020's shortenName / shortenNameScen: the small font's glyphs added up, and the one
 * that goes past the limit becomes a '.' and ends the name. */
static void shorten_dot(char *s, int32_t limit)
{
    extern uint8_t _smallCharsTable[];
    const int32_t spacing = ((CharsTableHeader *)_smallCharsTable)->charSpacing;
    int32_t i, w = 0;
    for (i = 0; s[i]; i++) {
        uint8_t one[2] = { (uint8_t)s[i], 0 };
        w += GetTextWidth(one, _smallCharsTable) - spacing;
        if (w > limit) {
            s[i] = '.';
            s[i + 1] = 0;
            break;
        }
    }
}

static void upper_in_place(char *s)
{
    for (; *s; s++)
        if (*s >= 'a' && *s <= 'z')
            *s = (char)(*s - 'a' + 'A');
}

/* A game's MODE (getMatchMakingModeStr): in which style, for what. The style, then what the
 * game is for: AMIGA FRIENDLY. "FRIENDLY (AMIGA)" filled the 80 wide MODE box from its left
 * edge. (The 60 fps style was shown as AMIGA: only DOS was asked for.) */
static const char *mode_text(char *text, size_t size, int32_t style, int32_t mode)
{
    snprintf(text, size, "%s %s",
             style == GAMEPLAY_DOS ? "DOS" : style == GAMEPLAY_XBLA ? "XBLA" : "AMIGA",
             mode == LOBBY_MODE_RANKED ? "RANKED" : mode == LOBBY_MODE_LEAGUE ? "TOURNEY" : "FRIENDLY");
    return text;
}

/* This player's own game: what OPEN made it for. */
static const char *own_mode(void)
{
    static char text[24];
    return mode_text(text, sizeof text, _gGameplayStyle, s_openMode);
}

/* Another's: what its host sent with it (online_menus.c mm_open_game, "U1;<style>;<mode>"), or "-"
 * from a host or server that sends none. */
static const char *game_mode(const MmGame *g)
{
    static char text[24];
    int style, mode;
    if (sscanf(g->data, "U1;%d;%d", &style, &mode) != 2 || style < 0 || style >= GAMEPLAY_STYLES ||
        mode < LOBBY_MODE_FRIENDLY || mode > LOBBY_MODE_RANKED)
        return "-";
    if (strcmp(g->data, "U1;0;0A") == 0)        /* hosted on an Amiga (amiga_net_online.c): always */
        return "ON AN AMIGA";                   /* this style, always a friendly */
    return mode_text(text, sizeof text, style, mode);
}

/* A game opened for this player alone that is no league or cup match: an invitation. Its kind
 * (LOBBY_MODE_*), or -1. */
static int32_t mm2_invite(const MmGame *g)
{
    char allowed[MM_GAME_DATA_MAX];
    int style, mode;
    if (is_me(g->owner) || sscanf(g->data, "U1;%d;%d", &style, &mode) != 2 || mode == LOBBY_MODE_LEAGUE)
        return -1;
    return mm_may_join(g, allowed, sizeof allowed) && allowed[0] ? mode : -1;
}

/* Whether a game is one this player could not play in: banned from its kind (the host's game
 * refuses them), or too far from its host for a ranked match. NULL: it is not, else what its
 * ACTION says. */
static const char *mm2_barred(const MmGame *g)
{
    extern int32_t United_Banned(const char *name, const char *mode);   /* (united_ui.h) */
    extern const char *United_UserName(void);
    int style, mode;
    if (sscanf(g->data, "U1;%d;%d", &style, &mode) != 2)
        return NULL;
#ifdef __EMSCRIPTEN__
    /* The browser plays friendlies only (online_account_united.c Account_Has): a ranked or league
     * game is locked in the list, not joined to be turned down in its lobby (netplay_lobby.c
     * rules_playable, which stays for a host that sends no mode). */
    if (mode != LOBBY_MODE_FRIENDLY)
        return "LOCKED";
#endif
    if ((mode == LOBBY_MODE_RANKED && United_Banned(United_UserName(), "RANKED MATCHES")) ||
        (mode == LOBBY_MODE_FRIENDLY && United_Banned(United_UserName(), "FRIENDLY MATCHES")))
        return "LOCKED";
    return mode == LOBBY_MODE_RANKED && !Srn_MayPlay(g->owner, style) ? "SRN" : NULL;
}

/* The styles there is a ranked game in to join or to host: whose rankings are needed. */
static uint32_t mm2_ranked_styles(const MmGame *games, int32_t n)
{
    uint32_t styles = 0;
    int32_t i;
    for (i = 0; i < n; i++) {
        int style, mode;
        if (is_me(games[i].owner)) {
            if (s_openMode == LOBBY_MODE_RANKED)
                styles |= 1u << _gGameplayStyle;
        } else if (sscanf(games[i].data, "U1;%d;%d", &style, &mode) == 2 && mode == LOBBY_MODE_RANKED &&
                   style >= 0 && style < GAMEPLAY_STYLES)
            styles |= 1u << style;
    }
    return styles;
}

/* SWOS 2020's drawScrollButtons: the red up and down arrows beside each list, each drawn by
 * its own entry after it is drawn (a redraw of one leaves it there). */
static const char *const k_mm2Arrows[12] = {
    "..A...........A.........",
    "..A3..........A3........",
    ".AAA..........A3........",
    ".AAA3.........A3........",
    "AAAAA.........A3........",
    "A.A3A3......A.A3A.......",
    "..A3.3......AAAAA3......",
    "..A3.........AAA33......",
    "..A3.........AAA3.......",
    "..A3..........A33.......",
    "..A3..........A3........",
    "...3...........3........",
};

static void mm2_arrow_AfterDraw(MenuEntry *e)
{
    extern volatile uintptr_t _frontbufferBasePtr;
    extern int _menu_draw_x_offset;
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr + _menu_draw_x_offset;
    const int32_t down = e == entry_at(MatchMakingMenu_scrollDown) || e == entry_at(MatchMakingMenu_scrollDown2);
    const int32_t users = e == entry_at(MatchMakingMenu_scrollUp2) || e == entry_at(MatchMakingMenu_scrollDown2);
    const int32_t ox = e->x + (users ? 2 : 1), oy = e->y + 1;
    int32_t x, y;
    for (y = 0; y < 12; y++)
        for (x = 0; x < 12; x++) {
            const char c = k_mm2Arrows[y][down * 12 + x];
            if (c != '.')
                fb[(uint32_t)(oy + y) * FRONTBUFFER_ROW_STRIDE_BYTES + ox + x] =
                    (uint8_t)(c <= '9' ? c - '0' : c - 'A' + 10);
        }
}

static void link(int32_t ordinal, int32_t left, int32_t right, int32_t up, int32_t down)
{
    MenuEntry *e = entry_at(ordinal);
    if (left != -2)  e->leftEntry  = (int8_t)left;
    if (right != -2) e->rightEntry = (int8_t)right;
    if (up != -2)    e->upEntry    = (int8_t)up;
    if (down != -2)  e->downEntry  = (int8_t)down;
    e->directionLeft = e->directionRight = e->directionUp = e->directionDown = -1;
}

/* A list's two arrows: there when it has more than one page. 1 when they are. */
static int32_t mm2_arrows(int32_t up, int32_t down, int32_t pages)
{
    extern uint8_t _currentMenu[];
    extern void SetCurrentEntry(uint16_t ordinal);
    const MenuEntry *sel = ((const Menu *)_currentMenu)->selectedEntry;
    const int32_t shown = pages > 1;
    set_visible(up, shown);
    set_visible(down, shown);
    if (!shown && (sel == entry_at(up) || sel == entry_at(down)))
        SetCurrentEntry(MatchMakingMenu_menuExit);      /* (the list got shorter under the cursor) */
    return shown;
}

/* The ACTION cell nearest to row `r` the cursor can stop on (a LOCKED or blank one is no stop): -1 none. */
static int32_t mm2_near_action(int32_t r)
{
    for (int32_t d = 0; d < MM_ROWS; d++)
        for (int32_t k = r - d; k <= r + d; k += d ? 2 * d : 1)
            if (k >= 1 && k <= MM_ROWS && !entry_at(MatchMakingMenu_action_00 + k)->isDisabled)
                return MatchMakingMenu_action_00 + k;
    return -1;
}

/* The player at row `r` of the list, or the last one above it (the rows fill from the top): -1 none. */
static int32_t mm2_near_user(int32_t r)
{
    while (r >= 0 && entry_at(MatchMakingMenu_users_00 + r)->isDisabled)
        r--;
    return r >= 0 ? MatchMakingMenu_users_00 + r : -1;
}

/* The cursor on a row that has gone blank: to the nearest of its list that has not, else EXIT; on a
 * button gone grey, to CANCEL, else EXIT. */
static void mm2_leave_blank(void)
{
    extern uint8_t _currentMenu[];
    extern void SetCurrentEntry(uint16_t ordinal);
    const MenuEntry *sel = ((const Menu *)_currentMenu)->selectedEntry;
    int32_t to = -2, r;
    for (r = 1; r <= MM_ROWS; r++)
        if (sel == entry_at(MatchMakingMenu_action_00 + r) && sel->isDisabled)
            to = mm2_near_action(r);
    for (r = 0; r < MM_USERS; r++)
        if (sel == entry_at(MatchMakingMenu_users_00 + r) && sel->isDisabled)
            to = mm2_near_user(r);
    if (to == -2 && sel->isDisabled && sel >= entry_at(MatchMakingMenu_menuSettings) &&
        sel <= entry_at(MatchMakingMenu_matchLogs))   /* (a button gone grey: */
        to = entry_at(MatchMakingMenu_cancelGame)->isDisabled ? -1 : MatchMakingMenu_cancelGame;  /*  HOST MATCH pressed, CANCEL next) */
    if (to != -2)
        SetCurrentEntry((uint16_t)(to >= 0 ? to : MatchMakingMenu_menuExit));
}

/* SWOS 2020's menu navigation (matchMakingMenu_OnDraw_New): ACTION is the column the cursor
 * walks, the arrows beside it, the player list right of them. -2: the template's link kept.
 * Without the arrows between them (`arrows` 0: one page) the lists' rows lead to each other.
 * Blank rows are passed over; with nothing to choose in ACTION the buttons lead to the players. */
static void mm2_links(int32_t arrows)
{
    const int32_t none = mm2_near_action(1) < 0;        /* (no row of ACTION to stop on) */
    const int32_t table = none ? MatchMakingMenu_users_00 + MM_USERS - 1 : MatchMakingMenu_action_00 + MM_ROWS;
    int32_t r;
    for (r = 1; r <= MM_ROWS; r++)      /* (users_00 is beside the heading: row r is users_r) */
        link(MatchMakingMenu_action_00 + r, -2, !arrows ? mm2_near_user(r) : r <= 3 ? MatchMakingMenu_scrollUp : MatchMakingMenu_scrollDown,
             r > 1 ? MatchMakingMenu_action_00 + r - 1 : -2,
             r < MM_ROWS ? MatchMakingMenu_action_00 + r + 1 : MatchMakingMenu_openGame);
    link(MatchMakingMenu_scrollUp, MatchMakingMenu_action_00 + 1, MatchMakingMenu_users_00, -2, MatchMakingMenu_scrollDown);
    link(MatchMakingMenu_scrollDown, MatchMakingMenu_action_00 + MM_ROWS, mm2_near_user(MM_USERS - 1),
         MatchMakingMenu_scrollUp, -2);
    link(MatchMakingMenu_scrollUp2, MatchMakingMenu_users_00, -2, -2, MatchMakingMenu_scrollDown2);
    link(MatchMakingMenu_scrollDown2, mm2_near_user(MM_USERS - 1), -2, MatchMakingMenu_scrollUp2, -2);
    for (r = 0; r < MM_USERS; r++)
        link(MatchMakingMenu_users_00 + r, !arrows ? mm2_near_action(r) : r < 5 ? MatchMakingMenu_scrollUp : MatchMakingMenu_scrollDown,
             r < 5 ? MatchMakingMenu_scrollUp2 : MatchMakingMenu_scrollDown2,
             r > 0 ? MatchMakingMenu_users_00 + r - 1 : -1, r < MM_USERS - 1 ? MatchMakingMenu_users_00 + r + 1 : none ? MatchMakingMenu_openGame : -1);
    /* the buttons' top row goes up into the table, the rows under it up to the button above
     * (SWOS 2020 sent CANCEL up into the table too: from EXIT, up skipped HOST MATCH) */
    link(MatchMakingMenu_menuSettings, -2, -2, table, -2);
    link(MatchMakingMenu_openGame, -2, -2, table, -2);
    link(MatchMakingMenu_rankings, -2, -2, table, -2);
    link(MatchMakingMenu_cancelGame, -2, -2, MatchMakingMenu_openGame, -2);
    for (r = 0; r <= MM_ROWS; r++) {            /* (the name and mode cells are not stops) */
        entry_at(MatchMakingMenu_host_00 + r)->isDisabled = 1;
        entry_at(MatchMakingMenu_mode_00 + r)->isDisabled = 1;
    }
    entry_at(MatchMakingMenu_action_00)->isDisabled = 1;
}

/* setMatchMakingMenu_New: the line of help and the nine buttons, by the menu's state. */
static void mm2_buttons(MmMenuMode mode)
{
    static const char *const kDesc[5] = {
        "SERVER NOT CONNECTED", "HOST OR JOIN A MATCH", "WAITING FOR OTHERS TO JOIN",
        "WAITING FOR HOST TO RESPOND", "ACCEPT A PLAYER OR CANCEL",
    };
    const int32_t busy = mode == MMM_1_WAIT || mode == MMM_2_REQUESTED || mode == MMM_3_ACCEPT;
    set_entry(MatchMakingMenu_desc, mode == MMM_X && MmClient_State() == MM_CONNECTING ? "CONNECTING TO SERVER"
                                                                                       : kDesc[mode], 0, 0);
    if (mode == MMM_0_DEFAULT) {        /* (the cursor on a name: SWOS 2020's hint) */
        extern uint8_t _currentMenu[];
        const MenuEntry *sel = ((Menu *)_currentMenu)->selectedEntry;
        if (sel >= entry_at(MatchMakingMenu_users_00) && sel <= entry_at(MatchMakingMenu_users_00 + MM_USERS - 1))
            set_entry(MatchMakingMenu_desc, "CLICK PLAYER NAME TO VIEW MATCH INFO", 0, 0);
    }
    /* (a grey button is no stop: the cursor and the mouse pass it by, so it never flashes) */
    mm_host_button("HOST MATCH", mode == MMM_0_DEFAULT, mode == MMM_0_DEFAULT, s_mmButtonColor[kMmBtnHost]);
    mm_cancel_button("CANCEL", busy, busy, s_mmButtonColor[kMmBtnCancel]);
    set_entry(MatchMakingMenu_menuSettings, "SETTINGS", !busy, busy ? kGray : s_mmButtonColor[kMmBtnSettings]);
    set_entry(MatchMakingMenu_menuCustomTeam, "MY CUSTOM TEAM", !busy, busy ? kGray : s_mmButtonColor[kMmBtnCustomTeam]);
    set_entry(MatchMakingMenu_rankings, "RANKINGS", !busy, busy ? kGray : s_mmButtonColor[kMmBtnRankings]);
    set_entry(MatchMakingMenu_leagues, "LEAGUES", !busy, busy ? kGray : s_mmButtonColor[kMmBtnLeagues]);
    set_entry(MatchMakingMenu_matchLogs, "MATCH LOGS", !busy, busy ? kGray : s_mmButtonColor[kMmBtnMatchLogs]);
    set_entry(MatchMakingMenu_menuExit, "EXIT", 1, s_mmButtonColor[kMmBtnExit]);
    /* RANKINGS, LEAGUES, MATCH LOGS: only a service with them (online_account.h). */
    entry_at(MatchMakingMenu_rankings)->isInvisible  = Account_Has(ACCOUNT_HAS_RANKINGS) ? 0 : 1;
    entry_at(MatchMakingMenu_leagues)->isInvisible   = Account_Has(ACCOUNT_HAS_LEAGUES) ? 0 : 1;
    entry_at(MatchMakingMenu_matchLogs)->isInvisible = Account_Has(ACCOUNT_HAS_MATCH_LOGS) ? 0 : 1;
    /* (LEAGUES has MATCH LOGS under it: hidden with a service that has none, then EXIT) */
    link(MatchMakingMenu_leagues, -2, -2, -2,
         entry_at(MatchMakingMenu_matchLogs)->isInvisible ? MatchMakingMenu_menuExit : MatchMakingMenu_matchLogs);
}

/* The player on the users list's row `row` (this page), their whole name: NULL none. */
static const char *fork_user_at(int32_t row)
{
    int32_t numUsers = 0;
    const MmUser *users = MmClient_Users(&numUsers);
    const int32_t idx = row + s_usersPage * MM_USERS;
    if (mm2_mode() == MMM_X || !users || row < 0 || row >= MM_USERS || idx < 0 || idx >= numUsers)
        return NULL;
    return users[idx].name;
}

static void mm2_draw(void)
{
    const MmMenuMode mode = mm2_mode();
    const MmGameInfo *gi = MmClient_GameInfo();
    int32_t numUsers = 0, numGames = 0, r;
    const MmUser *users = MmClient_Users(&numUsers);
    const MmGame *games = MmClient_OpenGames(&numGames);
    int32_t allowed[MM_MAX_IN_GAME];
    const int32_t numAllowed = mode == MMM_3_ACCEPT ? mm2_allowed(gi, allowed) : 0;
    const int32_t accept = mode == MMM_3_ACCEPT && numAllowed > 0;
    const int32_t numRows = accept ? numAllowed : numGames;
    int32_t *page = accept ? &s_joinersPage : &s_gamesPage;

    if (!gi || !gi->numRequested)
        s_mm2NumRefused = 0;
    Srn_Frame(mode != MMM_X ? mm2_ranked_styles(games, numGames) : 0);
    if (mode != MMM_X) {
        numUsers = numUsers < 0 ? 0 : numUsers;
    } else {
        numUsers = numGames = 0;
    }
    if (*page >= mm2_pages(numRows, MM_ROWS))
        *page = 0;
    if (s_usersPage >= mm2_pages(numUsers, MM_USERS))
        s_usersPage = 0;

    /* the lines above the table */
    {   /* (still connecting or logging in: neither yet, so not the red OFFLINE for a moment first) */
        const int32_t connecting = mode == MMM_X && MmClient_State() == MM_CONNECTING;
        set_text(MatchMakingMenu_connectionStatus, connecting ? "CONNECTING..." : mode == MMM_X ? "SERVER: OFFLINE"
                                                                                                : "SERVER: ONLINE");
        text_style(MatchMakingMenu_connectionStatus,     /* (the JSON's "state_colors": its text's) */
                   lobby_state_colour(MatchMakingMenu_connectionStatus,
                                      connecting ? "connecting" : mode == MMM_X ? "offline" : "connected",
                                      connecting || mode == MMM_X ? kMmWhiteText : kMmYellowText) & STR_COLOR_MASK,
                   kTextLeft);
    }
    snprintf(s_mm2Players, sizeof s_mm2Players, "%d PLAYER%s", (int)numUsers, numUsers == 1 ? "" : "S");
    set_text(MatchMakingMenu_numOfUsers, s_mm2Players);
    {   /* (no name, not logged in: no "-  -" either; SWOS_MM_FAKE's is the client's) */
        const char *me = s_username[0] ? s_username : MmClient_UserName();
        snprintf(s_mm2Name, sizeof s_mm2Name, me[0] ? "- %s -" : "%s", me);
    }
    upper_in_place(s_mm2Name);
    set_text(MatchMakingMenu_userName, s_mm2Name);

    /* the header row */
    if (accept)
        snprintf(s_mm2Head, sizeof s_mm2Head, "JOIN REQUESTS (%d)", (int)numAllowed);
    else
        snprintf(s_mm2Head, sizeof s_mm2Head, "OPEN GAMES (%d)", (int)numGames);
    set_entry(MatchMakingMenu_host_00, s_mm2Head, 0, s_mmHeadColor[0]);
    set_entry(MatchMakingMenu_mode_00, accept ? "" : "MODE", 0, s_mmHeadColor[1]);
    set_entry(MatchMakingMenu_action_00, "ACTION", 0, s_mmHeadColor[2]);

    /* the seven rows */
    for (r = 0; r < MM_ROWS; r++) {
        const int32_t idx = r + *page * MM_ROWS;
        const char *name = NULL;
        uint16_t actionColor = s_mmActionIdle;
        const char *actionState = "empty";     /* ("state_colors" / "state_flat" of the ACTION cell) */
        char allowedName[MM_GAME_DATA_MAX];
        s_mm2Host[r][0] = s_mm2Mode[r][0] = s_mm2Action[r][0] = 0;     /* (nothing in an empty one) */
        if (accept && idx < numAllowed) {
            name = gi->requested[allowed[idx]].name;
            snprintf(s_mm2Host[r], sizeof s_mm2Host[r], "%s", name);
            snprintf(s_mm2Action[r], sizeof s_mm2Action[r], "ACCEPT");
            actionColor = kGreen;
            actionState = "accept";
        } else if (!accept && idx < numGames) {
            const int32_t mine = is_me(games[idx].owner);
            name = games[idx].owner;
            snprintf(s_mm2Host[r], sizeof s_mm2Host[r], mine ? "%s (YOU)" : "%s", name);
            snprintf(s_mm2Mode[r], sizeof s_mm2Mode[r], "%s", mine ? own_mode() : game_mode(&games[idx]));
            actionState = mine ? "own" : "game";        /* (not one to join: this player's own, or busy) */
            if (mine)                           /* (shown, not a button: CANCEL closes it) */
                snprintf(s_mm2Action[r], sizeof s_mm2Action[r], "OPEN");
            if (mode == MMM_0_DEFAULT && !mine && !mm_may_join(&games[idx], allowedName, sizeof allowedName)) {
                /* (a league or cup match for another player: no button that only says no once pressed) */
                snprintf(s_mm2Action[r], sizeof s_mm2Action[r], "LOCKED");
                actionState = "locked";
            } else if (mode == MMM_0_DEFAULT && !mine && mm2_barred(&games[idx])) {
                snprintf(s_mm2Action[r], sizeof s_mm2Action[r], "%s", mm2_barred(&games[idx]));
                actionState = "locked";
            } else if (mode == MMM_0_DEFAULT && !mine) {
                /* (an invitation: theirs to accept -- the same click) */
                const int32_t invited = mm2_invite(&games[idx]) >= 0;
                snprintf(s_mm2Action[r], sizeof s_mm2Action[r], invited ? "ACCEPT" : "JOIN");
                actionColor = kGreen;
                /* ("invite": a game for this player -- host and mode as their own game's, light
                 *  blue, ACTION a button) */
                actionState = invited ? "invite" : "join";
            } else if (mode == MMM_2_REQUESTED && gi && SDL_strcasecmp(gi->owner, name) == 0) {
                snprintf(s_mm2Action[r], sizeof s_mm2Action[r], "ASKED");   /* (REQUESTED is wider than the box) */
                actionState = "asked";
            }
        }
        upper_in_place(s_mm2Host[r]);
        shorten_dot(s_mm2Host[r], 96 - 2);
        set_text(MatchMakingMenu_host_00 + 1 + r, s_mm2Host[r]);
        set_text(MatchMakingMenu_mode_00 + 1 + r, s_mm2Mode[r]);
        /* host and mode: the row's state, as ACTION's -- empty, a game (busy), LOCKED, JOIN, ASKED,
         * ACCEPT, this player's own -- the JSON's "state_colors" (the first row's); a menu from
         * before they had them: "filled" for every row with something in it, else as before */
        {
            const int32_t rh = MatchMakingMenu_host_00 + 1, rm = MatchMakingMenu_mode_00 + 1;
            entry_at(rh + r)->bgColor = lobby_state_colour(rh, actionState,
                name ? lobby_state_colour(rh, "filled", s_mmHostColor[0]) : s_mmHostColor[1]);
            entry_at(rm + r)->bgColor = lobby_state_colour(rm, actionState,
                name ? lobby_state_colour(rm, "filled", s_mmModeColor[0]) : s_mmModeColor[1]);
        }
        /* ACTION: its colour and whether it is a button or flat by what it is -- empty, a game,
         * JOIN, ASKED, ACCEPT -- the menu's JSON ("state_colors", "state_flat"), else as before */
        {
            extern int32_t MenuExtras_StateFlat(int32_t ordinal, const char *state, int32_t fallback);
            extern void MenuExtras_SetFlat(int32_t ordinal, int32_t on);
            const int32_t rule = MatchMakingMenu_action_00 + 1;     /* (the first row's rules: every row's) */
            const int32_t flat = MenuExtras_StateFlat(rule, actionState, -1);
            actionColor = lobby_state_colour(rule, actionState, actionColor);
            if (flat >= 0)
                MenuExtras_SetFlat(MatchMakingMenu_action_00 + 1 + r, flat);
        }
        set_entry(MatchMakingMenu_action_00 + 1 + r, s_mm2Action[r],
                  s_mm2Action[r][0] && strcmp(actionState, "locked") != 0 &&
                      strcmp(actionState, "own") != 0, actionColor);
        set_visible(MatchMakingMenu_host_00 + 1 + r, 1);
        set_visible(MatchMakingMenu_mode_00 + 1 + r, 1);
        set_visible(MatchMakingMenu_action_00 + 1 + r, 1);
    }
    set_visible(MatchMakingMenu_host_00, 1);
    set_visible(MatchMakingMenu_mode_00, 1);
    set_visible(MatchMakingMenu_action_00, 1);

    /* who is on: yellow, a league or cup match against them is still to be played (SWOS 2020's) */
    Opponents_Frame();
    for (r = 0; r < MM_USERS; r++) {
        const int32_t idx = r + s_usersPage * MM_USERS;
        snprintf(s_mm2User[r], sizeof s_mm2User[r], "%s", idx < numUsers ? users[idx].name : "");
        upper_in_place(s_mm2User[r]);
        shorten_dot(s_mm2User[r], 60);
        set_text(MatchMakingMenu_users_00 + r, s_mm2User[r]);
        {   /* the name's colour, the JSON's "state_colors" (the first row's): this player's own, one a
             * match is open against, anyone else's */
            const int32_t mine = idx < numUsers && is_me(users[idx].name);
            const int32_t open = !mine && idx < numUsers && Opponents_Open(users[idx].name);
            text_style(MatchMakingMenu_users_00 + r,
                       lobby_state_colour(MatchMakingMenu_users_00, mine ? "me" : open ? "opponent" : "player",
                                          open ? kMmYellowText : kMmWhiteText) & STR_COLOR_MASK, kTextLeft);
        }
        set_visible(MatchMakingMenu_users_00 + r, 1);
        entry_at(MatchMakingMenu_users_00 + r)->isDisabled = idx < numUsers ? 0 : 1;
    }

    /* the page, when there is more than one */
    if (numRows > MM_ROWS)
        snprintf(s_mm2Page, sizeof s_mm2Page, "(%d / %d)", (int)*page + 1, (int)mm2_pages(numRows, MM_ROWS));
    else
        s_mm2Page[0] = 0;
    set_text(MatchMakingMenu_page, s_mm2Page);
    if (numUsers > MM_USERS)            /* (the players', under their list) */
        snprintf(s_mm2Page2, sizeof s_mm2Page2, "(%d / %d)", (int)s_usersPage + 1, (int)mm2_pages(numUsers, MM_USERS));
    else
        s_mm2Page2[0] = 0;
    set_text(MatchMakingMenu_page2, s_mm2Page2);

    entry_at(MatchMakingMenu_scrollUp)->afterDrawCb = entry_at(MatchMakingMenu_scrollDown)->afterDrawCb =
        entry_at(MatchMakingMenu_scrollUp2)->afterDrawCb = entry_at(MatchMakingMenu_scrollDown2)->afterDrawCb =
            mm2_arrow_AfterDraw;
    if (mode == MMM_2_REQUESTED && gi)
        snprintf(s_mm2AskedOwner, sizeof s_mm2AskedOwner, "%s", gi->owner);
    mm2_arrows(MatchMakingMenu_scrollUp2, MatchMakingMenu_scrollDown2, mm2_pages(numUsers, MM_USERS));
    mm2_links(mm2_arrows(MatchMakingMenu_scrollUp, MatchMakingMenu_scrollDown, mm2_pages(numRows, MM_ROWS)));
    mm2_buttons(mode == MMM_3_ACCEPT && !accept ? MMM_1_WAIT : mode);
    mm2_leave_blank();
}

/* ACTION: JOIN a game, or (a host with players asking) ACCEPT one of them. */
static void matchMaking_action_onSelect(void)
{
    extern uint8_t _currentMenu[];
    const MmMenuMode mode = mm2_mode();
    const MmGameInfo *gi = MmClient_GameInfo();
    const MenuEntry *sel = ((Menu *)_currentMenu)->selectedEntry;
    int32_t r, numGames = 0;
    const MmGame *games = MmClient_OpenGames(&numGames);
    for (r = 1; r <= MM_ROWS; r++)
        if (sel == entry_at(MatchMakingMenu_action_00 + r))
            break;
    if (r > MM_ROWS)
        return;
    r--;
    if (mode == MMM_3_ACCEPT) {
        int32_t allowed[MM_MAX_IN_GAME];
        const int32_t n = mm2_allowed(gi, allowed), idx = r + s_joinersPage * MM_ROWS;
        if (idx < n)
            MmClient_Approve(gi->requested[allowed[idx]].name);
    } else if (mode == MMM_0_DEFAULT) {
        const int32_t idx = r + s_gamesPage * MM_ROWS;
        if (idx < numGames && !is_me(games[idx].owner)) {
            char allowed[MM_GAME_DATA_MAX];
            if (!mm_may_join(&games[idx], allowed, sizeof allowed)) {
                /* (SWOS 2020's YOU ARE NOT ALLOWED TO JOIN / ALLOWED PLAYER: on the line, for a
                 *  while, as the host's refusal is: a dialog would leave the link unserved) */
                snprintf(s_mm2NotAllowed, sizeof s_mm2NotAllowed, "NOT ALLOWED: ONLY %s MAY JOIN", allowed);
                s_mm2NotAllowedUntil = SDL_GetTicks() + 4000;
                fprintf(stderr, "[mm] not joining %s's game: a league or cup match for %s\n", games[idx].owner, allowed);
                return;
            }
            if (mm2_barred(&games[idx]))        /* (known since the menu was drawn) */
                return;
            snprintf(s_mm2AskedOwner, sizeof s_mm2AskedOwner, "%s", games[idx].owner);
            MmClient_JoinGame(games[idx].owner);
        }
    }
}

static void mm2_turn(int32_t *page, int32_t n, int32_t per, int32_t dir)
{
    const int32_t total = mm2_pages(n, per);
    if (n <= 0)
        return;
    *page = (*page + dir + total) % total;
}

static void matchMaking_scrollUp_onSelect(void)
{
    const MmGameInfo *gi = MmClient_GameInfo();
    int32_t n = 0;
    MmClient_OpenGames(&n);
    int32_t allowed[MM_MAX_IN_GAME];
    if (mm2_mode() == MMM_3_ACCEPT)
        mm2_turn(&s_joinersPage, mm2_allowed(gi, allowed), MM_ROWS, -1);
    else
        mm2_turn(&s_gamesPage, n, MM_ROWS, -1);
}

static void matchMaking_scrollDown_onSelect(void)
{
    const MmGameInfo *gi = MmClient_GameInfo();
    int32_t n = 0;
    MmClient_OpenGames(&n);
    int32_t allowed[MM_MAX_IN_GAME];
    if (mm2_mode() == MMM_3_ACCEPT)
        mm2_turn(&s_joinersPage, mm2_allowed(gi, allowed), MM_ROWS, +1);
    else
        mm2_turn(&s_gamesPage, n, MM_ROWS, +1);
}

static void matchMaking_scrollUp2_onSelect(void)
{
    int32_t n = 0;
    MmClient_Users(&n);
    mm2_turn(&s_usersPage, n, MM_USERS, -1);
}

static void matchMaking_scrollDown2_onSelect(void)
{
    int32_t n = 0;
    MmClient_Users(&n);
    mm2_turn(&s_usersPage, n, MM_USERS, +1);
}

/* Up or down (a stick, the cursor keys, the wheel) at the edge of the games, the joiners or the
 * players: the next page, the cursor on its first row, or the page before, on its last. A LOCKED
 * game is no stop, so the edge is the last row that is one. No further than the list goes: there
 * the cursor moves on as ever (the arrows go round). 1 when a page was turned
 * (MenuSystem_ScrollAtEdge). */
int32_t OnlineMenus_LobbyScroll(int32_t down)
{
    extern uint8_t _currentMenu[];
    extern void SetCurrentEntry(uint16_t ordinal);
    const Menu *menu = (const Menu *)_currentMenu;
    const MmMenuMode mode = mm2_mode();
    int32_t allowed[MM_MAX_IN_GAME], n = 0, row, r;
    if (menu->onDraw != (MenuVoidFn)matchMakingMenu_OnDraw || mode == MMM_X)
        return 0;
    for (int32_t list = 0; list < 2; list++) {
        const int32_t first = list ? MatchMakingMenu_users_00 : MatchMakingMenu_action_00 + 1;
        const int32_t rows = list ? MM_USERS : MM_ROWS, step = down ? 1 : -1;
        int32_t *page = list ? &s_usersPage : &s_gamesPage;
        for (row = 0; row < rows && menu->selectedEntry != entry_at(first + row); row++)
            ;
        if (row == rows)
            continue;
        for (r = row + step; r >= 0 && r < rows; r += step)
            if (!entry_at(first + r)->isDisabled)
                return 0;                       /* (a row to go to on this page) */
        if (list)
            MmClient_Users(&n);
        else if (mode == MMM_3_ACCEPT && (n = mm2_allowed(MmClient_GameInfo(), allowed)) > 0)
            page = &s_joinersPage;
        else
            MmClient_OpenGames(&n);
        if (down ? *page + 1 >= mm2_pages(n, rows) : *page <= 0)
            return 0;
        *page += step;
        mm2_draw();                             /* (which of its rows are stops) */
        for (r = down ? 0 : rows - 1; r >= 0 && r < rows && entry_at(first + r)->isDisabled; r += step)
            ;
        if (r >= 0 && r < rows)
            SetCurrentEntry((uint16_t)(first + r));
        else                                    /* (all LOCKED: the arrow, for the page after it) */
            SetCurrentEntry(down ? MatchMakingMenu_scrollDown : MatchMakingMenu_scrollUp);
        return 1;
    }
    return 0;
}
#else
int32_t OnlineMenus_LobbyScroll(int32_t down) { (void)down; return 0; }
#endif /* PROJECT_SWOS2020_MATCHMAKING */

#if PROJECT_SWOS2020_MATCHMAKING
/* ---- SWOS 2020's lobby, as SWOS United draws it ----
 * (swos-2020's mpGameSetupMenu_OnDraw / drawGoButtonAndStarsGraphics, game.cpp): LOCATIONS -- a
 * flag and the ISO2 code -- the stars of each player's SRN right of their name, TEAMS and TACTICS
 * light brown, GO a red box with a tick (ready) or a cross, the TEAM DB line and row, the red
 * chat arrows. LOCATIONS is where a player IS, for the ping: the country the matchmaker found
 * their connection in (MmClient_CountryOf), whatever their profile says or hides -- and for
 * "GB" the home nation of their nationality when it is one (an address is not told apart that
 * finely: a Scot's is often England's). Without it -- a server that tells no country, an address
 * it finds none for, a match set up without the matchmaker -- the account's country as before
 * (Account_PlayerInfo: where the player lives, else the nationality). The SRN is the account's.
 * None of it is sent between the games: no change to what the two of them say. */
#include "swos2020_lobby_art.h"
#include "world.h"            /* World_Tag: TEAM DB */
#include "kit_art.h"          /* the little players in each team's kits */
#include "team_colors.h"      /* KIT_COLOURS */
#include "kit_variants.h"     /* KitColour_Legacy, KitPattern_Base */
#include "text_render.h"      /* GetTextWidth: a name clear of the stars */

extern void Platform_PaletteRgb(int index, uint8_t *r, uint8_t *g, uint8_t *b);

static char    s_locText[2][12], s_teamDb[24], s_teamDb1[12];
static int16_t s_locFlag[2] = { -1, -1 };
static int8_t  s_stars[2] = { -1, -1 }, s_goState[2] = { -1, -1 };

/* The site's country (an ISO2 code, a home nation's GB-ENG, or a name) as an ISO2 code. */
static const char *country_iso2(const char *c)
{
    static const char *const alias[][2] = {
        { "UNITED STATES", "US" }, { "USA", "US" }, { "UNITED KINGDOM", "GB" }, { "GREAT BRITAIN", "GB" },
        { "TURKIYE", "TR" }, { "KOREA, SOUTH", "KR" }, { "SOUTH KOREA", "KR" }, { "RUSSIAN FEDERATION", "RU" },
        { "CZECH REPUBLIC", "CZ" }, { "CZECHIA", "CZ" }, { "NETHERLANDS", "NL" }, { "HOLLAND", "NL" },
        { "WALES", "GB-WLS" }, { "SCOTLAND", "GB-SCT" }, { "ENGLAND", "GB-ENG" }, { "NORTHERN IRELAND", "GB-NIR" },
        { "BOSNIA AND HERZEGOVINA", "BA" }, { "IRAN", "IR" }, { "MACEDONIA", "MK" }, { "NORTH MACEDONIA", "MK" },
    };
    static char up[40];
    uint32_t i;
    for (i = 0; c[i] && i < sizeof up - 1; i++)
        up[i] = (char)(c[i] >= 'a' && c[i] <= 'z' ? c[i] - 'a' + 'A' : c[i]);
    up[i] = 0;
    if (strlen(up) == 2 || strncmp(up, "GB-", 3) == 0)
        return up;
    for (i = 0; i < sizeof alias / sizeof alias[0]; i++)
        if (strcmp(up, alias[i][0]) == 0)
            return alias[i][1];
    for (i = 0; i < sizeof k_countryNames / sizeof k_countryNames[0]; i++)
        if (strcmp(up, k_countryNames[i][0]) == 0)
            return k_countryNames[i][1];
    return NULL;
}

static int16_t flag_of(const char *iso2)
{
    uint32_t i;
    for (i = 0; iso2 && i < sizeof k_countryFlags / sizeof k_countryFlags[0]; i++)
        if (strcmp(iso2, k_countryFlags[i].code) == 0)
            return k_countryFlags[i].flag;
    return 0;                                   /* (the atlas's "unknown") */
}

/* SWOS 2020's _getStarLevel: ten levels of SRN; unranked counts as 5. */
static int8_t star_level(int32_t srn)
{
    static const int16_t from[10] = { -1000, 200, 376, 500, 700, 951, 1051, 1400, 1900, 2300 };
    int8_t level = -1, i;
    if (srn == -5000)
        return 5;
    for (i = 0; i < 10; i++)
        if (srn >= from[i])
            level = i;
    return level;
}

static uint8_t *lobby_fb(void)
{
    extern volatile uintptr_t _frontbufferBasePtr;
    extern int _menu_draw_x_offset;
    return (uint8_t *)_frontbufferBasePtr + _menu_draw_x_offset;
}

static void put_map(const char *const *rows, int32_t nrows, int32_t sx, int32_t w, int32_t ox, int32_t oy)
{
    uint8_t *fb = lobby_fb();
    int32_t x, y;
    for (y = 0; y < nrows; y++)
        for (x = 0; x < w; x++) {
            const char c = rows[y][sx + x];
            if (c != '0')
                fb[(uint32_t)(oy + y) * FRONTBUFFER_ROW_STRIDE_BYTES + ox + x] =
                    (uint8_t)(c <= '9' ? c - '0' : c - 'A' + 10);
        }
}

/* A flag, its RGB put in the nearest colours of the palette the screen is drawn in -- and shown in
 * its own where the picture can be (MenuExtras_OwnPixel: the menu palette has no full red or
 * green, a flag's came out orange and olive). */
enum { kFlagEu = 70, kFlagRing = 1000 };     /* (OnlineMenus_CountryFlag) */
static void draw_flag(int16_t flag, int32_t ox, int32_t oy)
{
    static uint8_t pal[256][3];
    uint8_t *fb = lobby_fb();
    /* (a continent's: the EU's ring and field in these, the sheet's shading kept) */
    static const uint8_t k_ring[5][2][3] = {
        { { 40, 150, 70 }, { 255, 205, 40 } }, { { 70, 170, 235 }, { 255, 255, 255 } },
        { { 205, 45, 50 }, { 255, 255, 255 } }, { { 240, 190, 30 }, { 200, 40, 40 } },
        { { 20, 150, 150 }, { 255, 255, 255 } } };
    const int32_t ring = flag >= kFlagRing ? flag - kFlagRing : -1;
    if (ring >= 0)
        flag = kFlagEu;
    const int32_t fx = (flag % kFlagCols) * kFlagW, fy = (flag / kFlagCols) * kFlagH;
    int32_t i, x, y;
    for (i = 0; i < 256; i++)
        Platform_PaletteRgb(i, &pal[i][0], &pal[i][1], &pal[i][2]);
    for (y = 0; y < kFlagH; y++)
        for (x = 0; x < kFlagW; x++) {
            const uint8_t *c = &k_flagAtlasRgb[((fy + y) * kFlagAtlasW + fx + x) * 3];
            if (!(c[0] | c[1] | c[2]))
                continue;       /* (the sheet's empty: a flag's corners, the rest beside a square one) */
            uint8_t own[3];
            if (ring >= 0) {
                const int32_t gold = c[0] > c[2];
                const int32_t shade = gold ? 100 : 60 + c[2] * 40 / 190;
                for (i = 0; i < 3; i++)
                    own[i] = (uint8_t)(k_ring[ring][gold][i] * (shade > 100 ? 100 : shade) / 100);
                c = own;
            }
            int32_t best = 0, bestD = 0x7fffffff;
            for (i = 0; i < 256; i++) {
                const int32_t dr = c[0] - pal[i][0], dg = c[1] - pal[i][1], db = c[2] - pal[i][2];
                const int32_t d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
                if (d < bestD) {
                    bestD = d;
                    best = i;
                }
            }
            fb[(uint32_t)(oy + y) * FRONTBUFFER_ROW_STRIDE_BYTES + ox + x] = (uint8_t)best;
#ifdef SWOS_SDL_BUILD
            {
                extern void MenuExtras_OwnPixel(int x, int y, uint8_t index, uint32_t rgb);
                extern int _menu_draw_x_offset;
                MenuExtras_OwnPixel(ox + x + _menu_draw_x_offset, oy + y, (uint8_t)best,
                                    (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2]);
            }
#endif
        }
}

/* The lobby's flags for another screen (the TROPHY ROOM): a code's -- "EU" the Union's, "X-WORLD" the
 * sheet's world map, "X-AF" .. "X-OC" the continents' without one, the Union's ring in other
 * colours -- or -1. */
int32_t OnlineMenus_CountryFlag(const char *iso2)
{
    static const char *const ring[5] = { "X-AF", "X-SA", "X-NA", "X-AS", "X-OC" };
    if (strcmp(iso2, "EU") == 0)
        return kFlagEu;
    if (strcmp(iso2, "X-WORLD") == 0)
        return 0;
    for (int32_t i = 0; i < 5; i++)
        if (strcmp(iso2, ring[i]) == 0)
            return kFlagRing + i;
    const int32_t f = flag_of(iso2);
    return f ? f : -1;
}

void OnlineMenus_DrawFlag(int32_t flag, int32_t x, int32_t y)
{
    draw_flag((int16_t)flag, x, y);
}

static int32_t lobby_row_of(MenuEntry *e, int32_t ordinal01)
{
    return e == entry_at(ordinal01) ? 0 : e == entry_at(ordinal01 + 1) ? 1 : -1;
}

/* SWOS 2020's drawUniformSpritesInLobby / drawUniformSprite: the kit a team will play in (as the
 * match will dress the two: lobby_worn_kits; its first until both have a team) as a little player running on the spot, from
 * the front and from the back, under the table -- the top row's on the left (under LOCATIONS),
 * the other's on the right (under GO). Its frames 0 1 2 1, ten 50ths of a second each. */
static void draw_uniform(const KitLook *k, int32_t type, int32_t frame, int32_t ox, int32_t oy)
{
    extern uint16_t _kTeamColorsTable[];
    static const int8_t shift[2][3] = { { -1, 0, -2 }, { 0, -1, 1 } };     /* (SWOS 2020's offset[][]) */
    static const struct { char c; uint8_t colour; } kFixed[8] = {
        { 'a', 5 }, { 'b', 4 }, { 'c', 12 }, { 'd', 6 }, { 'e', 5 }, { 'f', 2 }, { 'g', 1 }, { 'h', 3 },
    };
    uint8_t *fb = lobby_fb();
    int32_t i, j, n;
    for (j = 0; j < 14; j++)
        for (i = 0; i < 16; i++) {
            const int32_t col = i + 48 * type + 16 * frame + shift[type][frame];
            const char c = col >= 0 && col < 96 ? k_uniformSprite[KitPattern_Base(k->type)][j][col] : '.';
            int32_t colour = -1;
            if (c == '0')      colour = TeamColors_MenuEntry(k->stripes);
            else if (c == '1') colour = TeamColors_MenuEntry(k->basic);
            else if (c == '2') colour = TeamColors_MenuEntry(k->shorts);
            else if (c == '3') colour = TeamColors_MenuEntry(k->socks);
            else
                for (n = 0; n < 8; n++)
                    if (kFixed[n].c == c)
                        colour = kFixed[n].colour;
            if (colour >= 0)
                fb[(uint32_t)(oy + j) * FRONTBUFFER_ROW_STRIDE_BYTES + ox + i] = (uint8_t)colour;
        }
}

/* The same little player for another screen (a challenge's page): kit `k`, type 1 the front, 0 the
 * back, frame 0..2. */
void OnlineMenus_DrawRunner(const KitLook *k, int32_t type, int32_t frame, int32_t x, int32_t y)
{
    draw_uniform(k, type, frame, x, y);
}

static void lobby_kits(int32_t row, int32_t x, int32_t y)
{
    static const int8_t cycle[4] = { 0, 1, 2, 1 };
    const LobbyPlayer *p = NetplayLobby_Player(row + 1);
    const int32_t frame = cycle[(SDL_GetTicks() / 200) % 4];
    KitLook look;
    if (!p->known || !p->hasTeam || NetplayLobby_State() == LOBBY_FAILED)
        return;
    {
        KitLook worn[2];
        if (lobby_worn_kits(worn))
            look = worn[row];
        else
            KitArt_FromTeam(&p->team.team, 0, &look);
    }
    draw_uniform(&look, 1, frame, x, y);                /* the front */
    draw_uniform(&look, 0, frame, x + 15, y);           /* the back */
}

static void location_AfterDraw(MenuEntry *e)
{
    const int32_t r = lobby_row_of(e, MpGameSetupMenu_location_01);
    if (r >= 0 && s_locFlag[r] >= 0)
        draw_flag(s_locFlag[r], e->x + 3, e->y + (e->dwHeight - kFlagH) / 2);
    if (r == 1)
        lobby_kits(0, e->x + 2, e->y + e->dwHeight + 2);
}

void OnlineMenus_DrawStars(int32_t srn, int32_t x, int32_t y)
{
    put_map(&k_starsMap[star_level(srn) * 10], 10, 0, 36, x, y);
}

static void player_AfterDraw(MenuEntry *e)
{
    const int32_t r = lobby_row_of(e, MpGameSetupMenu_cPlayers_01);
    /* (the map's last 3 columns are empty: the stars 2 in from the frame, as the name is) */
    if (r >= 0 && s_stars[r] >= 0)
        put_map(&k_starsMap[s_stars[r] * 10], 10, 0, 36, e->x + e->dwWidth - 36 + 2,
                e->y + e->dwHeight / 2 - 4);            /* (SWOS 2020's drawGoButtonAndStarsGraphics) */
}

static void go_AfterDraw(MenuEntry *e)
{
    const int32_t r = lobby_row_of(e, MpGameSetupMenu_go_01);
    if (r >= 0 && s_goState[r] >= 0)
        put_map(k_checkSymbols, 13, 12 * (s_goState[r] ? 2 : 3), 12, e->x + (e->dwWidth - 7) / 2,
                e->y + e->dwHeight / 2 - 4);            /* (as the stars; the tick and cross are 7 wide) */
    if (r == 1)
        lobby_kits(1, e->x + e->dwWidth - 15 - 16 - 1, e->y + e->dwHeight + 2);
}

static void chat_arrow_AfterDraw(MenuEntry *e)
{
    extern void United_DrawPageArrow(int32_t down, int32_t x, int32_t y);
    United_DrawPageArrow(e == entry_at(MpGameSetupMenu_scrollDown), e->x + 1, e->y + 1);
}

static void text_flags(int32_t ordinal, uint16_t color, uint16_t align)
{
    MenuEntry *e = entry_at(ordinal);
    e->stringFlags = (uint16_t)((e->stringFlags & ~(STR_COLOR_MASK | (1u << 15) | (1u << 14))) | color | align);
}

/* Every draw, after lobby_layout (which hides what OpenSWOS does not have). */
static void lobby2020_layout(void)
{
    const char *tag = World_Tag();
    int32_t i;
    for (i = 0; i < 3; i++) {
        set_visible(MpGameSetupMenu_location_00 + i, 1);
        entry_at(MpGameSetupMenu_location_00 + i)->isDisabled = 1;
    }
    set_entry(MpGameSetupMenu_location_00, "LOC.", 0, s_lobbyCol.head[0]);   /* (SWOS 2020 since its flags) */
    /* (a row is one player, their team and tactic: the headers so) */
    set_entry(MpGameSetupMenu_cPlayers_00, "PLAYER", 0, s_lobbyCol.head[1]);
    set_entry(MpGameSetupMenu_teams_00, "TEAM", 0, s_lobbyCol.head[2]);
    set_entry(MpGameSetupMenu_tactics_00, "TAC.", 0, s_lobbyCol.head[3]);    /* (short: its room is TEAM's, lobby2020_split) */
    /* (Where the columns stand -- LOC. 34 wide, GO 32, the ones between moved along -- is the
     * menu's JSON, swos2020/mpGameSetupMenu.json, not code: the menu editor draws what the game does.) */
    snprintf(s_teamDb1, sizeof s_teamDb1, "%.2s/%.2s", tag, strlen(tag) >= 4 ? tag + 2 : "");
    snprintf(s_teamDb, sizeof s_teamDb, "TEAM DB: %s", s_teamDb1);
    set_visible(MpGameSetupMenu_teamDB, 1);
    set_text(MpGameSetupMenu_teamDB, s_teamDb);
    set_visible(MpGameSetupMenu_teamDB1Label, 1);
    set_visible(MpGameSetupMenu_teamDB1, 1);
    set_entry(MpGameSetupMenu_teamDB1, s_teamDb1, 0, s_lobbyBase[MpGameSetupMenu_teamDB1]);   /* (the world each game plays: not the lobby's) */
    /* LATENCY: right-aligned under CONNECTED, as SWOS 2020 places it (its prediction figure,
     * latencyPercent, is not drawn here). Where both stand is the menu's JSON. */
    text_flags(MpGameSetupMenu_latencyPing, kWhiteText2, 1u << 14);
    text_flags(MpGameSetupMenu_latencyLabel, kWhiteText2, 1u << 14);
    /* the chat's arrows: SWOS 2020's red ones, nothing behind them */
    entry_at(MpGameSetupMenu_scrollUp)->background = entry_at(MpGameSetupMenu_scrollDown)->background = 0;
    set_text(MpGameSetupMenu_scrollUp, " ");
    set_text(MpGameSetupMenu_scrollDown, " ");
    entry_at(MpGameSetupMenu_scrollUp)->afterDrawCb = entry_at(MpGameSetupMenu_scrollDown)->afterDrawCb =
        chat_arrow_AfterDraw;
    for (i = 0; i < 2; i++) {
        entry_at(MpGameSetupMenu_location_01 + i)->afterDrawCb = location_AfterDraw;
        entry_at(MpGameSetupMenu_cPlayers_01 + i)->afterDrawCb = player_AfterDraw;
        entry_at(MpGameSetupMenu_go_01 + i)->afterDrawCb = go_AfterDraw;
    }
}

/* One player's row, SWOS 2020's way (after OpenSWOS's has set what each may do). */
static char s_rowName2[2][LOBBY_NAME_MAX + 4], s_rowTeam2[2][24];
/* FIRE on a name: their MATCH INFO. While this player is in it the match cannot start (as in the
 * team list), so their GO goes down for that time and comes back if it stood. */
static void lobby_player_onSelect(MenuEntry *unused)
{
    extern uint8_t _currentMenu[];
    const MenuEntry *e = ((Menu *)_currentMenu)->selectedEntry;
    const int32_t me = NetplayLobby_LocalPlayer();
    const LobbyPlayer *p = NetplayLobby_Player(e == entry_at(MpGameSetupMenu_cPlayers_01) ? 1 : 2);
    const LobbyPlayer *mine = NetplayLobby_Player(me);
    const int32_t wasReady = mine && mine->ready;
    (void)unused;
    if (!p || !p->name[0])
        return;
    if (wasReady) {
        NetplayLobby_SetReady(0);
        NetplayLobby_Poll();
    }
    Account_ShowPlayer(p->name);
    if (wasReady && NetplayLobby_State() == LOBBY_OPEN)
        NetplayLobby_SetReady(1);
}

/* H or A before the team in a league or cup match: who is at home in this leg (SWOS 2020's "(H)" /
 * "(A)" there). The site says it for each leg (api/open-matches' home_username, the old site's
 * home_user): Account_MatchInfo's home player, 1 the host; 0 -- a friendly, a ranked match, the leg
 * not chosen yet -- none. */
static int32_t lobby2020_home(void)
{
    AccountMatchInfo info;
    if (NetplayLobby_Rules()->mode != LOBBY_MODE_LEAGUE)
        return 0;
    Account_MatchInfo(&info);
    if (NetplayLobby_Fake() && !info.homePlayer)
        return 1;                       /* (SWOS_LOBBY_FAKE=league: the made-up leg, the host at home) */
    return info.homePlayer == 1 || info.homePlayer == 2 ? info.homePlayer : 0;
}

/* TEAMS takes the room PLAYERS and TAC. do not need: H / A before a long name ("A LOKOMOTIV
 * MOSCOW") does not fit TEAMS' 100 pixels. First from TAC. (its header short for it), as far as
 * both rows' tactics still fit, then the border to PLAYERS moves left as far as the names and
 * stars of both rows still fit; never past where the menu has them. What still does not fit is
 * cut with a dot (lobby2020_row). The header cells move with the rows. */

static int32_t lobby2020_text_w(const char *t)
{
    extern uint8_t _smallCharsTable[];
    const int32_t spacing = ((CharsTableHeader *)_smallCharsTable)->charSpacing;
    int32_t w = 0;
    for (; *t; t++) {
        uint8_t one[2] = { (uint8_t)*t, 0 };
        w += GetTextWidth(one, _smallCharsTable) - spacing;
    }
    return w;
}

static void lobby2020_split(int32_t home)
{
    static int32_t s_known;
    static uint16_t s_px[3], s_pw[3], s_tx[3], s_tw[3], s_cx[3], s_cw[3];
    int32_t r, needTeam = 0, needPlayer = 0, needTac = lobby2020_text_w("TAC.") + 6, fromTac, fromPlayers, short_;
    if (!s_known) {
        for (r = 0; r < 3; r++) {
            s_px[r] = entry_at(MpGameSetupMenu_cPlayers_00 + r)->x;
            s_pw[r] = entry_at(MpGameSetupMenu_cPlayers_00 + r)->dwWidth;
            s_tx[r] = entry_at(MpGameSetupMenu_teams_00 + r)->x;
            s_tw[r] = entry_at(MpGameSetupMenu_teams_00 + r)->dwWidth;
            s_cx[r] = entry_at(MpGameSetupMenu_tactics_00 + r)->x;
            s_cw[r] = entry_at(MpGameSetupMenu_tactics_00 + r)->dwWidth;
        }
        s_known = 1;
    }
    for (r = 0; r < 2; r++) {
        const LobbyPlayer *p = NetplayLobby_Player(r + 1);
        char t[40];
        int32_t w;
        if (!p || !p->known || !p->name[0])
            continue;
        snprintf(t, sizeof t, "%s", p->name);          /* (the name, the stars and their gap) */
        w = 2 + lobby2020_text_w(t) + 8 + 34;
        needPlayer = w > needPlayer ? w : needPlayer;
        if (p->hasTeam) {
            TeamName_Copy(t, sizeof t, p->team.team.teamName, sizeof p->team.team.teamName);
            w = 2 + lobby2020_text_w(t) + (home ? lobby2020_text_w("H ") : 0) + 3;
            needTeam = w > needTeam ? w : needTeam;
            {   /* (the tactic as the row shows it: centred, a margin each side) */
                char tac[32];
                w = lobby2020_text_w(p->tactic >= TACTIC_USER_A ? "CUSTOM" : tactic_name(p, tac, sizeof tac)) + 6;
                needTac = w > needTac ? w : needTac;
            }
        }
    }
    short_ = needTeam - (int32_t)s_tw[1];
    fromTac = short_ < (int32_t)s_cw[1] - needTac ? short_ : (int32_t)s_cw[1] - needTac;
    fromTac = fromTac > 0 ? fromTac : 0;
    short_ -= fromTac;
    fromPlayers = short_ < (int32_t)s_pw[1] - needPlayer ? short_ : (int32_t)s_pw[1] - needPlayer;
    fromPlayers = fromPlayers > 0 ? fromPlayers : 0;
    for (r = 0; r < 3; r++) {
        entry_at(MpGameSetupMenu_cPlayers_00 + r)->dwWidth = (uint16_t)(s_pw[r] - fromPlayers);
        entry_at(MpGameSetupMenu_teams_00 + r)->x = (uint16_t)(s_tx[r] - fromPlayers);
        entry_at(MpGameSetupMenu_teams_00 + r)->dwWidth = (uint16_t)(s_tw[r] + fromPlayers + fromTac);
        entry_at(MpGameSetupMenu_tactics_00 + r)->x = (uint16_t)(s_cx[r] + fromTac);
        entry_at(MpGameSetupMenu_tactics_00 + r)->dwWidth = (uint16_t)(s_cw[r] - fromTac);
    }
}

/* Tests (SWOS_LOBBY_FAKE): SWOS_LOBBY_FAKE_FROM="GB,SE" the country each row connects from,
 * SWOS_LOBBY_FAKE_NATION="GB-SCT,DE" each row's nationality -- an empty place leaves that row's
 * alone. Read only in a made-up lobby. */
static const char *lobby_fake_field(const char *var, int32_t row, char *out, uint32_t cap)
{
    const char *v = NetplayLobby_Fake() ? getenv(var) : NULL, *comma;
    uint32_t n;
    if (!v)
        return NULL;
    comma = strchr(v, ',');
    if (row == 1) {
        if (!comma)
            return NULL;
        v = comma + 1;
        comma = NULL;
    }
    n = (uint32_t)(comma ? comma - v : (long)strlen(v));
    if (!n || n >= cap)
        return NULL;
    memcpy(out, v, n);
    out[n] = 0;
    return out;
}

static const char *lobby_fake_from(int32_t row, const char *from)
{
    static char fake[2][8];
    const char *f = lobby_fake_field("SWOS_LOBBY_FAKE_FROM", row & 1, fake[row & 1], sizeof fake[0]);
    return f ? f : from;
}

static int32_t lobby_fake_nation(int32_t row, int32_t have, char *nation, uint32_t cap)
{
    return lobby_fake_field("SWOS_LOBBY_FAKE_NATION", row, nation, cap) ? 1 : have;
}

static void lobby2020_row(int32_t row, const LobbyPlayer *p, int32_t canEdit)
{
    extern uint8_t _smallCharsTable[];
    char country[32];
    int32_t srn = 0, i, w = 0;
    /* the other player gone (the link down): both rows "-", as SWOS 2020 empties its table when
     * the connection is lost -- no names, flags, stars, kits or GO left behind */
    const int32_t gone = NetplayLobby_State() == LOBBY_FAILED;
    const int32_t known = !gone && p->known && p->name[0];
    const int32_t info = known && Account_PlayerInfo(p->name, country, sizeof country, &srn);
    const char *iso = info && country[0] ? country_iso2(country) : NULL;
    const char *from = known ? lobby_fake_from(row, MmClient_CountryOf(p->name)) : "";
    char nation[12];
    if (from[0]) {
        const char *home = NULL;
        if (strcmp(from, "GB") == 0 && lobby_fake_nation(row, Account_PlayerNation(p->name, nation, sizeof nation), nation, sizeof nation))
            home = country_iso2(nation);
        iso = home && strncmp(home, "GB-", 3) == 0 ? home : from;
    }
    MenuEntry *pe;

    if (row == 0)
        lobby2020_split(lobby2020_home());
    pe = entry_at(MpGameSetupMenu_cPlayers_01 + row);

    s_locFlag[row] = known ? (iso ? flag_of(iso) : 0) : -1;
    snprintf(s_locText[row], sizeof s_locText[row], known ? "     %.2s" : "-", iso ? iso : "XX");
    set_entry(MpGameSetupMenu_location_01 + row, s_locText[row], 0,
              !known ? lobby_state_colour(MpGameSetupMenu_location_01, "empty", s_lobbyCol.loc[0])
              : row + 1 == NetplayLobby_LocalPlayer()
                  ? lobby_state_colour(MpGameSetupMenu_location_01, "own", s_lobbyCol.loc[0])
                  : s_lobbyCol.loc[0]);
    s_stars[row] = info ? star_level(srn) : -1;
    if (known && NetplayLobby_Fake())   /* (SWOS_LOBBY_FAKE: the widest, five full stars; or ..._STARS) */
        s_stars[row] = (int8_t)(getenv("SWOS_LOBBY_FAKE_STARS") ? atoi(getenv("SWOS_LOBBY_FAKE_STARS")) : 9);

    /* the name from the left, shortened with a dot clear of the stars (SWOS 2020's shortenName) */
    /* (no space before it: left-aligned text is 2 pixels in from the frame already) */
    snprintf(s_rowName2[row], sizeof s_rowName2[row], gone ? "-" : "%s", known ? p->name : "WAITING...");
    /* Only when the whole name does not fit: it may end 3 pixels before the stars (drawn from
     * 34 before the cell's right edge: player_AfterDraw), measured as drawn -- every glyph with
     * the spacing between them, none after the last. Then as much of it as fits with the dot. */
    if (s_stars[row] >= 0) {
        const int32_t room = (int32_t)pe->dwWidth - 2 - 34 - 3;
        const int32_t gap = ((CharsTableHeader *)_smallCharsTable)->charSpacing;
        if (GetTextWidth((uint8_t *)s_rowName2[row], _smallCharsTable) - gap > room) {
            uint8_t dot[2] = { '.', 0 };
            const int32_t dotW = GetTextWidth(dot, _smallCharsTable);
            for (i = 0; s_rowName2[row][i]; i++) {
                uint8_t one[2] = { (uint8_t)s_rowName2[row][i], 0 };
                const int32_t next = w + GetTextWidth(one, _smallCharsTable);
                if (next + dotW - gap > room)
                    break;
                w = next;
            }
            s_rowName2[row][i] = '.';
            s_rowName2[row][i + 1] = 0;
        }
    }
    set_entry(MpGameSetupMenu_cPlayers_01 + row, s_rowName2[row], known,
              !known ? lobby_state_colour(MpGameSetupMenu_cPlayers_01, "empty", s_lobbyCol.player[0])
              : row + 1 == NetplayLobby_LocalPlayer()
                  ? lobby_state_colour(MpGameSetupMenu_cPlayers_01, "own", s_lobbyCol.player[0])
                  : s_lobbyCol.player[0]);
    pe->onSelect = known ? lobby_player_onSelect : NULL;
    text_flags(MpGameSetupMenu_cPlayers_01 + row, kWhiteText2, gone ? 0 : kLeftAligned);

    /* TEAMS (from the left) and TACTICS light brown, GO red with its symbol */
    if (gone) {
        set_text(MpGameSetupMenu_teams_01 + row, "-");
        set_text(MpGameSetupMenu_tactics_01 + row, "-");
    } else if (p->hasTeam) {
        const int32_t home = lobby2020_home();
        const int32_t pre = home ? 2 : 0;    /* (no margin space: left-aligned text is 2 in already) */
        int32_t k, tw = 0;
        if (home) {                                                /* ("H " / "A ") */
            s_rowTeam2[row][0] = home == row + 1 ? 'H' : 'A';
            s_rowTeam2[row][1] = ' ';
        }
        TeamName_Copy(s_rowTeam2[row] + pre, sizeof s_rowTeam2[row] - pre, p->team.team.teamName,
                      sizeof p->team.team.teamName);
        /* (still too wide with all PLAYERS could give: the glyph past the cell a dot) */
        for (k = 0; s_rowTeam2[row][k]; k++) {
            uint8_t one[2] = { (uint8_t)s_rowTeam2[row][k], 0 };
            tw += GetTextWidth(one, _smallCharsTable) - ((CharsTableHeader *)_smallCharsTable)->charSpacing;
            if (tw > (int32_t)entry_at(MpGameSetupMenu_teams_01 + row)->dwWidth - 2 - 3) {
                s_rowTeam2[row][k] = '.';
                s_rowTeam2[row][k + 1] = 0;
                break;
            }
        }
        set_text(MpGameSetupMenu_teams_01 + row, s_rowTeam2[row]);
    }
    /* (the other player's TEAMS, TACTICS and GO cannot be used: "other" / "otherready", grey,
     * so the colour shows where to click) */
    const int32_t mineRow = row + 1 == NetplayLobby_LocalPlayer();
    entry_at(MpGameSetupMenu_teams_01 + row)->bgColor =
        !known ? lobby_state_colour(MpGameSetupMenu_teams_01, "empty", kGray)
        : !mineRow ? lobby_state_colour(MpGameSetupMenu_teams_01, "other", kGray)
        : p->hasTeam ? s_lobbyCol.team[0] : lobby_state_colour(MpGameSetupMenu_teams_01, "noteam", s_lobbyCol.team[0]);
    {
        /* flat or a button by its state, the menu's "state_flat" (SELECT TEAM a button, a chosen
         * team flat: Redhair's), else as the menu draws the first row's cell */
        extern int32_t MenuExtras_StateFlat(int32_t ordinal, const char *state, int32_t fallback);
        extern void    MenuExtras_SetFlat(int32_t ordinal, int32_t on);
        const char *state = !known ? "empty" : !mineRow ? "other" : p->hasTeam ? "team" : "noteam";
        MenuExtras_SetFlat(MpGameSetupMenu_teams_01 + row,
                           MenuExtras_StateFlat(MpGameSetupMenu_teams_01, state, s_lobbyTeamFlat));
    }
    text_flags(MpGameSetupMenu_teams_01 + row, kWhiteText2, gone ? 0 : kLeftAligned);
    entry_at(MpGameSetupMenu_tactics_01 + row)->bgColor =
        !known ? lobby_state_colour(MpGameSetupMenu_tactics_01, "empty", kGray)
        : !mineRow ? lobby_state_colour(MpGameSetupMenu_tactics_01, "other", kGray)
        : p->hasTeam ? s_lobbyCol.tactic[0] : lobby_state_colour(MpGameSetupMenu_tactics_01, "noteam", s_lobbyCol.tactic[0]);
    if (!gone && p->hasTeam && p->tactic >= TACTIC_USER_A)
        set_text(MpGameSetupMenu_tactics_01 + row, "CUSTOM");     /* (SWOS 2020's get_tactics_name) */
    s_goState[row] = known ? (int8_t)(p->ready ? 1 : 0) : -1;     /* (SWOS 2020's tick and cross) */
    set_text(MpGameSetupMenu_go_01 + row, known ? " " : "-");
    entry_at(MpGameSetupMenu_go_01 + row)->bgColor =                     /* (SWOS 2020's: grey, green, red) */
        !known ? lobby_state_colour(MpGameSetupMenu_go_01, "empty", kGray)
        : !mineRow ? lobby_state_colour(MpGameSetupMenu_go_01, p->ready ? "otherready" : "other", kGray)
        : p->ready ? lobby_state_colour(MpGameSetupMenu_go_01, "ready", kGreen) : s_lobbyCol.go[0];
    (void)canEdit;
}
#endif /* PROJECT_SWOS2020_MATCHMAKING */

/* Who plays whom, for Discord (include/live_ticker.h): at kick-off, the match's rules in force. */
static void ticker_begin(void)
{
    const LobbyRules *rules = NetplayLobby_Rules();
    const char *tag = World_Tag();
    const char *tour = Account_MatchTournament();
    LiveTickerMatch m;
    int32_t p;

    memset(&m, 0, sizeof m);
    for (p = 0; p < 2; p++) {
        const LobbyPlayer *lp = NetplayLobby_Player(p + 1);
        char country[40] = "", tactic[24];
        int32_t srn, i;
        if (!lp)
            continue;
        /* (in capitals, as SWOS 2020 posted them, however the lobby's name is spelled) */
        for (i = 0; lp->name[i] && i < (int32_t)sizeof m.name[p] - 1; i++)
            m.name[p][i] = (char)SDL_toupper((unsigned char)lp->name[i]);
        TeamName_Copy(m.team[p], sizeof m.team[p], lp->team.team.teamName, sizeof lp->team.team.teamName);
        snprintf(m.tactic[p], sizeof m.tactic[p], "%s", tactic_name(lp, tactic, sizeof tactic));
        if (Account_PlayerInfo(lp->name, country, sizeof country, &srn)) {
            const char *iso2 = country_iso2(country);
            if (iso2) {
                snprintf(m.country[p], sizeof m.country[p], "%s", iso2);
                for (i = 0; i < (int32_t)(sizeof k_countryNames / sizeof k_countryNames[0]); i++)
                    if (strcmp(k_countryNames[i][1], iso2) == 0) {
                        snprintf(m.location[p], sizeof m.location[p], "%s", k_countryNames[i][0]);
                        break;
                    }
                if (!m.location[p][0] && strncmp(iso2, "GB-", 3) == 0)
                    snprintf(m.location[p], sizeof m.location[p], "%s",
                             iso2[3] == 'E' ? "ENGLAND" : iso2[3] == 'S' ? "SCOTLAND" : iso2[3] == 'W' ? "WALES"
                                                                                         : "NORTHERN IRELAND");
            }
        }
    }
    m.mode = rules->mode;
    snprintf(m.tournament, sizeof m.tournament, "%s", tour ? tour : "");
    m.style = _gGameplayStyle;
    snprintf(m.teamDb, sizeof m.teamDb, "%.2s/%.2s", tag, strlen(tag) >= 4 ? tag + 2 : "");
    m.legs = rules->legs;
    m.leg = rules->leg;
    m.firstLeg1 = rules->firstLeg1;
    m.firstLeg2 = rules->firstLeg2;
    m.host = NetplayLobby_IsHost();
    m.localPlayer = NetplayLobby_LocalPlayer();
    LiveTicker_Begin(&m);
}

#if PROJECT_SWOS2020_MATCHMAKING
/* The three buttons' icons in icon wells at their left, as ONLINE RANKINGS' (united_rankings.c
 * set_style_icons; menu_extras.c). The prompt asks other questions too (ACCEPT / REFUSE):
 * hostGameMessageMenu_OnInit takes them away first. */
static void style_button_icons(void)
{
    extern void ModApi_SetMenuIconWell(int32_t entry, int32_t on);
    extern void ModApi_SetMenuIconPixels(int32_t entry, const uint8_t *idx, int32_t w, int32_t h);
    extern void ModApi_SetMenuImageAt(int32_t entry, int32_t x, int32_t y);
    static const int32_t buttons[3] = { HostGameMessageMenu_button1, HostGameMessageMenu_button2,
                                        HostGameMessageMenu_button3 };
    const int32_t on = United_ButtonIcons();       /* (the one switch: [mod.menus2020] icons) */
    for (int32_t i = 0; i < 3; i++) {
        uint8_t px[16 * 16];
        United_StyleIconPixels(i, px);
        ModApi_SetMenuIconPixels(buttons[i], on ? px : NULL, 16, 16);
        ModApi_SetMenuImageAt(buttons[i], 2, 2);
        ModApi_SetMenuIconWell(buttons[i], on);
    }
}

/* CHOOSE GAMEPLAY, SWOS United's: HOST MATCH, the three styles as ONLINE RANKINGS' buttons. */
static int32_t fork_host_style_layout(void)
{
    set_text(HostGameMessageMenu_header,   "HOST MATCH");    /* (MATCH MAKING's button) */
    set_text(HostGameMessageMenu_message1, "CHOOSE GAMEPLAY");   /* (SWOS United's words) */
    set_text(HostGameMessageMenu_message2, "");
    set_text(HostGameMessageMenu_message3, "");
    /* the three buttons as ONLINE RANKINGS' (rankingsMenu: 125 x 20, green, 36 apart, the
     * style's icon in a well at the left), centred on the menu as those are */
    {
        MenuEntry *b1 = entry_at(HostGameMessageMenu_button1), *b2 = entry_at(HostGameMessageMenu_button2);
        MenuEntry *b3 = entry_at(HostGameMessageMenu_button3);
        const int32_t centre = b1->x + b1->dwWidth / 2;
        /* the panel half as tall (one line, CHOOSE GAMEPLAY, centred in it), and the three
         * buttons centred between it and EXIT -- from the loaded menu's y, never absolute */
        MenuEntry *panel = entry_at(HostGameMessageMenu_panel), *line = entry_at(HostGameMessageMenu_message1);
        const int32_t exitTop = entry_at(HostGameMessageMenu_exit)->y;
        int32_t below, top;
        panel->dwHeight = (uint16_t)(panel->dwHeight / 2);
        line->y = (uint16_t)(panel->y + ((int32_t)panel->dwHeight - (int32_t)line->dwHeight) / 2);
        below = panel->y + panel->dwHeight;
        const int32_t xbox = Gameplay_Offered(Gameplay_Hosted60());   /* (the 60 fps style: a third button) */
        top = below + (exitTop - below - (xbox ? 20 + 16 + 20 + 16 + 20 : 20 + 16 + 20)) / 2;
        set_entry(HostGameMessageMenu_button1, "AMIGA", 1, kGreen);          /* (rankingsMenu's) */
        set_entry(HostGameMessageMenu_button2, "PC DOS", 1, kGreen);
        set_entry(HostGameMessageMenu_button3, "XBLA", 1, kGreen);           /* (SWOS 2020's third style's place) */
        set_visible(HostGameMessageMenu_button3, xbox);
        b1->dwWidth = b2->dwWidth = b3->dwWidth = 125;
        b1->dwHeight = b2->dwHeight = b3->dwHeight = 20;
        b1->x = b2->x = b3->x = (uint16_t)(centre - 125 / 2);
        b1->y = (uint16_t)top;
        b2->y = (uint16_t)(top + 36);
        b3->y = (uint16_t)(top + 72);
        style_button_icons();
        lobby_nav(HostGameMessageMenu_button2, -1, -1, HostGameMessageMenu_button1,
                  xbox ? HostGameMessageMenu_button3 : HostGameMessageMenu_exit);
        lobby_nav(HostGameMessageMenu_button3, -1, -1, HostGameMessageMenu_button2, HostGameMessageMenu_exit);
        lobby_nav(HostGameMessageMenu_exit, -1, -1, xbox ? HostGameMessageMenu_button3 : HostGameMessageMenu_button2, -1);
    }
    return 1;
}

static void fork_join_requested(const char *who)
{
    (void)who;
    online_sound("sound_dos/join.wav");         /* (SWOS 2020's playJoinSound) */
}

static void fork_auto_joining(const char *owner)
{
    snprintf(s_mm2AskedOwner, sizeof s_mm2AskedOwner, "%s", owner);
}

/* While this player's own game waits, another's invitation has no ACCEPT: two who invited each other
 * would both wait for good. The line for it -- CANCEL closes the own game, and ACCEPT is there --
 * or NULL. */
static const char *mm2_invited_by(void)
{
    static char text[64];
    int32_t i, n = 0;
    const MmGame *games = MmClient_OpenGames(&n);
    for (i = 0; games && i < n; i++)
        if (mm2_invite(&games[i]) >= 0 && !mm2_barred(&games[i])) {
            char name[MM_NAME_MAX];
            snprintf(name, sizeof name, "%.14s", games[i].owner);
            upper_in_place(name);
            shorten_dot(name, 60);      /* (the line ends where the players' list begins) */
            snprintf(text, sizeof text, "%s INVITES YOU: CANCEL TO ACCEPT", name);
            return text;
        }
    return NULL;
}

/* MATCH MAKING, SWOS 2020's table: the request a host turned down, or a host gone, then the table. */
static void fork_matchmaking_draw(void)
{
    static uint32_t removedUntil;
    static int32_t refused;
    online_sounds_preload();
    if (MmClient_TakeRemoved()) {
        removedUntil = SDL_GetTicks() + 4000;
        refused = mm2_still_open(s_mm2AskedOwner);
        s_mm2AskedOwner[0] = '\0';
    }
    mm2_draw();
    if (removedUntil && SDL_GetTicks() < removedUntil)
        set_entry(MatchMakingMenu_desc, refused ? "YOU ARE NOT ALLOWED TO JOIN" : "THE HOST LEFT THE GAME", 0, 0);
    else if (s_mm2NotAllowedUntil && SDL_GetTicks() < s_mm2NotAllowedUntil)
        set_entry(MatchMakingMenu_desc, s_mm2NotAllowed, 0, 0);
    else if (mm2_mode() == MMM_1_WAIT && mm2_invited_by())      /* waiting, and invited meanwhile: say how */
        set_entry(MatchMakingMenu_desc, mm2_invited_by(), 0, 0);
    else if (s_openFor[0] && mm2_mode() != MMM_0_DEFAULT) {     /* this player's invitation, while it is open */
        static char text[64];
        int32_t i, n = 0;
        const MmGame *games = MmClient_OpenGames(&n);
        for (i = 0; games && i < n; i++)
            if (is_me(games[i].owner)) {
                snprintf(text, sizeof text, "INVITED: %.14s - WAITING", s_openFor);
                upper_in_place(text);
                set_entry(MatchMakingMenu_desc, text, 0, 0);
                break;
            }
    } else if (mm2_mode() == MMM_0_DEFAULT) {   /* an invitation: said for as long as it is open */
        static char text[64];
        int32_t i, n = 0;
        const MmGame *games = MmClient_OpenGames(&n);
        for (i = 0; games && i < n; i++) {
            const int32_t kind = mm2_invite(&games[i]);
            if (kind >= 0) {
                /* (short: the line ends where the players' list begins) */
                snprintf(text, sizeof text, "%.14s INVITES YOU: %s", games[i].owner,
                         kind == LOBBY_MODE_RANKED ? "RANKED" : "FRIENDLY");
                upper_in_place(text);
                set_entry(MatchMakingMenu_desc, text, 0, 0);
                break;
            }
        }
    }
}

static void fork_lobby_layout(void)
{
    const int32_t row = NetplayLobby_LocalPlayer();
    const int32_t teams = MpGameSetupMenu_teams_00 + row;
    /* LEFT from TEAMS goes to LOCATIONS (SWOS 2020's flags) */
    lobby_nav(teams, MpGameSetupMenu_cPlayers_00 + row, MpGameSetupMenu_tactics_00 + row, -1, MpGameSetupMenu_legOpt1);
    lobby_nav(MpGameSetupMenu_cPlayers_01, -1, row == 1 ? teams : -1, -1, MpGameSetupMenu_cPlayers_02);
    /* DOWN from the names: the chat under them (its arrows, its line, then CANCEL beside it). The
     * names had no way down, and once every other cell of the two rows is locked -- the other
     * player gone -- the cursor could not leave them. */
    lobby_nav(MpGameSetupMenu_cPlayers_02, -1, row == 2 ? teams : -1, MpGameSetupMenu_cPlayers_01,
              MpGameSetupMenu_scrollUp);
    lobby2020_layout();
}

static const char *fork_style_name(int32_t style)
{
    return style == GAMEPLAY_DOS ? "PC DOS" : style == GAMEPLAY_XBLA ? "XBLA" : "AMIGA";   /* (SWOS 2020's, its XBOX now XBLA) */
}

/* CONNECTED in MATCH MAKING's colours for SERVER: ONLINE (the JSON's "state_colors": connected,
 * connecting, offline) -- it was yellow, and white while the link was not open. */
static void fork_lobby_status(int32_t st)
{
    const int32_t open = st == LOBBY_OPEN || st == LOBBY_STARTING || st == LOBBY_KICKOFF;
    text_flags(MpGameSetupMenu_connectionStatus,
               lobby_state_colour(MpGameSetupMenu_connectionStatus,
                                  open ? "connected" : st == LOBBY_FAILED ? "offline" : "connecting",
                                  open ? kYellowText : kWhiteText2) & STR_COLOR_MASK,
               (uint16_t)(entry_at(MpGameSetupMenu_connectionStatus)->stringFlags & ((1u << 15) | (1u << 14))));
}

static int32_t fork_chat_color(const LobbyChatLine *l)
{
    if (l->who != LOBBY_CHAT_BOT)
        return strncmp(l->text, "USING ", 6) == 0 ? kGreenText : kWhiteText2;
    return strncmp(l->text, "SRN ", 4) == 0 ? kYellowText : kGreenText;   /* (SWOS 2020's colours) */
}

/* GO: getting ready says what this player plays with, in the chat, as SWOS 2020's
 * selectStatus1/2 do ("USING <controller>", the pad's name or KEYBOARD) -- once in a
 * lobby, and again only when it changed: not at every ready, after every match. */
static char s_saidUsing[40];        /* (the last said in this lobby; fork_lobby_entered clears it) */

static void fork_readying(void)
{
    extern const char *InputSDL_Player1DeviceName(void);
    const char *pad = InputSDL_Player1DeviceName();
    char line[40];
    uint32_t i;
    snprintf(line, sizeof line, "USING %s", pad ? pad : "KEYBOARD");
    for (i = 0; line[i]; i++)
        if (line[i] >= 'a' && line[i] <= 'z')
            line[i] = (char)(line[i] - 'a' + 'A');
    if (strcmp(line, s_saidUsing) == 0)
        return;
    snprintf(s_saidUsing, sizeof s_saidUsing, "%s", line);
    NetplayLobby_Say(line);             /* (cut to a chat line's width) */
}
#endif /* PROJECT_SWOS2020_MATCHMAKING */

/* The joiner, accepted (SWOS 2020's playAcceptSound): once, not on each return from a match. */
static void fork_lobby_entered(int32_t player)
{
#if PROJECT_SWOS2020_MATCHMAKING
    s_saidUsing[0] = '\0';             /* (a new lobby: say it again) */
#endif
    if (player == 2 && accept_sound_on())
        online_sound("sound_dos/accept_1.wav");
}

static void fork_lobby_left(void)
{
#if PROJECT_SWOS2020_MATCHMAKING
    KitArt_Return();            /* (the kits' palette entries, if the Jaguar's art lent them) */
#endif
}

static void fork_live_start(void) { ticker_begin(); }
static void fork_live_end(int32_t finished, const char *why) { LiveTicker_End(finished, why); }

/* MULTIPLAYER SETTINGS' links (the owner, 2026-12-15). */
static void mmsSelectJoinASL(void)
{
    Platform_OpenUrl("https://swos.swosunited.com/tournaments/association-series?id=1");
}

static void mmsSelectJoinDiscord(void)
{
    Platform_OpenUrl("https://discord.gg/jFsBSSw");
}

static void fork_settings_draw(void)
{
    /* MY CUSTOM TEAM and the two links: one block, the same width, in the middle between CHAT WINDOW
     * SCALE and EXIT (the owner, 2026-12-15). No HELP DESK. */
    static const struct { uint8_t entry, color; } rows[3] = {
        { MmSettingsMenu_createOwnCustom, 11 },     /* dark blue */
        { MmSettingsMenu_joinASL,         14 },     /* green */
        { MmSettingsMenu_joinDiscord,     14 },     /* green */
    };
    enum { kPitch = 12 };                           /* (the screen's rows) */
    const MenuEntry *label = entry_at(MmSettingsMenu_chatWindowScaleLabel);
    const MenuEntry *value = entry_at(MmSettingsMenu_chatWindowScale);
    const MenuEntry *custom = entry_at(MmSettingsMenu_createOwnCustom);
    const int32_t width = custom->dwWidth;
    const int32_t x = (label->x + value->x + value->dwWidth - width) / 2;
    const int32_t top = value->y + value->dwHeight;
    const int32_t y = (top + entry_at(MmSettingsMenu_exitButton)->y - (2 * kPitch + custom->dwHeight)) / 2;
    int32_t i;

    set_text(MmSettingsMenu_acceptSound, accept_sound_on() ? "SOUND 1" : "OFF");   /* (SWOS 2020's words) */
    set_visible(MmSettingsMenu_helpDesk, 0);
    for (i = 0; i < 3; i++) {
        MenuEntry *e = entry_at(rows[i].entry);
        e->x = (uint16_t)x;
        e->y = (uint16_t)(y + i * kPitch);
        e->dwWidth = (uint16_t)width;
        e->bgColor = rows[i].color;
    }
    entry_at(MmSettingsMenu_joinDiscord)->rightEntry = -1;
}

static void fork_init(void)
{
    static const MenuSymbol handlers[] = {
        { "mmsAcceptSound", (void *)mmsAcceptSound, SYM_FUNC },
        { "mmsSelectJoinASL", (void *)mmsSelectJoinASL, SYM_FUNC },
        { "mmsSelectJoinDiscord", (void *)mmsSelectJoinDiscord, SYM_FUNC },
#if PROJECT_SWOS2020_MATCHMAKING
        { "matchMaking_action_onSelect", (void *)matchMaking_action_onSelect, SYM_FUNC },
        { "matchMaking_scrollUp_onSelect", (void *)matchMaking_scrollUp_onSelect, SYM_FUNC },
        { "matchMaking_scrollDown_onSelect", (void *)matchMaking_scrollDown_onSelect, SYM_FUNC },
        { "matchMaking_scrollUp2_onSelect", (void *)matchMaking_scrollUp2_onSelect, SYM_FUNC },
        { "matchMaking_scrollDown2_onSelect", (void *)matchMaking_scrollDown2_onSelect, SYM_FUNC },
#endif
    };
    MenuJson_RegisterSymbols(handlers, (int)(sizeof handlers / sizeof handlers[0]));
}

static const OnlineMenusFork *online_menus_fork(void)
{
    static const OnlineMenusFork fork = {
        .init            = fork_init,
#if PROJECT_SWOS2020_MATCHMAKING
        .ownsMatchMaking = 1,
        .matchMakingDraw = fork_matchmaking_draw,
        .userAt          = fork_user_at,
        .joinRequested   = fork_join_requested,
        .autoJoining     = fork_auto_joining,
        .hostStyleLayout = fork_host_style_layout,
        .lobbyLayout     = fork_lobby_layout,
        .styleName       = fork_style_name,
        .lobbyStatus     = fork_lobby_status,
        .lobbyRow        = lobby2020_row,
        .chatColor       = fork_chat_color,
        .readying        = fork_readying,
#endif
        .lobbyEntered    = fork_lobby_entered,
        .lobbyLeft       = fork_lobby_left,
        .liveMatchStart  = fork_live_start,
        .liveMatchEnd    = fork_live_end,
        .settingsDraw    = fork_settings_draw,
    };
    return &fork;
}
