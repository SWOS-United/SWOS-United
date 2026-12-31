/*
 * car_rebuild.c -- a career from an ORIGINAL SWOS save (.CAR), rebuilt: the Amiga's 96/97, or
 * the PC game's -- SWOS 96/97 on DOS, and SWOS 2020, which saves careers as the PC game does.
 *
 * OpenSWOS reads only its own JSON careers; an original save is a raw dump of the game's
 * careerFileBuffer (the Amiga's 98,476 bytes of header, the PC's 95,151; then numSelectedTeams
 * and 684 bytes a team), full of that machine's addresses. Rather than translate the whole dump, this starts a NEW
 * career for the saved team through the game's own InitCareer -- at the saved season and
 * year, so the season's competitions are that year's -- and puts back what makes the career
 * the player's:
 *
 *   - the squad as saved: all 32 slots, reserves too (the 1,292-byte careerTeam record;
 *     a PlayerFile is all bytes, so it copies as it is) and WHICH of them are the squad, in
 *     order (currentMatchPlayers), its wages worked out again
 *   - the exact bank balance (newBalance) and last season's (old_balance)
 *   - the manager: name, surname, Mr/Ms, coach or player-coach
 *   - the management record: games, wins, draws, losses, goals, reputation, trophy-bonus
 *     counts, the World Cup / continental cup / invitation wins, the board's confidence
 *   - the history: every finished season's row (club, trophies, results, scorers)
 *   - the divisions: every club in the one it has been promoted or relegated to
 *   - the player's own tactics, USER A-F
 *
 * Lost: the season in progress restarts (tables, fixtures, cup runs), the transfer market,
 * job offers and other clubs' squads start fresh.
 *
 * LOAD OLD COMPETITION takes such a save as any other (CarRebuild_Load, from file_io.c's
 * LoadCareerFile): the file itself is never written -- the career gets a new name, so SAVE
 * does not replace it.
 *
 * Offsets: the labels of careerFileBuffer, counted from careerFileBuffer -- data/SWOS2.s's for
 * the Amiga, the PC game's swos.asm for the PC (the same fields; most 2 bytes further on, the
 * manager's name 3, the year elsewhere: CarLayout below). Byte order: the Amiga's file is
 * big-endian, the PC's little-endian for its numbers -- but a team's number is a (country,
 * ordinal) byte pair on both, read as such. A file is told by its shape (header + 2 + 684 a
 * team, the count where its header ends), so the right layout needs no option.
 *
 * SWOS 2020 careers are of its own team database (a .DB beside the .CAR, a 7-Zip of its DATA
 * folder -- not needed): the save's other clubs, by name and players, are compared with every
 * season the game has (include/career_seasons.h) and the career is played in the one they are
 * from (find_season). The saved team is looked up by NAME in its country, so it is the same
 * club in this game's database (its number there may differ); the squad as saved comes with it
 * whatever the database.
 */
#include "career_scorers.h"
#include "game_types.h"
#include "teams.h"          /* Name_*: names without spaces at either end */
#include "endian_helpers.h"
#include "team_db.h"           /* this_games_team */
#include "world.h"
#include "career_params.h"
#include "career_seasons.h"
#include "menu_dialog.h"
#include "save_filename.h"
#include "swos_io.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OC_SI_SIZE              106u    /* SeasonInformations, on both */
#define OC_SI_COUNT             20u
#define OC_CAREER_TEAM_SIZE     1292u   /* TeamFileEx + 16 more players */

extern int32_t  _careerStartSeason, _careerStartYear;     /* career_init.c */
extern const uint8_t *_careerStartLeagues;
extern uint16_t _careerStartAtClub;
extern uint16_t _teamsCountryNumbers[256];
extern const void *Pristine_Of(const void *p);              /* world_switch.c */
extern uint8_t  _selectedFilename[];
extern TeamTactics _teamTacticsUSERA, _teamTacticsUSERB, _teamTacticsUSERC,
                   _teamTacticsUSERD, _teamTacticsUSERE, _teamTacticsUSERF;
