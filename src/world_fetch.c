/*
 * world_fetch.c -- a world's data made ready from inside the game (SWOS United, 2026-12-07).
 *
 * A world is a mod in the player's mods folder (mods/world<tag>/, docs/MODS.md §17), installed
 * until now by the setup alone: the game said "download the package, add it in the setup, click
 * Install" -- also when the mod was there and only turned off, which reads as not installed
 * (every read goes through the mods that are on). Here:
 *
 *   - installed but off: turned on, nothing asked (WorldFetch_Ready);
 *   - not installed: DOWNLOAD NOW -- the package fetched from the project's server
 *     (PROJECT_WORLD_PACKAGE_URL, include/project_identity.h), unpacked into the mods folder as
 *     the setup lays it out (tools/swosdata SwosData_InstallWorldMod), turned on;
 *   - installed, of other data than this build's: the start's notice offers the same download
 *     (WorldFetch_Update, src/assets_check.c) -- unless it is of this build's STRUCTURE
 *     (World_DataStructure, scripts/worldgen/seal.py): then it is newer squads for this build, played;
 *   - newer data on the server (since 1.0, Playa 2026-12-14): the package's list beside it
 *     (PROJECT_WORLD_DATA_LIST_URL, made by scripts/make_world_package.sh) asked for at each start,
 *     AFTER the game's own check (src/united_update.c: a newer game comes first -- its data comes
 *     with it); data of this build's structure with a higher serial than the installed one's is
 *     offered on the main menu, UPDATE NOW or LATER (WorldFetch_StartCheck, WorldFetch_MenuFrame).
 *     Squads, names, kits and prices change that way; new clubs or a league's shape need a new game
 *     (its update brings the data with it). A career keeps playing: the clubs keep their numbers.
 *
 * The package: <any folder>/mod.json, WORLD.ini, teams/, competitions/ (the PC game's) and data/
 * (the Amiga's team files). As a mod:
 *
 *   mods/world<tag>/mod.json
 *   mods/world<tag>/data_json/worlds/<tag>/   WORLD.ini, teams/, competitions/
 *   mods/world<tag>/amiga/data/               data/'s files, and WORLD naming the world
 *
 * SWOS's own team databases (V0.9 to 95/96 ECE, XBLA, MOON: include/mods.h MODS_ORIGINALS_DIR) are
 * downloaded the same way where the game came without them -- the portable copy, the phones --,
 * into originals/ in the player's folder (WorldFetch_Originals).
 *
 * SDL builds with worlds; the download where the build has HTTPS (native netplay builds).
 */
#include "game_types.h"
#include "world.h"

#if defined(SWOS_SDL_BUILD) && SWOS_WORLDS

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32
#include <direct.h>
#define world_mkdir(path) _mkdir(path)
#else
#define world_mkdir(path) mkdir((path), 0755)
#endif

#include "menu_dialog.h"
#include "mods.h"
#include "platform_sdl.h"
#include "project_identity.h"
#include "swos_settings.h"
#include "world_fetch.h"

extern PlatformInitOptions *g_arcadeOpts;
extern const char *g_arcadeIniPath;
extern void Mods_Reload(void);

enum { kOriginals = -1 };                /* (in a world's place: SWOS's own team databases) */

static const char *world_name(int32_t w)
{
    return w == kOriginals ? "The original seasons" : w == WORLD_2627 ? "World 2026-27" : w == WORLD_8485 ? "Europe 1984-85" : "the world";
}

static char s_zipUrl[400];              /* the server's list's "url" (else the project's link) */
static char s_expectSha[65];            /* the list's "sha256" of the package: the download checked by it */

static const char *world_url(int32_t w)
{
    if (w == kOriginals)
        return PROJECT_ORIGINALS_URL;
    if (s_zipUrl[0] && World_TagOf((WorldId)w) && strcmp(World_TagOf((WorldId)w), PROJECT_WORLD_DATA_TAG) == 0)
        return s_zipUrl;
    return w == WORLD_2627 ? PROJECT_WORLD_PACKAGE_URL : w == WORLD_8485 ? PROJECT_WORLD8485_PACKAGE_URL : "";
}

/* The world's mod: its slug, its folder in the player's mods folder (where a download goes), and the
 * one it is played from (the installer's, beside the game, or the player's: Mods_FolderOf). */
static void world_slug(int32_t w, char *out, uint32_t cap)
{
    snprintf(out, cap, "world%s", World_TagOf((WorldId)w));
}

static void world_dir(int32_t w, char *out, uint32_t cap)
{
    char slug[MODS_ID_MAX];
    world_slug(w, slug, sizeof slug);
    snprintf(out, cap, "%s/%s", Mods_Root(), slug);
}

static void world_played_dir(int32_t w, char *out, uint32_t cap)
{
    char slug[MODS_ID_MAX];
    world_slug(w, slug, sizeof slug);
    Mods_FolderOf(slug, out, cap);
}

/* The installed package's WORLD.ini (its mod's): what it says of its data. 0: none there. */
typedef struct {
    char fingerprint[40], structure[40], version[32];
    double serial;
} WorldIni;

