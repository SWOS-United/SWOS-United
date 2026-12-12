/*
 * united_update.c -- the game brings itself up to date (SWOS United, 2026-12-08; docs/UPDATES.md).
 *
 * A copy of the game that came with its list of files -- update.json beside the program, which
 * the installer ships (scripts/make_update.py writes it from the staged tree) -- asks the
 * project's server at each start for the newest list (PROJECT_UPDATE_URL + <platform>.json, the
 * platform its own list names: "windows", or "portable" for SWOS-portable.zip's tree). A
 * list with a higher serial is a newer version: the main menu offers it, UPDATE NOW or LATER.
 *
 * The lists are the same file, here and on the server:
 *
 *   { "format": 1, "platform": "windows", "version": "0.9.1", "serial": 202612081530,
 *     "notes": "a line|another", "base": "https://.../update/files/",
 *     "files": [ { "path": "SWOS.exe", "size": 123, "sha256": "...", "first": true, "exec": true },
 *                { "path": "data_json/x.json", "size": 45, "sha256": "..." } ] }
 *
 * A file is fetched from base + its sha256: the server keeps every file once, under its
 * content's name, whatever versions have it.
 *
 * UPDATE NOW, in two halves -- the second is the NEW program's, so what an update has to do
 * after the files are down is never an old version's to know:
 *
 *   this program   every file that differs from the new list (by its SHA-256, so a damaged
 *                  one too) is downloaded into update.tmp/, each checked against its
 *                  SHA-256. Nothing of the game is touched until all of them are there.
 *                  Then the new list is kept as update.pending.json, the files marked "first"
 *                  -- the program and the libraries it starts with -- are put in place (the
 *                  running ones renamed to <name>.old: a running program can be renamed, not
 *                  overwritten), and the game starts again.
 *   the new one    before its first menu (Update_FinishPending): the other files moved into
 *                  place, the files the old list had and the new one has not removed, the
 *                  .old ones and update.tmp/ removed, the new list made update.json; and it
 *                  starts once more, so everything it reads is the new version's.
 *
 * A half that stops -- no network, the game closed -- is taken up at the next start: the
 * downloads kept in update.tmp/ are not fetched twice, and a pending list is finished first.
 *
 * Only what the lists name is ever written or removed: the player's folder (settings, saves,
 * mods) is elsewhere and none of its business, and a file somebody put beside the game stays.
 *
 * No update.json (a developer's tree, a zip unpacked by hand): no update. SWOS_NO_UPDATE=1: none
 * either. SWOS_UPDATE_URL=<a list's address>: that list in place of the server's -- a test's,
 * which may be file:///... with a file:// base.
 */
#include "united_update.h"

#include "project_identity.h"

#if defined(SWOS_SDL_BUILD) && defined(SWOS_HTTPS) && !defined(SWOS_WASM_BUILD) && \
    !defined(SWOS_OGXBOX_BUILD) && defined(PROJECT_UPDATE_URL)

#include <SDL.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "build_info.h"         /* Build_ShownVersion */
#include <sys/stat.h>
#include <unistd.h>

#include "https_client.h"
#include "mbedtls/sha256.h"
#include "menu_dialog.h"
#include "miniz_swos.h"          /* tinfl: an order's files unpacked */
#include "mjson.h"

#if defined(_WIN32) || defined(__CYGWIN__)
#define UPDATE_PLATFORM "windows"
#elif defined(__APPLE__)
#define UPDATE_PLATFORM "macos"
#else
#define UPDATE_PLATFORM "linux"
#endif

#define LIST_NAME    "update.json"
#define PENDING_NAME "update.pending.json"
#define STAGE_NAME   "update.tmp"

extern const char *Main_SelfDir(void);
extern int32_t Main_CanRelaunch(void);
extern int32_t Main_Relaunch(void);

typedef struct {
    char     path[192];
    char     sha[65];
    uint32_t size;
    uint32_t gz;                /* its packed size on the server (files/<sha256>.gz); 0 not said */
    uint8_t  first, exec;
    uint8_t  need;              /* differs here: 1 to download, 2 downloaded (in update.tmp/) */
} UFile;

typedef struct {
    double   serial;
    char     version[24], platform[16], notes[400], base[256];
    UFile   *files;
    int32_t  count;
    char    *json;              /* the list as it came (kept: it becomes the pending list) */
    int32_t  jsonLen;
} UList;

static char    s_dir[1024];     /* the game's folder */
static UList   s_have;          /* this copy's list */
static UList   s_next;          /* the newer one (the server's, or the pending one) */

/* The newer one's version as the player reads it ("0.9.1" in the list: "0.9B", build_info.c). */
static const char *shown_next(void)
{
    static char text[32];
    Build_ShownVersion(s_next.version, text, (uint32_t)sizeof text);
    return text;
}
static int32_t s_on, s_pending, s_asked;
static SDL_atomic_t s_found;    /* the background check: 1 a newer list is in s_next */

/* ---- files -------------------------------------------------------------------------------- */

static void in_dir(char *out, size_t cap, const char *rel) { snprintf(out, cap, "%s/%s", s_dir, rel); }

