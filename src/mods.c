/*
 * mods.c -- the enabled mods (include/mods.h, docs/MODS.md §8.1).
 *
 * This file keeps the list; the overlay itself is where each target resolves a data file:
 * swos_data_path() on SDL (src/swos_io.c), make_read_path() on the Amiga (src/resload.c).
 *
 * The Amiga does not parse mod.json -- JSON on a 68k is slow and the manifest is for the
 * installers -- so its list is the drawer's data/MODS, which OpenSWOS Setup writes only with
 * mods whose targets include the Amiga. "changes" is taken from the same file: an id with
 * a '*' after it is not cosmetic.
 */
#include "mods.h"
#include "mod_api.h"     /* ModDef: a mod that keeps a career's state (Mods_NeedsRestart) */
#include "project_identity.h"   /* PROJECT_STATIC_MODS */

#include <string.h>

/* The Amiga m68k <string.h> is partial (memcpy, not strcmp): its prototype, as cal_label.c
 * gives it; the symbol is src/swos_io.c's. */
#if defined(__m68k__) || defined(__amigaos__) || defined(__amigaos4__)
extern int strcmp(const char *a, const char *b);
#else
#include <stdio.h>
#endif

static char    s_ids[MODS_MAX][MODS_ID_MAX];
static char    s_names[MODS_MAX][48];
static char    s_uuids[MODS_MAX][40];
static uint8_t s_canonical[MODS_MAX];
static uint8_t s_static[MODS_MAX];          /* PROJECT_STATIC_MODS: on for good, not listed */
static uint8_t s_cosmetic[MODS_MAX];
static uint8_t s_online[MODS_MAX];          /* must be alike online: "gameplay" or "data" */
static char    s_versions[MODS_MAX][24];
static uint32_t s_fileHash[MODS_MAX];
static uint8_t s_jagSprites[MODS_MAX];      /* "sprites": "jaguar" */
static int8_t  s_kitSwitch[MODS_MAX];       /* its "kit_shading" setting's default, -1 none */
static char    s_slots[MODS_MAX][16];       /* "slot": one on at a time */
static uint8_t s_offline[MODS_MAX];         /* "online": false */
static int32_t s_count;

int32_t Mods_Count(void) { return s_count; }
const char *Mods_Id(int32_t i) { return i >= 0 && i < s_count ? s_ids[i] : ""; }
const char *Mods_Uuid(int32_t i) { return i >= 0 && i < s_count ? s_uuids[i] : ""; }
int32_t Mods_IsCanonical(int32_t i) { return i >= 0 && i < s_count && s_canonical[i]; }
const char *Mods_Slot(int32_t i) { return i >= 0 && i < s_count ? s_slots[i] : ""; }
int32_t Mods_OfflineOnly(char *names, uint32_t cap)
{
#ifndef SWOS_SDL_BUILD
    (void)names; (void)cap;
    return 0;                           /* (the Amiga reads no manifest: no "online") */
#else
    int32_t n = 0;
    uint32_t at = 0;
    if (names && cap)
        names[0] = '\0';
    for (int32_t i = 0; i < s_count; i++) {
        if (!s_offline[i] && !(s_online[i] && strncmp(s_ids[i], "world", 5) != 0))
            continue;
        if (names && at + 2 < cap) {
            int w = snprintf(names + at, cap - at, "%s%s", n ? ", " : "", s_names[i]);
            at = w > 0 && (uint32_t)w < cap - at ? at + (uint32_t)w : cap - 1;
        }
        n++;
    }
    return n;
#endif
}
int32_t Mods_IsStatic(int32_t i) { return i >= 0 && i < s_count && s_static[i]; }
int32_t Mods_CountListed(void)
{
    int32_t n = 0;
    for (int32_t i = 0; i < s_count; i++)
        n += !s_static[i];
    return n;
}
int32_t Mods_IsOn(const char *slug)
{
    for (int32_t i = 0; i < s_count; i++)
        if (strcmp(s_ids[i], slug) == 0)
            return 1;
    return 0;
}
int32_t Mods_ChangesMatch(const char *slug)
{
    for (int32_t i = 0; i < s_count; i++)
        if (strcmp(s_ids[i], slug) == 0)
#ifdef SWOS_SDL_BUILD
            return s_online[i] != 0;
#else
            return 1;
#endif
    return 0;
}