static int32_t world_ini(int32_t w, WorldIni *out)
{
    char dir[1024], ini[1200], line[160];
    FILE *f;
    memset(out, 0, sizeof *out);
    if (!World_TagOf((WorldId)w))
        return 0;
    world_played_dir(w, dir, sizeof dir);
    snprintf(ini, sizeof ini, "%s/data_json/worlds/%s/WORLD.ini", dir, World_TagOf((WorldId)w));
    f = fopen(ini, "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        sscanf(line, " fingerprint = %39s", out->fingerprint);
        sscanf(line, " structure = %39s", out->structure);
        sscanf(line, " version = %31s", out->version);
        sscanf(line, " serial = %lf", &out->serial);
    }
    fclose(f);
    return 1;
}

static int32_t file_there(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

int32_t WorldFetch_State(int32_t w)
{
    char slug[MODS_ID_MAX], dir[1024], ini[1200];
    if (w == WORLD_9697)
        return WORLD_FETCH_ON;
    if (!World_TagOf((WorldId)w))
        return WORLD_FETCH_MISSING;
    world_slug(w, slug, sizeof slug);
    world_played_dir(w, dir, sizeof dir);
    snprintf(ini, sizeof ini, "%s/data_json/worlds/%s/WORLD.ini", dir, World_TagOf((WorldId)w));
    if (!file_there(ini))
        return World_Installed(w) ? WORLD_FETCH_ON : WORLD_FETCH_MISSING;   /* (an older setup's copy in the assets) */
    return Mods_IsOn(slug) ? WORLD_FETCH_ON : WORLD_FETCH_OFF;
}

/* The world's mod named in [mods] enabled, SWOS.ini saved, the mods read again. */
static void turn_on(int32_t w)
{
    char slug[MODS_ID_MAX];
    world_slug(w, slug, sizeof slug);
    if (!g_arcadeOpts)
        return;
    {
        const size_t n = strlen(slug);
        const char *list = g_arcadeOpts->mods, *p;
        int there = 0;
        for (p = list; (p = strstr(p, slug)) != NULL; p += n)
            if ((p == list || p[-1] == ',' || p[-1] == ' ') && (p[n] == '\0' || p[n] == ',' || p[n] == ' '))
                there = 1;
        if (!there) {
            const size_t used = strlen(list);
            if (used + n + 3 < sizeof g_arcadeOpts->mods)
                snprintf(g_arcadeOpts->mods + used, sizeof g_arcadeOpts->mods - used, "%s%s", used ? ", " : "", slug);
        }
    }
    if (g_arcadeIniPath)
        Settings_Save(g_arcadeOpts, g_arcadeIniPath);
    Mods_Reload();
    fprintf(stderr, "[world] %s: its mod %s turned on ([mods] enabled = %s)\n", World_TagOf((WorldId)w), slug,
            g_arcadeOpts->mods);
}

/* ---- the download ------------------------------------------------------------------------ */

#if defined(SWOS_HTTPS) && !defined(SWOS_WASM_BUILD)

#include "https_client.h"
#include "mbedtls/sha256.h"
#include "miniz_swos.h"
#include <SDL.h>
#ifdef SWOS_OGXBOX_BUILD
#include "swos_io.h"                    /* swos_user_dir */
#include "https_file.h"                 /* (its packages through the disk: not enough memory to hold one) */

static FILE    *s_pkg;                  /* the package's file, a piece of it in memory */
static uint32_t s_pkgSize, s_pkgAt, s_pkgHave;
static uint8_t *s_pkgBuf;
enum { kPkgBuf = 65536 };

static void package_path(char *out, uint32_t cap) { snprintf(out, cap, "%s/download.tmp", swos_user_dir()); }

/* miniz's reads: small ones (a head, a name) and a file's data, all in the order they lie in the package. */
static size_t package_read(void *opaque, mz_uint64 ofs, void *out, size_t n)
{
    size_t done = 0;
    (void)opaque;
    while (done < n && ofs + done < s_pkgSize) {
        const uint32_t at = (uint32_t)(ofs + done);
        if (at < s_pkgAt || at >= s_pkgAt + s_pkgHave) {
            s_pkgAt = at;
            s_pkgHave = 0;
            if (fseek(s_pkg, (long)at, SEEK_SET) != 0)
                break;
            s_pkgHave = (uint32_t)fread(s_pkgBuf, 1, kPkgBuf, s_pkg);
            if (!s_pkgHave)
                break;
        }
        size_t have = s_pkgAt + s_pkgHave - at;
        if (have > n - done)
            have = n - done;
        memcpy((uint8_t *)out + done, s_pkgBuf + (at - s_pkgAt), have);
        done += have;
    }
    return done;
}

static void package_close(int32_t drop)
{
    char path[1100];
    if (s_pkg)
        fclose(s_pkg);
    s_pkg = NULL;
    free(s_pkgBuf);
    s_pkgBuf = NULL;
    s_pkgSize = s_pkgAt = s_pkgHave = 0;
    if (drop) {
        package_path(path, sizeof path);
        remove(path);
    }
}
#endif

/* The downloaded package opened for reading. */
static int32_t package_open(mz_zip_archive *z, const HttpsReply *r)
{
    memset(z, 0, sizeof *z);
#ifdef SWOS_OGXBOX_BUILD
    if (!r->body) {
        char path[1100];
        package_close(0);
        package_path(path, sizeof path);
        s_pkg = fopen(path, "rb");
        s_pkgBuf = (uint8_t *)malloc(kPkgBuf);
        if (!s_pkg || !s_pkgBuf)
            return 0;
        fseek(s_pkg, 0, SEEK_END);
        s_pkgSize = (uint32_t)ftell(s_pkg);
        z->m_pRead = package_read;
        return mz_zip_reader_init(z, s_pkgSize, 0);
    }
#endif
    return mz_zip_reader_init_mem(z, r->body, r->length, 0);
}

static void make_dirs(const char *file)         /* every folder on the way to `file` */
{
    char tmp[1400];
    snprintf(tmp, sizeof tmp, "%s", file);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/' && p[-1] != ':') {
            *p = '\0';
            world_mkdir(tmp);
            *p = '/';
        }
}