extern void     InitCareer(uint16_t teamNo);
extern void     Career_UpdatePlayerWeeklyWageCache(uint16_t playerIndex);
extern void     TrainingMatch_SaveTeamSelectionState(void);
extern void     TrainingMatch_SaveLastMatchState(void);
extern uint8_t  _careerTeam[];
extern uint8_t  _currentMatchPlayers[];
extern uint8_t  _managerNameBuffer[], _managerSurnameBuffer[];
extern uint16_t _coachOrPlayer, _mrOrMs, _careerNumPlayers;
extern uint16_t _gamesPlayed, _numWins, _numDrawn, _numLost, _goalsScored, _goalsTaken;
extern uint16_t _careerReputationPoints, _careerSeasonsCompleted;
extern uint16_t _winCupBonusCount, _minorTrophyBonusCount, _majorTrophyBonusCount;
extern uint16_t _wonWorldCup, _wonContinentalCup, _wonInvitationTournament;
extern uint16_t _boardConfidenceScore, _boardConfidenceHistory[4];
extern int32_t  _newBalance, _old_balance, _startingBalance, _startingBalanceCopy;
extern int32_t  _competitionBonuses;
extern uint8_t  _seasonInformationsArray[];
extern uint16_t _careerUnavailablePlayerLookupTable[40];
extern uint8_t  _careerUnavailablePlayerNames[340];

/* The management record: each a u16 (RECORDS entries, in CarLayout.record's order). */
static const struct { uint16_t *dst; const char *name; } s_record[] = {
    { &_gamesPlayed,             "games" },
    { &_numWins,                 "wins" },
    { &_numDrawn,                "drawn" },
    { &_numLost,                 "lost" },
    { &_goalsScored,             "goals for" },
    { &_goalsTaken,              "goals against" },
    { &_careerReputationPoints,  "reputation" },
    { &_careerSeasonsCompleted,  "seasons completed" },
    { &_winCupBonusCount,        "cup bonuses" },
    { &_minorTrophyBonusCount,   "minor trophies" },
    { &_majorTrophyBonusCount,   "major trophies" },
    { &_wonWorldCup,             "won World Cup" },
    { &_wonContinentalCup,       "won continental cup" },
    { &_wonInvitationTournament, "won invitation" },
    { &_boardConfidenceScore,    "board confidence" },
};
#define RECORDS ((int32_t)(sizeof s_record / sizeof s_record[0]))

/* A game's name strings: where each is in that game's memory -> its text. A save's history
 * rows point at them, so the rows' four competition names are found by the one alignment
 * that puts every such pointer exactly on a name. */
typedef struct { int32_t at; const char *name; } OrigName;
/* The Amiga's: byte offset from aPremierLeague (generated from data/SWOS2.s). */
static const OrigName s_amigaNames[] = {
#include "car_rebuild_names.inc"
};
/* The PC game's: address in its data segment (generated from its swos.asm). */
static const OrigName s_pcNames[] = {
#include "car_rebuild_names_dos.inc"
};

/* Where a version keeps each field (careerFileBuffer offsets). */
typedef struct {
    const char     *what;
    int32_t         littleEndian;           /* its numbers (a team's number never) */
    uint32_t        header;                 /* to numSelectedTeams */
    uint32_t        currentSeason, atClub, newBalance, oldBalance, boardConfHist, selTeamNumber,
                    coachOrPlayer, mrOrMs, managerName, managerSurname, unavailLookup,
                    unavailNames, currentMatchPlayers, careerTeam, careerNumPlayers,
                    seasonInfos, leagues, seasonPlaying, gameType, userTactics;
    uint32_t        record[15];             /* s_record's, in its order */
    const OrigName *names;
    int32_t         numNames;
    uint32_t        namesBase;              /* where SWOS 2020 has them, always (0: not known) */
} CarLayout;

static const CarLayout s_layouts[] = {
    {   "an original Amiga career", 0, 98476u,
        /* data/SWOS2.s */
        54722u, 54724u, 54746u, 54750u, 54980u, 55112u, 55114u, 55126u, 55132u, 55141u, 55738u,
        55818u, 56158u, 56190u, 57482u, 57488u, 59610u, 96209u, 96214u, 96220u,
        { 55022u, 55024u, 55026u, 55028u, 55030u, 55032u, 55162u, 55410u, 55156u, 55158u,
          55160u, 55004u, 55006u, 55008u, 54988u },
        s_amigaNames, (int32_t)(sizeof s_amigaNames / sizeof s_amigaNames[0]), 0u },
    {   "a PC (DOS / SWOS 2020) career", 1, 95151u,
        /* the PC game's swos.asm: most fields 2 bytes on from the Amiga's (its manager's name
         * 3: managerSexBuffer is a byte longer), the year (seasonPlaying) elsewhere -- the
         * market before it is laid out differently */
        54724u, 54726u, 54748u, 54752u, 54982u, 55114u, 55116u, 55128u, 55135u, 55144u, 55740u,
        55820u, 56160u, 56192u, 57484u, 57490u, 59612u, 92861u, 92866u, 92872u,
        { 55024u, 55026u, 55028u, 55030u, 55032u, 55034u, 55164u, 55412u, 55158u, 55160u,
          55162u, 55006u, 55008u, 55010u, 54990u },
        s_pcNames, (int32_t)(sizeof s_pcNames / sizeof s_pcNames[0]), 0x5672u - 0xC6D6Au },
};