static char *slurp(const char *path, int32_t *len)
{
    FILE *f = fopen(path, "rb");
    char *buf = NULL;
    long n;
    *len = 0;
    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) >= 0 && n < (64L << 20) && fseek(f, 0, SEEK_SET) == 0 &&
        (buf = (char *)malloc((size_t)n + 1)) != NULL) {
        if (fread(buf, 1, (size_t)n, f) == (size_t)n) {
            buf[n] = '\0';
            *len = (int32_t)n;
        } else {
            free(buf);
            buf = NULL;
        }
    }
    fclose(f);
    return buf;
}

static void make_dirs(const char *file)         /* every folder on the way to `file` */
{
    char tmp[1400];
    snprintf(tmp, sizeof tmp, "%s", file);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/' && p[-1] != ':') {
            *p = '\0';
#ifdef _WIN32
            mkdir(tmp);
#else
            mkdir(tmp, 0755);
#endif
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

/* A file's SHA-256 as 64 hex digits; 0, or -1 when it cannot be read. */
static int32_t sha_of_file(const char *path, char out[65])
{
    static uint8_t buf[1 << 16];
    uint8_t hash[32];
    mbedtls_sha256_context c;
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f)
        return -1;
    mbedtls_sha256_init(&c);
    mbedtls_sha256_starts(&c, 0);
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        mbedtls_sha256_update(&c, buf, n);
    fclose(f);
    mbedtls_sha256_finish(&c, hash);
    mbedtls_sha256_free(&c);
    for (int i = 0; i < 32; i++)
        snprintf(out + i * 2, 3, "%02x", hash[i]);
    return 0;
}

static void sha_of_data(const void *data, size_t size, char out[65])
{
    uint8_t hash[32];
    mbedtls_sha256((const unsigned char *)data, size, hash, 0);
    for (int i = 0; i < 32; i++)
        snprintf(out + i * 2, 3, "%02x", hash[i]);
}

/* ---- a list ------------------------------------------------------------------------------- */

/* A file's name in a list, safe to write under the game's folder: no way up or out of it, and
 * never one of the updater's own. */
static int32_t safe_path(const char *p)
{
    if (!p[0] || p[0] == '/' || strchr(p, '\\') || strchr(p, ':') || strstr(p, ".."))
        return 0;
    if (strcmp(p, LIST_NAME) == 0 || strcmp(p, PENDING_NAME) == 0 || strncmp(p, STAGE_NAME, sizeof STAGE_NAME - 1) == 0)
        return 0;
    return 1;
}

static int32_t is_sha(const char *s)
{
    int n = 0;
    for (; s[n]; n++)
        if (!((s[n] >= '0' && s[n] <= '9') || (s[n] >= 'a' && s[n] <= 'f')))
            return 0;
    return n == 64;
}

static void list_free(UList *l)
{
    free(l->files);
    free(l->json);
    memset(l, 0, sizeof *l);
}

/* `json` (kept by the list from here, freed with it) read into *l. 0, or -1 with `why`. */
/* The array's next object, from *at on (0 at first; the array begins at its '['): its span, 1 --
 * 0 at the array's end. One walk over the text for the whole list: mjson_next reads the array
 * from its start at every call, and a list of 3913 files (the classic seasons with it) took six
 * seconds of every start so (2026-12-08). */
static int32_t next_object(const char *s, int32_t n, int32_t *at, int32_t *start, int32_t *len)
{
    int32_t depth = *at > 0 ? 1 : 0, inStr = 0, b = -1;
    for (int32_t i = *at; i < n; i++) {
        const char c = s[i];
        if (inStr) {
            if (c == '\\')
                i++;
            else if (c == '"')
                inStr = 0;
        } else if (c == '"') {
            inStr = 1;
        } else if (c == '{' || c == '[') {
            if (c == '{' && depth == 1)
                b = i;
            depth++;
        } else if (c == '}' || c == ']') {
            depth--;
            if (c == '}' && depth == 1 && b >= 0) {
                *start = b;
                *len = i - b + 1;
                *at = i + 1;
                return 1;
            }
            if (depth <= 0)
                break;
        }
    }
    return 0;
}