static int32_t write_file(const char *path, const void *data, size_t size)
{
    FILE *f;
    make_dirs(path);
    f = fopen(path, "wb");
    if (!f)
        return -1;
    const size_t n = size ? fwrite(data, 1, size, f) : 0;
    return fclose(f) == 0 && n == size ? 0 : -1;
}

/* A name inside the package, safe to write under the mod's folder: no way up or out of it. */
static int32_t safe_name(const char *name)
{
    if (!name[0] || name[0] == '/' || strchr(name, '\\') || strchr(name, ':') || strstr(name, ".."))
        return 0;
    return 1;
}

/* Where a file of the package goes in the mod's folder `dir`, 1; a file that is none of the
 * world's, 0. `rel`: its name without the package's own folder. */
static int32_t place(const char *dir, const char *tag, const char *rel, char *path, uint32_t cap)
{
    if (!safe_name(rel))
        return 0;
    if (strcmp(rel, "mod.json") == 0)
        snprintf(path, cap, "%s/mod.json", dir);
    else if (strcmp(rel, "WORLD.ini") == 0 || strncmp(rel, "teams/", 6) == 0 || strncmp(rel, "competitions/", 13) == 0)
        snprintf(path, cap, "%s/data_json/worlds/%s/%s", dir, tag, rel);
    else if (strncmp(rel, "data/", 5) == 0)
        snprintf(path, cap, "%s/amiga/%s", dir, rel);
    else
        return 0;
    return 1;
}

static const char *rel_name(const char *name)   /* (the package's own folder left out) */
{
    const char *rel = strchr(name, '/');
    return rel ? rel + 1 : name;
}

/* The files under `path` that this install did not write (kept[n]: their paths), removed -- an
 * older package's that the new one no longer has. */
static void prune(const char *path, char **kept, int32_t n)
{
    DIR *d = opendir(path);
    struct dirent *e;
    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        char sub[1400];
        struct stat st;
        int32_t k;
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
        if (stat(sub, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            prune(sub, kept, n);
            rmdir(sub);                 /* (goes only when it is empty) */
            continue;
        }
        for (k = 0; k < n; k++)
            if (strcmp(kept[k], sub) == 0)
                break;
        if (k == n)
            remove(sub);
    }
    closedir(d);
}

/* The downloaded package unpacked as the world `w`'s mod, over the one there. 0, or -1 with
 * why[cap].
 *
 * Checked whole first, nothing written: a download that is no world's package leaves the one
 * installed as it is. Then file by file over the mod's folder, and what the new package no longer
 * has removed. Not the folder moved aside and a new one put in its place: Windows moves no folder
 * the game has a file open in, and an update of the world that is being played has (2026-12-07). */
static int32_t install(int32_t w, const HttpsReply *r, char *why, uint32_t cap)
{
    const char *tag = World_TagOf((WorldId)w);
    char dir[1024], path[1400], tagLine[32];
    mz_zip_archive z;
    int32_t files = 0, haveIni = 0, haveLeagues = 0, rightTag = 0, bad = 0, n = 0;
    char **kept;
    if (!package_open(&z, r)) {
        snprintf(why, cap, "THE DOWNLOAD IS NOT A PACKAGE");
        return -1;
    }
    world_dir(w, dir, sizeof dir);
    snprintf(tagLine, sizeof tagLine, "tag = %s", tag);
    const mz_uint count = mz_zip_reader_get_num_files(&z);
    for (mz_uint i = 0; i < count; i++) {           /* the check */
        mz_zip_archive_file_stat st;
        const char *rel;
        if (!mz_zip_reader_file_stat(&z, i, &st) || mz_zip_reader_is_file_a_directory(&z, i))
            continue;
        rel = rel_name(st.m_filename);
        if (strcmp(rel, "competitions/leagues.json") == 0)
            haveLeagues = 1;
        if (strcmp(rel, "WORLD.ini") == 0) {
            size_t got = 0;
            char *data = (char *)mz_zip_reader_extract_to_heap(&z, i, &got, 0);
            haveIni = data != NULL;
            for (size_t k = 0; data && k + strlen(tagLine) <= got; k++)
                if (memcmp(data + k, tagLine, strlen(tagLine)) == 0)
                    rightTag = 1;
            mz_free(data);
        }
    }
    if (!haveIni || !haveLeagues || !rightTag) {
        snprintf(why, cap, "%s", haveIni && !rightTag ? "THE PACKAGE IS FOR ANOTHER WORLD" : "THE DOWNLOAD IS NOT A WORLD PACKAGE");
        mz_zip_reader_end(&z);
        return -1;
    }
    kept = (char **)calloc((size_t)count + 2, sizeof *kept);
    for (mz_uint i = 0; kept && i < count && !bad; i++) {       /* the files */
        mz_zip_archive_file_stat st;
        size_t got = 0;
        void *data;
        if (!mz_zip_reader_file_stat(&z, i, &st) || mz_zip_reader_is_file_a_directory(&z, i))
            continue;
        if (!place(dir, tag, rel_name(st.m_filename), path, (uint32_t)sizeof path))
            continue;
        data = mz_zip_reader_extract_to_heap(&z, i, &got, 0);
        if (!data && st.m_uncomp_size)
            bad = 1;
        else if (write_file(path, data, got) != 0) {
            fprintf(stderr, "[world] %s: cannot write %s\n", tag, path);
            bad = 2;
        }
        mz_free(data);
        if (!bad && (kept[n] = strdup(path)) != NULL)
            n++;
        files++;
    }
    mz_zip_reader_end(&z);
    if (kept && !bad) {
        snprintf(path, sizeof path, "%s/amiga/data", dir);     /* (the Amiga's: which world its files are) */
        if (file_there(path)) {
            snprintf(path, sizeof path, "%s/amiga/data/WORLD", dir);
            if (write_file(path, tag, strlen(tag)) == 0 && (kept[n] = strdup(path)) != NULL)
                n++;
        }
        prune(dir, kept, n);
    }
    for (int32_t k = 0; kept && k < n; k++)
        free(kept[k]);
    if (!kept || bad) {
        free(kept);
        snprintf(why, cap, "%s", !kept ? "OUT OF MEMORY" : bad == 2 ? "COULD NOT WRITE TO THE MODS FOLDER" : "THE DOWNLOAD IS DAMAGED");
        return -1;
    }
    free(kept);
    fprintf(stderr, "[world] %s: its package installed as a mod, %d files in %s\n", tag, files, dir);
    return 0;
}

