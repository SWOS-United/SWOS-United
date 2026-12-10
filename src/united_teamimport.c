/*
 * united_teamimport.c -- MY CUSTOM TEAMS' IMPORT FROM SWOS 2020 (the screen: src/custom_team.c).
 *
 * SWOS 2020 uploads a player's custom teams to sensiblesoccer.de as <USER>.TEAM, <USER>_2.TEAM and
 * <USER>_3.TEAM (its uploadCustomTeamToServer), in capitals: PROJECT_SWOS2020_TEAMS. Each is the raw
 * 684-byte record, so a team here comes from it the way a .TEAM put in a slot does: CustomTeam_FromTeam
 * finds the database team by its PLAYERS, never by the number in the file (SWOS 2020 renumbers its
 * custom teams): all sixteen, by position, skills and price, against the 96/97 data. A team that
 * cannot be verified -- one player that does not match, one skill altered -- is refused, by name.
 *
 * The files are asked for by name, on a thread of their own; what they mean for the slots is decided
 * back on the menu's thread. A team already in a slot is left there, so pressing the button again
 * adds nothing. For the others the player is always asked first, with their number, and told how
 * many teams of their own would be replaced: a team goes over an older edit of itself (the same name),
 * else to an empty slot, else over the slots in use, in order. YES imports them all; NO imports nothing. A slot holding one of the SWOS 2020 teams
 * is never overwritten.
 */
#include "online_account.h"
#include "project_identity.h"

#if PROJECT_ACCOUNTS && defined(SWOS_SDL_BUILD) && defined(SWOS_HTTPS)
#include "united_api.h"
#include "united_ui.h"            /* OpenLeg, the screens */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "custom_team.h"
#include "https_client.h"
#include "game_types.h"
#include "teams.h"          /* Name_*: names without spaces at either end */

enum { RECORD = 684, FILES = 3 };

static struct {
    SDL_atomic_t done;
    int32_t      reached;               /* the site answered at all */
    int32_t      have[FILES];
    uint8_t      bytes[FILES][RECORD];
    char         url[FILES][256];
} *s_job;

static int32_t    s_state;              /* TEAM_IMPORT_* */
static int32_t    s_changed;            /* the slots changed: told once */
static TeamFileEx s_team[TEAM_IMPORT_MAX];
static int32_t    s_teamCount;
/* The slots that already hold one of the player's SWOS 2020 teams, as decide() found them. Those
 * teams are not in s_team (nothing to do for them), so finish() cannot find their slots again by
 * looking for s_team's: without this, YES put a new team over one imported a moment ago, and the
 * next press put that one back over it. */
static int32_t    s_kept[CUSTOM_TEAM_SLOTS];
/* What there is to say: one pair of lines, or several in turn (a refused team, each by name). */
enum { MESSAGES = FILES + 1, MESSAGE_MS = 3000 };
static char       s_msg[MESSAGES][2][64];
static int32_t    s_msgCount;
static char       s_refused[FILES][2][64];
static int32_t    s_refusedCount;
static char       s_line1[64], s_line2[64];

static void say(const char *line1, const char *line2)
{
    snprintf(s_msg[0][0], sizeof s_msg[0][0], "%s", line1);
    snprintf(s_msg[0][1], sizeof s_msg[0][1], "%s", line2);
    s_msgCount = 1;
}

/* The refused teams' warnings after whatever has been said. */
static void say_refused(void)
{
    int32_t i;
    for (i = 0; i < s_refusedCount && s_msgCount < MESSAGES; i++) {
        memcpy(s_msg[s_msgCount], s_refused[i], sizeof s_msg[0]);
        s_msgCount++;
    }
}

static void refuse(const TeamFileEx *record)
{
    char name[20];
    int32_t i = 0, o = 0;
    while (i < 17 && record->team.teamName[i] == ' ')   /* (SWOS 2020's names start with a space) */
        i++;
    for (; i < 17 && record->team.teamName[i]; i++) {
        const char c = (char)record->team.teamName[i];
        if (c >= 0x20)
            name[o++] = (char)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    }
    while (o > 0 && name[o - 1] == ' ')
        o--;
    name[o] = 0;
    snprintf(s_refused[s_refusedCount][0], sizeof s_refused[0][0], "'%s' CANNOT BE IMPORTED.", name);
    snprintf(s_refused[s_refusedCount][1], sizeof s_refused[0][1], "PLEASE CREATE IT MANUALLY.");
    s_refusedCount++;
    fprintf(stderr, "[united] %s.TEAM: its players are not a 96/97 team's: refused\n", name);
}

