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
 *     (WorldFetch_Update, src/assets_check.c).
 *
 * The package: <any folder>/mod.json, WORLD.ini, teams/, competitions/ (the PC game's) and data/
 * (the Amiga's team files). As a mod:
 *
 *   mods/world<tag>/mod.json
 *   mods/world<tag>/data_json/worlds/<tag>/   WORLD.ini, teams/, competitions/
 *   mods/world<tag>/amiga/data/               data/'s files, and WORLD naming the world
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

static const char *world_name(int32_t w)
{
    return w == WORLD_2627 ? "World 2026-27" : w == WORLD_8485 ? "Europe 1984-85" : "the world";
}

static const char *world_url(int32_t w)
{
    return w == WORLD_2627 ? PROJECT_WORLD_PACKAGE_URL : w == WORLD_8485 ? PROJECT_WORLD8485_PACKAGE_URL : "";
}

/* The world's mod: its slug, and its folder in the player's mods folder. */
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
    world_dir(w, dir, sizeof dir);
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
    {   /* (said on the screen: the game did it by itself) */
        extern void Platform_ShowNote(const char *text);
        char note[96];
        snprintf(note, sizeof note, "%s turned on", world_name(w));
        Platform_ShowNote(note);
    }
}

/* ---- the download ------------------------------------------------------------------------ */

#if defined(SWOS_HTTPS) && !defined(SWOS_WASM_BUILD)

#include "https_client.h"
#include "miniz_swos.h"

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

static void remove_tree(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL) {
                char sub[1400];
                if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
                    continue;
                snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
                remove_tree(sub);
            }
            closedir(d);
        }
        rmdir(path);
    } else
        remove(path);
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

/* The package `zip[size]` unpacked as the world `w`'s mod, in place of the one there. 0, or -1
 * with why[cap]. */
static int32_t install(int32_t w, const void *zip, size_t size, char *why, uint32_t cap)
{
    const char *tag = World_TagOf((WorldId)w);
    char dir[1024], fresh[1040], old[1040], path[1400], tagLine[32];
    mz_zip_archive z;
    int32_t files = 0, haveIni = 0, haveLeagues = 0, rightTag = 0, bad = 0;
    memset(&z, 0, sizeof z);
    if (!mz_zip_reader_init_mem(&z, zip, size, 0)) {
        snprintf(why, cap, "THE DOWNLOAD IS NOT A PACKAGE");
        return -1;
    }
    world_dir(w, dir, sizeof dir);
    snprintf(fresh, sizeof fresh, "%s.new", dir);
    snprintf(old, sizeof old, "%s.old", dir);
    remove_tree(fresh);
    remove_tree(old);
    snprintf(tagLine, sizeof tagLine, "tag = %s", tag);
    const mz_uint count = mz_zip_reader_get_num_files(&z);
    for (mz_uint i = 0; i < count && !bad; i++) {
        mz_zip_archive_file_stat st;
        const char *rel;
        size_t got = 0;
        void *data;
        if (!mz_zip_reader_file_stat(&z, i, &st) || mz_zip_reader_is_file_a_directory(&z, i))
            continue;
        rel = strchr(st.m_filename, '/');       /* (the package's own folder left out) */
        rel = rel ? rel + 1 : st.m_filename;
        if (!safe_name(rel))
            continue;
        if (strcmp(rel, "mod.json") == 0)
            snprintf(path, sizeof path, "%s/mod.json", fresh);
        else if (strcmp(rel, "WORLD.ini") == 0 || strncmp(rel, "teams/", 6) == 0 || strncmp(rel, "competitions/", 13) == 0)
            snprintf(path, sizeof path, "%s/data_json/worlds/%s/%s", fresh, tag, rel);
        else if (strncmp(rel, "data/", 5) == 0)
            snprintf(path, sizeof path, "%s/amiga/%s", fresh, rel);
        else
            continue;
        data = mz_zip_reader_extract_to_heap(&z, i, &got, 0);
        if (!data && st.m_uncomp_size) {
            bad = 1;
            break;
        }
        if (strcmp(rel, "WORLD.ini") == 0) {
            haveIni = 1;
            for (size_t k = 0; data && k + strlen(tagLine) <= got; k++)
                if (memcmp((const char *)data + k, tagLine, strlen(tagLine)) == 0)
                    rightTag = 1;
        }
        if (strcmp(rel, "competitions/leagues.json") == 0)
            haveLeagues = 1;
        if (write_file(path, data, got) != 0)
            bad = 2;
        mz_free(data);
        files++;
    }
    mz_zip_reader_end(&z);
    if (bad || !haveIni || !haveLeagues || !rightTag) {
        snprintf(why, cap, "%s", bad == 2 ? "COULD NOT WRITE TO THE MODS FOLDER"
                               : bad ? "THE DOWNLOAD IS DAMAGED"
                               : !rightTag && haveIni ? "THE PACKAGE IS ANOTHER WORLD'S" : "THE DOWNLOAD IS NOT A WORLD'S PACKAGE");
        remove_tree(fresh);
        return -1;
    }
    snprintf(path, sizeof path, "%s/amiga/data/WORLD", fresh);     /* (the Amiga's: which world its files are) */
    if (file_there(path) == 0) {
        char amiga[1400];
        snprintf(amiga, sizeof amiga, "%s/amiga/data", fresh);
        if (file_there(amiga))
            write_file(path, tag, strlen(tag));
    }
    if (file_there(dir) && rename(dir, old) != 0) {     /* the one there aside, the new one in, then it goes */
        snprintf(why, cap, "COULD NOT REPLACE THE WORLD'S FOLDER");
        remove_tree(fresh);
        return -1;
    }
    if (rename(fresh, dir) != 0) {
        rename(old, dir);
        snprintf(why, cap, "COULD NOT WRITE TO THE MODS FOLDER");
        remove_tree(fresh);
        return -1;
    }
    remove_tree(old);
    fprintf(stderr, "[world] %s: its package installed as a mod, %d files in %s\n", tag, files, dir);
    return 0;
}

