/*
 * united_onlineteams.c -- SWOS 2020's downloaded teams in SWOS United (fork mod "onlineteams2020"),
 * SDL builds:
 *
 *  - FUN CUP TEAMS: team databases SWOS 2020 keeps on sensiblesoccer.de (PROJECT_FUNCUP_ARCHIVE: a
 *    7z of customs-<NAME>.edt, each with a line of description in customs-<NAME>.txt), picked on
 *    CHOOSE TEAMS' FUN CUP TEAMS row -- its selectFunCupTeams screen, four files with their
 *    descriptions -- and played like any team, online too.
 *  - The lobby's CHOOSE YOUR TEAM as SWOS 2020's, with ONLINE CUSTOM TEAMS (the players' own
 *    teams: PROJECT_ONLINE_CUSTOMS) and MY CUSTOM TEAM beside the game's own lists.
 *
 * Both files are asked for once the menus are up and again after each log-in (SWOS 2020's
 * downloadCustomsEdtAndOthers ran at its log-in), kept in the save folder's mods/onlineteams2020/,
 * and read from there when the site cannot be reached. Their teams become team packs held in
 * memory (include/team_packs.h): the fun cup's numbers 240.. in the files' order, so two games with
 * the same archive number them alike; the online custom teams 239, in no list of packs.
 *
 * Online, a fun cup team's ids are the formula's: the matchmaking server's list cannot name it,
 * and each game checks the other's against its own copy (netplay_lobby.c) -- a team that is not
 * in it, or is not as it is there, is refused. An online custom team is a database team with
 * names, kits and the like changed (MY CUSTOM TEAM's kind), so the one picked is made that --
 * the database's team with the changes -- and the server and the other game check it as any.
 */
#include "mod_api.h"

#if defined(SWOS_SDL_BUILD)

#include "custom_team.h"        /* CustomTeam_Forget */
#include "endian_helpers.h"
#include "game_types.h"
#include "menu_load_json.h"
#include "menu_system.h"
#include "online_menus.h"
#include "swos2020_menus.h"
#include "team_packs.h"
#include "united_scn.h"         /* United7z_Each */
#include "world_packs.h"
#include "teams.h"          /* Name_*: names without spaces at either end */
#if defined(SWOS_NETPLAY)
#include "netplay_lobby.h"
#endif
#if defined(SWOS_HTTPS)
#include "https_client.h"
#include "project_identity.h"
#endif

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLUG    "onlineteams2020"
#define ARCHIVE "customs-X.7z"
#define CUSTOMS "CUSTOMS.EDT"

extern void SetExitMenuFlag(void);
extern uint16_t _fireResetFlag;

enum { kOnline = 239, kFirst = 240, kFiles = 10, kSlots = 4, kRecord = 684, kGrey = 7, kLightBlue = 13, kGreen = 14 };

/* ---- the archive's files ---- */

typedef struct {
    char        name[32], desc[64];
    TeamFileEx *teams;
    int32_t     count;
} File;

typedef struct {
    File    file[kFiles];
    int32_t n;
    struct { char name[32], desc[64]; } text[kFiles * 2];
    int32_t texts;
} Reading;

/* "customs-<NAME>.<ext>" (case ignored): <NAME> in capitals into out. */
static int32_t fun_cup_name(const char *file, const char *ext, char *out, uint32_t cap)
{
    const char *base = strrchr(file, '/');
    base = base ? base + 1 : file;
    const size_t n = strlen(base);
    if (n <= 12 || SDL_strncasecmp(base, "customs-", 8) != 0 || SDL_strcasecmp(base + n - 4, ext) != 0)
        return 0;
    snprintf(out, cap, "%.*s", (int)(n - 12), base + 8);
    for (char *c = out; *c; c++)
        if (*c >= 'a' && *c <= 'z')
            *c = (char)(*c - 32);
    return 1;
}

static void end_string(void *field, size_t size) { ((char *)field)[size - 1] = 0; }

static int32_t read_teams(File *f, const char *name, const unsigned char *bytes, uint32_t size);