static int worker(void *arg)
{
    (void)arg;
    for (int32_t i = 0; i < FILES; i++) {
        HttpsReply r;
        memset(&r, 0, sizeof r);
        Https_Request(s_job->url[i], NULL, &r);
        if (r.status > 0)
            s_job->reached = 1;
        /* (a file that is not there is a redirect to a page: only a whole record is a team) */
        if (r.status == 200 && r.body && r.length == RECORD && r.body[0] != '{') {
            memcpy(s_job->bytes[i], r.body, RECORD);
            s_job->have[i] = 1;
        }
        Https_Free(&r);
    }
    SDL_AtomicSet(&s_job->done, 1);
    return 0;
}

void Account_TeamImportStart(void)
{
    const char *test = getenv("SWOS_UNITED_TEST_IMPORT");       /* <name>[:y|n]: another player's */
    char user[40], up[40], esc[120];
    uint32_t i;
    SDL_Thread *t;

    if (s_state == TEAM_IMPORT_BUSY)
        return;
    snprintf(user, sizeof user, "%s", test ? test : United_UserName());
    if (strchr(user, ':'))
        *strchr(user, ':') = 0;
    say("", "");
    if (!user[0]) {
        say("PLEASE LOG IN FIRST.", "");
        return;
    }
    s_job = calloc(1, sizeof *s_job);
    if (!s_job)
        return;
    for (i = 0; user[i] && i < sizeof up - 1; i++)
        up[i] = (char)(user[i] >= 'a' && user[i] <= 'z' ? user[i] - 'a' + 'A' : user[i]);
    up[i] = 0;
    Https_Escape(up, esc, sizeof esc);
    snprintf(s_job->url[0], sizeof s_job->url[0], PROJECT_SWOS2020_TEAMS "%s.TEAM", esc);
    snprintf(s_job->url[1], sizeof s_job->url[1], PROJECT_SWOS2020_TEAMS "%s_2.TEAM", esc);
    snprintf(s_job->url[2], sizeof s_job->url[2], PROJECT_SWOS2020_TEAMS "%s_3.TEAM", esc);
    t = SDL_CreateThread(worker, "teamimport", NULL);
    if (!t) {
        free(s_job);
        s_job = NULL;
        return;
    }
    SDL_DetachThread(t);
    s_state = TEAM_IMPORT_BUSY;
}

/* The slots this import may not touch: already holding one of the teams. */
static int32_t in_slot(const TeamFileEx *team, int32_t *kept)
{
    int32_t slot, found = 0;
    for (slot = 0; slot < CUSTOM_TEAM_SLOTS; slot++) {
        TeamFileEx have;
        if (CustomTeam_Load(slot, &have) && memcmp(&have, team, sizeof have) == 0) {
            kept[slot] = 1;
            found = 1;
        }
    }
    return found;
}

/* Where each team to import goes, to[] (a slot, or -1: no room), and how many teams of the player's
 * own that puts something over. A slot holding an older edit of the same team -- the same name --
 * is that team's, before anything else: the import brings the team up to date in its place rather
 * than standing a second one beside it. Then the empty slots, then the others in use, in order. A
 * slot that holds one of the SWOS 2020 teams as it is (s_kept) is nobody's. */
static int32_t plan(int32_t *to)
{
    int32_t used[CUSTOM_TEAM_SLOTS], over = 0, t, slot;
    TeamFileEx have[CUSTOM_TEAM_SLOTS];

    for (slot = 0; slot < CUSTOM_TEAM_SLOTS; slot++)
        used[slot] = CustomTeam_Load(slot, &have[slot]) ? 1 : 0;
    for (t = 0; t < s_teamCount; t++) {
        to[t] = -1;
        for (slot = 0; slot < CUSTOM_TEAM_SLOTS && to[t] < 0; slot++)
            if (used[slot] == 1 && !s_kept[slot] &&
                Name_Same(have[slot].team.teamName, s_team[t].team.teamName, sizeof s_team[t].team.teamName)) {
                to[t] = slot;
                used[slot] = 2;             /* (this import's: not the next team's) */
                over++;
            }
    }
    for (t = 0; t < s_teamCount; t++) {
        if (to[t] >= 0)
            continue;
        for (slot = 0; slot < CUSTOM_TEAM_SLOTS && to[t] < 0; slot++)
            if (!used[slot])
                to[t] = slot;
        for (slot = 0; slot < CUSTOM_TEAM_SLOTS && to[t] < 0; slot++)
            if (used[slot] == 1 && !s_kept[slot]) {
                to[t] = slot;
                over++;
            }
        if (to[t] >= 0)
            used[to[t]] = 2;
    }
    return over;
}