static int32_t list_read(UList *l, char *json, int32_t len, const char **why)
{
    const char *arr;
    int32_t arrl = 0, off = 0, vo = 0, vl = 0, n = 0;
    double format = 0;
    memset(l, 0, sizeof *l);
    l->json = json;
    l->jsonLen = len;
    *why = "";
    if (!mjson_get_number(json, len, "$.format", &format) || format != 1)
        *why = "not a list this version reads (format)";
    else if (!mjson_get_number(json, len, "$.serial", &l->serial) || l->serial <= 0)
        *why = "no serial";
    else if (mjson_find(json, len, "$.files", &arr, &arrl) != MJSON_TOK_ARRAY)
        *why = "no files";
    if ((*why)[0]) {
        list_free(l);
        return -1;
    }
    mjson_get_string(json, len, "$.version", l->version, (int)sizeof l->version);
    mjson_get_string(json, len, "$.platform", l->platform, (int)sizeof l->platform);
    mjson_get_string(json, len, "$.notes", l->notes, (int)sizeof l->notes);
    mjson_get_string(json, len, "$.base", l->base, (int)sizeof l->base);
    while (next_object(arr, arrl, &off, &vo, &vl))
        n++;
    l->files = (UFile *)calloc((size_t)(n ? n : 1), sizeof *l->files);
    if (!l->files) {
        *why = "no memory";
        list_free(l);
        return -1;
    }
    off = 0;
    while (l->count < n && next_object(arr, arrl, &off, &vo, &vl)) {
        UFile *f = &l->files[l->count];
        double size = -1;
        int b = 0;
        mjson_get_string(arr + vo, vl, "$.path", f->path, (int)sizeof f->path);
        mjson_get_string(arr + vo, vl, "$.sha256", f->sha, (int)sizeof f->sha);
        mjson_get_number(arr + vo, vl, "$.size", &size);
        if (!safe_path(f->path) || !is_sha(f->sha) || size < 0 || size > 4.0e9) {
            *why = "a file's entry is not right";
            list_free(l);
            return -1;
        }
        f->size = (uint32_t)size;
        {
            double gz = 0;
            if (mjson_get_number(arr + vo, vl, "$.gz", &gz) && gz > 0 && gz < 4.0e9)
                f->gz = (uint32_t)gz;
        }
        f->first = (uint8_t)(mjson_get_bool(arr + vo, vl, "$.first", &b) && b);
        f->exec = (uint8_t)(mjson_get_bool(arr + vo, vl, "$.exec", &b) && b);
        l->count++;
    }
    return 0;
}

static int32_t list_load(UList *l, const char *name)
{
    char path[1300];
    const char *why;
    int32_t len;
    char *json;
    in_dir(path, sizeof path, name);
    json = slurp(path, &len);
    if (!json)
        return -1;
    if (list_read(l, json, len, &why) != 0) {
        fprintf(stderr, "[update] %s: %s\n", path, why);
        return -1;
    }
    return 0;
}

static const UFile *list_find(const UList *l, const char *path)
{
    for (int32_t i = 0; i < l->count; i++)
        if (strcmp(l->files[i].path, path) == 0)
            return &l->files[i];
    return NULL;
}

/* ---- the server --------------------------------------------------------------------------- */

static const char *test_url(void)
{
    const char *e = getenv("SWOS_UPDATE_URL");
    return e && e[0] ? e : NULL;
}

/* GET `url` into *r, as Https_Request -- or, in a test (SWOS_UPDATE_URL), a file:// one from
 * the disk. */
static void fetch(const char *url, HttpsReply *r)
{
    memset(r, 0, sizeof *r);
    if (test_url() && strncmp(url, "file://", 7) == 0) {
        int32_t len;
        r->body = slurp(url + 7, &len);
        r->length = (uint32_t)len;
        r->status = r->body ? 200 : 404;
        return;
    }
    Https_Request(url, NULL, r);
}

/* The list this copy asks for: its own list's platform -- "windows" for an installed game, "portable"
 * for SWOS-portable.zip's mixed tree (Windows, Linux PCs, Raspberry Pis: one list, whichever program
 * of it runs) -- else the program's own (UPDATE_PLATFORM). */
static const char *channel(void)
{
    return s_have.platform[0] ? s_have.platform : UPDATE_PLATFORM;
}

static int check_main(void *unused)
{
    char url[400];
    const char *why;
    HttpsReply r;
    (void)unused;
    if (test_url())
        snprintf(url, sizeof url, "%s", test_url());
    else
        snprintf(url, sizeof url, "%s%s.json", PROJECT_UPDATE_URL, channel());
    fetch(url, &r);
    if (r.status != 200 || !r.body) {
        fprintf(stderr, "[update] no list from the server (%d): %s\n", (int)r.status, url);
        Https_Free(&r);
        return 0;
    }
    {
        /* (a copy: the reply is the HTTPS client's to free, the list's text the list's) */
        char *json = (char *)malloc((size_t)r.length + 1);
        const int32_t len = (int32_t)r.length;
        if (json) {
            memcpy(json, r.body, (size_t)len);
            json[len] = '\0';
        }
        Https_Free(&r);
        if (!json)
            return 0;
        if (list_read(&s_next, json, len, &why) != 0) {
            fprintf(stderr, "[update] the server's list: %s (%s)\n", why, url);
            return 0;
        }
    }
    if (strcmp(s_next.platform, channel()) != 0) {
        fprintf(stderr, "[update] the server's list is for %s, this is %s: left alone\n", s_next.platform, channel());
        list_free(&s_next);
    } else if (s_next.serial <= s_have.serial) {
        fprintf(stderr, "[update] up to date: %s (%.0f), the server has %s (%.0f)\n", s_have.version, s_have.serial,
                s_next.version, s_next.serial);
        list_free(&s_next);
    } else {
        fprintf(stderr, "[update] version %s (%.0f) is there, this is %s (%.0f)\n", s_next.version, s_next.serial,
                s_have.version, s_have.serial);
        SDL_AtomicSet(&s_found, 1);
    }
    return 0;
}

/* ---- at start ----------------------------------------------------------------------------- */