static void read_file(void *ctx, const char *file, const unsigned char *bytes, uint32_t size)
{
    Reading *r = (Reading *)ctx;
    char name[32];
    if (fun_cup_name(file, ".txt", name, sizeof name)) {     /* (the first line: the description) */
        if (r->texts >= kFiles * 2)
            return;
        char *d = r->text[r->texts].desc;
        uint32_t k = 0;
        for (uint32_t i = 0; i < size && bytes[i] != '\r' && bytes[i] != '\n' && k + 1 < sizeof r->text[0].desc; i++)
            if (bytes[i] >= ' ' && bytes[i] < 127)
                d[k++] = (char)(bytes[i] >= 'a' && bytes[i] <= 'z' ? bytes[i] - 32 : bytes[i]);
        while (k && d[k - 1] == ' ')
            k--;
        d[k] = 0;
        snprintf(r->text[r->texts++].name, sizeof r->text[0].name, "%s", name);
        return;
    }
    if (!fun_cup_name(file, ".edt", name, sizeof name) || r->n >= kFiles)
        return;
    if (read_teams(&r->file[r->n], name, bytes, size))
        r->n++;
}

/* A team file -- a big-endian count, then the records -- into *f. 0 if there is no team in it. */
static int32_t read_teams(File *f, const char *name, const unsigned char *bytes, uint32_t size)
{
    if (size < 2 + kRecord)
        return 0;
    int32_t count = BE_READ_U16(bytes);
    if (count > (int32_t)((size - 2) / kRecord))
        count = (int32_t)((size - 2) / kRecord);
    if (count > TEAMPACK_MEMORY_TEAMS)
        count = TEAMPACK_MEMORY_TEAMS;
    if (count <= 0)
        return 0;
    f->teams = (TeamFileEx *)malloc(sizeof(TeamFileEx) * (size_t)count);
    if (!f->teams)
        return 0;
    memcpy(f->teams, bytes + 2, (size_t)count * kRecord);
    f->count = count;
    snprintf(f->name, sizeof f->name, "%s", name);
    f->desc[0] = 0;
    return 1;
}

static int by_name(const void *a, const void *b) { return strcmp(((const File *)a)->name, ((const File *)b)->name); }

/* A file's teams made a memory pack's: host order, the pack's number, in the file's order. */
static void make_pack(TeamPackMemory *pack, File *f, int32_t number, int32_t hidden)
{
    for (int32_t k = 0; k < f->count; k++) {
        TeamFileEx *team = &f->teams[k];
        team->team.globalTeamNumber = (int16_t)BE_READ_U16(&team->team.globalTeamNumber);
        team->team.countryNumber = (uint8_t)number;
        team->team.teamOrdinal = (uint8_t)k;
        end_string(team->team.teamName, sizeof team->team.teamName);
        end_string(team->team.coachName, sizeof team->team.coachName);
        for (int32_t p = 0; p < TEAM_PLAYERS; p++)
            end_string(team->players[p].playerName, sizeof team->players[p].playerName);
        TeamFile_TrimNames(1, (uint8_t *)team);         /* (include/teams.h: names) */
    }
    pack->number = number;
    pack->name = f->name;
    pack->description = f->desc;
    pack->teams = f->teams;
    pack->count = f->count;
    pack->hidden = hidden;
    fprintf(stderr, "[online-teams] %d: %s \"%s\", %d teams\n", (int)number, f->name, f->desc, (int)f->count);
}

/* ---- the site's files ---- */

typedef struct {
    uint8_t *data;
    uint32_t size;
} Blob;

enum { kArchive, kCustoms, kSources };
static const char *const k_file[kSources] = { ARCHIVE, CUSTOMS };
static Blob    s_held[kSources];        /* what the packs are of */
static int32_t s_online;                /* the online custom teams are held */

static int32_t is_7z(const void *d, uint32_t n) { return n > 32 && memcmp(d, "7z\xBC\xAF\x27\x1C", 6) == 0; }

