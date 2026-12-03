/*
 * team_packs.h -- teams a mod brings (docs/TEAM_IDS.md "Team packs", docs/MODS.md §19). SDL builds.
 *
 * A team pack is a mod's data_json/teampacks/<name>.json, in the database's own team format (the
 * header of bin/data_json/teams/<COUNTRY>.json: "type": "team", "country": <its number>, ...), each
 * team with its uuid and checksum (scripts/make_team_pack.py fills them in). Its number is its own,
 * in TEAMPACK_FIRST..TEAMPACK_LAST, outside every country file's -- but NOT outside every world
 * file's: a world's second files sit at 186-197 (World 2026-27, the 96/97 Mod's Italy 197), and a
 * world's file wins its number (dj_slurp_country_teams), so a pack there vanishes while that world
 * plays. Use 150..185 or 198..249. The team database (src/team_db.c), match loading (LoadTeamFile)
 * and the online team rule (CustomTeam_Allowed) take its teams as they take the database's. A mod of packs is "changes": "data": both players of an
 * online match need it alike (Mods_OnlineSignature), and the server knows its teams from the list
 * the script writes beside it.
 */
#ifndef TEAM_PACKS_H
#define TEAM_PACKS_H

#include <stdint.h>

#define TEAMPACK_FIRST 150      /* (210 until 2026-11-09: 40 numbers; SWOS 2020's 30 team collections) */
#define TEAMPACK_LAST  249

#ifdef SWOS_SDL_BUILD
/* The pack file (a path through the mods' overlay, "data_json/teampacks/<name>.json") of that
 * country number, or NULL. */
const char *TeamPacks_File(int country);

/* The packs found (in number order), for the screens that offer them: CHOOSE TEAMS' TEAM PACKS
 * row (src/menus.c) and the mods (ModApi_PackCount / ModApi_PackInfo). Name: the file's
 * "country_name"; description: its optional "description". */
int32_t     TeamPacks_Count(void);
int32_t     TeamPacks_Info(int32_t i, int32_t *number, const char **name, const char **description,
                           int32_t *teams);

/* Once at start-up (src/main.c, after the mods): each pack a country name and a league of its
 * own at its number (_countriesTable, _competitionsTable: a copy of the customs league, the
 * pack's number its team file), so the game's team lists show it as they show ORIGINAL CUSTOM
 * TEAMS -- straight to its teams. */
void        TeamPacks_Install(void);

/* ---- packs held in memory ----
 * A pack from a source other than a mod's file (SWOS United's downloaded teams, src/united_onlineteams.c): its
 * records as the game holds them (host order), its ids the formula's (src/team_db.c). They are
 * listed ahead of the mods' packs. The matchmaking server's list cannot name their teams: online
 * each game checks them against its own copy (netplay_lobby.c). */
struct TeamFileEx;
typedef struct {
    int32_t                  number;        /* TEAMPACK_FIRST..TEAMPACK_LAST */
    const char              *name, *description;
    const struct TeamFileEx *teams;
    int32_t                  count;
    int32_t                  hidden;        /* in no list or count: reached by its number alone */
} TeamPackMemory;
enum { TEAMPACK_MEMORY_MAX = 11, TEAMPACK_MEMORY_TEAMS = 48 };

/* All of them, replacing those held (copied; installed at once; the team database forgets their
 * numbers). A number a mod's pack or the game has is left out. */
void    TeamPacks_SetMemory(const TeamPackMemory *packs, int32_t n);
/* The records of the memory pack of that number (their count into *count), or NULL. */
const struct TeamFileEx *TeamPacks_Memory(int32_t number, int32_t *count);
int32_t TeamPacks_MemoryCount(void);            /* the listed ones */
/* The memory packs' country names and leagues put back where they are missing (a world switch
 * restores the compiled tables). */
void    TeamPacks_Ensure(void);
/* A screen of a mod's own in place of the list: the pack picked (its number), 0 left, -1 show the
 * list after all. */
void    TeamPacks_SetChooser(int32_t (*choose)(void));
int32_t TeamPacks_Chooser(void);                /* the screen's answer; -1 there is none */

/* The pack CHOOSE TEAMS goes to (its TEAM PACKS row, ModApi_ChoosePackTeam), 0 none. */
void        TeamPacks_SetChosen(int32_t number);
int32_t     TeamPacks_Chosen(void);
#endif

#endif /* TEAM_PACKS_H */
