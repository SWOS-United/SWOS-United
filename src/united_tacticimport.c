/*
 * united_tacticimport.c -- IMPORT TACTICS' IMPORT FROM SWOS 2020 (the screens: the teamimport2020 mod,
 * src/mod_teamimport2020.c).
 *
 * SWOS 2020 uploads a player's tactics to the site as .TAC files, into a folder named as the player
 * (PROJECT_SWOS2020_TACTICS). The name is the one typed at the time, so one player may have folders
 * that differ only in case ("Name" and "name"): all of them are the player's, as in swos.eu's tactics
 * editor, and every file keeps the path it has, since on the server those are different folders.
 * Only the logged-in player's own tactics, all of them at once: the screen puts them into the save
 * folder, where the load list finds them. A file is the 370-byte TeamTactics record (some are 376:
 * six bytes more at the end, not read), as LOAD reads a .TAC from disk.
 *
 * The requests go on a thread of their own; the menu polls. A job the menu has let go (Reset, a new
 * Start) is freed by whichever side is done with it last.
 */
#include "online_account.h"
#include "project_identity.h"

#if PROJECT_ACCOUNTS && defined(SWOS_SDL_BUILD) && defined(SWOS_HTTPS)
#include "united_api.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "https_client.h"
#include "mjson.h"

enum { NAME = 16, PATH = 128, FOLDERS = 8 };

typedef struct {
    char    name[NAME];                 /* the file's, in capitals (the save folder's are) */
    char    path[PATH];                 /* as the server has it */
    int32_t have;                       /* bytes came */
    uint8_t bytes[TACTIC_IMPORT_BYTES];
} Tactic;

typedef struct {
    SDL_atomic_t refs;                  /* the menu's and the thread's: the last to let go frees it */
    SDL_atomic_t done;
    char         user[40];
    int32_t      reached;               /* the site answered at all */
    int32_t      count;
    Tactic       list[TACTIC_IMPORT_MAX];
    char         folders[FOLDERS][PATH];   /* the player's folders */
    int32_t      folderCount;
} Job;

static Job    *s_job;
static int32_t s_state;                 /* TACTIC_IMPORT_* */
static Tactic  s_list[TACTIC_IMPORT_MAX];
static int32_t s_count;
static char    s_line[64];

static void release(Job *job)
{
    if (job && SDL_AtomicAdd(&job->refs, -1) == 1)
        free(job);
}

static const char *user_name(void)
{
    const char *test = getenv("SWOS_UNITED_TEST_IMPORT");       /* <name>[:y|n]: another player's */
    return test ? test : United_UserName();
}

/* One "?do=list" folder's entries: each its name, path and whether it is a folder. */
typedef void (*EntryFn)(Job *job, const char *name, const char *path, int32_t isDir);

static int32_t list_folder(Job *job, const char *folder, EntryFn fn)
{
    char esc[3 * PATH], url[sizeof esc + 96];
    const char *arr;
    int arrl, off = 0, ko, kl, vo, vl, vt;
    HttpsReply r;
    int32_t ok = 0;

    Https_Escape(folder, esc, sizeof esc);
    snprintf(url, sizeof url, PROJECT_SWOS2020_TACTICS "?do=list&file=%s", esc);
    memset(&r, 0, sizeof r);
    Https_Request(url, NULL, &r);
    if (r.status > 0)
        job->reached = 1;
    if (r.status == 200 && r.body &&
        mjson_find(r.body, (int)r.length, "$.results", &arr, &arrl) == MJSON_TOK_ARRAY) {
        ok = 1;
        while ((off = mjson_next(arr, arrl, off, &ko, &kl, &vo, &vl, &vt)) != 0) {
            char name[PATH], path[2 * PATH];
            int isDir = 0;
            /* (the path is the folder's and the name: the reply's own "path" writes its slash as
             *  "\/", which mjson does not read) */
            if (vt != MJSON_TOK_OBJECT || mjson_get_string(arr + vo, vl, "$.name", name, (int)sizeof name) <= 0)
                continue;
            snprintf(path, sizeof path, "%s%s%s", folder, folder[0] ? "/" : "", name);
            mjson_get_bool(arr + vo, vl, "$.is_dir", &isDir);
            fn(job, name, path, isDir);
            ok++;
        }
    }
    fprintf(stderr, "[united] SWOS 2020 tactics, folder '%s': HTTP %d, %d entries\n", folder, (int)r.status,
            ok ? (int)ok - 1 : 0);
    Https_Free(&r);
    return ok;
}

static void take_folder(Job *job, const char *name, const char *path, int32_t isDir)
{
    if (isDir && SDL_strcasecmp(name, job->user) == 0 && job->folderCount < FOLDERS)
        snprintf(job->folders[job->folderCount++], PATH, "%s", path);
}

static void take_tactic(Job *job, const char *name, const char *path, int32_t isDir)
{
    const size_t n = strlen(name);
    Tactic *t;
    size_t i;
    if (isDir || n <= 4 || SDL_strcasecmp(name + n - 4, ".TAC") != 0 || job->count >= TACTIC_IMPORT_MAX)
        return;
    t = &job->list[job->count++];
    for (i = 0; i < n && i < NAME - 1; i++)
        t->name[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 'a' + 'A' : name[i]);
    t->name[i] = 0;
    snprintf(t->path, sizeof t->path, "%s", path);
}