static const CarLayout *s_lay;      /* the file's */

static uint16_t rd16(const uint8_t *b, uint32_t o)
{
    return s_lay->littleEndian ? LE_READ_U16(b + o) : BE_READ_U16(b + o);
}
static int32_t  rd32(const uint8_t *b, uint32_t o)
{
    return (int32_t)(s_lay->littleEndian ? LE_READ_U32(b + o) : BE_READ_U32(b + o));
}
/* a team's number: (country, ordinal) bytes on both */
static uint16_t rd_team(const uint8_t *b, uint32_t o) { return BE_READ_U16(b + o); }

static const char *orig_name_at(int32_t at)
{
    int32_t lo = 0, hi = s_lay->numNames - 1;
    while (lo <= hi) {
        int32_t mid = (lo + hi) / 2;
        if (s_lay->names[mid].at == at) {       /* (a competition's: all capitals, no colon) */
            const char *t = s_lay->names[mid].name;
            for (const char *c = t; *c; c++)
                if ((*c >= 'a' && *c <= 'z') || *c == ':') return NULL;
            return t;
        }
        if (s_lay->names[mid].at < at) lo = mid + 1; else hi = mid - 1;
    }
    return NULL;
}

/* The game's own string when the history screen tells it by ADDRESS (statistics.c:
 * FRIENDLY, and the tours), else the name's text. */
static uint8_t *game_name(const char *text)
{
    extern uint8_t _aFriendly[], _aEuropeanTour[], _aAfricanTour[], _aSouthAmericanT[],
                   _aNorthAmericanT[], _aAsianTour[], _aOceaniaTour[];
    uint8_t *const own[] = { _aFriendly, _aEuropeanTour, _aAfricanTour, _aSouthAmericanT,
                             _aNorthAmericanT, _aAsianTour, _aOceaniaTour };
    for (uint32_t i = 0; i < sizeof own / sizeof own[0]; i++)
        if (strcmp(text, (const char *)own[i]) == 0)
            return own[i];
    return (uint8_t *)text;
}

/* The base address (in the writer's machine) that puts the most of `ptr[0..n)` on a
 * name; 0 when none puts them all. */
static uint32_t orig_names_base(const uint32_t *ptr, int32_t n)
{
    uint32_t best = 0;
    int32_t bestHits = 0;
    if (n == 0) return 0;
    for (int32_t k = s_lay->namesBase ? -1 : 0; k < s_lay->numNames; k++) {
        uint32_t base = k < 0 ? s_lay->namesBase : ptr[0] - (uint32_t)s_lay->names[k].at;
        int32_t hits = 0;
        for (int32_t j = 0; j < n; j++)
            if (orig_name_at((int32_t)(ptr[j] - base))) hits++;
        if (hits > bestHits) { bestHits = hits; best = base; }
        if (hits == n) break;
    }
    return bestHits == n ? best : 0;
}

/* The saved team in THIS game's database: the same number if it is the same club, else the
 * club of that name in its country (a SWOS 2020 career is of its own database). */
static uint16_t this_games_team(uint16_t teamNo, const TeamFileEx *saved)
{
    char want[18];
    memcpy(want, saved->team.teamName, 17);
    want[17] = 0;
    const int32_t country = teamNo >> 8;
    const TeamDbEntry *e = TeamDb_Team(country, teamNo & 0xFF);
    if (e && Name_Is(e->team.team.teamName, sizeof e->team.team.teamName, want))
        return teamNo;
    for (int32_t i = 0; (e = TeamDb_Entry(country, i)) != NULL; i++)
        if (Name_Is(e->team.team.teamName, sizeof e->team.team.teamName, want)) {
            const uint16_t found = PACK_BE_U16(e->team.team.countryNumber, e->team.team.teamOrdinal);
            printf("[rebuild]   %s is %04x in this database (%04x in the save's)\n", want,
                   (unsigned)found, (unsigned)teamNo);
            return found;
        }
    e = TeamDb_Team(country, teamNo & 0xFF);
    printf("[rebuild]   %s is not in this database's country %d by name: its number, %04x, is %.17s here\n",
           want, (int)country, (unsigned)teamNo, e ? (const char *)e->team.team.teamName : "no team");
    return teamNo;
}

/* The season a save is in. SWOS 2020 plays on past the twentieth by counting from 0 again: a save in
 * season 0 whose history already has later seasons is in the last of those. *again: it is one. */