#ifdef SWOS_SDL_BUILD
static uint32_t fnv(uint32_t h, const void *data, uint32_t n)
{
    const uint8_t *p = (const uint8_t *)data;
    for (uint32_t i = 0; i < n; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

uint32_t Mods_OnlineSignature(char *names, uint32_t cap)
{
    /* in uuid order, so the order the mods are listed in does not matter */
    int32_t order[MODS_MAX], n = 0;
    for (int32_t i = 0; i < s_count; i++)
        /* (never a world's own mod -- world2627, world8485: online is 96/97 original whatever either
         *  player has (menus.c MultiplayerMenuSelected), and the handshake compares the world played
         *  on its own. Until 2026-12-10 the world being played counted, so two players whose online
         *  stayed in World 2026-27 with two versions of its package were refused as "YOUR MODS ARE
         *  DIFFERENT", Playa) */
        if (s_online[i] && strncmp(s_ids[i], "world", 5) != 0) {
            int32_t k = n++;
            while (k > 0 && strcmp(s_uuids[order[k - 1]], s_uuids[i]) > 0) {
                order[k] = order[k - 1];
                k--;
            }
            order[k] = i;
        }
    if (names && cap)
        names[0] = '\0';
    if (!n)
        return 0;
    uint32_t h = 2166136261u, used = 0;
    for (int32_t k = 0; k < n; k++) {
        const int32_t i = order[k];
        h = fnv(h, s_uuids[i], (uint32_t)strlen(s_uuids[i]) + 1);
        h = fnv(h, s_versions[i], (uint32_t)strlen(s_versions[i]) + 1);
        h = fnv(h, &s_fileHash[i], sizeof s_fileHash[i]);
        if (names && used + 1 < cap)
            used += (uint32_t)snprintf(names + used, cap - used, "%s%s %s", k ? ", " : "",
                                       s_names[i][0] ? s_names[i] : s_ids[i], s_versions[i]);
    }
    return h ? h : 1;
}
const char *Mods_JaguarSprites(void)
{
    for (int32_t i = 0; i < s_count; i++)
        if (s_jagSprites[i])
            return s_ids[i];
    return NULL;
}
/* That mod's "kit_shading" switch: its default (1 on, 0 off), -1 when it has none. */
int32_t Mods_JaguarKitSwitch(void)
{
    for (int32_t i = 0; i < s_count; i++)
        if (s_jagSprites[i])
            return s_kitSwitch[i];
    return -1;
}
#else
/* (the Amiga plays no online match) */
uint32_t Mods_OnlineSignature(char *names, uint32_t cap)
{
    if (names && cap)
        names[0] = '\0';
    return 0;
}
#endif

/* The next id in `p` (separated by commas, spaces, tabs, new lines), into `out`; returns
 * where the scan stopped, or NULL at the end. An id with anything but letters, digits, '-'
 * and '_' is skipped (it names a folder: no '/', no '..'). `*star`: a '*' followed it. */
#ifdef SWOS_SDL_BUILD
#include <dirent.h>
#include <stdlib.h>
#include <sys/stat.h>
/* Every file under a mod's folder, in name order: its path and its bytes (the online
 * signature's; a copy edited by hand, or half updated, is another mod). */
static int name_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* (the paths and the file's bytes in one buffer of their own, not on the stack: a folder within a
 * folder took 14 KB each, and a world's mod, five deep, was more than the original Xbox's 64 KB --
 * the start crashed. `path`: the mod's folder and what is below it, `at` where that begins.) */
enum { HASH_PATH = 1300, HASH_BUF = 8192 };

static uint32_t hash_below(char *path, uint32_t at, uint8_t *buf, uint32_t h)
{
    const uint32_t len = (uint32_t)strlen(path);
    DIR *d = opendir(path);
    if (!d)
        return h;
    char **names = (char **)malloc(512 * sizeof *names);
    int32_t n = 0;
    struct dirent *e;
    while (names && (e = readdir(d)) != NULL && n < 512)
        if (e->d_name[0] != '.' && (names[n] = strdup(e->d_name)) != NULL)
            n++;
    closedir(d);
    if (n)
        qsort(names, (size_t)n, sizeof names[0], name_cmp);
    for (int32_t i = 0; i < n; i++) {
        struct stat st;
        snprintf(path + len, HASH_PATH - len, "/%s", names[i]);
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            h = hash_below(path, at, buf, h);
        } else {
            FILE *f = fopen(path, "rb");
            h = fnv(h, path + at, (uint32_t)strlen(path + at) + 1);
            if (f) {
                size_t got;
                while ((got = fread(buf, 1, HASH_BUF, f)) > 0)
                    h = fnv(h, buf, (uint32_t)got);
                fclose(f);
            }
        }
        free(names[i]);
    }
    free(names);
    path[len] = '\0';
    return h;
}

static uint32_t hash_tree(const char *root, uint32_t h)
{
    char *path = (char *)malloc(HASH_PATH + HASH_BUF);
    if (!path)
        return h;
    snprintf(path, HASH_PATH, "%s", root);
    h = hash_below(path, (uint32_t)strlen(path) + 1, (uint8_t *)path + HASH_PATH, h);
    free(path);
    return h;
}
#endif

static const char *next_id(const char *p, char *out, uint32_t cap, int *star)
{
    for (;;) {
        while (*p == ',' || *p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            p++;
        if (!*p)
            return NULL;
        uint32_t n = 0;
        int ok = 1;
        *star = 0;
        while (*p && *p != ',' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
            const char c = *p++;
            if (c == '*') { *star = 1; continue; }
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '-' || c == '_'))
                ok = 0;
            if (n + 1 < cap)
                out[n++] = c;
            else
                ok = 0;
        }
        out[n] = '\0';
        if (ok && n)
            return p;
#ifdef SWOS_SDL_BUILD
        if (n)                          /* (said, not skipped in silence: a DLC's long slug) */
            fprintf(stderr, "[mods] \"%s...\": not a mod's name -- letters, digits, '-' and '_', at most %u "
                            "(MODS_ID_MAX): left out\n", out, (unsigned)(cap - 1));
#endif
    }
}

/* A slug PROJECT_STATIC_MODS names: part of this game, on for good, not listed. */
int32_t Mods_SlugIsStatic(const char *slug)
{
    char x[MODS_ID_MAX];
    int star;
    for (const char *p = PROJECT_STATIC_MODS; (p = next_id(p, x, sizeof x, &star)) != NULL;)
        if (strcmp(x, slug) == 0)
            return 1;
    return 0;
}

static int slug_listed(const char *list, const char *slug)
{
    char x[MODS_ID_MAX];
    int star;
    for (const char *p = list; (p = next_id(p, x, sizeof x, &star)) != NULL;)
        if (strcmp(x, slug) == 0)
            return 1;
    return 0;
}

#ifndef PROJECT_HIDDEN_MODS
#define PROJECT_HIDDEN_MODS ""          /* (a fork's: include/project_identity.h) */
#endif
/* A canonical mod PROJECT_HIDDEN_MODS names: not in this game -- never listed, never on. */
static int32_t slug_hidden(const char *slug) { return slug_listed(PROJECT_HIDDEN_MODS, slug); }

#ifndef PROJECT_UNLISTED_MODS
#define PROJECT_UNLISTED_MODS ""        /* (a fork's: include/project_identity.h) */
#endif
/* A canonical mod PROJECT_UNLISTED_MODS names: in the game, but the game's own to turn on -- never
 * listed, and [mods] enabled does not turn it on. The arcade cabinet does (Mods_SetCabinet: main.c
 * puts its mod first in the list for that run). */
static int32_t s_cabinet;
void Mods_SetCabinet(int32_t on) { s_cabinet = on; }
static int32_t slug_unlisted(const char *slug) { return slug_listed(PROJECT_UNLISTED_MODS, slug); }

/* A canonical mod's default in this game: off when PROJECT_OFF_MODS names it, on when
 * PROJECT_DEFAULT_MODS does, else its manifest's "default". */
static int fork_default(const char *slug, int manifest)
{
    if (slug_listed(PROJECT_OFF_MODS, slug))
        return 0;
    return manifest || slug_listed(PROJECT_DEFAULT_MODS, slug);
}

static int known(const char *id)
{
    for (int32_t i = 0; i < s_count; i++)
        if (strcmp(s_ids[i], id) == 0)
            return 1;
    return 0;
}

#ifdef SWOS_SDL_BUILD

#include <stdlib.h>
#include <sys/stat.h>
#include <dirent.h>
#ifndef SWOS_OGXBOX_BUILD
#include <unistd.h>             /* rmdir (an older version's mod folder: remove_tree) */
#endif
#include "mjson.h"
#include "swos_io.h"

static char s_root[1024];
static char s_dirs[MODS_MAX][1100];

const char *Mods_Dir(int32_t i) { return i >= 0 && i < s_count ? s_dirs[i] : ""; }
const char *Mods_Root(void) { return s_root; }

const char *Mods_PlayerOriginals(void)
{
    static char dir[1100];
    if (!swos_user_dir()[0])
        return "";
    snprintf(dir, sizeof dir, "%s/%s", swos_user_dir(), MODS_ORIGINALS_DIR);
    return dir;
}

/* The player's mods folder: SWOS_MODS, else the user folder's mods/, else mods/ (Mods_Init). */
static void set_root(void)
{
    const char *env = getenv("SWOS_MODS");
    if (env && env[0])
        snprintf(s_root, sizeof s_root, "%s", env);
    else if (swos_user_dir()[0])
        snprintf(s_root, sizeof s_root, "%s/mods", swos_user_dir());
    else
        snprintf(s_root, sizeof s_root, "mods");
}

/* The player's folder is the canonical mods' own: the user folder is the game's (the original
 * Xbox: "."), so "./mods" is "mods". A mod there is one mod, canonical -- read once, not a second
 * time as a DLC whose uuid is then "a canonical mod's" (its own) and left out. */
static int root_is_canonical(void)
{
    const char *a = s_root, *b = MODS_CANONICAL_DIR;
    while (a[0] == '.' && a[1] == '/')
        a += 2;
    while (b[0] == '.' && b[1] == '/')
        b += 2;
    size_t na = strlen(a), nb = strlen(b);
    while (na && a[na - 1] == '/')
        na--;
    while (nb && b[nb - 1] == '/')
        nb--;
    return na == nb && strncmp(a, b, na) == 0;
}

static char *slurp(const char *path, int *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    char *buf = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        const long n = ftell(f);
        if (n > 0 && n < 65536 && fseek(f, 0, SEEK_SET) == 0 && (buf = (char *)malloc((size_t)n + 1)) != NULL) {
            if (fread(buf, 1, (size_t)n, f) == (size_t)n) {
                buf[n] = '\0';
                *len = (int)n;
            } else {
                free(buf);
                buf = NULL;
            }
        }
    }
    fclose(f);
    return buf;
}