void Update_Start(int32_t quiet)
{
    const char *off = getenv("SWOS_NO_UPDATE");
    snprintf(s_dir, sizeof s_dir, "%s", Main_SelfDir());
    if (quiet || (off && off[0] && off[0] != '0') || !s_dir[0] || !Main_CanRelaunch())
        return;
    if (list_load(&s_have, LIST_NAME) != 0)
        return;                         /* (no list: not a copy that updates itself -- nothing said) */
    s_on = 1;
    fprintf(stderr, "[update] this copy: %s (%.0f), %d files listed in %s/" LIST_NAME "\n", s_have.version, s_have.serial,
            (int)s_have.count, s_dir);
    for (int32_t i = 0; i < s_have.count; i++)      /* (a program replaced while it ran: gone by now) */
        if (s_have.files[i].first) {
            char old[1400];
            snprintf(old, sizeof old, "%s/%s.old", s_dir, s_have.files[i].path);
            remove(old);
        }
    if (list_load(&s_next, PENDING_NAME) == 0) {
        s_pending = 1;
        fprintf(stderr, "[update] an update to %s (%.0f) is waiting to be finished\n", s_next.version, s_next.serial);
        return;
    }
    {
        SDL_Thread *t = SDL_CreateThread(check_main, "update-check", NULL);
        if (t)
            SDL_DetachThread(t);
    }
}

/* ---- the download (this program's half) --------------------------------------------------- */

/* An order: the files that differ fetched from the server's pack.php in one download each
 * (about PACK_BYTES packed), every one packed (files/<sha256>.gz, its packed size "gz" in the
 * list), cut apart here, unpacked and checked. What an order cannot get -- no pack.php, a list
 * without "gz", a reply not as asked -- is fetched one by one, unpacked, as before. */
enum { PACK_BYTES = 16 << 20, PACK_FILES = 4000 };

static struct {
    int32_t phase;              /* 0 comparing, 1 downloading, 2 put in place, 3 done */
    int32_t at;                 /* comparing: the next file */
    uint64_t total;             /* bytes to download (packed ones while orders are on) */
    char    why[80];
} D;

static struct {                 /* the worker's, read by the menu's thread */
    SDL_atomic_t running, done, failed, cancel;
    SDL_atomic_t packed;        /* orders on: progress in packed bytes */
    uint64_t     bytes;         /* downloaded and checked so far (written by the worker alone) */
    uint64_t     asked;         /* what the request now being read is worth of D.total */
    uint32_t     askedRaw;      /* its body's bytes as they come */
    char         why[80];
} W;

static void stage_path(char *out, size_t cap, const char *sha) { snprintf(out, cap, "%s/" STAGE_NAME "/%s", s_dir, sha); }

/* What a file is worth of D.total. */
static uint64_t worth(const UFile *f) { return SDL_AtomicGet(&W.packed) ? f->gz : f->size; }

/* pack.php beside files/ ("https://.../update/files/" -> ".../update/pack.php"); 0 when the
 * base is not like that. */
static int32_t pack_url(char *out, size_t cap)
{
    const size_t n = strlen(s_next.base);
    if (n < 6 || strcmp(s_next.base + n - 6, "files/") != 0 || n - 6 + 9 > cap)
        return 0;
    memcpy(out, s_next.base, n - 6);
    strcpy(out + n - 6, "pack.php");
    return 1;
}

/* A gzip file's content, size bytes (as the list says): *out malloc'd. 0, or -1 when it is not
 * one, or not of that size. */
static int32_t gunzip(const uint8_t *src, uint32_t len, uint32_t size, uint8_t **out)
{
    uint32_t p = 10;
    uint8_t flags;
    *out = NULL;
    if (len < 18 || src[0] != 0x1f || src[1] != 0x8b || src[2] != 8)
        return -1;
    flags = src[3];
    if (flags & 4)                                  /* FEXTRA */
        p += 2 + (uint32_t)(src[p] | src[p + 1] << 8);
    for (int32_t bit = 8; bit <= 16; bit <<= 1)     /* FNAME, FCOMMENT: up to their NUL */
        if (flags & bit) {
            while (p < len && src[p])
                p++;
            p++;
        }
    if (flags & 2)                                  /* FHCRC */
        p += 2;
    if (p + 8 > len || (uint32_t)(src[len - 4] | src[len - 3] << 8 | src[len - 2] << 16 | (uint32_t)src[len - 1] << 24) != size)
        return -1;
    *out = (uint8_t *)malloc(size ? size : 1);
    if (!*out)
        return -1;
    if (tinfl_decompress_mem_to_mem(*out, size, src + p, len - p - 8, 0) != size) {
        free(*out);
        *out = NULL;
        return -1;
    }
    return 0;
}

/* POST the order to `url` -- or, in a test (SWOS_UPDATE_URL, a file:// base), the same made
 * from the files on the disk. */
static void fetch_order(const char *url, const char *form, const int32_t *which, int32_t n, HttpsReply *r)
{
    memset(r, 0, sizeof *r);
    if (test_url() && strncmp(s_next.base, "file://", 7) == 0) {
        uint32_t at = 0, all = 0;
        for (int32_t i = 0; i < n; i++)
            all += s_next.files[which[i]].gz;
        r->body = (char *)malloc(all + 1);
        r->status = r->body ? 200 : -1;
        for (int32_t i = 0; r->body && i < n; i++) {
            char path[1300];
            int32_t len;
            char *gz;
            snprintf(path, sizeof path, "%s%s.gz", s_next.base + 7, s_next.files[which[i]].sha);
            gz = slurp(path, &len);
            if (!gz || at + (uint32_t)len > all) {
                free(gz);
                r->status = 404;
                break;
            }
            memcpy(r->body + at, gz, (size_t)len);
            at += (uint32_t)len;
            free(gz);
        }
        r->length = at;
        return;
    }
    Https_Request(url, form, r);
}