/* Whether a file is what its place says (a file the site does not have comes back as a web page). */
static int32_t is_it(int32_t which, const uint8_t *d, uint32_t n)
{
    if (n >= (4u << 20))
        return 0;
    if (which == kArchive)
        return is_7z(d, n);
    return n >= 2 + kRecord && BE_READ_U16(d) > 0 && 2u + (uint32_t)BE_READ_U16(d) * kRecord <= n;
}

/* All the held files' teams made the memory packs. */
static void apply(void)
{
    static Reading r;
    static File online;
    TeamPackMemory packs[kFiles + 1];
    int32_t n = 0;
    memset(&r, 0, sizeof r);
    if (s_held[kArchive].data &&
        (United7z_Each(s_held[kArchive].data, s_held[kArchive].size, read_file, &r) < 0 || !r.n))
        fprintf(stderr, "[online-teams] the fun cup's archive holds no team files that can be read\n");
    qsort(r.file, (size_t)r.n, sizeof r.file[0], by_name);
    for (int32_t i = 0; i < r.n; i++) {
        File *f = &r.file[i];
        for (int32_t t = 0; t < r.texts; t++)
            if (!strcmp(r.text[t].name, f->name))
                snprintf(f->desc, sizeof f->desc, "%s", r.text[t].desc);
        make_pack(&packs[n++], f, kFirst + i, 0);
    }
    s_online = s_held[kCustoms].data &&
               read_teams(&online, "ONLINE CUSTOM TEAMS", s_held[kCustoms].data, s_held[kCustoms].size);
    if (s_online)
        make_pack(&packs[n++], &online, kOnline, 1);
    TeamPacks_SetMemory(packs, n);
    CustomTeam_Forget();
    for (int32_t i = 0; i < r.n; i++)
        free(r.file[i].teams);
    if (s_online)
        free(online.teams);
}

/* A file come (owns data): held when it is a new one, and kept for next time if asked. 1 then. */
static int32_t take(int32_t which, uint8_t *data, uint32_t size, int32_t keep)
{
    Blob *h = &s_held[which];
    if (!data)
        return 0;
    if (!is_it(which, data, size) || (h->data && size == h->size && !memcmp(h->data, data, size))) {
        free(data);
        return 0;
    }
    free(h->data);
    h->data = data;
    h->size = size;
    if (keep && ModApi_SaveFile(SLUG, k_file[which], data, size) != 0)
        fprintf(stderr, "[online-teams] %s could not be kept\n", k_file[which]);
    return 1;
}

#if defined(SWOS_HTTPS)
static SDL_atomic_t s_running, s_done;
static Blob         s_got[kSources];

static int fetch_main(void *unused)
{
    static const char *const url[kSources] = { PROJECT_FUNCUP_ARCHIVE, PROJECT_ONLINE_CUSTOMS };
    (void)unused;
    for (int32_t i = 0; i < kSources; i++) {
        HttpsReply r;
        memset(&r, 0, sizeof r);
        Https_Request(url[i], NULL, &r);
        if (r.status == 200 && r.body && is_it(i, (const uint8_t *)r.body, r.length)) {
            s_got[i].data = (uint8_t *)malloc(r.length);
            if (s_got[i].data) {
                memcpy(s_got[i].data, r.body, r.length);
                s_got[i].size = r.length;
            }
        } else {
            fprintf(stderr, "[online-teams] %s could not be fetched (%d)\n", k_file[i], (int)r.status);
        }
        Https_Free(&r);
    }
    SDL_AtomicSet(&s_done, 1);
    return 0;
}

static void fetch(void)
{
    if (SDL_AtomicGet(&s_running))
        return;
    SDL_AtomicSet(&s_running, 1);
    SDL_AtomicSet(&s_done, 0);
    SDL_Thread *t = SDL_CreateThread(fetch_main, "online-teams", NULL);
    if (t)
        SDL_DetachThread(t);
    else
        SDL_AtomicSet(&s_running, 0);
}
#endif

/* Each menu frame: the kept files at the first, the site's asked for then and after each log-in,
 * taken when they have come -- not under an online lobby, whose teams are being checked. */