/* Whether the manifest's `targets` names `want`. */
static int has_target(const char *json, int len, const char *want)
{
    char t[16];
    for (int i = 0; i < 8; i++) {
        char key[16];
        snprintf(key, sizeof key, "$.targets[%d]", i);
        if (mjson_get_string(json, len, key, t, (int)sizeof t) < 0)
            return 0;
        if (strcmp(t, want) == 0)
            return 1;
    }
    return 0;
}

/* A UUID's text form, 8-4-4-4-12 hex digits. */
static int uuid_ok(const char *u)
{
    for (int i = 0; i < 36; i++) {
        const char c = u[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return 0;
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
            return 0;
        }
    }
    return u[36] == '\0';
}

/* The canonical mods: those in the game's own mods/ folder (include/mods.h). */
static struct { char id[MODS_ID_MAX]; char uuid[40]; uint8_t byDefault, cosmetic; } s_canon[MODS_MAX];

/* A rig is running (--replay-test, --srp-resim, --career-golden): it proves the original game, so
 * a canonical mod that is on by default is on only if it changes nothing but the picture; one
 * the run names itself (--mods) is still on (docs/MODS.md §26). */
static int32_t s_rig;
void Mods_SetRig(int32_t on) { s_rig = on; }
int32_t Mods_IsRig(void) { return s_rig; }
static int32_t s_canonCount;

static int in_list(const char *list, const char *id)
{
    char x[MODS_ID_MAX];
    int star;
    for (const char *p = list; p && (p = next_id(p, x, sizeof x, &star)) != NULL;)
        if (strcmp(x, id) == 0) return 1;
    return 0;
}

static int uuid_taken(const char *u)
{
    for (int32_t i = 0; i < s_count; i++)
        if (strcmp(s_uuids[i], u) == 0) return 1;
    return 0;
}

/* A world's data in the mod folder `dir` (slug "world<tag>"): its WORLD.ini's serial -- when it was
 * sealed -- and structure. 0: none there. */