static int by_name(const void *a, const void *b)
{
    const Tactic *x = a, *y = b;
    const int c = SDL_strcasecmp(x->name, y->name);
    return c ? c : strcmp(x->path, y->path);
}

static void download(Job *job, Tactic *t)
{
    char esc[3 * PATH], url[sizeof esc + 96];
    HttpsReply r;
    Https_Escape(t->path, esc, sizeof esc);
    snprintf(url, sizeof url, PROJECT_SWOS2020_TACTICS "?do=download&file=%s", esc);
    memset(&r, 0, sizeof r);
    Https_Request(url, NULL, &r);
    if (r.status > 0)
        job->reached = 1;
    /* (one that is not there is an error in JSON: only a whole record is a tactic) */
    if (r.status == 200 && r.body && r.length >= TACTIC_IMPORT_BYTES && r.body[0] != '{') {
        memcpy(t->bytes, r.body, TACTIC_IMPORT_BYTES);
        t->have = 1;
    } else
        fprintf(stderr, "[united] SWOS 2020 tactic %s: not loaded (HTTP %d)\n", t->path, (int)r.status);
    Https_Free(&r);
}

static int worker(void *arg)
{
    Job *job = arg;
    if (list_folder(job, "", take_folder))
        for (int32_t i = 0; i < job->folderCount; i++)
            list_folder(job, job->folders[i], take_tactic);
    qsort(job->list, (size_t)job->count, sizeof job->list[0], by_name);
    for (int32_t i = 0; i < job->count && !(SDL_AtomicGet(&job->refs) < 2); i++)
        download(job, &job->list[i]);       /* (not when the menu has let it go) */
    SDL_AtomicSet(&job->done, 1);
    release(job);
    return 0;
}

static void say(const char *line)
{
    snprintf(s_line, sizeof s_line, "%s", line);
}

static void start(Job *job)
{
    SDL_Thread *t;
    SDL_AtomicSet(&job->refs, 2);
    t = SDL_CreateThread(worker, "tacticimport", job);
    if (!t) {
        free(job);
        say("THE TACTICS COULD NOT BE LOADED.");
        s_state = TACTIC_IMPORT_ERROR;
        return;
    }
    SDL_DetachThread(t);
    s_job = job;
    s_state = TACTIC_IMPORT_BUSY;
}

int32_t Account_TacticImportAvailable(void)
{
    return user_name()[0] != 0;
}

void Account_TacticImportReset(void)
{
    release(s_job);
    s_job = NULL;
    s_state = TACTIC_IMPORT_IDLE;
    s_count = 0;
    say("");
}

void Account_TacticImportStart(void)
{
    Job *job;
    char *colon;
    Account_TacticImportReset();
    if (!user_name()[0]) {
        say("PLEASE LOG IN FIRST.");
        s_state = TACTIC_IMPORT_ERROR;
        return;
    }
    job = calloc(1, sizeof *job);
    if (!job)
        return;
    snprintf(job->user, sizeof job->user, "%s", user_name());
    if ((colon = strchr(job->user, ':')) != NULL)
        *colon = 0;
    say("CHECKING SWOS 2020...");
    start(job);
}

int32_t Account_TacticImportPoll(const char **line)
{
    if (s_state == TACTIC_IMPORT_BUSY && SDL_AtomicGet(&s_job->done)) {
        Job *job = s_job;
        int32_t i;
        s_job = NULL;
        s_count = 0;
        for (i = 0; i < job->count; i++)
            if (job->list[i].have)
                s_list[s_count++] = job->list[i];
        s_state = s_count ? TACTIC_IMPORT_DONE : TACTIC_IMPORT_ERROR;
        say(s_count ? "" : !job->reached ? "SWOS 2020 COULD NOT BE REACHED." : "NO TACTICS FOUND IN SWOS 2020.");
        fprintf(stderr, "[united] SWOS 2020 tactics: %d of %d loaded\n", (int)s_count, (int)job->count);
        release(job);
    }
    *line = s_line;
    return s_state;
}

int32_t Account_TacticImportCount(void)
{
    return s_count;
}

const char *Account_TacticImportFile(int32_t i)
{
    return i >= 0 && i < s_count ? s_list[i].name : "";
}

const uint8_t *Account_TacticImportBytes(int32_t i)
{
    return i >= 0 && i < s_count ? s_list[i].bytes : NULL;
}

#else

int32_t     Account_TacticImportAvailable(void)  { return 0; }
void        Account_TacticImportStart(void)      {}
int32_t     Account_TacticImportPoll(const char **line) { *line = ""; return TACTIC_IMPORT_IDLE; }
int32_t     Account_TacticImportCount(void)      { return 0; }
const char *Account_TacticImportFile(int32_t i)  { (void)i; return ""; }
const uint8_t *Account_TacticImportBytes(int32_t i) { (void)i; return NULL; }
void        Account_TacticImportReset(void)      {}

#endif