static void teams_menu(void)
{
    static int32_t started, logged;
    if (!started) {
        started = 1;
        int32_t any = 0;
        for (int32_t i = 0; i < kSources; i++) {
            uint32_t size = 0;
            uint8_t *kept = (uint8_t *)ModApi_LoadFile(SLUG, k_file[i], &size);
            any |= take(i, kept, size, 0);
        }
        if (any)
            apply();
#if defined(SWOS_HTTPS)
        fetch();
#endif
    }
#if defined(SWOS_HTTPS)
    {
        extern const char *United_UserName(void);
        const int32_t now = United_UserName()[0] != 0;
        if (now && !logged)
            fetch();
        logged = now;
    }
    if (SDL_AtomicGet(&s_running) && SDL_AtomicGet(&s_done)) {
#if defined(SWOS_NETPLAY)
        if (NetplayLobby_State() == LOBBY_CLOSED)
#endif
        {
            int32_t any = 0;
            for (int32_t i = 0; i < kSources; i++) {
                any |= take(i, s_got[i].data, s_got[i].size, 1);
                s_got[i].data = NULL;
            }
            if (any)
                apply();
            SDL_AtomicSet(&s_running, 0);
        }
    }
#endif
    TeamPacks_Ensure();
}

/* ---- SWOS 2020's selectFunCupTeams: a file a button, its description under it ---- */

static const int32_t k_team[kSlots] = { SelectFunCupTeams_team1, SelectFunCupTeams_team2, SelectFunCupTeams_team3,
                                        SelectFunCupTeams_team4 };
static const int32_t k_desc[kSlots] = { SelectFunCupTeams_team1_desc, SelectFunCupTeams_team2_desc,
                                        SelectFunCupTeams_team3_desc, SelectFunCupTeams_team4_desc };
static int32_t s_result;                /* the pick: a number, 0 left, -1 the whole list */
static char    s_last[32];              /* the file picked last: its button light blue */
static char    s_name[kSlots][32], s_text[kSlots][64];

/* Packs a mod brings, or another world's clubs: more than the fun cup's to offer. */
static int32_t others(void)
{
    int32_t n = TeamPacks_Count() - TeamPacks_MemoryCount();
#if SWOS_WORLDS
    n += WorldPacks_WorldCount();
#endif
    return n > 0;
}

static void selectFunCupTeamsMenu_OnInit(void) {}

static void selectFunCupTeamsMenu_OnDraw(void)
{
    for (int32_t i = 0; i < kSlots; i++) {
        MenuEntry *e = CalcMenuEntryAddress((uint16_t)k_team[i]), *d = CalcMenuEntryAddress((uint16_t)k_desc[i]);
        const char *name = NULL, *desc = NULL;
        const int32_t is = i < TeamPacks_MemoryCount() && TeamPacks_Info(i, NULL, &name, &desc, NULL) == 0;
        const int32_t more = !is && i == TeamPacks_MemoryCount() && others();
        snprintf(s_name[i], sizeof s_name[i], "%s", is ? name : more ? "OTHER TEAMS" : "-");
        snprintf(s_text[i], sizeof s_text[i], "%s", is ? desc : "");
        e->fg = (uintptr_t)s_name[i];
        d->fg = (uintptr_t)s_text[i];
        e->background = ENTRY_FRAME_AND_BACK_COLOR;
        e->bgColor = is && !strcmp(s_name[i], s_last) ? kLightBlue : kGreen;
    }
}

static void pick(int32_t i)
{
    int32_t number = 0;
    const char *name = NULL;
    if (i < TeamPacks_MemoryCount() && TeamPacks_Info(i, &number, &name, NULL, NULL) == 0) {
        snprintf(s_last, sizeof s_last, "%s", name);
        s_result = number;
        SetExitMenuFlag();
    } else if (i == TeamPacks_MemoryCount() && others()) {
        s_result = -1;
        SetExitMenuFlag();
    }
}

