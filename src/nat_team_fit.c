/*
 * nat_team_fit.c -- the compiled national-team records fitted to the team database played
 * (include/national_teams.h).
 *
 * The compiled records (_nationalTeams) name each team by its national file (80 EUROPE .. 85
 * OCEANIA) and its ordinal there, as 96/97 orders them. An older team database orders them
 * differently: V0.9 has NETHERLANDS (not HOLLAND) after MOLDOVA and no URUGUAY, so eleven records
 * named the team one place on (HOLLAND's played as HUNGARY, ITALY's as LATVIA, VENEZUELA's past
 * the file's end); V1.0 to 95/96 ECE have no TRINIDAD-TOBAGO. Each record's team is therefore
 * found by its 96/97 name (src/nat_team_names.c, scripts/worldgen/nat_team_names.py) in its
 * national file, HOLLAND also as NETHERLANDS; a record whose team the database lacks is dropped,
 * the rest keep their order and their groups (the job offers' first ones, those with a
 * nationality, the rest). 96/97's own data, and any database that orders them as 96/97, finds
 * every team where the record says: nothing changes.
 *
 * Only the compiled table in 96/97's world: a world or a mod with its own table
 * (national_teams.json, src/save_format_json.c DataJson_LoadNationalTeams) names its own data.
 * The switch (src/world_switch.c) puts the compiled table back before the next fit.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_types.h"
#include "national_teams.h"
#include "save_format_json.h"
#include "world.h"

#ifdef SWOS_SDL_BUILD
extern const uint16_t kNatTeamNamesCount;
extern const char *const kNatTeamNames[];
extern uint8_t  _nationalTeams[];
extern uint16_t _numNationalTeams, _nat_teams_rand_limit1, _natTeamsRandLimit2;

enum { kFirstFile = 80, kFiles = 6, kMaxTeams = 64 };

/* A team's name without the padding behind it. */
static void name_of(const TeamFile *t, char out[18])
{
    memcpy(out, t->teamName, 17);
    out[17] = '\0';
    for (int32_t i = 16; i >= 0 && (out[i] == ' ' || out[i] == '\0'); i--)
        out[i] = '\0';
}

/* The other name a nation goes by in another release. */
static const char *alias_of(const char *name)
{
    static const char *const kAlias[][2] = { { "HOLLAND", "NETHERLANDS" } };
    for (uint32_t i = 0; i < sizeof kAlias / sizeof kAlias[0]; i++)
        if (strcmp(name, kAlias[i][0]) == 0)
            return kAlias[i][1];
    return NULL;
}

void NationalTeams_FitData(void)
{
    if (World_Current() != WORLD_9697 || _natTeamsRandLimit2 != kNatTeamNamesCount)
        return;                         /* (a world's table, or not the compiled one) */
    const size_t perFile = 2 + (size_t)kMaxTeams * sizeof(TeamFileEx);
    uint8_t *buf = (uint8_t *)malloc(perFile * kFiles);
    if (!buf)
        return;
    int32_t count[kFiles];
    for (int32_t f = 0; f < kFiles; f++)
        count[f] = DataJson_LoadTeamFileForCountry(kFirstFile + f, buf + perFile * (size_t)f, kMaxTeams);

    const uint16_t total = _natTeamsRandLimit2;
    const uint16_t ends[3] = { _nat_teams_rand_limit1, _numNationalTeams, total };
    uint16_t groups[3] = { ends[0], ends[1], ends[2] };
    int32_t moved = 0, dropped = 0, at = 0;
    char gone[160] = "";
    for (int32_t k = 0; k < total; k++) {
        uint8_t r[6];
        memcpy(r, _nationalTeams + 6 * k, 6);
        const int32_t f = r[0] - kFirstFile;
        int32_t found = -1;
        if (f >= 0 && f < kFiles && count[f] > 0) {
            const TeamFileEx *teams = (const TeamFileEx *)(buf + perFile * (size_t)f + 2);
            const char *alias = alias_of(kNatTeamNames[k]);
            char name[18];
            if (r[1] < count[f]) {          /* (where the record says, first: 96/97's place) */
                name_of(&teams[r[1]].team, name);
                if (strcmp(name, kNatTeamNames[k]) == 0)
                    found = r[1];
            }
            for (int32_t t = 0; found < 0 && t < count[f]; t++) {
                name_of(&teams[t].team, name);
                if (strcmp(name, kNatTeamNames[k]) == 0 || (alias && strcmp(name, alias) == 0))
                    found = t;
            }
        } else {
            found = r[1];                   /* (no national file read: left as it is) */
        }
        if (found < 0) {
            dropped++;
            if (strlen(gone) + strlen(kNatTeamNames[k]) + 3 < sizeof gone)
                snprintf(gone + strlen(gone), sizeof gone - strlen(gone), "%s%s", gone[0] ? ", " : "",
                         kNatTeamNames[k]);
            for (int32_t g = 0; g < 3; g++)     /* (each group it was in is one shorter) */
                if (k < ends[g])
                    groups[g]--;
            continue;
        }
        if (found != r[1])
            moved++;
        r[1] = (uint8_t)found;
        memcpy(_nationalTeams + 6 * at, r, 6);
        at++;
    }
    free(buf);
    if (!moved && !dropped)
        return;
    memset(_nationalTeams + 6 * at, 0, 6 * (size_t)(total - at));
    _nat_teams_rand_limit1 = groups[0];
    _numNationalTeams = groups[1];
    _natTeamsRandLimit2 = (uint16_t)at;
    fprintf(stderr, "[nat-teams] fitted to the team database: %d found elsewhere, %d not in it%s%s%s\n",
            (int)moved, (int)dropped, dropped ? " (" : "", gone, dropped ? ")" : "");
}
#endif