static double world_serial(const char *dir, const char *slug, char *structure, uint32_t cap)
{
    char path[1300], line[160], st[40] = "";
    double serial = 0;
    FILE *f;
    snprintf(path, sizeof path, "%s/data_json/worlds/%s/WORLD.ini", dir, slug + 5);
    f = fopen(path, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            sscanf(line, " structure = %39s", st);
            sscanf(line, " serial = %lf", &serial);
        }
        fclose(f);
    }
    snprintf(structure, cap, "%s", st);
    return serial;
}

/* The folder of the mod `slug`: beside the game, else the player's. A world can be in both -- the
 * installer brings its data beside the game, the game's data update writes to the player's folder --
 * and the newer data is the one played, when it is of the same structure (what this build plays). Until
 * 2026-12-17 the one beside the game always was: an update was downloaded, offered again, never played. */
void Mods_FolderOf(const char *slug, char *out, uint32_t cap)
{
    char own[1100], player[1100], a[40], b[40];
    struct stat st;
    snprintf(own, sizeof own, "%s/%s", MODS_CANONICAL_DIR, slug);
    snprintf(player, sizeof player, "%s/%s", s_root, slug);
    int usePlayer = stat(own, &st) != 0 || !S_ISDIR(st.st_mode);
    if (!usePlayer && !root_is_canonical() && strncmp(slug, "world", 5) == 0 && slug[5]) {
        const double so = world_serial(own, slug, a, (uint32_t)sizeof a);
        const double sp = world_serial(player, slug, b, (uint32_t)sizeof b);
        usePlayer = sp > so && a[0] && strcmp(a, b) == 0;
    }
    snprintf(out, cap, "%s", usePlayer ? player : own);
}

/* What a mod's folder and manifest say (`info`), or why it cannot be a mod (the return: "" when
 * it can). The checks the loader and the MODS screen share. */
static const char *read_manifest(const char *dir, int canonical, ModInfo *info)
{
    char manifest[1200], changes[16] = "";
    struct stat st;
    int len = 0, b = 0;
    info->canonical = (uint8_t)canonical;
    if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode))
        return "no folder";
    snprintf(manifest, sizeof manifest, "%s/mod.json", dir);
    char *json = slurp(manifest, &len);
    if (!json)
        return "no mod.json in its folder";
    if (mjson_get_string(json, len, "$.name", info->name, (int)sizeof info->name) < 0)
        snprintf(info->name, sizeof info->name, "%s", info->slug);
    if (mjson_get_string(json, len, "$.version", info->version, (int)sizeof info->version) < 0)
        info->version[0] = '\0';
    if (mjson_get_string(json, len, "$.changes", changes, (int)sizeof changes) < 0)
        changes[0] = '\0';
    /* What it changes: "cosmetic" (how it looks), "modes" (matches of its own, a normal one
     * untouched), "career" (careers and their saves) never matter online; "gameplay" (how a
     * match plays) and "data" (the teams, the world it plays with) must be alike in both
     * players' games (Mods_OnlineSignature) -- and a mod that says nothing is not assumed
     * harmless. Canonical or not: the build's own mods can be on in one game and off in the
     * other. */
    snprintf(info->changes, sizeof info->changes, "%s", changes[0] ? changes : "gameplay");
    if (mjson_get_string(json, len, "$.sprites", info->sprites, (int)sizeof info->sprites) < 0)
        info->sprites[0] = '\0';
    {   /* a sprite set with ONE switch, "kit_shading" among its settings (main.c, docs/JAGUAR.md) */
        const char *sa;
        int sal, so = 0, sko, skl, svo, svl, svt;
        info->kitSwitch = -1;
        if (mjson_find(json, len, "$.settings", &sa, &sal) == MJSON_TOK_ARRAY)
            while ((so = mjson_next(sa, sal, so, &sko, &skl, &svo, &svl, &svt)) != 0) {
                char key[40] = "", dv[16] = "";
                mjson_get_string(sa + svo, svl, "$.key", key, (int)sizeof key);
                if (strcmp(key, "kit_shading") != 0)
                    continue;
                mjson_get_string(sa + svo, svl, "$.default", dv, (int)sizeof dv);
                info->kitSwitch = !(strcmp(dv, "off") == 0 || strcmp(dv, "false") == 0 || strcmp(dv, "0") == 0);
            }
    }
    if (mjson_get_string(json, len, "$.slot", info->slot, (int)sizeof info->slot) < 0)
        info->slot[0] = '\0';
    info->offline = (uint8_t)(mjson_get_bool(json, len, "$.online", &b) && !b);   /* ("online": false) */
    b = 0;
    info->cosmetic = (uint8_t)(strcmp(info->changes, "gameplay") != 0 && strcmp(info->changes, "data") != 0);
    (void)canonical;
    {
        const int manifest = mjson_get_bool(json, len, "$.default", &b) && b;
        info->byDefault = (uint8_t)(canonical ? fork_default(info->slug, manifest) : manifest);
    }
    const int uuidOk = mjson_get_string(json, len, "$.uuid", info->uuid, (int)sizeof info->uuid) >= 0 &&
                       uuid_ok(info->uuid);
    const int sdl = has_target(json, len, "sdl");
    free(json);
    if (!uuidOk)
        return "its mod.json has no \"uuid\" (every mod has one: docs/MODS.md)";
    if (!sdl)
        return "not made for this game (its targets have no \"sdl\")";
    if (!canonical)
        for (int32_t c = 0; c < s_canonCount; c++)
            if (strcmp(s_canon[c].uuid, info->uuid) == 0)
                return "its uuid is a canonical mod's";
    return "";
}

/* Online play (MULTIPLAYER, src/world_switch.c WorldSwitch_OnlineBegin): the mods not for it
 * ("online": false: a team database), the mods that change the match (gameplay, data: a world's
 * aside, world_online.c) and SEASON START's season are left out until it ends. */
static int32_t s_onlinePlay;
void Mods_SetOnlinePlay(int32_t on) { s_onlinePlay = on; }

