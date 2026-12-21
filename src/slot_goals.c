/*
 * slot_goals.c -- the goals of a career's slot-4 contests (include/slot_goals.h).
 */
#include "slot_goals.h"
#include "endian_helpers.h"
#include "play_match_menu.h"    /* GAME_TYPE_CAREER */
#include "world.h"

/* Prevent GCC from converting byte loops to memcpy/memset (no libc on the Amiga) */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

extern uint16_t _gameType;
extern uint16_t _currentSeasonShowing;      /* the career's season (_currentSeasonNumber is the record screen's) */
extern uint16_t _isNationalSelector;
extern uint16_t _selTeamNumber;
extern uint8_t *_careerCompetitionSlotPtrTable[];

static SlotGoal s_goals[SLOT_GOALS_MAX];
static uint16_t s_n;

void SlotGoals_Reset(void) { s_n = 0; }
int32_t SlotGoals_Count(void) { return s_n; }
const SlotGoal *SlotGoals_At(int32_t i) { return i >= 0 && i < s_n ? &s_goals[i] : 0; }

static void copy(char *d, const char *s, int32_t size)
{
    int32_t k = 0;
    for (; k < size - 1 && s[k]; k++)
        d[k] = s[k];
    d[k] = 0;
}

static int32_t same(const char *a, const char *b, int32_t size)     /* (a kept, b to its size) */
{
    for (int32_t k = 0; k < size - 1; k++) {
        if (a[k] != b[k])
            return 0;
        if (!a[k])
            return 1;
    }
    return 1;
}

static int32_t current(const SlotGoal *g) { return g->season == (uint8_t)_currentSeasonShowing; }

void SlotGoals_Add(uint8_t season, const char *contest, uint16_t team, const char *club,
                   const char *player, uint8_t goals)
{
    for (uint16_t i = 0; i < s_n; i++) {
        SlotGoal *g = &s_goals[i];
        if (g->season == season && g->team == team && same(g->player, player, (int32_t)sizeof g->player) &&
            same(g->contest, contest, (int32_t)sizeof g->contest)) {
            g->goals = (uint8_t)(g->goals + goals > 255 ? 255 : g->goals + goals);
            return;
        }
    }
    if (s_n >= SLOT_GOALS_MAX)
        return;                         /* (full: those stay the league's, as before) */
    SlotGoal *g = &s_goals[s_n++];
    copy(g->contest, contest, (int32_t)sizeof g->contest);
    copy(g->player, player, (int32_t)sizeof g->player);
    copy(g->club, club, (int32_t)sizeof g->club);
    g->team = team;
    g->season = season;
    g->goals = goals;
}

void SlotGoals_Scored(const TeamFile *team, const PlayerFile *p, uint8_t goals)
{
    if (_gameType != GAME_TYPE_CAREER || World_Current() == WORLD_9697 || !goals)
        return;
    uint16_t k = 0;                     /* (the seasons before: their counters are cleared too) */
    for (uint16_t i = 0; i < s_n; i++)
        if (current(&s_goals[i])) {
            if (k != i)
                s_goals[k] = s_goals[i];
            k++;
        }
    s_n = k;
    char club[18];                      /* (a 17-byte name may have no NUL) */
    for (int32_t i = 0; i < 17; i++)
        club[i] = (char)team->teamName[i];
    club[17] = 0;
    SlotGoals_Add((uint8_t)_currentSeasonShowing,
                  (const char *)((const DIYCompetition *)_careerCompetitionSlotPtrTable[4])->competitionName,
                  PACK_BE_U16(team->countryNumber, team->teamOrdinal), club, (const char *)p->playerName, goals);
}

static uint16_t count(const char *contest, uint16_t team, const PlayerFile *p)
{
    uint16_t n = 0;
    if (_gameType != GAME_TYPE_CAREER)
        return 0;
    for (uint16_t i = 0; i < s_n; i++)
        if (current(&s_goals[i]) && s_goals[i].team == team &&
            (!contest || same(s_goals[i].contest, contest, SLOT_GOALS_CONTEST)) &&
            same(s_goals[i].player, (const char *)p->playerName, (int32_t)sizeof s_goals[i].player))
            n = (uint16_t)(n + s_goals[i].goals);
    return n > p->goalStats[0] ? p->goalStats[0] : n;   /* (a player whose counters were cleared) */
}

/* A national coach's knockouts are the contest of his column 0 (the Nations League's, a World Cup's). */
static int32_t apart(void) { return _gameType == GAME_TYPE_CAREER && !_isNationalSelector; }

uint8_t SlotGoals_Of(uint16_t team, const PlayerFile *p)
{
    return apart() ? (uint8_t)count(0, team, p) : 0;
}

uint8_t SlotGoals_In(const char *contest, uint16_t team, const PlayerFile *p)
{
    return (uint8_t)count(contest, team, p);
}