/* One order: the next files to download, up to PACK_BYTES packed. 1 done (or nothing left),
 * 0 the order did not work out (what it brought is kept; the rest goes one by one). */
static int32_t download_order(const char *url, int32_t *from)
{
    static int32_t which[PACK_FILES];
    int32_t n = 0;
    uint64_t bytes = 0;
    char *form;
    HttpsReply r;
    uint32_t off = 0;
    while (*from < s_next.count && n < PACK_FILES && (n == 0 || bytes + s_next.files[*from].gz <= PACK_BYTES)) {
        const UFile *f = &s_next.files[*from];
        if (f->need == 1) {
            which[n++] = *from;
            bytes += f->gz;
        }
        (*from)++;
    }
    if (n == 0)
        return 1;
    form = (char *)malloc(6 + (size_t)n * 65 + 1);
    if (!form)
        return 0;
    {
        char *p = form + 6;
        memcpy(form, "files=", 6);
        for (int32_t i = 0; i < n; i++) {
            if (i)
                *p++ = ',';
            memcpy(p, s_next.files[which[i]].sha, 64);
            p += 64;
        }
        *p = 0;
    }
    W.asked = bytes;
    W.askedRaw = (uint32_t)bytes;
    fetch_order(url, form, which, n, &r);
    free(form);
    if (r.status != 200 || r.length != bytes) {
        fprintf(stderr, "[update] an order of %d files: %d, %u of %u bytes -- one by one from here\n", (int)n,
                (int)r.status, (unsigned)r.length, (unsigned)bytes);
        Https_Free(&r);
        W.asked = 0;
        return 0;
    }
    for (int32_t i = 0; i < n; i++) {
        UFile *f = &s_next.files[which[i]];
        uint8_t *data;
        char path[1300], sha[65];
        if (gunzip((const uint8_t *)r.body + off, f->gz, f->size, &data) != 0) {
            fprintf(stderr, "[update] %s: not unpacked from the order -- one by one from here\n", f->path);
            break;
        }
        sha_of_data(data, f->size, sha);
        stage_path(path, sizeof path, f->sha);
        if (strcmp(sha, f->sha) != 0 || write_file(path, data, f->size) != 0) {
            fprintf(stderr, "[update] %s: %s -- one by one from here\n", f->path,
                    strcmp(sha, f->sha) ? "what came is not the file" : "cannot be written");
            free(data);
            break;
        }
        free(data);
        off += f->gz;
        f->need = 2;
        W.bytes += f->gz;
    }
    Https_Free(&r);
    W.asked = 0;
    return off == bytes;
}

static int download_main(void *unused)
{
    (void)unused;
    if (SDL_AtomicGet(&W.packed)) {
        char url[400];
        int32_t from = 0;
        if (!pack_url(url, sizeof url))
            SDL_AtomicSet(&W.packed, 0);
        while (SDL_AtomicGet(&W.packed) && from < s_next.count && !SDL_AtomicGet(&W.cancel))
            if (!download_order(url, &from)) {
                /* (the rest one by one: D.total is packed bytes, so what is left is counted so) */
                break;
            }
    }
    for (int32_t i = 0; i < s_next.count && !SDL_AtomicGet(&W.cancel); i++) {
        UFile *f = &s_next.files[i];
        char url[400], path[1300], sha[65];
        HttpsReply r;
        if (f->need != 1)
            continue;
        snprintf(url, sizeof url, "%s%s", s_next.base, f->sha);
        W.asked = worth(f);
        W.askedRaw = f->size;
        fetch(url, &r);
        W.asked = 0;
        if (r.status != 200 || (!r.body && f->size)) {
            fprintf(stderr, "[update] %s: the download failed (%d) from %s\n", f->path, (int)r.status, url);
            snprintf(W.why, sizeof W.why, r.status < 0 ? "NO CONNECTION TO THE SERVER" : "THE SERVER DID NOT SEND A FILE (%d)",
                     (int)r.status);
            Https_Free(&r);
            SDL_AtomicSet(&W.failed, 1);
            break;
        }
        sha_of_data(r.body ? r.body : "", r.length, sha);
        if (r.length != f->size || strcmp(sha, f->sha) != 0) {
            fprintf(stderr, "[update] %s: what came is not the file (%u bytes, %s; wanted %u, %s)\n", f->path,
                    (unsigned)r.length, sha, (unsigned)f->size, f->sha);
            snprintf(W.why, sizeof W.why, "A DOWNLOADED FILE WAS DAMAGED");
            Https_Free(&r);
            SDL_AtomicSet(&W.failed, 1);
            break;
        }
        stage_path(path, sizeof path, f->sha);
        if (write_file(path, r.body, r.length) != 0) {
            fprintf(stderr, "[update] cannot write %s\n", path);
            snprintf(W.why, sizeof W.why, "A FILE COULD NOT BE WRITTEN");
            Https_Free(&r);
            SDL_AtomicSet(&W.failed, 1);
            break;
        }
        Https_Free(&r);
        f->need = 2;
        W.bytes += worth(f);
    }
    SDL_AtomicSet(&W.done, 1);
    SDL_AtomicSet(&W.running, 0);
    return 0;
}