static void selectFunCupTeam1(void) { pick(0); }
static void selectFunCupTeam2(void) { pick(1); }
static void selectFunCupTeam3(void) { pick(2); }
static void selectFunCupTeam4(void) { pick(3); }

/* The team packs' own screen (include/team_packs.h TeamPacks_SetChooser). -1: the list instead --
 * no fun cup files, or more than the screen holds. */
static int32_t choose(void)
{
    const int32_t n = TeamPacks_MemoryCount();
    if (!n || n > kSlots || (n == kSlots && others()))
        return -1;
    uint8_t *menu = MenuJson_Load("swos2020/selectFunCupTeams");
    if (!menu)
        return -1;
    s_result = 0;
    _fireResetFlag = 1;         /* (the fire that chose the row is not the screen's) */
    ShowMenu(menu);
    _fireResetFlag = 1;
    return s_result;
}

/* ---- the lobby's CHOOSE YOUR TEAM (SWOS 2020's ChooseTeamsOnDraw there) ----
 * The game's lists (their entries do what CHOOSE TEAMS' own do), ONLINE CUSTOM TEAMS in EDITED
 * CUSTOM TEAMS' place, FUN CUP TEAMS beside it, and MY CUSTOM TEAM. */

enum { L_clubs, L_nationals, L_original, L_online, L_funCup, L_myTeam, L_exit, kLobbyEntries };

static int32_t s_myTeam;        /* MY CUSTOM TEAM was fired on */
static int32_t s_haveMine;      /* a slot holds one */

static void unitedLobbyTeamsMenu_OnDraw(void)
{
    extern char _aClubTeams[], _aNationalTeams[], _aOriginalCustom[], _aExit[], _aTeamPacks[];
    static char online[] = "ONLINE CUSTOM TEAMS", mine[] = "MY CUSTOM TEAM", packs[] = "TEAM PACKS",
                worlds[] = "OTHER WORLDS";
    MenuEntry *e[kLobbyEntries];
    for (int32_t i = 0; i < kLobbyEntries; i++)
        e[i] = CalcMenuEntryAddress((uint16_t)i);
    e[L_clubs]->fg = (uintptr_t)_aClubTeams;
    e[L_nationals]->fg = (uintptr_t)_aNationalTeams;
    e[L_original]->fg = (uintptr_t)_aOriginalCustom;
    e[L_exit]->fg = (uintptr_t)_aExit;
    e[L_online]->fg = (uintptr_t)online;
    e[L_myTeam]->fg = (uintptr_t)mine;

    /* the fifth button: the fun cup's, else the mods' packs, else other worlds' clubs */
    const int32_t mods = TeamPacks_Count() > 0;
#if SWOS_WORLDS
    const int32_t more = mods || WorldPacks_WorldCount() > 0;
#else
    const int32_t more = mods;
#endif
    e[L_funCup]->fg = (uintptr_t)(TeamPacks_MemoryCount() ? _aTeamPacks : mods ? packs : worlds);

    /* the two side by side, or the one in the middle */
    e[L_funCup]->isInvisible = !more;
    e[L_online]->x = (int16_t)(e[L_clubs]->x - (more ? 64 : 0));
    e[L_funCup]->x = (int16_t)(e[L_clubs]->x + 64);

    e[L_online]->isDisabled = !s_online;
    e[L_online]->bgColor = s_online ? kLightBlue : kGrey;
    e[L_myTeam]->isDisabled = !s_haveMine;
    e[L_myTeam]->bgColor = s_haveMine ? kLightBlue : kGrey;
    /* (without the online teams the way down and up goes by the fun cup's button) */
    const int32_t middle = s_online || !more ? L_online : L_funCup;
    e[L_original]->downEntry = (int8_t)middle;
    e[L_myTeam]->upEntry = (int8_t)middle;
    e[L_funCup]->leftEntry = (int8_t)(s_online ? L_online : -1);
    e[L_online]->rightEntry = (int8_t)(more ? L_funCup : -1);
}

