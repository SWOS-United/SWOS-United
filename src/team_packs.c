/*
 * team_packs.c -- teams a mod brings (include/team_packs.h). SDL builds.
 *
 * Every mod that is on is looked in for data_json/teampacks/<name>.json once, at the first question;
 * each file's number is read from its header. A number outside TEAMPACK_FIRST..TEAMPACK_LAST, or
 * one a pack earlier in the mods' order took, is refused and logged.
 */
#include "team_packs.h"

#ifdef SWOS_SDL_BUILD

#include "game_types.h"
#include "mjson.h"
#include "mods.h"
#include "team_db.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { kSlots = TEAMPACK_LAST - TEAMPACK_FIRST + 1 };
static char    s_file[kSlots][96];
static char    s_name[kSlots][32], s_desc[kSlots][64];
static int32_t s_teams[kSlots];
static int     s_scanned;
static int32_t s_chosen;

/* the memory packs (TeamPacks_SetMemory) and the tables made for each */
static struct {
    int32_t     number, count, hidden;
    char        name[32], desc[64];
    TeamFileEx *teams;
} s_mem[TEAMPACK_MEMORY_MAX];
static int32_t s_memN;
static int32_t (*s_chooser)(void);

static void scan(void)
{
    s_scanned = 1;
    for (int32_t m = 0; m < Mods_Count(); m++) {
        char dir[1200];
        snprintf(dir, sizeof dir, "%s/data_json/teampacks", Mods_Dir(m));
        DIR *d = opendir(dir);
        if (!d)
            continue;
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            const size_t l = strlen(e->d_name);
            if (l <= 5 || strcmp(e->d_name + l - 5, ".json") != 0 || l > 60)
                continue;
            char path[1300];
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            FILE *f = fopen(path, "rb");
            if (!f)
                continue;
            char head[4096];
            const int n = (int)fread(head, 1, sizeof head - 1, f);
            fclose(f);
            head[n > 0 ? n : 0] = '\0';
            /* (the header, before the teams: "type", "country") */
            char type[16] = "";
            double country = -1, count = 0;
            const char *teams = strstr(head, "\"teams\"");
            const int hlen = teams ? (int)(teams - head) : n;
            char probe[4096];
            snprintf(probe, sizeof probe, "%.*s\"end\": 0}", hlen, head);
            mjson_get_string(probe, (int)strlen(probe), "$.type", type, (int)sizeof type);
            mjson_get_number(probe, (int)strlen(probe), "$.country", &country);
            mjson_get_number(probe, (int)strlen(probe), "$.count", &count);
            const int c = (int)country;
            if (strcmp(type, "team") != 0 || c < TEAMPACK_FIRST || c > TEAMPACK_LAST) {
                fprintf(stderr, "[team-packs] %s (%s): not a team pack -- \"type\": \"team\" and a country "
                                "number %d..%d\n", e->d_name, Mods_Id(m), TEAMPACK_FIRST, TEAMPACK_LAST);
                continue;
            }
            char *slot = s_file[c - TEAMPACK_FIRST];
            if (slot[0]) {
                fprintf(stderr, "[team-packs] %s (%s): number %d is %s's already -- left out\n", e->d_name,
                        Mods_Id(m), c, slot);
                continue;
            }
            snprintf(slot, sizeof s_file[0], "data_json/teampacks/%s", e->d_name);
            {
                const int32_t k = c - TEAMPACK_FIRST;
                if (mjson_get_string(probe, (int)strlen(probe), "$.country_name", s_name[k], (int)sizeof s_name[k]) < 0)
                    snprintf(s_name[k], sizeof s_name[k], "TEAM PACK %d", c);
                mjson_get_string(probe, (int)strlen(probe), "$.description", s_desc[k], (int)sizeof s_desc[k]);
                for (char *q = s_name[k]; *q; q++)
                    if (*q >= 'a' && *q <= 'z') *q = (char)(*q - 32);
                for (char *q = s_desc[k]; *q; q++)
                    if (*q >= 'a' && *q <= 'z') *q = (char)(*q - 32);
                s_teams[k] = (int32_t)count;
            }
            fprintf(stderr, "[team-packs] %d: %s (%s)\n", c, e->d_name, Mods_Id(m));
        }
        closedir(d);
    }
}