static uint16_t saved_season(const uint8_t *b, int32_t *again)
{
    uint16_t season = rd16(b, s_lay->currentSeason);
    *again = 0;
    for (uint16_t i = 1; season == 0 && i < OC_SI_COUNT; i++)
        if (b[s_lay->seasonInfos + (uint32_t)(OC_SI_COUNT - i) * OC_SI_SIZE + 2u] > ' ') {
            season = (uint16_t)(OC_SI_COUNT - i);
            *again = 1;
        }
    return season;
}

/* One finished season's history row, field by field (on 64-bit the struct holds 8-byte
 * pointers, so it is not the file's 106 bytes). */
static void read_season_row(SeasonInformations *si, const uint8_t *r)
{
    memset(si, 0, sizeof *si);
    si->clubNo = BE_READ_U16(r + 0x00);     /* (a team's number: bytes) */
    memcpy(si->clubName, r + 0x02, sizeof si->clubName);
    si->trophyFlags = (uint16_t)rd16(r, 0x14);
    /* 0x16-0x25: four pointers into the original machine's memory -- left NULL */
    si->bestScorerNumGoals = (uint16_t)rd16(r, 0x26);
    memcpy(si->bestScorerName, r + 0x28, sizeof si->bestScorerName);
    memcpy(si->secondScorerName, r + 0x3F, sizeof si->secondScorerName);
    si->comp1Result = (int8_t)r[0x56];
    si->comp2Result = (int8_t)r[0x57];
    si->comp3Result = (int8_t)r[0x58];
    si->comp4Result = (int8_t)r[0x59];
    si->totalGoalsScored = (uint16_t)rd16(r, 0x5A);
    si->totalGoalsTaken  = (uint16_t)rd16(r, 0x5C);
    si->totalGames    = r[0x5E];
    si->totalWins     = r[0x5F];
    si->totalDrawn    = r[0x60];
    si->totalLost     = r[0x61];
    si->friendlyWins  = r[0x62];
    si->friendlyDraws = r[0x63];
    si->friendlyLost  = r[0x64];
    si->tourWins      = r[0x65];
    si->tourDraws     = r[0x66];
    si->tourLost      = r[0x67];
    si->tournamentStatus = r[0x68];
    si->managerStatus    = (int8_t)r[0x69];
}

/* ---- which season a save is of ------------------------------------------------------------ */

enum { SAVED_TEAM = 684, FILE_TEAMS_MAX = 256, LEAGUE_STATES = 2000 };

static const TeamFileEx *saved_team(const uint8_t *b, uint32_t i)
{
    return (const TeamFileEx *)(b + s_lay->header + 2u + i * SAVED_TEAM);
}

/* How much of the save's clubs of `country` (the manager's own left out: its squad is the
 * career's) is in the `n` teams of `t`: 4 for a club there by name, 4 more when it has the
 * same number, and 1 a player at the same place in its squad. */
static int32_t score_teams(const uint8_t *b, uint32_t teams, int32_t country, const TeamFileEx *t, int32_t n)
{
    const uint16_t own = rd_team(b, s_lay->selTeamNumber);
    int32_t score = 0;
    for (uint32_t i = 0; i < teams; i++) {
        const TeamFileEx *a = saved_team(b, i);
        char want[18], player[24];
        if (a->team.countryNumber != country || PACK_BE_U16(a->team.countryNumber, a->team.teamOrdinal) == own)
            continue;
        memcpy(want, a->team.teamName, 17);
        want[17] = 0;
        const TeamFileEx *same = NULL;
        for (int32_t k = 0; k < n; k++)
            if (Name_Is(t[k].team.teamName, sizeof t[k].team.teamName, want)) {
                same = &t[k];
                if (t[k].team.teamOrdinal == a->team.teamOrdinal)
                    break;
            }
        if (!same)
            continue;
        score += same->team.teamOrdinal == a->team.teamOrdinal ? 8 : 4;
        for (int32_t p = 0; p < 16; p++) {
            memset(player, 0, sizeof player);
            memcpy(player, a->players[p].playerName, sizeof a->players[p].playerName);
            if (player[0] && Name_Is(same->players[p].playerName, sizeof same->players[p].playerName, player))
                score++;
        }
    }
    return score;
}

/* The season (an index: include/career_seasons.h) whose teams the save's are, by the two
 * countries most of them are of; of two alike the one nearer the year the career began. A
 * database of the player's own making is none of them (under half of the clubs): the nearest by
 * the year alone. *matched: the part of the save's teams that are that season's, in percent. */