/* The file `rel` of the game replaced by `from` (a file in update.tmp/), also while it is in
 * use: that one is renamed to <rel>.old first. 0, or -1. */
static int32_t put_in_place(const UFile *f, const char *from)
{
    char to[1300], old[1310];
    struct stat st;
    mode_t mode = f->exec ? 0755 : 0644;
    in_dir(to, sizeof to, f->path);
    if (stat(to, &st) == 0)
        mode = st.st_mode & 0777;
    make_dirs(to);
    if (rename(from, to) != 0) {
        snprintf(old, sizeof old, "%s.old", to);
        remove(old);
        if (rename(to, old) != 0 || rename(from, to) != 0) {
            fprintf(stderr, "[update] cannot put %s in place\n", to);
            rename(old, to);            /* (back, if it went) */
            return -1;
        }
    }
    chmod(to, mode | (f->exec ? 0111 : 0));
    return 0;
}

static int32_t download_step(void *user, int32_t *percent, char *line, uint32_t cap)
{
    (void)user;
    if (D.phase == 0) {                 /* which files differ: a few each frame */
        const uint32_t t0 = SDL_GetTicks();
        static time_t listTime;         /* (when this copy's list was written: the install's, the last update's) */
        if (D.at == 0) {
            char path[1300];
            struct stat st;
            in_dir(path, sizeof path, LIST_NAME);
            listTime = stat(path, &st) == 0 ? st.st_mtime : 0;
        }
        while (D.at < s_next.count && SDL_GetTicks() - t0 < 12) {
            const int32_t at = D.at;
            UFile *f = &s_next.files[D.at++];
            const UFile *had = at < s_have.count && strcmp(s_have.files[at].path, f->path) == 0 ? &s_have.files[at]
                                                                                           : list_find(&s_have, f->path);
            char path[1300], sha[65];
            struct stat st;
            in_dir(path, sizeof path, f->path);
            f->need = 1;
            if (stat(path, &st) == 0 && (uint64_t)st.st_size == f->size) {
                /* Not read again when this copy's list has it with the same content, and it has not
                 * been changed since that list was written (the installer keeps the build's times;
                 * an update puts its files in place before its list): only what is new, changed or
                 * touched since is read -- a minute less on Windows, where every file opened is
                 * scanned. */
                if (had && strcmp(had->sha, f->sha) == 0 && listTime && st.st_mtime <= listTime)
                    f->need = 0;
                else if (sha_of_file(path, sha) == 0 && strcmp(sha, f->sha) == 0)
                    f->need = 0;
            }
            if (f->need) {              /* (downloaded before, a run that stopped: not again) */
                stage_path(path, sizeof path, f->sha);
                if (sha_of_file(path, sha) == 0 && strcmp(sha, f->sha) == 0)
                    f->need = 2;
            }
        }
        *percent = s_next.count ? (int32_t)((int64_t)D.at * 100 / s_next.count) : 100;
        snprintf(line, cap, "CHECKING THE FILES: %d OF %d", (int)D.at, (int)s_next.count);
        if (D.at < s_next.count)
            return 0;
        if (SDL_AtomicGet(&W.running))  /* (one cancelled before, still on its last file: wait for it) */
            return 0;
        memset(&W, 0, sizeof W);
        {
            /* Orders when the list says every packed size and pack.php is beside files/. */
            char url[400];
            int32_t n = 0, packed = pack_url(url, sizeof url);
            for (int32_t i = 0; i < s_next.count; i++)
                if (s_next.files[i].need == 1) {
                    n++;
                    packed = packed && s_next.files[i].gz > 0;
                }
            SDL_AtomicSet(&W.packed, packed);
            D.total = 0;
            for (int32_t i = 0; i < s_next.count; i++)
                if (s_next.files[i].need == 1)
                    D.total += worth(&s_next.files[i]);
            fprintf(stderr, "[update] %d files to download, %u.%u MB%s\n", (int)n, (unsigned)(D.total >> 20),
                    (unsigned)((D.total & 0xFFFFF) * 10 >> 20), packed ? " packed, in orders" : "");
        }
        SDL_AtomicSet(&W.running, 1);
        {
            SDL_Thread *t = SDL_CreateThread(download_main, "update", NULL);
            if (!t) {
                SDL_AtomicSet(&W.running, 0);
                snprintf(D.why, sizeof D.why, "THE DOWNLOAD COULD NOT START");
                return -1;
            }
            SDL_DetachThread(t);
        }
        D.phase = 1;
        return 0;
    }
    if (D.phase == 1) {
        uint32_t got = 0, all = 0;
        uint64_t have = W.bytes;
        Https_Progress(&got, &all);
        if (!SDL_AtomicGet(&W.done) && W.asked && W.askedRaw)   /* (the request being read, so far) */
            have += (uint64_t)(got < W.askedRaw ? got : W.askedRaw) * W.asked / W.askedRaw;
        *percent = D.total ? (int32_t)(have * 100 / D.total) : 100;
        if (*percent > 100)
            *percent = 100;
        snprintf(line, cap, "DOWNLOADING %u.%u OF %u.%u MB", (unsigned)(have >> 20), (unsigned)((have & 0xFFFFF) * 10 >> 20),
                 (unsigned)(D.total >> 20), (unsigned)((D.total & 0xFFFFF) * 10 >> 20));
        if (!SDL_AtomicGet(&W.done))
            return 0;
        if (SDL_AtomicGet(&W.failed)) {
            snprintf(D.why, sizeof D.why, "%s", W.why);
            return -1;
        }
        D.phase = 2;
        *percent = 100;
        snprintf(line, cap, "INSTALLING");
        return 0;
    }
    if (D.phase == 2) {
        /* Everything is down. The new list first (the new program finishes from it), then the
         * program and what it starts with; the rest is the new program's. */
        char path[1300];
        in_dir(path, sizeof path, PENDING_NAME);
        if (write_file(path, s_next.json, (size_t)s_next.jsonLen) != 0) {
            snprintf(D.why, sizeof D.why, "THE GAME'S FOLDER CANNOT BE WRITTEN");
            return -1;
        }
        for (int32_t i = 0; i < s_next.count; i++) {
            const UFile *f = &s_next.files[i];
            char from[1300];
            if (!f->first || f->need != 2)
                continue;
            stage_path(from, sizeof from, f->sha);
            if (put_in_place(f, from) != 0) {
                remove(path);           /* (not pending: the next start asks the server again) */
                snprintf(D.why, sizeof D.why, "THE PROGRAM COULD NOT BE REPLACED");
                return -1;
            }
            fprintf(stderr, "[update] %s: the new one in place\n", f->path);
        }
        D.phase = 3;
        *percent = 100;
        snprintf(line, cap, "DOWNLOADED. THE GAME STARTS AGAIN");
        return 1;
    }
    return 1;
}