/* Load the mod in `dir` (its slug `id`) as the next one, if its manifest allows. */
static void load_one(const char *id, const char *dir, int canonical)
{
    ModInfo info;
    memset(&info, 0, sizeof info);
    snprintf(info.slug, sizeof info.slug, "%s", id);
    if (s_count >= MODS_MAX) {
        fprintf(stderr, "[mods] %s: left out -- at most %d mods\n", id, MODS_MAX);
        return;
    }
    const char *why = read_manifest(dir, canonical, &info);
    if (!why[0] && uuid_taken(info.uuid))
        why = "another enabled mod has its uuid";
    if (!why[0] && info.slot[0])            /* (one mod a slot: the first enabled keeps it) */
        for (int32_t i = 0; i < s_count; i++)
            if (strcmp(s_slots[i], info.slot) == 0) {
                fprintf(stderr, "[mods] %s: left out -- its slot \"%s\" is %s's (one %s mod at a time: the "
                                "first in [mods] enabled)\n", id, info.slot, s_ids[i], info.slot);
                return;
            }
    if (why[0]) {
        fprintf(stderr, "[mods] %s: left out -- %s (%s)\n", id, why, dir);
        return;
    }
    if (s_onlinePlay && info.offline) {     /* (MULTIPLAYER plays 96/97 as it comes: Mods_SetOnlinePlay) */
        fprintf(stderr, "[mods] %s: left out while playing online (\"online\": false)\n", id);
        return;
    }
    /* Nor a mod that changes the match ("changes": gameplay or data, or nothing said): online is
     * SWOS 96/97 original whatever mods either player has on (Playa, 2026-12-10: "YOUR MODS ARE
     * DIFFERENT" should never happen). A world's own mod is world_online.c's: it is set aside there. */
    if (s_onlinePlay && !info.cosmetic && strncmp(id, "world", 5) != 0) {
        fprintf(stderr, "[mods] %s: left out while playing online (\"changes\": %s)\n", id, info.changes);
        return;
    }
    s_cosmetic[s_count] = info.cosmetic;
    s_online[s_count] = (uint8_t)!info.cosmetic;
    /* ("kit_overlay": a kit shading laid on the game's own sprites, <mod>/kit_overlay/ -- drawn
     * by the same machinery as a whole sprite set, see JagGfx_OverlayBank) */
    s_jagSprites[s_count] = strcmp(info.sprites, "jaguar") == 0 || strcmp(info.sprites, "kit_overlay") == 0;
    s_kitSwitch[s_count] = info.kitSwitch;
    snprintf(s_slots[s_count], sizeof s_slots[0], "%s", info.slot);
    s_offline[s_count] = info.offline;
    snprintf(s_versions[s_count], sizeof s_versions[0], "%s", info.version);
    /* (a world's own mod is in no signature -- Mods_OnlineSignature --, and its files are many: read
     * for nothing, they took an original Xbox 4 to 5 s at the start and at every season's switch) */
    s_fileHash[s_count] = s_online[s_count] && strncmp(id, "world", 5) != 0 ? hash_tree(dir, 2166136261u) : 0;
    s_canonical[s_count] = (uint8_t)canonical;
    s_static[s_count] = (uint8_t)(canonical && Mods_SlugIsStatic(id));
    snprintf(s_names[s_count], sizeof s_names[0], "%s", info.name);
    snprintf(s_ids[s_count], sizeof s_ids[0], "%s", id);
    snprintf(s_uuids[s_count], sizeof s_uuids[0], "%s", info.uuid);
    snprintf(s_dirs[s_count], sizeof s_dirs[0], "%s", dir);
    fprintf(stderr, "[mods] on: %s (%s %s, %s, %s %s%s%s%s) from %s\n", id, info.name, info.version, info.changes,
            s_static[s_count] ? "static" : canonical ? "canonical" : "dlc", info.uuid,
            info.slot[0] ? ", slot " : "", info.slot, info.offline ? ", offline only" : "", dir);
    s_count++;
}

/* Whether turning the mod on or off needs the game started again (2026-11-17: everything else is
 * done live, Mods_Reload). Live: what is read when it is used -- the hooks (they ask Mods_IsOn),
 * a mod's own menus (data_json/menus/<slug>/, loaded when first shown), its pictures, shaders,
 * clips, maps and challenges. A restart: what the game installs once at start -- competitions,
 * teams, tactics, translations, the game's own menus, graphics, sounds and music, a Jaguar sprite
 * set, a world -- and a career's state (a "career" or "data" mod, or one that saves into a
 * career: careerSave / careerLoad). */