static void finish(void)
{
    int32_t to[TEAM_IMPORT_MAX], done = 0, left = 0, t;
    char line[64];

    plan(to);
    for (t = 0; t < s_teamCount; t++) {
        if (to[t] < 0)
            left++;
        else if (CustomTeam_Save(to[t], &s_team[t]))
            done++;
    }
    s_changed = done > 0;
    snprintf(line, sizeof line, done == 1 ? "1 TEAM IMPORTED." : "%d TEAMS IMPORTED.", (int)done);
    say(line, left ? "THE OTHERS WERE LEFT OUT." : "");
    say_refused();
    s_state = TEAM_IMPORT_IDLE;
}

static void decide(void)
{
    const int32_t reached = s_job->reached;
    int32_t files = 0, i;

    s_teamCount = s_refusedCount = 0;
    memset(s_kept, 0, sizeof s_kept);
    for (i = 0; i < FILES; i++) {
        TeamFileEx record;
        CustomTeam custom;
        if (!s_job->have[i])
            continue;
        files++;
        memcpy(&record, s_job->bytes[i], RECORD);
        if (!CustomTeam_FromTeam(&record, &custom) || !CustomTeam_Resolve(&custom, &s_team[s_teamCount])) {
            refuse(&record);
            continue;
        }
        if (!in_slot(&s_team[s_teamCount], s_kept))
            s_teamCount++;
    }
    free(s_job);
    s_job = NULL;
    s_state = TEAM_IMPORT_IDLE;
    if (!files) {
        if (reached)
            say("NO CUSTOM TEAMS FOUND IN SWOS 2020.", "PLEASE CREATE A TEAM MANUALLY.");
        else
            say("COULD NOT REACH SENSIBLESOCCER.DE.", "PLEASE TRY AGAIN.");
        return;
    }
    if (!s_teamCount) {
        s_msgCount = 0;
        if (!s_refusedCount)
            say("YOUR SWOS 2020 TEAMS ARE ALREADY HERE.", "");
        say_refused();
        return;
    }
    {   /* Always asked, with the number, and what it costs: the teams of the player's own that
         * the import would be put over. */
        char ask[64], cost[64] = "";
        int32_t to[TEAM_IMPORT_MAX];
        const int32_t over = plan(to);
        snprintf(ask, sizeof ask, s_teamCount == 1 ? "IMPORT 1 TEAM FROM SWOS 2020?"
                                                   : "IMPORT %d TEAMS FROM SWOS 2020?", (int)s_teamCount);
        if (over > 0)
            snprintf(cost, sizeof cost, over == 1 ? "1 EXISTING TEAM WILL BE REPLACED."
                                                  : "%d EXISTING TEAMS WILL BE REPLACED.", (int)over);
        say(ask, cost);
        fprintf(stderr, "[united] import: %s %s\n", ask, cost);
    }
    s_state = TEAM_IMPORT_ASKING;
}

void Account_TeamImportAnswer(int32_t yes)
{
    if (s_state != TEAM_IMPORT_ASKING)
        return;
    if (yes) {
        finish();
        return;
    }
    s_msgCount = 0;                     /* NO: nothing imported; a refused team is still named */
    say_refused();
    if (!s_msgCount)
        say("", "");
    s_state = TEAM_IMPORT_IDLE;
}

void Account_TeamImportReset(void)
{
    if (s_state != TEAM_IMPORT_BUSY) {
        s_state = TEAM_IMPORT_IDLE;
        say("", "");
    }
}

int32_t Account_TeamImportPoll(const char **line1, const char **line2, int32_t *changed)
{
    const char *test = getenv("SWOS_UNITED_TEST_IMPORT");
    if (s_state == TEAM_IMPORT_BUSY && SDL_AtomicGet(&s_job->done))
        decide();
    if (test && s_state == TEAM_IMPORT_ASKING && strchr(test, ':'))
        Account_TeamImportAnswer(strchr(test, ':')[1] == 'y');
    if (s_state == TEAM_IMPORT_ASKING || s_msgCount <= 1) {
        memcpy(s_line1, s_msg[0][0], sizeof s_line1);
        memcpy(s_line2, s_msg[0][1], sizeof s_line2);
    } else {
        const int32_t i = (int32_t)(SDL_GetTicks() / MESSAGE_MS % (uint32_t)s_msgCount);
        memcpy(s_line1, s_msg[i][0], sizeof s_line1);
        memcpy(s_line2, s_msg[i][1], sizeof s_line2);
    }
    *line1 = s_line1;
    *line2 = s_line2;
    *changed = s_changed;
    s_changed = 0;
    return s_state;
}

#else

void    Account_TeamImportStart(void)        {}
void    Account_TeamImportAnswer(int32_t yes) { (void)yes; }
void    Account_TeamImportReset(void)        {}
int32_t Account_TeamImportPoll(const char **line1, const char **line2, int32_t *changed)
{
    *line1 = *line2 = "";
    *changed = 0;
    return TEAM_IMPORT_IDLE;
}

#endif