static int32_t find_season(const uint8_t *b, uint32_t teams, int32_t *matched)
{
    const uint16_t own = rd_team(b, s_lay->selTeamNumber);
    int32_t again;
    const int32_t began = ((int32_t)b[s_lay->seasonPlaying] - (int32_t)saved_season(b, &again) + 200) % 100;
    int32_t count[256] = { 0 }, country[2] = { -1, -1 }, most = 0;
    for (uint32_t i = 0; i < teams; i++) {
        const TeamFileEx *a = saved_team(b, i);
        if (PACK_BE_U16(a->team.countryNumber, a->team.teamOrdinal) != own)
            count[a->team.countryNumber]++;
    }
    for (int32_t k = 0; k < 2; k++) {
        for (int32_t c = 0; c < 256; c++)
            if (count[c] && (country[k] < 0 || count[c] > count[country[k]]))
                country[k] = c;
        if (country[k] >= 0) {
            most += count[country[k]] * 24;
            count[country[k]] = 0;
        }
    }
    TeamFileEx *t = (TeamFileEx *)malloc((size_t)FILE_TEAMS_MAX * sizeof *t);
    int32_t best = 0, bestScore = -1, bestYears = 999, near = 0, nearScore = -1, nearYears = 999;
    for (int32_t i = 0; t && i < CareerSeasons_Count(); i++) {
        extern int DataJson_LoadSeasonTeams(const char *dir, int countryNum, struct TeamFileEx *out, int maxTeams);
        int32_t score = 0;
        for (int32_t k = 0; k < 2 && country[k] >= 0; k++) {
            const int32_t n = DataJson_LoadSeasonTeams(CareerSeasons_Dir(i), country[k], t, FILE_TEAMS_MAX);
            if (n > 0)
                score += score_teams(b, teams, country[k], t, n);
        }
        int32_t years = atoi(CareerSeasons_Sort(i));        /* ("2020-21": 2020) */
        years = years > 0 ? (years % 100 - began + 100) % 100 : 50;
        if (years > 50)
            years = 100 - years;
        printf("[rebuild]   season %-12s %5d of %d, %d year(s) off\n", CareerSeasons_Label(i), (int)score,
               (int)most, (int)years);
        if (score > bestScore || (score == bestScore && years < bestYears)) {
            best = i;
            bestScore = score;
            bestYears = years;
        }
        if (years < nearYears || (years == nearYears && score > nearScore)) {
            near = i;
            nearScore = score;
            nearYears = years;
        }
    }
    if (bestScore * 2 < most) {
        best = near;
        bestScore = nearScore;
    }
    free(t);
    *matched = most > 0 && bestScore > 0 ? bestScore * 100 / most : 0;
    printf("[rebuild] the season: %s (%d%% of the save's clubs), begun in %02d\n", CareerSeasons_Title(best),
           (int)*matched, (int)began);
    return best;
}

/* The save's divisions (an offset a club from the one its season's file has it in, by the
 * original's global numbers) as this game numbers them, into out[GLOBAL_TEAM_NUMBERS]. Only a
 * country whose divisions come out the size they are in the season played: another database's
 * moves would make a division of 23. */
static void saved_divisions(const uint8_t *b, uint8_t *out)
{
    extern int DataJson_LoadSeasonTeams(const char *dir, int countryNum, struct TeamFileEx *out, int maxTeams);
    const uint16_t *orig = (const uint16_t *)Pristine_Of(_teamsCountryNumbers);
    TeamFileEx *t = (TeamFileEx *)malloc((size_t)FILE_TEAMS_MAX * sizeof *t);
    memset(out, 0, GLOBAL_TEAM_NUMBERS);
    int32_t kept = 0, dropped = 0;
    for (int32_t c = 0; t && c < 255; c++) {
        const int32_t base = orig[c], end = orig[c + 1] < LEAGUE_STATES ? orig[c + 1] : LEAGUE_STATES;
        int32_t moved = 0, size[16] = { 0 };
        for (int32_t g = base; g < end; g++)
            moved += b[s_lay->leagues + (uint32_t)g] != 0;
        if (!moved)
            continue;
        const int32_t n = DataJson_LoadSeasonTeams(CareerSeasons_Dir(CareerSeasons_Running()), c, t, FILE_TEAMS_MAX);
        int32_t ok = n > 0;
        for (int32_t i = 0; i < n && ok; i++) {
            const int32_t g = base + t[i].team.teamOrdinal;
            const int32_t from = t[i].team.league, to = from + (g < end ? (int8_t)b[s_lay->leagues + (uint32_t)g] : 0);
            if (from > 15 || to < 0 || to > 15) {
                ok = 0;
                break;
            }
            size[from]++;
            size[to]--;
        }
        for (int32_t i = 0; i < 16; i++)
            ok = ok && size[i] == 0;
        if (!ok) {
            dropped++;
            printf("[rebuild]   divisions of country %d: %d clubs moved, not this season's: as they start\n", (int)c,
                   (int)moved);
            continue;
        }
        kept++;
        for (int32_t g = base; g < end; g++)
            if (_teamsCountryNumbers[c] + (g - base) < GLOBAL_TEAM_NUMBERS)
                out[_teamsCountryNumbers[c] + (g - base)] = b[s_lay->leagues + (uint32_t)g];
    }
    free(t);
    printf("[rebuild]   divisions: %d countries as saved, %d not\n", (int)kept, (int)dropped);
}