/* The game's folder can be written (a copy installed for every user cannot be). */
static int32_t can_write(void)
{
    char path[1300];
    FILE *f;
    in_dir(path, sizeof path, STAGE_NAME ".w");
    f = fopen(path, "wb");
    if (!f)
        return 0;
    fclose(f);
    remove(path);
    return 1;
}

static void after_dialog(void)
{
    extern int16_t _shortFire;
    extern void InputSDL_ClearKeyState(void);
    _shortFire = 0;                     /* (the dialog's last press is not the menu's) */
    InputSDL_ClearKeyState();
}

void Update_MenuFrame(void)
{
    extern int32_t Menu_IsMainMenu(void);
    extern volatile uint16_t _gTextInputActive;
    extern void Platform_RequestQuit(void);
    static const char *const ask[] = { "UPDATE NOW", "LATER" };
    static const char *const ok[] = { "OK" };
    static int32_t busy;
    char text[640];
    if (!s_on || s_asked || busy || !SDL_AtomicGet(&s_found) || !Menu_IsMainMenu() || _gTextInputActive)
        return;
    s_asked = 1;
    busy = 1;
    if (!can_write()) {
        snprintf(text, sizeof text, "Version %s is available.|This copy cannot update itself: its folder cannot be written. "
                 "Install the new version with its setup.", shown_next());
        MenuDialog_Show(PROJECT_NAME_UPPER " UPDATE", text, ok, 1, 0);
        fprintf(stderr, "[update] %s cannot be written: the update is the setup's\n", s_dir);
    } else {
        snprintf(text, sizeof text, "Version %s is available.%s%s", shown_next(), s_next.notes[0] ? "|" : "", s_next.notes);
        if (MenuDialog_Show(PROJECT_NAME_UPPER " UPDATE", text, ask, 2, 0) == 0) {
            int32_t rc;
            memset(&D, 0, sizeof D);
            snprintf(text, sizeof text, "Version %s from the " PROJECT_NAME " server.", shown_next());
            rc = MenuDialog_Progress(PROJECT_NAME_UPPER " UPDATE", text, download_step, NULL);
            if (rc == 0 && D.phase == 1)
                SDL_AtomicSet(&W.cancel, 1);    /* (it ends after the file it is on; what is down is kept) */
            if (rc < 0) {
                snprintf(text, sizeof text, "The update could not be made.|%s.|Nothing was changed.", D.why[0] ? D.why : "IT FAILED");
                MenuDialog_Show(PROJECT_NAME_UPPER " UPDATE", text, ok, 1, 0);
            }
            if (rc > 0) {
                fprintf(stderr, "[update] downloaded: starting again to finish\n");
                if (!Main_Relaunch())
                    Platform_RequestQuit();     /* (the next start finishes it) */
            } else {
                s_asked = 0;                    /* (cancelled or failed: UPDATE NOW may be asked for again...) */
                SDL_AtomicSet(&s_found, 0);     /* (...but not by itself in this run) */
            }
        } else {
            fprintf(stderr, "[update] later\n");
        }
    }
    busy = 0;
    after_dialog();
}

/* ---- the new program's half --------------------------------------------------------------- */

static struct {
    int32_t phase;              /* 0 the files, 1 what is no longer the game's, 2 done */
    int32_t at, placed, removed;
    char    why[80];
} P;