static void unitedLobbyOnlineTeams(void)
{
    extern uint16_t _teamsType, _chooseTeamsResult, _viewSelectedTeams, _changeTeams, _abortSelectTeams,
                    _exitSelectTeams;
    if (!s_online)
        return;
    TeamPacks_SetChosen(kOnline);
    _teamsType = 4;                         /* TEAM_PACK_TEAMS (teams.c), as TeamPacksTeams */
    _chooseTeamsResult = 0;
    _viewSelectedTeams = 0;
    _changeTeams = 0;
    _abortSelectTeams = 0;
    _exitSelectTeams = 0;
    SetExitMenuFlag();
}

static void unitedLobbyMyTeam(void)
{
    extern uint16_t _teamsType;
    if (!s_haveMine)
        return;
    s_myTeam = 1;
    _teamsType = 0xFFFF;                    /* (no list of teams: the slots' screen) */
    SetExitMenuFlag();
}

/* An online custom team as the database's team with its changes (MY CUSTOM TEAM's kind): what it
 * was made from is found by its players, its number in the file saying nothing. */
static int32_t as_custom_team(const TeamFileEx *picked, TeamFileEx *out)
{
    static CustomTeam custom;
    static TeamFileEx team;
    team = *picked;
    team.team.countryNumber = 0xFF;         /* (nobody's: not to be taken for its own base) */
    return CustomTeam_FromTeam(&team, &custom) && CustomTeam_Resolve(&custom, out);
}

/* include/online_menus.h OnlineMenus_SetTeamChooser. */
static int32_t lobby_choose(TeamFileEx *out)
{
    extern void ChooseTeamsDialogOn(uint8_t *menu, uint8_t *title);
    extern void ShowErrorMenu(uint8_t *errorTextStr);
    extern uint16_t _selectedTeamCountryNumber;
    extern TeamFileEx *_selectedTeamPtr;
    static char title[] = "CHOOSE YOUR TEAM", notDatabase[] = "THIS TEAM IS NOT MADE FROM A DATABASE TEAM";

    for (;;) {
        static TeamFileEx slot;
        s_haveMine = 0;
        for (int32_t i = 0; i < CUSTOM_TEAM_SLOTS && !s_haveMine; i++)
            s_haveMine = CustomTeam_Load(i, &slot);
        uint8_t *menu = MenuJson_Load("united/lobbyTeams");
        if (!menu)
            return -1;
        s_myTeam = 0;
        _fireResetFlag = 1;                 /* (the fire that opened this is not the screen's) */
        ChooseTeamsDialogOn(menu, (uint8_t *)title);
        _fireResetFlag = 1;
        if (s_myTeam) {
            if (CustomTeam_Pick(out) == 1)
                return 1;
            continue;                       /* (left the slots: the teams again) */
        }
        if ((int16_t)_selectedTeamCountryNumber == -1 || !_selectedTeamPtr)
            return 0;
        if (_selectedTeamPtr->team.countryNumber != kOnline) {
            *out = *_selectedTeamPtr;
            return 1;
        }
        if (as_custom_team(_selectedTeamPtr, out))
            return 1;
        ShowErrorMenu((uint8_t *)notDatabase);
    }
}

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(selectFunCupTeamsMenu_OnInit), HANDLER(selectFunCupTeamsMenu_OnDraw), HANDLER(selectFunCupTeam1),
    HANDLER(selectFunCupTeam2), HANDLER(selectFunCupTeam3), HANDLER(selectFunCupTeam4),
    HANDLER(unitedLobbyTeamsMenu_OnDraw), HANDLER(unitedLobbyOnlineTeams), HANDLER(unitedLobbyMyTeam),
};
#undef HANDLER

static void teams_init(void)
{
    MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    TeamPacks_SetChooser(choose);
#if defined(SWOS_NETPLAY)
    OnlineMenus_SetTeamChooser(lobby_choose);
#else
    (void)lobby_choose;
#endif
}

const ModDef ModDef_onlineteams2020 = {
    .slug = SLUG,
    .init = teams_init,
    .menuDrawn = teams_menu,
};

#else
const ModDef ModDef_onlineteams2020 = { .slug = "onlineteams2020" };
#endif