extern void *_countriesTable[];
extern void *_competitionsTable[];
extern CompetitionLeague _customsLeague;

static int32_t memory_of(int32_t number)
{
    for (int32_t i = 0; i < s_memN; i++)
        if (s_mem[i].number == number)
            return i;
    return -1;
}

const TeamFileEx *TeamPacks_Memory(int32_t number, int32_t *count)
{
    const int32_t i = memory_of(number);
    if (i < 0)
        return NULL;
    if (count)
        *count = s_mem[i].count;
    return s_mem[i].teams;
}

int32_t TeamPacks_MemoryCount(void)
{
    int32_t n = 0;
    for (int32_t i = 0; i < s_memN; i++)
        n += !s_mem[i].hidden;
    return n;
}

void TeamPacks_SetChooser(int32_t (*choose)(void)) { s_chooser = choose; }
int32_t TeamPacks_Chooser(void) { return s_chooser ? s_chooser() : -1; }

const char *TeamPacks_File(int country)
{
    if (!s_scanned)
        scan();
    if (memory_of(country) >= 0)
        return "data_json/teampacks/(memory)";      /* (taken: no file of it to read) */
    if (country < TEAMPACK_FIRST || country > TEAMPACK_LAST)
        return NULL;
    return s_file[country - TEAMPACK_FIRST][0] ? s_file[country - TEAMPACK_FIRST] : NULL;
}

int32_t TeamPacks_Count(void)
{
    int32_t n = TeamPacks_MemoryCount();
    if (!s_scanned)
        scan();
    for (int32_t k = 0; k < kSlots; k++)
        n += s_file[k][0] != 0;
    return n;
}

int32_t TeamPacks_Info(int32_t i, int32_t *number, const char **name, const char **description, int32_t *teams)
{
    if (!s_scanned)
        scan();
    if (i < 0)
        return -1;
    for (int32_t m = 0; m < s_memN; m++) {
        if (s_mem[m].hidden || i--)
            continue;
        if (number) *number = s_mem[m].number;
        if (name) *name = s_mem[m].name;
        if (description) *description = s_mem[m].desc;
        if (teams) *teams = s_mem[m].count;
        return 0;
    }
    for (int32_t k = 0; k < kSlots; k++) {
        if (!s_file[k][0] || i--)
            continue;
        if (number) *number = TEAMPACK_FIRST + k;
        if (name) *name = s_name[k];
        if (description) *description = s_desc[k];
        if (teams) *teams = s_teams[k];
        return 0;
    }
    return -1;
}

void TeamPacks_SetChosen(int32_t number) { s_chosen = number; }
int32_t TeamPacks_Chosen(void) { return s_chosen; }


/* A memory pack's country name and league, in storage of its own number's (made once: a pack
 * replaced, or the tables restored, take the same). */
static void install_memory(int32_t i)
{
    static struct {
        uint8_t           name[34];
        CompetitionLeague league;
        QualifyingGroup   table;
    } own[kSlots];
    const int32_t number = s_mem[i].number, k = number - TEAMPACK_FIRST;
    if ((_countriesTable[number] && _countriesTable[number] != own[k].name) ||
        (_competitionsTable[number] && _competitionsTable[number] != &own[k].table))
        return;                                     /* the game's own there */
    const size_t len = strlen(s_mem[i].name);
    own[k].name[0] = (uint8_t)len;
    memcpy(own[k].name + 1, s_mem[i].name, len + 1);
    memcpy(&own[k].league, &_customsLeague, sizeof own[k].league);
    ((uint8_t *)&own[k].league)[2] = (uint8_t)number;                   /* its team file */
    ((uint8_t *)&own[k].league)[9] = 1;                                 /* divisions */
    ((uint8_t *)&own[k].league)[0xD] = (uint8_t)s_mem[i].count;         /* its teams */
    own[k].table.compCup[0] = (Competition *)&own[k].league;
    own[k].table.compCup[1] = (Competition *)(intptr_t)-2;
    own[k].table.compCup[2] = (Competition *)(intptr_t)-1;
    _countriesTable[number] = own[k].name;
    _competitionsTable[number] = &own[k].table;
}