/* Is it an original career? Its layout (s_lay) and its count of teams. */
static int32_t is_original(const uint8_t *b, uint32_t size, uint32_t *teams)
{
    s_lay = NULL;
    for (uint32_t k = 0; k < sizeof s_layouts / sizeof s_layouts[0] && !s_lay && size && b[0] != '{'; k++) {
        const CarLayout *L = &s_layouts[k];
        if (size < L->header + 2u)
            continue;
        s_lay = L;
        *teams = (uint32_t)rd16(b, L->header);
        if (size != L->header + 2u + *teams * SAVED_TEAM)
            s_lay = NULL;
    }
    if (!s_lay)
        return 0;
    /* (a season, .SEA, is the same dump: game type 3; a career's is 4) */
    const TeamFileEx *ct = (const TeamFileEx *)(b + s_lay->careerTeam);
    const uint16_t players = rd16(b, s_lay->careerNumPlayers);
    if (rd16(b, s_lay->gameType) == 4 && players > 0 && players <= 32 && ct->team.teamName[0] > ' ' &&
        rd16(b, s_lay->currentSeason) < OC_SI_COUNT && b[s_lay->seasonPlaying] < 100)
        return 1;
    printf("[rebuild] %s's shape, but no career in it (game type %u, %u players, season %u, year %u)\n", s_lay->what,
           (unsigned)rd16(b, s_lay->gameType), (unsigned)players, (unsigned)rd16(b, s_lay->currentSeason),
           (unsigned)b[s_lay->seasonPlaying]);
    return 0;
}

/* The career of the original save `b` set up in this game, in its season (switched to). 0 when it
 * is; the caller saves and plays it. *matched: find_season's. */