/* The originals' package unpacked into the player's originals/, a piece at a time (the dialog goes on
 * drawing: 563 files, 69 MB). 96/97's own is left out: it is the game's data, and the player has it from
 * the setup. Each one's mod.json, by which it is listed, is written after every other file: an
 * install that broke off lists none, and the download is offered again. */
static struct {
    mz_zip_archive z;
    int32_t  on, pass, files, all, lists;       /* pass 1 the files, 2 the mod.json */
    mz_uint  at, count;
} O;

/* The package's file i, when it is one of the originals': its name under originals/, *list a mod.json. */
static const char *original_file(mz_uint i, mz_zip_archive_file_stat *st, int32_t *list)
{
    static const char kRoot[] = MODS_ORIGINALS_DIR "/";
    const size_t root = sizeof kRoot - 1;
    if (!mz_zip_reader_file_stat(&O.z, i, st) || mz_zip_reader_is_file_a_directory(&O.z, i) ||
        strncmp(st->m_filename, kRoot, root) != 0)
        return NULL;
    const char *rel = st->m_filename + root, *file = strchr(rel, '/');
    if (!file || !safe_name(rel) || strncmp(rel, MODS_BASE_9697 "/", sizeof MODS_BASE_9697) == 0)
        return NULL;
    *list = strcmp(file, "/mod.json") == 0;
    return rel;
}

static void originals_end(void)
{
    if (O.on)
        mz_zip_reader_end(&O.z);
    memset(&O, 0, sizeof O);
}

/* 0, or -1 with why[cap]. */
static int32_t originals_begin(const HttpsReply *r, char *why, uint32_t cap)
{
    mz_zip_archive_file_stat st;
    int32_t list = 0;
    originals_end();
    if (!Mods_PlayerOriginals()[0]) {
        snprintf(why, cap, "NO FOLDER TO WRITE TO");
        return -1;
    }
    if (!package_open(&O.z, r)) {
        snprintf(why, cap, "THE DOWNLOAD IS NOT A PACKAGE");
        return -1;
    }
    O.on = 1;
    O.count = mz_zip_reader_get_num_files(&O.z);
    for (mz_uint i = 0; i < O.count; i++)
        if (original_file(i, &st, &list)) {
            O.all++;
            O.lists += list;
        }
    if (!O.lists) {
        snprintf(why, cap, "THE DOWNLOAD IS NOT THE ORIGINALS' PACKAGE");
        originals_end();
        return -1;
    }
    O.pass = 1;
    return 0;
}

/* The next files, for about a tenth of a second. 0 more to do, 1 all there, -1 with why[cap]. */
static int32_t originals_step(int32_t *percent, char *why, uint32_t cap)
{
    const uint32_t t0 = SDL_GetTicks();
    while (O.pass < 3) {
        mz_zip_archive_file_stat st;
        char path[1400];
        size_t got = 0;
        int32_t list = 0, bad = 0;
        if (O.at >= O.count) {
            O.at = 0;
            O.pass++;
            continue;
        }
        const mz_uint i = O.at++;
        const char *rel = original_file(i, &st, &list);
        if (!rel || list != (O.pass == 2))
            continue;
        void *data = mz_zip_reader_extract_to_heap(&O.z, i, &got, 0);
        snprintf(path, sizeof path, "%s/%s", Mods_PlayerOriginals(), rel);
        if (!data && st.m_uncomp_size)
            bad = 1;
        else if (write_file(path, data, got) != 0)
            bad = 2;
        mz_free(data);
        if (bad) {
            fprintf(stderr, "[seasons] originals: cannot %s %s\n", bad == 2 ? "write" : "unpack", path);
            snprintf(why, cap, "%s", bad == 2 ? "COULD NOT WRITE TO THE PLAYER'S FOLDER" : "THE DOWNLOAD IS DAMAGED");
            originals_end();
            return -1;
        }
        O.files++;
        if (SDL_GetTicks() - t0 >= 100) {
            *percent = O.files * 100 / O.all;
            return 0;
        }
    }
    fprintf(stderr, "[seasons] %d originals downloaded, %d files in %s\n", (int)O.lists, (int)O.files, Mods_PlayerOriginals());
    originals_end();
    return 1;
}