void TeamPacks_Ensure(void)
{
    for (int32_t i = 0; i < s_memN; i++)
        if (!_countriesTable[s_mem[i].number] || !_competitionsTable[s_mem[i].number])
            install_memory(i);
}

void TeamPacks_SetMemory(const TeamPackMemory *packs, int32_t n)
{
    int32_t before[TEAMPACK_MEMORY_MAX];
    const int32_t numBefore = s_memN;
    if (!s_scanned)
        scan();
    for (int32_t i = 0; i < numBefore; i++) {
        before[i] = s_mem[i].number;
        free(s_mem[i].teams);
    }
    s_memN = 0;
    for (int32_t i = 0; i < n && s_memN < TEAMPACK_MEMORY_MAX; i++) {
        const int32_t number = packs[i].number;
        const int32_t count = packs[i].count < TEAMPACK_MEMORY_TEAMS ? packs[i].count : TEAMPACK_MEMORY_TEAMS;
        if (number < TEAMPACK_FIRST || number > TEAMPACK_LAST || count <= 0 || s_file[number - TEAMPACK_FIRST][0] ||
            memory_of(number) >= 0) {
            fprintf(stderr, "[team-packs] %d: %s left out (the number taken, or no teams)\n", (int)number,
                    packs[i].name);
            continue;
        }
        TeamFileEx *teams = (TeamFileEx *)malloc(sizeof *teams * (size_t)count);
        if (!teams)
            continue;
        memcpy(teams, packs[i].teams, sizeof *teams * (size_t)count);
        s_mem[s_memN].number = number;
        s_mem[s_memN].count = count;
        s_mem[s_memN].hidden = packs[i].hidden;
        s_mem[s_memN].teams = teams;
        snprintf(s_mem[s_memN].name, sizeof s_mem[0].name, "%s", packs[i].name);
        snprintf(s_mem[s_memN].desc, sizeof s_mem[0].desc, "%s", packs[i].description);
        s_memN++;
        install_memory(s_memN - 1);
        TeamDb_ForgetCountry(number);
    }
    /* a number given up: gone from the game */
    for (int32_t i = 0; i < numBefore; i++)
        if (memory_of(before[i]) < 0) {
            _countriesTable[before[i]] = NULL;
            _competitionsTable[before[i]] = NULL;
            TeamDb_ForgetCountry(before[i]);
        }
}

void TeamPacks_Install(void)
{
    if (!s_scanned)
        scan();
    for (int32_t k = 0; k < kSlots; k++) {
        const int32_t number = TEAMPACK_FIRST + k;
        if (!s_file[k][0])
            continue;
        if (_countriesTable[number] || _competitionsTable[number]) {
            fprintf(stderr, "[team-packs] %d: the game has that number already -- not offered\n", (int)number);
            continue;
        }
        /* its name, length-prefixed as the table's are */
        const size_t len = strlen(s_name[k]);
        uint8_t *name = (uint8_t *)calloc(len + 2, 1);
        /* the customs league, its team file the pack's, one division of its teams */
        CompetitionLeague *league = (CompetitionLeague *)malloc(sizeof *league);
        QualifyingGroup *table = (QualifyingGroup *)calloc(1, sizeof *table);
        if (!name || !league || !table) {
            free(name);
            free(league);
            free(table);
            continue;
        }
        name[0] = (uint8_t)len;
        memcpy(name + 1, s_name[k], len);
        memcpy(league, &_customsLeague, sizeof *league);
        ((uint8_t *)league)[2] = (uint8_t)number;                                       /* its team file */
        ((uint8_t *)league)[9] = 1;                                                     /* divisions */
        ((uint8_t *)league)[0xD] = (uint8_t)(s_teams[k] > 0 && s_teams[k] < 48 ? s_teams[k] : 48);  /* its teams */
        table->compCup[0] = (Competition *)league;
        table->compCup[1] = (Competition *)(intptr_t)-2;
        table->compCup[2] = (Competition *)(intptr_t)-1;
        _countriesTable[number] = name;
        _competitionsTable[number] = table;
    }
}

#endif /* SWOS_SDL_BUILD */