static int32_t rebuild(const char *path, const uint8_t *b, uint32_t size, int32_t *matched)
{
    extern int32_t WorldSwitch_Borrow(const char *world, const char *season);
    static uint8_t divisions[GLOBAL_TEAM_NUMBERS];
    uint32_t teams = 0;
    if (!is_original(b, size, &teams)) {
        printf("[rebuild] %s is not an original Amiga or PC career (%u bytes)\n", path, (unsigned)size);
        return 1;
    }
    printf("[rebuild] %s: %s, %u teams\n", path, s_lay->what, (unsigned)teams);
    const int32_t inSeason = find_season(b, teams, matched);
    if (WorldSwitch_Borrow("9697", CareerSeasons_Slug(inSeason)) != 0)
        return 1;
    if (CareerSeasons_Running() != inSeason)    /* (a test rig plays 96/97 unless SWOS_TEST_SEASONS) */
        printf("[rebuild] %s is not played here: %s\n", CareerSeasons_Title(inSeason),
               CareerSeasons_Title(CareerSeasons_Running()));
    saved_divisions(b, divisions);

    const uint16_t teamNo = this_games_team(rd_team(b, s_lay->selTeamNumber),
                                            (const TeamFileEx *)(b + s_lay->careerTeam));
    int32_t again;
    const uint16_t season = saved_season(b, &again);
    const uint8_t  year   = b[s_lay->seasonPlaying];

    /* The manager, before the career starts (as the CAREER menu sets them). */
    _coachOrPlayer = rd16(b, s_lay->coachOrPlayer);
    _mrOrMs = rd16(b, s_lay->mrOrMs);
    memcpy(_managerNameBuffer, b + s_lay->managerName, 9);
    memcpy(_managerSurnameBuffer, b + s_lay->managerSurname, 13);

    /* A new career for the saved team, at the saved season and year. */
    _careerStartSeason = season;
    /* (this game counts a season's years from its first, as 96/97's do from 96: world.h) */
    _careerStartYear = (int32_t)(96u + 100u + year - World_FirstYear() % 100u) % 100;
    _careerStartAtClub = rd16(b, s_lay->atClub);
    _careerStartLeagues = divisions;
    /* (its length: the original's 20 seasons; 40 for one that has gone on past them) */
    _careerParams.num_seasons = again ? CAREER_MAX_SEASONS : 20;
    InitCareer(teamNo);
    _careerStartLeagues = NULL;
    _careerStartSeason = -1;
    _careerStartYear = -1;

    /* The squad as saved: every player, reserves too. The one word in the record
     * (globalTeamNumber) is the new career's, in host order, for today's database. */
    TeamFileEx *ct = (TeamFileEx *)_careerTeam;
    const int16_t globalNo = ct->team.globalTeamNumber;
    memcpy(_careerTeam, b + s_lay->careerTeam, OC_CAREER_TEAM_SIZE);
    ct->team.globalTeamNumber = globalNo;
    ct->team.countryNumber = (uint8_t)(teamNo >> 8);    /* (this database's number of the club) */
    ct->team.teamOrdinal = (uint8_t)(teamNo & 0xFF);
    memcpy(&_selectedTeams[0], _careerTeam, sizeof(TeamFileEx));
    /* Which slots ARE the squad, in squad order (all 32): a slot not in it is a player who
     * left -- sold or released, his name stamped "*ERR* " (teams.c) -- and must stay out. */
    memcpy(_currentMatchPlayers, b + s_lay->currentMatchPlayers, 32);
    _careerNumPlayers = rd16(b, s_lay->careerNumPlayers);
    TrainingMatch_SaveTeamSelectionState();     /* (the selections a training match and the last */
    TrainingMatch_SaveLastMatchState();         /*  match keep: this squad's, not the new career's) */
    /* A national squad's players each come from a club: per squad slot the club's team
     * number and the player's index in it ({u16, u16}, host order here) and the club's
     * name (17 bytes) -- the squad screen's CLUBS view and the call-ups read them. */
    for (int32_t i = 0; i < 40; i++)    /* {team: bytes, index: a number} */
        _careerUnavailablePlayerLookupTable[i] = (i & 1) ? rd16(b, s_lay->unavailLookup + 2u * (uint32_t)i)
                                                         : rd_team(b, s_lay->unavailLookup + 2u * (uint32_t)i);
    memcpy(_careerUnavailablePlayerNames, b + s_lay->unavailNames, 20 * 17);
    for (uint16_t i = 0; i < _careerNumPlayers; i++)   /* each wage, then the week's total */
        Career_UpdatePlayerWeeklyWageCache(i);

    /* The player's own tactics (a TeamTactics is all bytes): a team's tactics 12-17. */
    TeamTactics *const user[6] = { &_teamTacticsUSERA, &_teamTacticsUSERB, &_teamTacticsUSERC,
                                   &_teamTacticsUSERD, &_teamTacticsUSERE, &_teamTacticsUSERF };
    for (uint32_t i = 0; i < 6; i++)
        memcpy(user[i], b + s_lay->userTactics + i * sizeof(TeamTactics), sizeof(TeamTactics));

    /* The management record, the board, and the money -- exact. */
    for (int32_t i = 0; i < RECORDS; i++)
        *s_record[i].dst = rd16(b, s_lay->record[i]);
    for (int32_t i = 0; i < 4; i++)
        _boardConfidenceHistory[i] = rd16(b, s_lay->boardConfHist + 2u * (uint32_t)i);
    _newBalance = rd32(b, s_lay->newBalance);
    _old_balance = rd32(b, s_lay->oldBalance);
    _startingBalance = _newBalance;         /* this season starts with what the bank holds */
    _startingBalanceCopy = _newBalance;
    _competitionBonuses = 0;

    /* The finished seasons' history rows (the current one InitCareer has just made),
     * with their competition names resolved from the original pointers. */
    SeasonInformations *si = (SeasonInformations *)_seasonInformationsArray;
    uint32_t ptrs[OC_SI_COUNT * 4];
    int32_t nptr = 0;
    for (uint16_t i = 0; i < season; i++)
        for (uint32_t s = 0; s < 4; s++) {
            uint32_t p = (uint32_t)rd32(b, s_lay->seasonInfos + (uint32_t)i * OC_SI_SIZE + 0x16 + 4 * s);
            if (p) ptrs[nptr++] = p;
        }
    const uint32_t base = orig_names_base(ptrs, nptr);
    for (uint16_t i = 0; i < season; i++) {
        const uint8_t *r = b + s_lay->seasonInfos + (uint32_t)i * OC_SI_SIZE;
        uint8_t **slot[4] = { &si[i].leagueStrPtr, &si[i].strPtr1, &si[i].strPtr2, &si[i].strPtr3 };
        read_season_row(&si[i], r);
        for (uint32_t s = 0; s < 4; s++) {
            uint32_t p = (uint32_t)rd32(r, 0x16 + 4 * s);
            const char *t = (p && base) ? orig_name_at((int32_t)(p - base)) : NULL;
            *slot[s] = t ? game_name(t) : NULL;
        }
    }
    printf("[rebuild]   history names: %d pointers, %s\n", (int)nptr,
           nptr == 0 ? "none" : base ? "all resolved" : "NOT resolved (left blank)");

    printf("[rebuild] %s: team %04x %.17s, manager %.9s %.13s, season %u (year %02u), "
           "squad %u, balance %d\n", path, (unsigned)teamNo, (const char *)ct->team.teamName,
           (const char *)_managerNameBuffer, (const char *)_managerSurnameBuffer,
           (unsigned)season, (unsigned)year, (unsigned)_careerNumPlayers, (int)_newBalance);
    for (int32_t i = 0; i < RECORDS; i++)
        printf("[rebuild]   %-20s %u\n", s_record[i].name, (unsigned)*s_record[i].dst);
    for (uint16_t i = 0; i < season; i++)
        printf("[rebuild]   history %u: %.18s trophies %04x  %s / %s / %s / %s\n", (unsigned)i,
               (const char *)si[i].clubName, (unsigned)si[i].trophyFlags,
               si[i].leagueStrPtr ? (const char *)si[i].leagueStrPtr : "-", si[i].strPtr1 ? (const char *)si[i].strPtr1 : "-",
               si[i].strPtr2 ? (const char *)si[i].strPtr2 : "-", si[i].strPtr3 ? (const char *)si[i].strPtr3 : "-");
    return 0;
}