static void remove_tree(const char *path)       /* (update.tmp/: a folder of files) */
{
    DIR *d = opendir(path);
    struct dirent *e;
    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        char sub[1400];
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
        remove(sub);
    }
    closedir(d);
    rmdir(path);
}

static int32_t finish_step(void *user, int32_t *percent, char *line, uint32_t cap)
{
    (void)user;
    if (P.phase == 0) {
        const uint32_t t0 = SDL_GetTicks();
        snprintf(line, cap, "INSTALLING");
        while (P.at < s_next.count && SDL_GetTicks() - t0 < 12) {
            const UFile *f = &s_next.files[P.at];
            char path[1300], from[1300], sha[65];
            struct stat st;
            in_dir(path, sizeof path, f->path);
            if (stat(path, &st) == 0 && (uint64_t)st.st_size == f->size && sha_of_file(path, sha) == 0 &&
                strcmp(sha, f->sha) == 0) {
                P.at++;
                continue;               /* (as the new list has it: the program itself, and what did not change) */
            }
            stage_path(from, sizeof from, f->sha);
            if (sha_of_file(from, sha) != 0 || strcmp(sha, f->sha) != 0) {
                /* (not among the downloads -- they were cleared, or the old program's list of
                 *  what to fetch was not this one's: fetched now, the frame held for it) */
                char url[400];
                HttpsReply r;
                snprintf(url, sizeof url, "%s%s", s_next.base, f->sha);
                fetch(url, &r);
                if (r.status == 200)
                    sha_of_data(r.body ? r.body : "", r.length, sha);
                if (r.status != 200 || strcmp(sha, f->sha) != 0 || write_file(from, r.body, r.length) != 0) {
                    fprintf(stderr, "[update] %s: missing from the downloads and not to be had (%d)\n", f->path, (int)r.status);
                    snprintf(P.why, sizeof P.why, r.status < 0 ? "NO CONNECTION TO THE SERVER" : "A FILE IS MISSING");
                    Https_Free(&r);
                    return -1;
                }
                Https_Free(&r);
            }
            if (put_in_place(f, from) != 0) {
                snprintf(P.why, sizeof P.why, "A FILE COULD NOT BE REPLACED");
                return -1;
            }
            P.placed++;
            P.at++;
        }
        *percent = s_next.count ? P.at * 95 / s_next.count : 95;
        if (P.at >= s_next.count)
            P.phase = 1;
        return 0;
    }
    if (P.phase == 1) {
        char path[1300], to[1300];
        /* What the list before had and this one has not: no longer the game's. */
        for (int32_t i = 0; i < s_have.count; i++)
            if (!list_find(&s_next, s_have.files[i].path)) {
                in_dir(path, sizeof path, s_have.files[i].path);
                if (remove(path) == 0)
                    P.removed++;
                for (char *slash; (slash = strrchr(path, '/')) != NULL && slash > path + strlen(s_dir);) {
                    *slash = '\0';
                    if (rmdir(path) != 0)   /* (its folder too, once it is empty) */
                        break;
                }
            }
        for (int32_t i = 0; i < s_next.count; i++) {
            snprintf(path, sizeof path, "%s/%s.old", s_dir, s_next.files[i].path);
            if (s_next.files[i].first)
                remove(path);           /* (the program before, if it has gone; else the next start's) */
        }
        in_dir(path, sizeof path, STAGE_NAME);
        remove_tree(path);
        in_dir(path, sizeof path, PENDING_NAME);
        in_dir(to, sizeof to, LIST_NAME);
        remove(to);
        if (rename(path, to) != 0) {
            snprintf(P.why, sizeof P.why, "THE LIST OF FILES COULD NOT BE WRITTEN");
            return -1;
        }
        fprintf(stderr, "[update] now %s (%.0f): %d files put in place, %d removed\n", s_next.version, s_next.serial,
                (int)P.placed, (int)P.removed);
        P.phase = 2;
        *percent = 100;
        snprintf(line, cap, "UPDATED TO VERSION %s", shown_next());
        return 1;
    }
    return 1;
}

int32_t Update_FinishPending(void)
{
    static const char *const ok[] = { "OK" };
    char text[400];
    int32_t rc;
    if (!s_on || !s_pending)
        return 0;
    s_pending = 0;
    memset(&P, 0, sizeof P);
    snprintf(text, sizeof text, "Version %s is being installed.", shown_next());
    rc = MenuDialog_Progress(PROJECT_NAME_UPPER " UPDATE", text, finish_step, NULL);
    if (rc == 0 && P.phase != 2) {
        /* (CANCEL: what is done is done, the rest at the next start) */
        fprintf(stderr, "[update] left unfinished: the next start goes on\n");
        after_dialog();
        return 0;
    }
    if (rc < 0) {
        snprintf(text, sizeof text, "The update could not be finished.|%s.|The next start tries again.",
                 P.why[0] ? P.why : "IT FAILED");
        MenuDialog_Show(PROJECT_NAME_UPPER " UPDATE", text, ok, 1, 0);
        after_dialog();
        return 0;
    }
    after_dialog();
    return Main_Relaunch() ? 1 : 0;     /* (again: every file it reads from here is the new version's) */
}

#else

void    Update_Start(int32_t quiet) { (void)quiet; }
int32_t Update_FinishPending(void) { return 0; }
void    Update_MenuFrame(void) {}

#endif