/* The dialog's step (MenuDialog_Progress): the request started, watched, then unpacked. */
static struct {
    int32_t w, phase;                   /* 0 to start, 1 downloading, 2 to unpack, 4 to read the world again, 3 done */
    char    why[64];
    HttpsReply reply;
} F;
static int32_t s_abandoned;             /* a download left running (CANCEL): its reply is dropped when it comes */
static uint32_t s_ticket;               /* (the download's request, Https_StartAsync) */

/* A test's file:// address (SWOS_WORLD_DATA_URL set): the file read into *r as a reply. 1 it was one. */
static int32_t test_file(const char *url, HttpsReply *r)
{
    FILE *f;
    long n;
    memset(r, 0, sizeof *r);
    if (!getenv("SWOS_WORLD_DATA_URL") || strncmp(url, "file://", 7) != 0)
        return 0;
    r->status = 404;
    if ((f = fopen(url + 7, "rb")) == NULL)
        return 1;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    r->body = (char *)malloc((size_t)n + 1);
    if (r->body && fread(r->body, 1, (size_t)n, f) == (size_t)n) {
        r->body[n] = '\0';
        r->length = (uint32_t)n;
        r->status = 200;
    }
    fclose(f);
    return 1;
}

static int32_t fetch_step(void *user, int32_t *percent, char *line, uint32_t cap)
{
    (void)user;
    if (F.phase == 0 && test_file(world_url(F.w), &F.reply)) {
        F.phase = 1;                    /* (a test's package: read, as if it had come) */
        *percent = 0;
        snprintf(line, cap, "CONNECTING TO THE SERVER");
        return 0;
    }
#ifdef SWOS_OGXBOX_BUILD
    if (F.phase == 0) {
        char path[1100];
        package_path(path, sizeof path);
        if (HttpsFile_Start(world_url(F.w), path) == 0)
            F.phase = 1;
        *percent = 0;
        snprintf(line, cap, "CONNECTING TO THE SERVER");
        return 0;
    }
#endif
    if (F.phase == 0) {
        if (s_abandoned) {              /* (the one cancelled before: let it end, drop what it brought) */
            HttpsReply stale;
            if (Https_TakeAsync(s_ticket, &stale)) {
                Https_Free(&stale);
                s_abandoned = 0;
            }
        }
        if (!s_abandoned && Https_StartAsync(world_url(F.w), NULL, &s_ticket) == 0)
            F.phase = 1;
        *percent = 0;
        snprintf(line, cap, "CONNECTING TO THE SERVER");
        return 0;
    }
    if (F.phase == 1) {
        uint32_t got = 0, total = 0;
#ifdef SWOS_OGXBOX_BUILD
        HttpsFile_Progress(&got, &total);
#else
        Https_Progress(&got, &total);
#endif
        if (total)
            *percent = (int32_t)((uint64_t)got * 100 / total);
        if (total)
            snprintf(line, cap, "DOWNLOADING %u.%u OF %u.%u MB", (unsigned)(got >> 20), (unsigned)((got & 0xFFFFF) * 10 >> 20),
                     (unsigned)(total >> 20), (unsigned)((total & 0xFFFFF) * 10 >> 20));
        else if (got)
            snprintf(line, cap, "DOWNLOADING %u.%u MB", (unsigned)(got >> 20), (unsigned)((got & 0xFFFFF) * 10 >> 20));
        else
            snprintf(line, cap, "CONNECTING TO THE SERVER");
#ifdef SWOS_OGXBOX_BUILD
        if (!F.reply.status && !HttpsFile_Take(&F.reply.status))
            return 0;
        if (F.reply.status != 200) {
#else
        if (!F.reply.status && !Https_TakeAsync(s_ticket, &F.reply))
            return 0;
        if (F.reply.status != 200 || !F.reply.body || !F.reply.length) {
#endif
            fprintf(stderr, "[world] %s: the download failed (%d) from %s\n", world_name(F.w),
                    (int)F.reply.status, world_url(F.w));
            snprintf(F.why, sizeof F.why, F.reply.status == HTTPS_EPROTO ? "IT COULD NOT BE KEPT" :
                     F.reply.status < 0 ? "NO CONNECTION TO THE SERVER" : "THE SERVER DID NOT SEND IT (%d)",
                     (int)F.reply.status);
            Https_Free(&F.reply);
            return -1;
        }
        F.phase = 2;
        *percent = 100;
        snprintf(line, cap, "INSTALLING");
        return 0;                       /* (INSTALLING is on the screen before the unpacking holds the frame) */
    }
    if (F.phase == 2 && s_expectSha[0]) {
        unsigned char sum[32];
        char hex[65];
#ifdef SWOS_OGXBOX_BUILD
        if (!F.reply.body) {
            char path[1100];
            unsigned char piece[4096];
            mbedtls_sha256_context sha;
            size_t n;
            package_path(path, sizeof path);
            FILE *f = fopen(path, "rb");
            mbedtls_sha256_init(&sha);
            mbedtls_sha256_starts(&sha, 0);
            while (f && (n = fread(piece, 1, sizeof piece, f)) > 0)
                mbedtls_sha256_update(&sha, piece, n);
            if (f)
                fclose(f);
            mbedtls_sha256_finish(&sha, sum);
            mbedtls_sha256_free(&sha);
        } else
#endif
        mbedtls_sha256((const unsigned char *)F.reply.body, F.reply.length, sum, 0);
        for (int32_t i = 0; i < 32; i++)
            snprintf(hex + i * 2, 3, "%02x", sum[i]);
        if (strcmp(hex, s_expectSha) != 0) {
            fprintf(stderr, "[world] %s: the download is not the list's package (sha256 %s, the list's %s)\n",
                    World_TagOf((WorldId)F.w), hex, s_expectSha);
            snprintf(F.why, sizeof F.why, "THE DOWNLOAD IS DAMAGED");
            Https_Free(&F.reply);
            return -1;
        }
    }
    if (F.phase == 2) {
        if (F.w == kOriginals) {
            int32_t rc = O.on ? 0 : originals_begin(&F.reply, F.why, (uint32_t)sizeof F.why);
            if (rc == 0)
                rc = originals_step(percent, F.why, (uint32_t)sizeof F.why);
            snprintf(line, cap, "INSTALLING");
            if (rc <= 0)
                return rc;
        } else if (install(F.w, &F.reply, F.why, (uint32_t)sizeof F.why) != 0) {
            return -1;
        }
        if ((int32_t)World_Current() == F.w) {      /* (the world that is played: read again, said first) */
            F.phase = 4;
            snprintf(line, cap, "LOADING %s", world_name(F.w));
            return 0;
        }
        F.phase = 3;
        *percent = 100;
        snprintf(line, cap, "DOWNLOADED AND INSTALLED");
        return 1;
    }
    if (F.phase == 4) {
        /* The new data in place of what the game holds of the old: away from the world, then to
         * it (a few seconds: under the dialog's line, not after it has gone). */
        extern int32_t WorldSwitch_To(const char *world, const char *season);
        char tag[16];
        snprintf(tag, sizeof tag, "%s", World_TagOf((WorldId)F.w));
        extern int32_t WorldSwitch_Borrow(const char *world, const char *season), WorldSwitch_Borrowed(void);
        int32_t (*const go)(const char *, const char *) =       /* (a career's own: still borrowed) */
            WorldSwitch_Borrowed() ? WorldSwitch_Borrow : WorldSwitch_To;
        go("9697", g_arcadeOpts ? g_arcadeOpts->season : "");
        go(tag, NULL);
        F.phase = 3;
        *percent = 100;
        snprintf(line, cap, "DOWNLOADED AND INSTALLED");
        return 1;
    }
    return 1;
}

/* The world's package downloaded and installed, its progress shown. 1 installed; 0 cancelled or failed
 * (said). */
static int32_t download(int32_t w)
{
    char title[48], text[200];
    memset(&F, 0, sizeof F);
    F.w = w;
    snprintf(title, sizeof title, "%s", world_name(w));
    snprintf(text, sizeof text, "%s from the " PROJECT_NAME " server.", world_name(w));
    const int32_t rc = MenuDialog_Progress(title, text, fetch_step, NULL);
#ifdef SWOS_OGXBOX_BUILD
    if (rc == 0 && F.phase == 1)
        HttpsFile_Cancel();
    originals_end();
    package_close(F.phase != 1);        /* (one still coming is the download's own to remove) */
#else
    if (rc == 0 && F.phase == 1)
        s_abandoned = 1;                /* (cancelled while it ran: the request ends by itself) */
    originals_end();                    /* (cancelled while it was unpacked) */
#endif
    Https_Free(&F.reply);
    if (rc < 0) {
        static const char *const ok[] = { "OK" };
        snprintf(text, sizeof text, "%s could not be downloaded.|%s.", world_name(w), F.why[0] ? F.why : "IT FAILED");
        MenuDialog_Show(title, text, ok, 1, 0);
    }
    return rc > 0;
}

static int32_t can_download(int32_t w) { return world_url(w)[0] != '\0'; }

#else
static int32_t download(int32_t w) { (void)w; return 0; }
static int32_t can_download(int32_t w) { (void)w; return 0; }
#endif

/* ---- what the menus ask ------------------------------------------------------------------ */

/* The installed world's data is the one this build was made for (or nothing says otherwise). */
static int32_t up_to_date(int32_t w)
{
    extern const char *WorldData2627_DataFingerprint(void);
    extern const char *WorldData8485_DataFingerprint(void);
    const char *want = w == WORLD_2627 ? WorldData2627_DataFingerprint() : w == WORLD_8485 ? WorldData8485_DataFingerprint() : "";
    extern const char *WorldData2627_DataStructure(void);
    WorldIni have;
    if (!want || !want[0])
        return 1;
    if (!world_ini(w, &have))
        return 1;                       /* (an older setup's copy in the assets: the setup's to update) */
    if (w == WORLD_2627 && have.structure[0] && strcmp(have.structure, WorldData2627_DataStructure()) == 0)
        return 1;                       /* (of this build's structure: its squads may be newer -- played) */
    return strcmp(have.fingerprint, want) == 0;
}

/* The world is on and wanted, its data another version's: the update offered, once a run. */
static void offer_update(int32_t w)
{
    static uint8_t asked[WORLD_COUNT];
    static const char *const buttons[] = { "DOWNLOAD NOW", "LATER" };
    char title[64], text[320];
    if (w <= 0 || w >= WORLD_COUNT || asked[w] || !can_download(w) || up_to_date(w))
        return;
    asked[w] = 1;
    snprintf(title, sizeof title, "Update %s", world_name(w));
    snprintf(text, sizeof text, "Your %s data is not the one this version of the game was made for.|"
             "The game can download and install it now. Until then a career in it may not play correctly.", world_name(w));
    if (MenuDialog_Show(title, text, buttons, 2, 0) == 0)
        download(w);
}

int32_t WorldFetch_Ready(int32_t w)
{
    const int32_t state = WorldFetch_State(w);
    char title[64], text[320];
    if (state == WORLD_FETCH_ON) {
        offer_update(w);
        return 1;
    }
    if (state == WORLD_FETCH_OFF) {
        /* There, its mod turned off by the player: asked, and only here, where the world is
         * wanted -- not at the start, and no word of updates while it is off (2026-12-07). */
        static const char *const buttons[] = { "TURN ON", "CANCEL" };
        snprintf(title, sizeof title, "%s is turned off", world_name(w));
        snprintf(text, sizeof text, "%s is installed, but turned off in MODS.|Turn it on to play it?", world_name(w));
        if (MenuDialog_Show(title, text, buttons, 2, 0) != 0)
            return 0;
        turn_on(w);
        if (WorldFetch_State(w) != WORLD_FETCH_ON)
            return 0;
        offer_update(w);
        return 1;
    }
    snprintf(title, sizeof title, "%s is not installed", world_name(w));
    if (!can_download(w)) {
        extern int32_t AssetsCheck_LaunchSetup(void);
        static const char *const buttons[] = { "LAUNCH SETUP", "OK" };
        snprintf(text, sizeof text, "Its data is not installed. Download the %s package, then add it in "
                 PROJECT_SETUP_NAME " and click Install.", world_name(w));
        if (MenuDialog_Show(title, text, buttons, 2, 1) == 0)
            AssetsCheck_LaunchSetup();
        return 0;
    }
    {
        static const char *const buttons[] = { "DOWNLOAD NOW", "CANCEL" };
        snprintf(text, sizeof text, "%s is a download of its own: its countries, leagues, cups and squads.|"
                 "The game can download and install it now. It takes a moment.", world_name(w));
        if (MenuDialog_Show(title, text, buttons, 2, 0) != 0)
            return 0;
    }
    if (!download(w))
        return 0;
    turn_on(w);
    return WorldFetch_State(w) == WORLD_FETCH_ON;
}

int32_t WorldFetch_CanUpdate(int32_t w) { return w != WORLD_9697 && can_download(w); }

int32_t WorldFetch_Update(int32_t w)
{
    if (!WorldFetch_CanUpdate(w) || !download(w))
        return 0;
    if (WorldFetch_State(w) != WORLD_FETCH_ON)
        turn_on(w);
    return 1;
}

int32_t WorldFetch_CanOriginals(void) { return can_download(kOriginals); }

int32_t WorldFetch_Originals(void)
{
    static const char *const buttons[] = { "DOWNLOAD NOW", "CANCEL" };
    if (!can_download(kOriginals) ||
        MenuDialog_Show(world_name(kOriginals), "The team databases SWOS itself was released with: V0.9, V1.0, V1.1, "
                        "95/96, 95/96 ECE and XBLA, and the MOON demo.|"
                        "The game can download and install them now. The download is 12 MB.", buttons, 2, 0) != 0)
        return 0;
    return download(kOriginals);
}

/* ---- newer data on the server (1.0) --------------------------------------------------------- */

#if defined(SWOS_HTTPS) && !defined(SWOS_WASM_BUILD)

#include <SDL.h>
#include "mjson.h"
#include "united_update.h"

static struct {
    char   world[16], version[32], fingerprint[40], structure[40], sha256[65], url[400], notes[300];
    double serial;
} s_list;
static SDL_atomic_t s_listFound;        /* 1: newer data of this build's structure is there (s_list) */
static int32_t s_listAsked;

static const char *list_url(void)
{
    const char *e = getenv("SWOS_WORLD_DATA_URL");      /* (a test's list) */
    return e && e[0] ? e : PROJECT_WORLD_DATA_LIST_URL;
}

static int world_check_main(void *user)
{
    const int32_t w = (int32_t)(intptr_t)user;
    extern const char *WorldData2627_DataStructure(void);
    HttpsReply r;
    WorldIni have;
    char *json;
    int32_t len, waited = 0, game;
    /* The game's own check first: a newer game brings the data made for it (Playa, 2026-12-14). */
    while ((game = Update_CheckState()) == 0 && waited < 300) {
        SDL_Delay(100);
        waited++;
    }
    if (game == 2) {
        fprintf(stderr, "[world] data check: a newer game is there -- its update first\n");
        return 0;
    }
    if (!test_file(list_url(), &r))
        Https_Request(list_url(), NULL, &r);
    if (r.status != 200 || !r.body || !r.length) {
        fprintf(stderr, "[world] data check: no list from the server (%d): %s\n", (int)r.status, list_url());
        Https_Free(&r);
        return 0;
    }
    len = (int32_t)r.length;
    json = (char *)malloc((size_t)len + 1);
    if (!json) {
        Https_Free(&r);
        return 0;
    }
    memcpy(json, r.body, (size_t)len);
    json[len] = '\0';
    Https_Free(&r);
    {
        double format = 0;
        memset(&s_list, 0, sizeof s_list);
        if (!mjson_get_number(json, len, "$.format", &format) || format != 1 ||
            !mjson_get_number(json, len, "$.serial", &s_list.serial) ||
            mjson_get_string(json, len, "$.world", s_list.world, (int)sizeof s_list.world) <= 0 ||
            mjson_get_string(json, len, "$.structure", s_list.structure, (int)sizeof s_list.structure) <= 0) {
            fprintf(stderr, "[world] data check: the server's list is not one (%s)\n", list_url());
            free(json);
            return 0;
        }
        mjson_get_string(json, len, "$.version", s_list.version, (int)sizeof s_list.version);
        mjson_get_string(json, len, "$.fingerprint", s_list.fingerprint, (int)sizeof s_list.fingerprint);
        mjson_get_string(json, len, "$.sha256", s_list.sha256, (int)sizeof s_list.sha256);
        mjson_get_string(json, len, "$.url", s_list.url, (int)sizeof s_list.url);
        mjson_get_string(json, len, "$.notes", s_list.notes, (int)sizeof s_list.notes);
        free(json);
    }
    world_ini(w, &have);
    if (strcmp(s_list.world, World_TagOf((WorldId)w)) != 0 || strcmp(s_list.structure, WorldData2627_DataStructure()) != 0) {
        fprintf(stderr, "[world] data check: the server's data %s %s (structure %s) is for another game version "
                "(this one's: %s %s) -- left\n", s_list.world, s_list.version, s_list.structure,
                World_TagOf((WorldId)w), WorldData2627_DataStructure());
        return 0;
    }
    if (s_list.serial <= have.serial || (s_list.fingerprint[0] && strcmp(s_list.fingerprint, have.fingerprint) == 0)) {
        fprintf(stderr, "[world] data check: up to date (%s, serial %.0f; the server's %s, %.0f)\n",
                have.version[0] ? have.version : "?", have.serial, s_list.version, s_list.serial);
        return 0;
    }
    fprintf(stderr, "[world] data check: version %s (serial %.0f) is there, the installed one is %s (%.0f)\n",
            s_list.version, s_list.serial, have.version[0] ? have.version : "older", have.serial);
    SDL_AtomicSet(&s_listFound, 1);
    return 0;
}

void WorldFetch_StartCheck(int32_t quiet)
{
    const char *off = getenv("SWOS_NO_UPDATE");
    const int32_t w = World_FromTag(PROJECT_WORLD_DATA_TAG);
    const char *turbo = getenv("SWOS_HARNESS_TURBO");  /* (a test rig's run: no network, no dialog) */
    if (quiet || (off && off[0] && off[0] != '0') || (turbo && turbo[0] == '1') || !list_url()[0] || w <= 0)
        return;
    {
        WorldIni have;
        if (WorldFetch_State(w) != WORLD_FETCH_ON || !world_ini(w, &have))
            return;                     /* (not installed, or off: nothing to update -- WorldFetch_Ready's) */
    }
    {
        SDL_Thread *t = SDL_CreateThread(world_check_main, "world-data-check", (void *)(intptr_t)w);
        if (t)
            SDL_DetachThread(t);
    }
}

void WorldFetch_MenuFrame(void)
{
    extern int32_t Menu_IsMainMenu(void);
    extern volatile uint16_t _gTextInputActive;
    extern int16_t _shortFire;
    extern void InputSDL_ClearKeyState(void);
    static const char *const ask[] = { "UPDATE NOW", "LATER" };
    const int32_t w = World_FromTag(PROJECT_WORLD_DATA_TAG);
    char title[64], text[600];
    extern int32_t CareerAutopilot_Active(void);
    extern uint16_t _gameType;
    if (_gameType != 0 /* GAME_TYPE_NO_GAME */)
        return;                         /* (a contest is on: its world is not read again under it -- later) */
    if (s_listAsked || !SDL_AtomicGet(&s_listFound) || !Menu_IsMainMenu() || _gTextInputActive || w <= 0 ||
        CareerAutopilot_Active())
        return;
    s_listAsked = 1;
    snprintf(title, sizeof title, "%s DATA", world_name(w));
    snprintf(text, sizeof text, "Version %s of the %s data is available: newer squads and teams.%s%s|"
             "Your careers keep playing.", s_list.version[0] ? s_list.version : "?", world_name(w),
             s_list.notes[0] ? "|" : "", s_list.notes);
    {
        const char *autoYes = getenv("SWOS_WORLD_DATA_URL") ? getenv("SWOS_UPDATE_AUTO") : NULL;   /* (a test's) */
        if ((autoYes && autoYes[0] == '1') || MenuDialog_Show(title, text, ask, 2, 0) == 0) {
            snprintf(s_zipUrl, sizeof s_zipUrl, "%s", s_list.url);
            snprintf(s_expectSha, sizeof s_expectSha, "%s", s_list.sha256);
            if (WorldFetch_Update(w))
                fprintf(stderr, "[world] data updated to %s\n", s_list.version);
            s_zipUrl[0] = s_expectSha[0] = '\0';
        } else
            fprintf(stderr, "[world] data update: later\n");
    }
    _shortFire = 0;                     /* (the dialog's last press is not the menu's) */
    InputSDL_ClearKeyState();
}

#else
void WorldFetch_StartCheck(int32_t quiet) { (void)quiet; }
void WorldFetch_MenuFrame(void) {}
#endif

#elif defined(SWOS_SDL_BUILD)
void WorldFetch_StartCheck(int32_t quiet) { (void)quiet; }
void WorldFetch_MenuFrame(void) {}
int32_t WorldFetch_Ready(int32_t w) { (void)w; return 0; }     /* (SWOS_WORLDS=0: no other world) */
#endif /* SWOS_SDL_BUILD && SWOS_WORLDS */