static int32_t live_entry(const char *slug, const char *dir, const char *name)
{
    static const char *const kLive[] = {
        "mod.json", "images", "flags", "flags.json", "shaders", "classic", "pixmaps.txt", "video_dos",
        "pitchmaps", "looks.csv", "shavedart.json", "preview.png", "README.md", "README.txt", NULL,
    };
    for (int32_t i = 0; kLive[i]; i++)
        if (strcmp(name, kLive[i]) == 0)
            return 1;
    if (!strncmp(name, "LICENSE", 7) || !strncmp(name, "license", 7))
        return 1;
    if (strcmp(name, "data_json") == 0) {   /* only its own menus and challenges */
        char sub[1200];
        struct dirent *e;
        int32_t ok = 1;
        snprintf(sub, sizeof sub, "%s/data_json", dir);
        DIR *d = opendir(sub);
        if (!d)
            return 1;
        while (ok && (e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.')
                continue;
            if (strcmp(e->d_name, "challenges") == 0)
                continue;
            if (strcmp(e->d_name, "menus") == 0) {
                char menus[1300];
                struct dirent *m;
                snprintf(menus, sizeof menus, "%s/menus", sub);
                DIR *md = opendir(menus);
                while (md && (m = readdir(md)) != NULL)
                    if (m->d_name[0] != '.' && strcmp(m->d_name, slug) != 0)
                        ok = 0;
                if (md)
                    closedir(md);
                continue;
            }
            ok = 0;
        }
        closedir(d);
        return ok;
    }
    return 0;
}

int32_t Mods_NeedsRestart(const ModInfo *m, char *why, uint32_t cap)
{
    extern const ModDef *const g_builtinMods[];
    char dir[1100];
    struct dirent *e;
    if (why && cap)
        why[0] = 0;
    if (!strcmp(m->changes, "career") || !strcmp(m->changes, "data")) {
        if (why) snprintf(why, cap, "it changes the %s", !strcmp(m->changes, "career") ? "career" : "game's data");
        return 1;
    }
    if (m->sprites[0]) {
        if (why) snprintf(why, cap, "its sprites");
        return 1;
    }
    for (const ModDef *const *d = g_builtinMods; *d; d++)
        if (strcmp((*d)->slug, m->slug) == 0 && ((*d)->careerSave || (*d)->careerLoad)) {
            if (why) snprintf(why, cap, "it keeps a career's state");
            return 1;
        }
    snprintf(dir, sizeof dir, "%s/%s", m->canonical ? MODS_CANONICAL_DIR : s_root, m->slug);
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    int32_t restart = 0;
    while (!restart && (e = readdir(d)) != NULL)
        if (e->d_name[0] != '.' && !live_entry(m->slug, dir, e->d_name)) {
            restart = 1;
            if (why) snprintf(why, cap, "its %s", e->d_name);
        }
    closedir(d);
    return restart;
}

/* Mods the game no longer has, their folders left beside it by an install over an older one (a
 * setup copies the new files, it removes none): each by its slug and its manifest's uuid -- the uuid,
 * as a slug comes back (the ticker's is SWOS 2020's news ticker now). Their settings went with them
 * to the mod that took their place (the scoreboard's: Mods_LegacyScoreboard). */
static const struct { const char *slug, *uuid, *now; } k_retired[] = {
    { "scoreboard",       "5ad3974a-73e9-572c-ab93-93690f5f2e4b", "the SWOS 2020 HUD display (display2020)" },
    { "ticker",           "2b64e1bb-b4b4-510f-835f-9f0e8761ffdb", "the news ticker of SWOS 2020's menus" },
    { "petarku-practice", "dc0bac4c-0fb8-5bed-8458-7b8f16918cf6", "SWOS 2020's practice (practice)" },
};

/* 1 when mods/<slug> beside the game is a retired mod's folder (its manifest's uuid). */
static int32_t retired_folder(const char *slug, int32_t *which)
{
    for (int32_t i = 0; i < (int32_t)(sizeof k_retired / sizeof k_retired[0]); i++) {
        char path[1200], uuid[48] = "";
        int len = 0;
        if (strcmp(slug, k_retired[i].slug) != 0)
            continue;
        snprintf(path, sizeof path, "%s/%s/mod.json", MODS_CANONICAL_DIR, slug);
        char *json = slurp(path, &len);
        if (!json)
            return 0;
        mjson_get_string(json, len, "$.uuid", uuid, (int)sizeof uuid);
        free(json);
        if (strcmp(uuid, k_retired[i].uuid) != 0)
            return 0;
        if (which)
            *which = i;
        return 1;
    }
    return 0;
}

static void remove_tree(const char *path)
{
#ifdef SWOS_OGXBOX_BUILD
    (void)path;                         /* (nxdk has no rmdir: left out by the scans instead) */
#else
    struct stat st;
    if (stat(path, &st) != 0)
        return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL) {
                char sub[1280];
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
#endif
}

/* The retired mods' folders beside the game, deleted (once: then they are gone). One that cannot be
 * deleted (a read-only install) is left out all the same: retired_folder, in the scans. */
static void remove_retired(void)
{
    for (int32_t i = 0; i < (int32_t)(sizeof k_retired / sizeof k_retired[0]); i++) {
        char dir[1100];
        struct stat st;
        if (!retired_folder(k_retired[i].slug, NULL))
            continue;
        snprintf(dir, sizeof dir, "%s/%s", MODS_CANONICAL_DIR, k_retired[i].slug);
        remove_tree(dir);
        fprintf(stderr, "[mods] %s: an older version's mod, now %s -- its folder %s\n", k_retired[i].slug,
                k_retired[i].now, stat(dir, &st) == 0 ? "could not be deleted (left out)" : "deleted");
    }
}

int32_t Mods_Scan(ModInfo *out, int32_t max)
{
    int32_t n = 0;
    for (int pass = 0; pass < (root_is_canonical() ? 1 : 2); pass++) {   /* the canonical ones, then the DLC */
        DIR *d = opendir(pass == 0 ? MODS_CANONICAL_DIR : s_root);
        if (!d)
            continue;
        struct dirent *e;
        while ((e = readdir(d)) != NULL && n < max) {
            char x[MODS_ID_MAX], dir[1100];
            int star;
            if (e->d_name[0] == '.' || !next_id(e->d_name, x, sizeof x, &star) || strcmp(x, e->d_name) != 0)
                continue;
            if ((pass == 0 && (Mods_SlugIsStatic(e->d_name) || retired_folder(e->d_name, NULL))) ||
                slug_hidden(e->d_name) || slug_unlisted(e->d_name))
                continue;                           /* (part of the game, or not in it -- from either
                                                       folder, as Mods_Init loads neither: never listed) */
            if (pass == 0)
                Mods_FolderOf(e->d_name, dir, (uint32_t)sizeof dir);
            else
                snprintf(dir, sizeof dir, "%s/%s", s_root, e->d_name);
            memset(&out[n], 0, sizeof out[n]);
            snprintf(out[n].slug, sizeof out[n].slug, "%s", e->d_name);
            const char *why = read_manifest(dir, pass == 0, &out[n]);
            if (why[0] && strcmp(why, "no folder") == 0)
                continue;                           /* (a file, not a mod's folder) */
            if (pass == 1 && strcmp(why, "its uuid is a canonical mod's") == 0)
                continue;                           /* (a download of a mod that now comes with the
                                                       game: listed once, as the game's own) */
            snprintf(out[n].problem, sizeof out[n].problem, "%s", why);
            out[n].on = (uint8_t)known(e->d_name);
            n++;
        }
        closedir(d);
    }
    return n;
}

/* A SWOS.ini from before the scoreboard mod became display2020's names it in [mods]: 4, with 1 the
 * scoreboard was on and 2 display2020 was; the display2020 mod's first start after that sets its
 * SCOREBOARD (and, with only the scoreboard on before, the rest off) from it (mod_display2020.c). */
static int32_t s_legacyBoard;
int32_t Mods_LegacyScoreboard(void) { return s_legacyBoard; }

static char s_season[MODS_ID_MAX];       /* Mods_SetSeason's: a folder in MODS_SEASONS_DIR */
/* A canonical mod of that slug, beside the game (Mods_Init's list). */
static int canon_has(const char *id)
{
    for (int32_t c = 0; c < s_canonCount; c++)
        if (strcmp(s_canon[c].id, id) == 0)
            return 1;
    return 0;
}

void Mods_SetSeason(const char *slug) { snprintf(s_season, sizeof s_season, "%s", slug ? slug : ""); }

/* A team database DLC: a folder of the player's mods folder whose mod.json says "slot": "teamdb". */
int32_t Mods_IsTeamDbDlc(const char *slug)
{
    char path[1200], slot[16] = "";
    int len = 0;
    if (!slug || !slug[0] || strchr(slug, '/') || strchr(slug, '\\') || slug[0] == '.')
        return 0;
    if (!s_root[0])
        set_root();
    if (root_is_canonical())
        return 0;
    snprintf(path, sizeof path, "%s/%s/mod.json", s_root, slug);
    char *json = slurp(path, &len);
    if (!json)
        return 0;
    mjson_get_string(json, len, "$.slot", slot, (int)sizeof slot);
    free(json);
    return strcmp(slot, "teamdb") == 0;
}

void Mods_Init(const char *enabled, const char *disabled)
{
    s_count = s_canonCount = 0;
    set_root();

    remove_retired();

    /* The canonical mods, beside the game: their slugs, uuids and "default". */
    DIR *d = opendir(MODS_CANONICAL_DIR);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (s_canonCount == MODS_MAX) {
                fprintf(stderr, "[mods] more than %d canonical mods in %s: the rest left out (MODS_MAX)\n",
                        MODS_MAX, MODS_CANONICAL_DIR);
                break;
            }
            char path[1200], x[MODS_ID_MAX];
            int len = 0, star, b = 0;
            if (e->d_name[0] == '.' || !next_id(e->d_name, x, sizeof x, &star) || strcmp(x, e->d_name) != 0 ||
                retired_folder(e->d_name, NULL))
                continue;
            snprintf(path, sizeof path, "%s/%s/mod.json", MODS_CANONICAL_DIR, e->d_name);
            char *json = slurp(path, &len);
            if (!json)
                continue;
            snprintf(s_canon[s_canonCount].id, sizeof s_canon[0].id, "%s", e->d_name);
            if (mjson_get_string(json, len, "$.uuid", s_canon[s_canonCount].uuid, (int)sizeof s_canon[0].uuid) < 0)
                s_canon[s_canonCount].uuid[0] = '\0';
            s_canon[s_canonCount].byDefault = fork_default(e->d_name, mjson_get_bool(json, len, "$.default", &b) && b);
            {
                char changes[24] = "";
                mjson_get_string(json, len, "$.changes", changes, (int)sizeof changes);
                s_canon[s_canonCount].cosmetic = strcmp(changes, "cosmetic") == 0;
            }
            free(json);
            s_canonCount++;
        }
        closedir(d);
    }

    /* The season SEASON START chose (MODS_SEASONS_DIR) first: its teams over every other mod's.
     * Then the player's list, in its order: a DLC from the player's folder, else a canonical
     * mod of that slug; then each canonical mod that is on by default and not disabled. */
    char id[MODS_ID_MAX], dir[1100];
    int star;
    if (s_season[0] && s_onlinePlay)
        fprintf(stderr, "[mods] season %s: left out while playing online\n", s_season);
    else if (s_season[0]) {
        struct stat st;
        snprintf(dir, sizeof dir, "%s/%s", MODS_ORIGINALS_DIR, s_season);   /* (an original: V0.9 ...) */
        if ((stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) && Mods_PlayerOriginals()[0])
            snprintf(dir, sizeof dir, "%s/%s", Mods_PlayerOriginals(), s_season);   /* (downloaded) */
        if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode))
            snprintf(dir, sizeof dir, "%s/%s", MODS_SEASONS_DIR, s_season);
        if (strcmp(s_season, MODS_BASE_9697) == 0)
            ;                           /* (96/97's own: the game's data, no season) */
        else if (stat(dir, &st) == 0 && S_ISDIR(st.st_mode))
            load_one(s_season, dir, 0);
        else if (Mods_IsTeamDbDlc(s_season)) {      /* (a team database DLC, chosen as the season) */
            snprintf(dir, sizeof dir, "%s/%s", s_root, s_season);
            load_one(s_season, dir, 0);
        } else
            fprintf(stderr, "[mods] season %s: left out -- no folder %s (the seasons come with the game) "
                    "nor a team database in %s\n", s_season, dir, s_root);
    }
    {   /* The scoreboard mod is the display2020 mod's since 2026-12-04: a SWOS.ini from before that
         * names it in [mods] says what was on (Mods_LegacyScoreboard). On before -- the old mod
         * defaulted on where display2020 did (SWOS United) -- it keeps display2020 on. */
        const int boardDef = slug_listed(PROJECT_DEFAULT_MODS, "display2020");
        s_legacyBoard = 0;
        if (in_list(enabled, "scoreboard") || in_list(disabled, "scoreboard")) {
            int32_t dispDef = 0;
            for (int32_t c = 0; c < s_canonCount; c++)
                if (strcmp(s_canon[c].id, "display2020") == 0)
                    dispDef = s_canon[c].byDefault;
            const int board = in_list(enabled, "scoreboard") || (boardDef && !in_list(disabled, "scoreboard"));
            const int disp = in_list(enabled, "display2020") || (dispDef && !in_list(disabled, "display2020"));
            s_legacyBoard = 4 | (board ? 1 : 0) | (disp ? 2 : 0);
            if (board && !disp && !known("display2020")) {
                snprintf(dir, sizeof dir, "%s/%s", MODS_CANONICAL_DIR, "display2020");
                load_one("display2020", dir, 1);
            }
        }
    }
    for (const char *p = enabled; p && (p = next_id(p, id, sizeof id, &star)) != NULL;) {
        struct stat st;
        if (strcmp(id, "scoreboard") == 0)
            continue;                       /* (above) */
        if (known(id))
            continue;
        if (Mods_IsTeamDbDlc(id)) {         /* (main.c moved it to [general] season once) */
            fprintf(stderr, "[mods] %s: left out -- a team database is chosen under WORLD, not turned on\n", id);
            continue;
        }
        if (slug_hidden(id)) {
            fprintf(stderr, "[mods] %s: left out -- not in this game (PROJECT_HIDDEN_MODS)\n", id);
            continue;
        }
        if (slug_unlisted(id) && !s_cabinet) {
            fprintf(stderr, "[mods] %s: left out -- the game's own to turn on (PROJECT_UNLISTED_MODS)\n", id);
            continue;
        }
        if (canon_has(id) && strncmp(id, "world", 5) == 0) {    /* (the newer of its two folders) */
            Mods_FolderOf(id, dir, (uint32_t)sizeof dir);
            load_one(id, dir, 1);
            continue;
        }
        snprintf(dir, sizeof dir, "%s/%s", s_root, id);
        if (!root_is_canonical() && stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) {
            load_one(id, dir, 0);
            /* (refused as a copy of a canonical mod -- a DLC that now comes with the game, still in
             * the player's folder from its download: the game's own, below) */
            if (known(id) || !canon_has(id))
                continue;
        }
        int32_t c;
        for (c = 0; c < s_canonCount && strcmp(s_canon[c].id, id) != 0; c++)
            ;
        if (c < s_canonCount) {
            snprintf(dir, sizeof dir, "%s/%s", MODS_CANONICAL_DIR, id);
            load_one(id, dir, 1);
        } else {
            fprintf(stderr, "[mods] %s: left out -- no folder %s/%s and no canonical mod of that name\n", id, s_root, id);
        }
    }
    /* (a static one -- PROJECT_STATIC_MODS -- whatever its "default" and [mods] disabled say: it is
     * part of this game; a rig still takes only what changes the picture, as for the defaults) */
    for (int32_t c = 0; c < s_canonCount; c++)
        if (!known(s_canon[c].id) && (!s_rig || s_canon[c].cosmetic) && !slug_hidden(s_canon[c].id) &&
            (Mods_SlugIsStatic(s_canon[c].id) ||
             (s_canon[c].byDefault && !in_list(disabled, s_canon[c].id)))) {
            Mods_FolderOf(s_canon[c].id, dir, (uint32_t)sizeof dir);
            load_one(s_canon[c].id, dir, 1);
        }
    {
        char x[MODS_ID_MAX];
        int st;
        for (const char *p = PROJECT_STATIC_MODS; (p = next_id(p, x, sizeof x, &st)) != NULL;)
            if (!known(x))
                fprintf(stderr, "[mods] %s: static (PROJECT_STATIC_MODS) but not on -- no canonical mod of "
                                "that name in %s%s\n", x, MODS_CANONICAL_DIR, s_rig ? ", or a rig left it out" : "");
    }
    if (!s_count)
        fprintf(stderr, "[mods] none on ([mods] enabled in SWOS.ini; DLC mods are folders in %s, canonical ones in %s)\n",
                s_root, MODS_CANONICAL_DIR);
}