/* Start the rebuilt career from `path` (an original .CAR; --career-golden=rebuild:<path>). 0 when
 * the career is set up; the caller saves it (SaveJson_WriteCareer) and plays it. */
int32_t CarRebuild_Start(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("[rebuild] cannot open %s\n", path);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = (uint8_t *)malloc(size > 0 ? (size_t)size : 1);
    if (!b || size <= 0 || fread(b, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        free(b);
        printf("[rebuild] cannot read %s\n", path);
        return 1;
    }
    fclose(f);
    int32_t matched;
    const int32_t bad = rebuild(path, b, (uint32_t)size, &matched);
    free(b);
    return bad;
}

/* The name a converted career is saved under: <NAME>-UNITED.CAR, then -UNITED2, ... -- the first
 * there is no file of, so neither the original nor an earlier converted one is replaced. */
static void new_name(uint8_t *filename)
{
    char stem[SAVE_FILENAME_CHARS + 1], name[SAVE_FILENAME_BUF(14)];
    snprintf(stem, sizeof stem, "%s", (const char *)filename);
    char *dot = strrchr(stem, '.');
    if (dot)
        *dot = 0;
    for (int32_t k = 1; k < 100; k++) {
        char tail[16] = "-UNITED";
        uint8_t *there = NULL;
        uint32_t size = 0;
        if (k > 1)
            snprintf(tail, sizeof tail, "-UNITED%d", (int)k);
        snprintf(name, sizeof name, "%.*s%s.CAR", (int)(SAVE_FILENAME_CHARS - strlen(tail)), stem, tail);
        if (swos_io_load_alloc((const uint8_t *)name, &there, &size) != 0)
            break;
        swos_io_free(there);
    }
    snprintf((char *)filename, SAVE_FILENAME_BUF(14), "%s", name);
}

/* LOAD OLD COMPETITION's: the original career `filename` (the save folder's; a SAVE_FILENAME_BUF)
 * set up, `filename` then the new name to save it under, and the player told what came of it.
 * 0 when it is; 1 when it is not an original career (nothing changed, nothing shown). */
int32_t CarRebuild_Load(uint8_t *filename)
{
    extern int32_t CareerAutopilot_Active(void);
    uint8_t *b = NULL;
    uint32_t size = 0;
    int32_t matched = 0;
    if (swos_io_load_alloc(filename, &b, &size) != 0)
        return 1;
    const int32_t bad = rebuild((const char *)filename, b, size, &matched);
    if (!bad)
        CareerScorers_FromRecords();        /* (TOP SCORERS: its seasons' best) */
    if (!bad && !CareerAutopilot_Active()) {
        static const char *const ok[] = { "OK" };
        char text[640];
        const uint32_t n = (uint32_t)snprintf(text, sizeof text,
            "%.17s: a career of the original SWOS. It goes on here, with the teams of %s.|"
            "Your squad, money, record, history and tactics are as you saved them, and every club is in its "
            "division. The season in progress starts again.",
            (const char *)((const TeamFileEx *)_careerTeam)->team.teamName,
            CareerSeasons_Title(CareerSeasons_Running()));
        if (matched < 50 && n < sizeof text)
            snprintf(text + n, sizeof text - n, "|Its own team database is not one of the game's seasons: "
                     "this is the nearest.");
        const uint32_t m = (uint32_t)strlen(text);
        snprintf(text + m, sizeof text - m, "|The old file stays as it is: SAVE gives this career a new name.");
        MenuDialog_Show("ORIGINAL CAREER", text, ok, 1, 0);
    }
    swos_io_free(b);
    if (!bad)
        new_name(filename);
    return bad;
}