/* The dialog's step (MenuDialog_Progress): the request started, watched, then unpacked. */
static struct {
    int32_t w, phase;                   /* 0 to start, 1 downloading, 2 to unpack, 3 done */
    char    why[64];
    HttpsReply reply;
} F;
static int32_t s_abandoned;             /* a download left running (CANCEL): its reply is dropped when it comes */

static int32_t fetch_step(void *user, int32_t *percent, char *line, uint32_t cap)
{
    (void)user;
    if (F.phase == 0) {
        if (s_abandoned) {              /* (the one cancelled before: let it end, drop what it brought) */
            HttpsReply stale;
            if (Https_PollAsync(&stale)) {
                Https_Free(&stale);
                s_abandoned = 0;
            }
        }
        if (!s_abandoned && Https_RequestAsync(world_url(F.w), NULL) == 0)
            F.phase = 1;
        *percent = 0;
        snprintf(line, cap, "CONNECTING TO THE SERVER");
        return 0;
    }
    if (F.phase == 1) {
        uint32_t got = 0, total = 0;
        Https_Progress(&got, &total);
        if (total)
            *percent = (int32_t)((uint64_t)got * 100 / total);
        if (total)
            snprintf(line, cap, "DOWNLOADING %u.%u OF %u.%u MB", (unsigned)(got >> 20), (unsigned)((got & 0xFFFFF) * 10 >> 20),
                     (unsigned)(total >> 20), (unsigned)((total & 0xFFFFF) * 10 >> 20));
        else if (got)
            snprintf(line, cap, "DOWNLOADING %u.%u MB", (unsigned)(got >> 20), (unsigned)((got & 0xFFFFF) * 10 >> 20));
        else
            snprintf(line, cap, "CONNECTING TO THE SERVER");
        if (!Https_PollAsync(&F.reply))
            return 0;
        if (F.reply.status != 200 || !F.reply.body || !F.reply.length) {
            fprintf(stderr, "[world] %s: the download failed (%d) from %s\n", World_TagOf((WorldId)F.w),
                    (int)F.reply.status, world_url(F.w));
            snprintf(F.why, sizeof F.why, F.reply.status < 0 ? "NO CONNECTION TO THE SERVER" : "THE SERVER DID NOT SEND IT (%d)",
                     (int)F.reply.status);
            Https_Free(&F.reply);
            return -1;
        }
        F.phase = 2;
        *percent = 100;
        snprintf(line, cap, "INSTALLING");
        return 0;                       /* (INSTALLING is on the screen before the unpacking holds the frame) */
    }
    if (F.phase == 2) {
        const int32_t rc = install(F.w, F.reply.body, F.reply.length, F.why, (uint32_t)sizeof F.why);
        Https_Free(&F.reply);
        if (rc != 0)
            return -1;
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
    if (rc == 0 && F.phase == 1)
        s_abandoned = 1;                /* (cancelled while it ran: the request ends by itself) */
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

int32_t WorldFetch_Ready(int32_t w)
{
    const int32_t state = WorldFetch_State(w);
    char title[64], text[320];
    if (state == WORLD_FETCH_ON)
        return 1;
    if (state == WORLD_FETCH_OFF) {     /* (there, only off: on, nothing asked) */
        turn_on(w);
        return WorldFetch_State(w) == WORLD_FETCH_ON;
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
    turn_on(w);
    return 1;
}

#endif /* SWOS_SDL_BUILD && SWOS_WORLDS */