#else  /* the Amiga */

/* (data/MODS is read by src/resload.c at its first file read, with the DOS calls it is
 *  already inside: a file read from here would nest the interrupt swap every read does.) */
static char s_dirs[MODS_MAX][MODS_ID_MAX + 6];

const char *Mods_Dir(int32_t i) { return i >= 0 && i < s_count ? s_dirs[i] : ""; }
const char *Mods_Root(void) { return "mods"; }

void Mods_Init(const char *list, const char *disabled)
{
    char id[MODS_ID_MAX];
    int star;
    (void)disabled;             /* (the setup writes data/MODS with what is on) */
    s_count = 0;
    for (const char *p = list; p && (p = next_id(p, id, sizeof id, &star)) != NULL;) {
        if (s_count >= MODS_MAX || known(id))
            continue;
        uint32_t n = 0;
        const char *pre = "mods/";
        while (*pre) s_dirs[s_count][n++] = *pre++;
        for (const char *q = id; *q; ) s_dirs[s_count][n++] = *q++;
        s_dirs[s_count][n] = '\0';
        for (n = 0; id[n]; n++) s_ids[s_count][n] = id[n];
        s_ids[s_count][n] = '\0';
        s_names[s_count][0] = '\0';
        s_cosmetic[s_count] = !star;
        s_count++;
    }
}

#endif