/* The contests with a column: their names into `out`; how many there are (may be more than fit). */
static int32_t contests(uint16_t team, const char *out[SLOT_GOALS_COLUMNS])
{
    int32_t n = 0;
    if (!apart())
        return 0;
    for (uint16_t i = 0; i < s_n; i++) {
        if (!current(&s_goals[i]) || (team != _selTeamNumber && s_goals[i].team != team))
            continue;
        uint16_t j = 0;                 /* (its first goal counted?) */
        while (j < i && !(current(&s_goals[j]) && (team == _selTeamNumber || s_goals[j].team == team) &&
                          same(s_goals[j].contest, s_goals[i].contest, SLOT_GOALS_CONTEST)))
            j++;
        if (j < i)
            continue;
        if (n < SLOT_GOALS_COLUMNS)
            out[n] = s_goals[i].contest;
        n++;
    }
    return n;
}

int32_t SlotGoals_Columns(uint16_t team)
{
    const char *c[SLOT_GOALS_COLUMNS];
    const int32_t n = contests(team, c);
    return n > SLOT_GOALS_COLUMNS ? SLOT_GOALS_COLUMNS : n;
}

static int32_t has(const char *s, const char *word)
{
    for (; *s; s++) {
        int32_t k = 0;
        while (word[k] && s[k] == word[k])
            k++;
        if (!word[k])
            return 1;
    }
    return 0;
}

/* GERMAN SUPER CUP: SUP; UEFA SUPER CUP: USC; INTERCONTINENTAL CUP: INT; a play-off: P-O; else the
 * first letters of three words, or of the one. */
const char *SlotGoals_Heading(uint16_t team, int32_t column)
{
    static char h[4];
    const char *c[SLOT_GOALS_COLUMNS];
    const int32_t n = contests(team, c);
    int32_t words = 0, first = 0;
    if (n > SLOT_GOALS_COLUMNS && column == SLOT_GOALS_COLUMNS - 1)
        return "OTH";
    if (column < 0 || column >= n)
        return "";
    const char *s = c[column];
    if (has(s, "PLAY"))
        return "P-O";
    while (s[first] && s[first] != ' ')
        first++;
    if (has(s, "SUPER") && first > 4)
        return "SUP";
    h[0] = h[1] = h[2] = h[3] = 0;
    for (int32_t i = 0; s[i]; i++) {
        const int32_t letter = s[i] >= 'A' && s[i] <= 'Z';
        if (letter && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '-')) {
            if (words < 3)
                h[words] = s[i];
            words++;
        }
    }
    if (words < 3)
        for (int32_t i = 0, e = 0; i < 3; i++) {
            e |= !s[i];
            h[i] = e ? 0 : s[i];
        }
    return h;
}

uint8_t SlotGoals_InColumn(uint16_t team, uint16_t playersTeam, const PlayerFile *p, int32_t column)
{
    const char *c[SLOT_GOALS_COLUMNS];
    const int32_t n = contests(team, c);
    const uint16_t all = count(0, playersTeam, p);
    uint16_t sum = 0;
    for (int32_t i = 0; i < n && i < SLOT_GOALS_COLUMNS; i++) {     /* (together never more than his) */
        uint16_t g = i == SLOT_GOALS_COLUMNS - 1 && n > SLOT_GOALS_COLUMNS ? all : count(c[i], playersTeam, p);
        if (g > all - sum)
            g = (uint16_t)(all - sum);
        if (i == column)
            return (uint8_t)g;
        sum = (uint16_t)(sum + g);
    }
    return 0;
}

static const char *surname(const char *s)
{
    const char *r = s;
    for (; *s; s++)
        if (*s == ' ')
            r = s + 1;
    return r;
}

static int32_t before(uint16_t a, uint16_t b)
{
    if (s_goals[a].goals != s_goals[b].goals)
        return s_goals[a].goals > s_goals[b].goals;
    const char *x = surname(s_goals[a].player), *y = surname(s_goals[b].player);
    while (*x && *x == *y) { x++; y++; }
    return *x != *y ? (uint8_t)*x < (uint8_t)*y : a < b;
}

const SlotGoal *SlotGoals_Scorer(const char *contest, int32_t n)
{
    for (uint16_t i = 0; i < s_n; i++) {            /* the one with n before him */
        if (!current(&s_goals[i]) || !same(s_goals[i].contest, contest, SLOT_GOALS_CONTEST))
            continue;
        int32_t k = 0;
        for (uint16_t j = 0; j < s_n; j++)
            if (j != i && current(&s_goals[j]) && same(s_goals[j].contest, contest, SLOT_GOALS_CONTEST) && before(j, i))
                k++;
        if (k == n)
            return &s_goals[i];
    }
    return 0;
}
