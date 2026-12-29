/*
 * platform_ogxbox.c - the POSIX bits nxdk lacks, for the original Xbox build
 * (Makefile.ogxbox, branch ogxbox, experimental): opendir/readdir/closedir and
 * stat/mkdir on the Win32-style API nxdk provides. Declared in include/ogxbox/.
 * Compiles to nothing on every other target.
 */
#ifdef SWOS_OGXBOX_BUILD

#undef WriteFile             /* (swos_platform.h renames the game's) */
#undef fopen
#undef freopen
#undef remove
#undef rename
#undef strtod
#undef strtof
#undef strtold
#undef fread
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>
#include <direct.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <threads.h>
#include "ogxbox/dirent.h"
#include "ogxbox/sys/stat.h"
#include "ogxbox/utime.h"

struct ogx_dir {
    HANDLE h;
    WIN32_FIND_DATAA fd;
    int first;                  /* fd already holds the next entry */
    char pat[MAX_PATH];
    struct dirent ent;
};

/* ---- start-up I/O profile: calls and time per kind, logged with every
 * [startup] step (Ogx_IoReport), to see where a 60x slower start goes. */
enum { IO_FOPEN, IO_FREAD, IO_STAT, IO_DIR, IO_KINDS };
static const char *const kIoName[IO_KINDS] = { "fopen", "fread", "stat", "dir" };
static volatile LONG s_ioCalls[IO_KINDS];
static volatile LONGLONG s_ioTicks[IO_KINDS];
static volatile LONGLONG s_ioBytes;
static LONGLONG s_ioLast[IO_KINDS], s_ioLastCalls[IO_KINDS], s_ioLastBytes;

static LONGLONG io_now(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

static void io_add(int kind, LONGLONG t0)
{
    InterlockedIncrement(&s_ioCalls[kind]);
    __atomic_fetch_add(&s_ioTicks[kind], io_now() - t0, __ATOMIC_RELAXED);
}

void Ogx_IoReport(const char *what)
{
    /* (whole numbers only: nxdk's printf has no %f) */
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    const LONGLONG perMs = f.QuadPart / 1000 ? f.QuadPart / 1000 : 1;
    char line[256];
    int n = snprintf(line, sizeof line, "[ogxbox-io] %-16s", what);
    for (int k = 0; k < IO_KINDS; k++) {
        const LONGLONG c = s_ioCalls[k], t = s_ioTicks[k];
        n += snprintf(line + n, sizeof line - (size_t)n, " %s %ld/%ldms", kIoName[k],
                      (long)(c - s_ioLastCalls[k]), (long)((t - s_ioLast[k]) / perMs));
        s_ioLastCalls[k] = c;
        s_ioLast[k] = t;
    }
    snprintf(line + n, sizeof line - (size_t)n, " read %ldKB\n", (long)((s_ioBytes - s_ioLastBytes) / 1024));
    s_ioLastBytes = s_ioBytes;
    fputs(line, stderr);
}

size_t ogx_fread(void *buf, size_t size, size_t n, FILE *f)
{
    const LONGLONG t0 = io_now();
    const size_t got = fread(buf, size, n, f);
    io_add(IO_FREAD, t0);
    __atomic_fetch_add(&s_ioBytes, (LONGLONG)(got * size), __ATOMIC_RELAXED);
    return got;
}

/* "data/x/" -> "D:\data\x": backslashes, no trailing one (but "D:\"), and
 * a relative path anchored at D:, the XBE's folder -- nxdk has no working
 * directory, and a relative name is looked up in \?? and fails. "./" and a
 * lone "." are dropped. */
static size_t ogx_path_into(char *out, size_t cap, const char *in)
{
    size_t n = 0;
    if (!in)
        in = "";
    const int absolute = in[0] && in[1] == ':';
    if (!absolute) {
        while (in[0] == '.' && (in[1] == '/' || in[1] == '\\'))
            in += 2;
        if (in[0] == '.' && !in[1])
            in++;
        while (*in == '/' || *in == '\\')
            in++;
        if (cap > 3) {
            memcpy(out, "D:\\", 3);
            n = 3;
        }
    }
    for (; *in && n + 1 < cap; in++)
        out[n++] = *in == '/' ? '\\' : *in;
    while (n > 3 && out[n - 1] == '\\')
        n--;
    out[n] = 0;
    return n;
}

/* ---- the directory cache ----------------------------------------------
 * A lookup of a file that is not there costs ~4.5 ms on the Xbox's disk, and the
 * game asks for each of its files in every enabled mod's folder first: 1512 of the
 * 1576 opens while the competitions load came back empty (7 s). Each folder is
 * listed once instead, and "is it there?" answered from memory. Anything that
 * writes (a write-mode open, rename, remove, mkdir) forgets every listing. */
typedef struct {
    char *dir;                  /* "D:\data\x", lower case */
    int missing;                /* the folder itself is not there */
    int n;
    char **names;               /* lower case, sorted */
} DirCache;

static DirCache *s_dc;
static int s_dcN, s_dcCap;
static CRITICAL_SECTION s_dcLock;
static volatile LONG s_dcInit;

static void dc_lock(void)
{
    if (InterlockedCompareExchange(&s_dcInit, 1, 0) == 0) {
        InitializeCriticalSection(&s_dcLock);
        s_dcInit = 2;
    }
    while (s_dcInit != 2)
        Sleep(1);        /* (not 0: the one at it may be of a lower priority) */
    EnterCriticalSection(&s_dcLock);
}

static void dc_lower(char *p)
{
    for (; *p; p++)
        *p = (char)tolower((unsigned char)*p);
}

static int dc_cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void dc_clear(void)
{
    dc_lock();
    for (int i = 0; i < s_dcN; i++) {
        for (int k = 0; k < s_dc[i].n; k++)
            free(s_dc[i].names[k]);
        free(s_dc[i].names);
        free(s_dc[i].dir);
    }
    s_dcN = 0;
    LeaveCriticalSection(&s_dcLock);
}


/* The listing of `dir` (lower case), read on first use. Called under the lock. */
static DirCache *dc_get(const char *dir)
{
    for (int i = 0; i < s_dcN; i++)
        if (!strcmp(s_dc[i].dir, dir))
            return &s_dc[i];
    if (s_dcN == s_dcCap) {
        const int cap = s_dcCap ? s_dcCap * 2 : 64;
        DirCache *n = (DirCache *)realloc(s_dc, (size_t)cap * sizeof *n);
        if (!n)
            return NULL;
        s_dc = n;
        s_dcCap = cap;
    }
    DirCache *e = &s_dc[s_dcN];
    memset(e, 0, sizeof *e);
    e->dir = strdup(dir);
    if (!e->dir)
        return NULL;
    char pat[MAX_PATH];
    snprintf(pat, sizeof pat, "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    const LONGLONG t0 = io_now();
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        e->missing = 1;
    } else {
        int cap = 0;
        do {
            if (e->n == cap) {
                cap = cap ? cap * 2 : 32;
                char **nn = (char **)realloc(e->names, (size_t)cap * sizeof *nn);
                if (!nn)
                    break;
                e->names = nn;
            }
            char *name = strdup(fd.cFileName);
            if (!name)
                break;
            dc_lower(name);
            e->names[e->n++] = name;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
        if (e->n > 1)
            qsort(e->names, (size_t)e->n, sizeof *e->names, dc_cmp);
    }
    io_add(IO_DIR, t0);
    s_dcN++;
    return e;
}

/* 0 when `full` ("D:\a\b", from ogx_path_into) is certainly not there; 1 when it
 * is, or the cache cannot tell (then the real call decides). */
static int dc_maybe_exists(const char *full)
{
    const char *slash = strrchr(full, '\\');
    if (!slash || !slash[1] || slash - full < 2)
        return 1;
    char dir[MAX_PATH], name[MAX_PATH];
    const size_t dn = (size_t)(slash - full);
    if (dn >= sizeof dir || strlen(slash + 1) >= sizeof name)
        return 1;
    memcpy(dir, full, dn);
    dir[dn] = 0;
    if (dn == 2)                        /* "D:" -> the root "D:\" */
        strcpy(dir + 2, "\\"), dir[3] = 0;
    strcpy(name, slash + 1);
    dc_lower(dir);
    dc_lower(name);
    if (strchr(name, '*') || strchr(name, '?'))
        return 1;
    dc_lock();
    int r = 1;
    DirCache *e = dc_get(dn == 2 ? "d:" : dir);
    if (e) {
        const char *key = name;
        r = !e->missing && e->n && bsearch(&key, e->names, (size_t)e->n, sizeof *e->names, dc_cmp) != NULL;
    }
    LeaveCriticalSection(&s_dcLock);
    return r;
}

/* A read-only open ("r", "rb"): nothing is written, the cache stays good. */
static int mode_reads_only(const char *mode)
{
    return mode && mode[0] == 'r' && !strchr(mode, '+');
}

/* For call sites that take a name and return: one of 16 rotating buffers, so
 * two names in one call (rename) and the game's few threads do not collide. */
const char *ogx_path(const char *path)
{
    static char bufs[16][MAX_PATH];
    static volatile LONG next;
    char *b = bufs[(unsigned)InterlockedIncrement(&next) & 15];
    ogx_path_into(b, MAX_PATH, path);
    return b;
}

FILE *ogx_fopen(const char *path, const char *mode)
{
    char p[MAX_PATH];
    ogx_path_into(p, sizeof p, path);
    if (mode_reads_only(mode)) {
        if (!dc_maybe_exists(p)) {
            errno = ENOENT;
            return NULL;
        }
    } else {
        dc_clear();
    }
    const LONGLONG t0 = io_now();
    FILE *f = fopen(p, mode);
    io_add(IO_FOPEN, t0);
    /* PDCLib's own buffer is 1 KB, refilled by one kernel read each: 17 MB of
     * team JSON was 17,000 of them (15 s). 64 KB for a file that is read -- or written: each
     * kilobyte was a write of its own there, ~15 ms on the console's disk, and a highlight of
     * 2.7 MB stopped the game for a minute and a half. */
    if (f && !strchr(mode, '+'))
        setvbuf(f, NULL, _IOFBF, 64 * 1024);
    return f;
}

FILE *ogx_freopen(const char *path, const char *mode, FILE *f)
{
    char p[MAX_PATH];
    if (!path)
        return freopen(NULL, mode, f);
    ogx_path_into(p, sizeof p, path);
    if (!mode_reads_only(mode))
        dc_clear();
    return freopen(p, mode, f);
}

int ogx_remove(const char *path)
{
    char p[MAX_PATH];
    ogx_path_into(p, sizeof p, path);
    dc_clear();
    return remove(p);
}

/* SDL_RWFromFile's name (sdl_compat_ogxbox.h): a write forgets the listings too. */
const char *ogx_rw_path(const char *path, const char *mode)
{
    if (!mode_reads_only(mode))
        dc_clear();
    return ogx_path(path);
}

/* rename() as POSIX has it: an existing target is replaced. Not nxdk's MoveFileA: it
 * refuses an existing target (ReplaceIfExists FALSE) and, when it fails, leaves the
 * source open with DELETE access -- SWOS.ini's temp file then could neither be put in
 * place nor written again (EEXIST, then EBUSY on every later save). Here, the kernel's
 * rename with ReplaceIfExists, and the handle always closed. */
int ogx_rename(const char *from, const char *to)
{
    char a[MAX_PATH], b[MAX_PATH];
    ANSI_STRING path;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    FILE_RENAME_INFORMATION ri;
    HANDLE h;
    NTSTATUS st;

    ogx_path_into(a, sizeof a, from);
    ogx_path_into(b, sizeof b, to);
    dc_clear();
    RtlInitAnsiString(&path, a);
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE, ObDosDevicesDirectory(), NULL);
    st = NtOpenFile(&h, DELETE | SYNCHRONIZE, &oa, &io, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    FILE_SYNCHRONOUS_IO_NONALERT | FILE_OPEN_FOR_BACKUP_INTENT);
    if (!NT_SUCCESS(st)) {
        errno = ENOENT;
        return -1;
    }
    ri.ReplaceIfExists = TRUE;
    ri.RootDirectory = ObDosDevicesDirectory();
    RtlInitAnsiString(&ri.FileName, b);
    st = NtSetInformationFile(h, &io, &ri, sizeof ri, FileRenameInformation);
    NtClose(h);
    if (!NT_SUCCESS(st)) {
        errno = EACCES;
        return -1;
    }
    return 0;
}

DIR *opendir(const char *path)
{
    DIR *d = (DIR *)calloc(1, sizeof *d);
    if (!d)
        return NULL;
    size_t n = ogx_path_into(d->pat, sizeof d->pat - 3, path);
    if (n && d->pat[n - 1] != '\\')
        d->pat[n++] = '\\';
    d->pat[n++] = '*';
    d->pat[n] = 0;
    const LONGLONG t0 = io_now();
    d->h = FindFirstFileA(d->pat, &d->fd);
    io_add(IO_DIR, t0);
    if (d->h == INVALID_HANDLE_VALUE) {
        free(d);
        return NULL;
    }
    d->first = 1;
    return d;
}

struct dirent *readdir(DIR *d)
{
    if (!d)
        return NULL;
    if (!d->first) {
        const LONGLONG t0 = io_now();
        const BOOL more = FindNextFileA(d->h, &d->fd);
        io_add(IO_DIR, t0);
        if (!more)
            return NULL;
    }
    d->first = 0;
    strncpy(d->ent.d_name, d->fd.cFileName, sizeof d->ent.d_name - 1);
    d->ent.d_name[sizeof d->ent.d_name - 1] = 0;
    d->ent.d_type = (d->fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? DT_DIR : DT_REG;
    return &d->ent;
}

int closedir(DIR *d)
{
    if (!d)
        return -1;
    FindClose(d->h);
    free(d);
    return 0;
}

void rewinddir(DIR *d)
{
    if (!d)
        return;
    FindClose(d->h);
    d->h = FindFirstFileA(d->pat, &d->fd);
    d->first = d->h != INVALID_HANDLE_VALUE;
}

int ogx_stat(const char *path, struct stat *st)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    char p[MAX_PATH];
    ogx_path_into(p, sizeof p, path);
    if (!dc_maybe_exists(p))
        return -1;
    const LONGLONG t0 = io_now();
    const BOOL ok = GetFileAttributesExA(p, GetFileExInfoStandard, &a);
    io_add(IO_STAT, t0);
    if (!ok)
        return -1;
    const uint64_t t = ((uint64_t)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime;
    st->st_mode = (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? (S_IFDIR | 0755) : (S_IFREG | 0644);
    st->st_size = ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    st->st_mtime = t < 116444736000000000ULL ? 0 : (time_t)((t - 116444736000000000ULL) / 10000000ULL);
    return 0;
}

/* A file's date set (replay_files.c: a highlight written again keeps the date the lists sort by).
 * FATX keeps it to two seconds, as it gave it. */
int ogx_utime(const char *path, const struct utimbuf *t)
{
    char p[MAX_PATH];
    FILETIME ft;
    if (!t)
        return -1;
    ogx_path_into(p, sizeof p, path);
    const uint64_t v = (uint64_t)t->modtime * 10000000ULL + 116444736000000000ULL;
    ft.dwLowDateTime  = (DWORD)v;
    ft.dwHighDateTime = (DWORD)(v >> 32);
    HANDLE h = CreateFileA(p, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return -1;
    const BOOL ok = SetFileTime(h, NULL, NULL, &ft);
    CloseHandle(h);
    return ok ? 0 : -1;
}

int ogx_mkdir(const char *path, ...)
{
    char p[MAX_PATH];
    ogx_path_into(p, sizeof p, path);
    dc_clear();
    return (_mkdir)(p);     /* (nxdk's own: the name is a macro for this one) */
}

/* _mkdir's (include/sdl_compat_ogxbox.h) */
int ogx_mkdir1(const char *path)
{
    return ogx_mkdir(path);
}

/* (a directory goes only when it is empty, as POSIX has it) */
int ogx_rmdir(const char *path)
{
    char p[MAX_PATH];
    ogx_path_into(p, sizeof p, path);
    dc_clear();
    return RemoveDirectoryA(p) ? 0 : -1;
}

/* ---- C library functions nxdk's PDCLib/xboxrt lack -------------------- */

#include <stdio.h>
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>

double atof(const char *s)
{
    return ogx_strtod(s, NULL);
}

/* strtod: decimal (and inf/nan), what the game's JSON, ini and shader
 * parameters hold. Up to 19 significant digits exactly, then scaled by a
 * power of ten -- within an ulp or two, which nothing here needs closer. */
double ogx_strtod(const char *s, char **end)
{
    const char *p = s;
    while (isspace((unsigned char)*p))
        p++;
    int neg = 0;
    if (*p == '+' || *p == '-')
        neg = *p++ == '-';
    if ((p[0] | 32) == 'i' && (p[1] | 32) == 'n' && (p[2] | 32) == 'f') {
        p += 3;
        if (!strncasecmp(p, "inity", 5))
            p += 5;
        if (end) *end = (char *)p;
        return neg ? -HUGE_VAL : HUGE_VAL;
    }
    if ((p[0] | 32) == 'n' && (p[1] | 32) == 'a' && (p[2] | 32) == 'n') {
        if (end) *end = (char *)p + 3;
        return NAN;
    }
    uint64_t m = 0;
    int digits = 0, exp10 = 0, any = 0;
    for (; *p >= '0' && *p <= '9'; p++, any = 1) {
        if (digits < 19) { m = m * 10 + (uint64_t)(*p - '0'); if (m) digits++; }
        else exp10++;
    }
    if (*p == '.') {
        p++;
        for (; *p >= '0' && *p <= '9'; p++, any = 1) {
            if (digits < 19) { m = m * 10 + (uint64_t)(*p - '0'); if (m) digits++; exp10--; }
        }
    }
    if (!any) {
        if (end) *end = (char *)s;
        return 0.0;
    }
    if ((*p | 32) == 'e') {
        const char *q = p + 1;
        int eneg = 0, e = 0, edig = 0;
        if (*q == '+' || *q == '-')
            eneg = *q++ == '-';
        for (; *q >= '0' && *q <= '9'; q++, edig = 1)
            if (e < 10000) e = e * 10 + (*q - '0');
        if (edig) {
            exp10 += eneg ? -e : e;
            p = q;
        }
    }
    if (end) *end = (char *)p;
    double v = (double)m;
    if (exp10 < 0) {
        /* (two steps below 1e-308: the divisor alone would overflow) */
        if (exp10 < -300) { v /= 1e300; exp10 += 300; }
        v /= pow(10.0, -exp10);
    } else if (exp10 > 0) {
        v *= pow(10.0, exp10);
    }
    if (v == HUGE_VAL || (m && v == 0.0))
        errno = ERANGE;
    return neg ? -v : v;
}

float ogx_strtof(const char *s, char **end)
{
    return (float)ogx_strtod(s, end);
}

/* ---- math functions nxdk's PDCLib has only as assert(0) stubs ----------
 * (pdclib/platform/xbox/functions/math: cbrt, round, fmin, fmax, hypot,
 * remainder are the ones this game reaches). Each family whole -- double,
 * float, long double -- so the stub's object is never pulled in. */

double cbrt(double x)
{
    if (x == 0.0 || isnan(x) || isinf(x))
        return x;
    const double a = fabs(x);
    double y = pow(a, 1.0 / 3.0);
    y = y - (y * y * y - a) / (3.0 * y * y);        /* one Newton step: exact cubes come out exact */
    return x < 0 ? -y : y;
}
float cbrtf(float x) { return (float)cbrt(x); }
long double cbrtl(long double x) { return cbrt((double)x); }

double round(double x)
{
    if (isnan(x) || isinf(x))
        return x;
    const double a = fabs(x);
    double t = floor(a);
    if (a - t >= 0.5)
        t += 1.0;
    return x < 0 ? -t : t;
}
float roundf(float x) { return (float)round(x); }
long double roundl(long double x) { return round((double)x); }

double fmax(double a, double b) { return isnan(a) ? b : isnan(b) ? a : a > b ? a : b; }
float fmaxf(float a, float b) { return isnan(a) ? b : isnan(b) ? a : a > b ? a : b; }
long double fmaxl(long double a, long double b) { return fmax((double)a, (double)b); }
double fmin(double a, double b) { return isnan(a) ? b : isnan(b) ? a : a < b ? a : b; }
float fminf(float a, float b) { return isnan(a) ? b : isnan(b) ? a : a < b ? a : b; }
long double fminl(long double a, long double b) { return fmin((double)a, (double)b); }

double hypot(double x, double y)
{
    x = fabs(x);
    y = fabs(y);
    if (isinf(x) || isinf(y))
        return HUGE_VAL;
    const double big = x > y ? x : y, small = x > y ? y : x;
    if (big == 0.0)
        return 0.0;
    const double r = small / big;
    return big * sqrt(1.0 + r * r);
}
float hypotf(float x, float y) { return (float)hypot(x, y); }
long double hypotl(long double x, long double y) { return hypot((double)x, (double)y); }

/* IEEE remainder: x - n*y, n the nearest integer to x/y, ties to even. */
double remainder(double x, double y)
{
    if (isnan(x) || isnan(y) || isinf(x) || y == 0.0)
        return NAN;
    const double q = x / y;
    double n = floor(q);
    const double d = q - n;
    if (d > 0.5 || (d == 0.5 && fmod(n, 2.0) != 0.0))
        n += 1.0;
    return x - n * y;
}
float remainderf(float x, float y) { return (float)remainder(x, y); }
long double remainderl(long double x, long double y) { return remainder((double)x, (double)y); }

int strcasecmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        const int d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
        if (d || !*a)
            return d;
    }
}

int strncasecmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        const int d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
        if (d || !*a)
            return d;
    }
    return 0;
}

size_t strnlen(const char *s, size_t max)
{
    size_t n = 0;
    while (n < max && s[n])
        n++;
    return n;
}

/* stb_image's MSVC branch (nxdk's clang poses as MSVC). */
int fopen_s(FILE **f, const char *name, const char *mode)
{
    *f = ogx_fopen(name, mode);
    return *f ? 0 : (errno ? errno : ENOENT);
}

char *getcwd(char *buf, size_t size)
{
    return _getcwd(buf, size);
}

/* The environment: the box has none, so a test's switches (SWOS_KEY_SCRIPT, SWOS_ARGS ...) come
 * from a file beside the XBE, SWOS.env -- a NAME=value a line, '#' a comment. No file (every
 * player's box): nothing is set, as before. Read at the first question; linked from the game's
 * objects, this replaces the library's getenv (which has nothing to answer with). An emulator's
 * run needs no hands this way: the key script works the menus (xemu, 2026-12-07). */
char *getenv(const char *name)
{
    enum { kMax = 16 };
    static char *s_text, *s_name[kMax], *s_value[kMax];
    static int s_count = -1;
    if (s_count < 0) {
        s_count = 0;                    /* (first: the file's own opening may ask) */
        FILE *f = ogx_fopen("SWOS.env", "rb");
        if (f) {
            s_text = (char *)calloc(1, 4097);
            const size_t got = s_text ? fread(s_text, 1, 4096, f) : 0;
            fclose(f);
            for (char *p = s_text; p && p < s_text + got && *p && s_count < kMax; ) {
                char *eol = p + strcspn(p, "\r\n"), *eq;
                const int last = *eol == 0;
                *eol = 0;
                if (*p != '#' && (eq = strchr(p, '=')) != NULL) {
                    *eq = 0;
                    s_name[s_count] = p;
                    s_value[s_count++] = eq + 1;
                }
                if (last)
                    break;
                p = eol + 1;
            }
            fprintf(stderr, "[ogxbox] SWOS.env: %d test switches set\n", s_count);
        }
    }
    for (int i = 0; i < s_count; i++)
        if (!strcmp(s_name[i], name))
            return s_value[i];
    return NULL;
}

/* One process: the test harness's own switches have nothing to set. */
int getpid(void)
{
    return 1;
}

int _putenv(const char *s)
{
    (void)s;
    return 0;
}

int setenv(const char *name, const char *value, int overwrite)
{
    (void)name; (void)value; (void)overwrite;
    return 0;
}

/* The game's folder is where the XBE was started from: nxdk mounts it as D:. */
DWORD GetModuleFileNameA(HMODULE m, LPSTR out, DWORD cap)
{
    static const char self[] = "D:\\default.xbe";
    (void)m;
    if (!out || cap == 0)
        return 0;
    const DWORD n = (DWORD)(sizeof self - 1 < cap ? sizeof self - 1 : cap - 1);
    memcpy(out, self, n);
    out[n] = 0;
    return n;
}

/* ---- video ---------------------------------------------------------- */

#include <hal/video.h>

/* The mode every nxdk sample sets before SDL: 640x480, 32 bpp. 1 when set. */

/* ---- memcpy / memset / memmove -------------------------------------------
 * PDCLib's are a byte at a time, and nxdk builds with -fno-builtin, so every copy in
 * the game, in SDL and in the C library went through them: 3.9 ms for one 400 KB frame
 * into the GPU's write-combined memory (a tester's log, 2026-12-02), the presenter's
 * whole budget. These are the CPU's string instructions, a 32-bit word at a time;
 * defined here, the linker takes them before the library's. */
#undef memcpy
#undef memset
#undef memmove
void *memcpy(void *dst, const void *src, size_t n)
{
    void *ret = dst;
    size_t words = n >> 2, rest = n & 3;
    __asm__ volatile("rep movsl" : "+D"(dst), "+S"(src), "+c"(words) : : "memory");
    __asm__ volatile("rep movsb" : "+D"(dst), "+S"(src), "+c"(rest) : : "memory");
    return ret;
}

void *memset(void *dst, int c, size_t n)
{
    void *ret = dst;
    const uint32_t v = (uint8_t)c * 0x01010101u;
    size_t words = n >> 2, rest = n & 3;
    __asm__ volatile("rep stosl" : "+D"(dst), "+c"(words) : "a"(v) : "memory");
    __asm__ volatile("rep stosb" : "+D"(dst), "+c"(rest) : "a"(v) : "memory");
    return ret;
}

void *memmove(void *dst, const void *src, size_t n)
{
    if ((uintptr_t)dst - (uintptr_t)src >= n)       /* (no overlap with dst after src) */
        return memcpy(dst, src, n);
    /* backwards, a byte at a time from the end: the direction flag set for it only */
    void *d = (uint8_t *)dst + n - 1;
    const void *s = (const uint8_t *)src + n - 1;
    __asm__ volatile("std\n\trep movsb\n\tcld" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return dst;
}

/* ---- watchdog: the Xbox's hangs leave a log cut short --------------------
 * FATX commits a file's size lazily: switched off after a hang, SWOS.log lost its
 * last lines -- exactly the ones that say where it stopped. A thread writes the
 * (buffered) log out and flushes it every second, and when something stops it writes down
 * where: no picture for 3 s (the presenter's stage, the GPU and pbkit's flip queue), smooth
 * motion's thread not past a blank for 3 s, or the game not making a frame for 5 s (a load
 * does that too). It runs above everything else: smooth motion's thread runs high, and stuck
 * in one of its waits it let nothing else run -- the log just stopped (2026-12-03). The report
 * goes to SWOS_hang.log first, written straight to the disk: the game may hold the log's lock
 * where it stopped. */
extern volatile const char *g_ogxPresentStage;
volatile const char        *g_ogxGameStage = "none yet";   /* (set where the game's frame goes: menu_system.c) */
volatile const char        *g_ogxTimerStage = "none yet";  /* (the 50/60 Hz timer thread's: platform_sdl.c) */
extern volatile LONG        g_ogxPresents;
volatile const char        *g_ogxStartStage;              /* (the start's, before any picture: main.c) */
extern volatile const char *g_ogxSmoothStage;
extern volatile long        g_ogxSmoothBeat;
extern volatile long        g_ogxSmoothSleepMs;
int Ogx_GpuBusy(void);
int Ogx_HangState(char *buf, int size);
uint32_t Platform_FrameSerial(void);

static void flush_stream(FILE *f)
{
    IO_STATUS_BLOCK io;
    HANDLE h = *(HANDLE *)f;        /* (PDCLib's FILE: the OS handle comes first) */
    if (h && h != INVALID_HANDLE_VALUE)
        NtFlushBuffersFile(h, &io);
}

/* What a log has waiting, onto the disk, without holding the log's lock meanwhile: PDCLib's fflush
 * keeps it for the whole write, and the game's next line waited for the disk -- frames of 50 to
 * 70 ms in an online match (2026-12-13). The stream gets the spare buffer, its own is written. */
static void write_out(FILE *f, char **spare)
{
    char *full;
    size_t n, done = 0;
    if (!*spare && !(*spare = (char *)malloc(f->bufsize)))
        return;
    mtx_lock(&f->mtx);
    n = f->bufidx;
    if (n && (f->status & _PDCLIB_FWRITE)) {
        full = f->buffer;
        f->buffer = *spare;
        f->bufidx = 0;
        f->pos.offset += n;
        *spare = full;
    } else {
        n = 0;
    }
    mtx_unlock(&f->mtx);
    while (done < n) {
        DWORD w = 0;
        if (!WriteFile(*(HANDLE *)f, *spare + done, (DWORD)(n - done), &w, NULL) || !w)
            break;
        done += w;
    }
    if (n)
        flush_stream(f);
}

/* Where every thread stands: the return addresses on its stack, innermost first (an address
 * after a CALL in the game's code; a few are old ones, left there) -- against bin-ogxbox/main.map
 * they name the functions, scripts/ogxbox_hang.py does it. Read while the threads are stopped in
 * a hang anyway; this one runs above them all. */
static int stack_line(char *buf, int size, const KTHREAD *t)
{
    const uint32_t *sect = *(const uint32_t *const *)0x10120;   /* (the XBE's first section: .text) */
    const uint32_t lo = sect[1], hi = lo + sect[2];
    int n = snprintf(buf, (size_t)size, "[ogxbox-watchdog] thread %p state %d prio %d wait %d:", (const void *)t,
                     (int)t->State, (int)t->Priority, (int)t->WaitReason), found = 0;
    const uint32_t *p = (const uint32_t *)t->KernelStack, *end = (const uint32_t *)t->StackBase;
    for (; p < end && found < 28 && n < size - 12; p++) {
        if (*p < lo + 8 || *p >= hi)
            continue;
        const uint8_t *c = (const uint8_t *)*p;
        if (c[-5] == 0xE8 || c[-6] == 0xFF || c[-3] == 0xFF || c[-2] == 0xFF) {
            n += snprintf(buf + n, (size_t)(size - n), " %lx", (unsigned long)*p);
            found++;
        }
    }
    n += snprintf(buf + n, (size_t)(size - n), "\n");
    return n;
}

/* ---- who interrupts the processor ----
 * The game froze in a menu with every thread ready to run and none running (2026-12-13): the
 * time went to interrupts, but whose? Each device's interrupt routine is counted: the kernel
 * calls it through its KINTERRUPT, which the processor's interrupt table points into
 * (DispatchCode), so one place does for nxdk's USB, sound and network and for pbkit. */
enum { IRQS = 4 };
static const struct { int irq; const char *name; } k_irqs[IRQS] = { { 1, "usb" }, { 3, "gpu" }, { 4, "network" }, { 6, "sound" } };
typedef BOOLEAN (__stdcall *IsrFn)(PKINTERRUPT, PVOID);
static IsrFn         s_isr[IRQS];
static volatile LONG s_irqCount[IRQS];
static LONG          s_irqSeen[IRQS], s_irqLast[IRQS], s_irqMost[IRQS];     /* (the watchdog's: in the last second, the most) */
#define COUNTED(i) static BOOLEAN __stdcall isr_##i(PKINTERRUPT k, PVOID c) { s_irqCount[i]++; return s_isr[i](k, c); }
COUNTED(0) COUNTED(1) COUNTED(2) COUNTED(3)
static const IsrFn k_counted[IRQS] = { isr_0, isr_1, isr_2, isr_3 };

/* (once a second: the network's comes late) */
static void count_interrupts(void)
{
    const uint32_t *sect = *(const uint32_t *const *)0x10120;   /* (the XBE's first section: .text) */
    struct __attribute__((packed)) { uint16_t limit; uint32_t base; } idt;
    __asm__ volatile("sidt %0" : "=m"(idt));
    for (int i = 0; i < IRQS; i++) {
        const LONG n = s_irqCount[i];
        s_irqLast[i] = n - s_irqSeen[i];
        s_irqSeen[i] = n;
        if (s_irqLast[i] > s_irqMost[i])
            s_irqMost[i] = s_irqLast[i];
        if (s_isr[i])
            continue;
        KIRQL irql;
        const ULONG vector = HalGetInterruptVector((ULONG)k_irqs[i].irq, &irql);
        if (vector * 8 + 7 > idt.limit)
            continue;
        const uint16_t *gate = (const uint16_t *)(idt.base + vector * 8);
        const uint32_t code = gate[0] | (uint32_t)gate[3] << 16;
        KINTERRUPT *k = CONTAINING_RECORD((ULONG *)code, KINTERRUPT, DispatchCode);
        if (code < 0x10000 || !MmIsAddressValid(k) || !MmIsAddressValid((char *)(k + 1) - 1) || !k->Connected ||
            (uint32_t)k->ServiceRoutine < sect[1] || (uint32_t)k->ServiceRoutine >= sect[1] + sect[2])
            continue;                       /* (not connected yet, or not the game's) */
        s_isr[i] = (IsrFn)k->ServiceRoutine;
        k->ServiceRoutine = (PVOID)k_counted[i];
        fprintf(stderr, "[ogxbox-irq] %s counted\n", k_irqs[i].name);
    }
}

static int interrupt_line(char *buf, int size)
{
#define REG(a) ((unsigned long)*(volatile uint32_t *)(a))
    int n = snprintf(buf, (size_t)size, "[ogxbox-irq] interrupts in the last second (the most in one):");
    for (int i = 0; i < IRQS; i++)
        n += snprintf(buf + n, (size_t)(size - n), " %s %ld (%ld)%s", k_irqs[i].name, (long)s_irqLast[i],
                      (long)s_irqMost[i], s_isr[i] ? "" : " not counted");
    n += snprintf(buf + n, (size_t)(size - n),
                  "; usb status %08lx enabled %08lx ports %08lx %08lx %08lx %08lx; gpu %08lx graph %08lx fifo %08lx; network %08lx\n",
                  REG(0xFED0000C), REG(0xFED00010), REG(0xFED00054), REG(0xFED00058), REG(0xFED0005C), REG(0xFED00060),
                  REG(0xFD000100), REG(0xFD400100), REG(0xFD002100), REG(0xFEF00000));
#undef REG
    return n < size ? n : size - 1;
}

/* A USB device that did not answer (third_party/usb_ogxbox). */
void Ogx_UsbNote(const char *where, int port, int result, unsigned status, int tries)
{
    fprintf(stderr, "[ogxbox-usb] hub %s port %d: no answer from the device (%d, port status %08x), try %d%s\n",
            where, port, result, status, tries, tries >= 3 ? ": left alone until it is pulled out" : "");
}

static void hang_report(const char *what, int secs)
{
    static HANDLE file = INVALID_HANDLE_VALUE;
    static char irqs[480];
    char buf[800], st[320];
    Ogx_HangState(st, sizeof st);
    int n = snprintf(buf, sizeof buf,
                     "[ogxbox-watchdog] %s for %d s: the game at \"%s\", the timer at \"%s\"; presenter at \"%s\", %ld presents; smooth thread at \"%s\" "
                     "(a sleep of %ld ms), %ld blanks; the game's frame %lu; %s\n",
                     what, secs, (const char *)g_ogxGameStage, (const char *)g_ogxTimerStage, (const char *)g_ogxPresentStage, (long)g_ogxPresents, (const char *)g_ogxSmoothStage,
                     (long)g_ogxSmoothSleepMs, (long)g_ogxSmoothBeat, (unsigned long)Platform_FrameSerial(), st);
    if (n < 0)
        return;
    if (n >= (int)sizeof buf)
        n = (int)sizeof buf - 1;
    if (file == INVALID_HANDLE_VALUE)
        file = CreateFileA("D:\\SWOS_hang.log",       /* (D: the XBE's folder; a bare name opened nothing) */ GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        IO_STATUS_BLOCK io;
        DWORD wrote = 0;
        WriteFile(file, buf, (DWORD)n, &wrote, NULL);
        WriteFile(file, irqs, (DWORD)interrupt_line(irqs, sizeof irqs), &wrote, NULL);
        const PKTHREAD self = KeGetCurrentThread();
        const LIST_ENTRY *head = &self->ApcState.Process->ThreadListHead;
        int left = 24;
        for (const LIST_ENTRY *e = head->Flink; e != head && left--; e = e->Flink) {
            const KTHREAD *t = CONTAINING_RECORD(e, KTHREAD, ThreadListEntry);
            static char line[420];
            if (t == self)
                continue;
            WriteFile(file, line, (DWORD)stack_line(line, sizeof line, t), &wrote, NULL);
        }
        NtFlushBuffersFile(file, &io);
    }
    fputs(buf, stderr);             /* (the log as well, if the game does not hold it) */
    fputs(irqs, stderr);
}

static DWORD WINAPI watchdog(LPVOID arg)
{
    LONG seen = -1;
    long beatSeen = -1;
    uint32_t frameSeen = 0;
    int still = 0, beatStill = 0, frameStill = 0, startStill = 0;
    const char *startSeen = NULL;
    (void)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    for (;;) {
        Sleep(1000);
        count_interrupts();
        const LONG n = g_ogxPresents;
        /* Before the first picture nothing below counts: a start that stood still in the USB
         * devices' init left a log that just ended (2026-12-12). */
        const char *st = n > 0 ? NULL : (const char *)g_ogxStartStage;
        if (st != startSeen) {
            if (startStill >= 4)
                fprintf(stderr, "[ogxbox-watchdog] the start goes on after %d s at \"%s\"\n", startStill, startSeen);
            startSeen = st;
            startStill = 0;
        } else if (st && (++startStill == 4 || startStill == 8 || startStill == 20)) {
            char what[96];
            snprintf(what, sizeof what, "the start at \"%s\"", st);
            hang_report(what, startStill);
        }
        if (n != seen) {
            if (still >= 3)
                fprintf(stderr, "[ogxbox-watchdog] pictures again after %d s\n", still);
            seen = n;
            still = 0;
        } else if (n > 0 && (++still == 3 || still == 10)) {
            hang_report("no picture", still);
        }
        const long b = g_ogxSmoothBeat;
        if (b != beatSeen) {
            if (beatStill >= 3)
                fprintf(stderr, "[ogxbox-watchdog] smooth thread going again after %d s\n", beatStill);
            beatSeen = b;
            beatStill = 0;
        } else if (b > 0 && (++beatStill == 3 || beatStill == 10)) {
            hang_report("smooth thread past no blank", beatStill);
        }
        const uint32_t f = Platform_FrameSerial();
        if (f != frameSeen) {
            if (frameStill >= 5)
                fprintf(stderr, "[ogxbox-watchdog] the game's frames again after %d s\n", frameStill);
            frameSeen = f;
            frameStill = 0;
        } else if (f > 0 && (++frameStill == 5 || frameStill == 15)) {
            hang_report("no frame from the game", frameStill);
        }
        {   /* (both buffered: main.c) */
            static char *spareErr, *spareOut;
            write_out(stderr, &spareErr);
            write_out(stdout, &spareOut);
        }
    }
    return 0;
}

/* ---- crash log: an exception's where, before the box stops ----------------
 * A crash left a log that just ends (a tester, 1080i, 2026-12-02). An SEH frame on main()'s
 * stack (main.c) writes the exception, its address and the registers -- the address against
 * bin-ogxbox/main.map names the function -- and the memory left, then lets it go on as
 * before. */
#include <excpt.h>
void Ogx_LogMemory(const char *when);
static EXCEPTION_DISPOSITION __cdecl crash_log(PEXCEPTION_RECORD r, void *frame, PCONTEXT c, void *dispatcher)
{
    static int once;
    (void)frame; (void)dispatcher;
    if (!once++ && r) {
        fprintf(stderr, "[ogxbox-crash] exception 0x%08lx at 0x%08lx", (unsigned long)r->ExceptionCode,
                (unsigned long)r->ExceptionAddress);
        if (r->NumberParameters >= 2)
            fprintf(stderr, " (%s 0x%08lx)", r->ExceptionInformation[0] ? "writing" : "reading",
                    (unsigned long)r->ExceptionInformation[1]);
        if (c) {
            fprintf(stderr, "; eip %08lx esp %08lx ebp %08lx eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx",
                    (unsigned long)c->Eip, (unsigned long)c->Esp, (unsigned long)c->Ebp, (unsigned long)c->Eax,
                    (unsigned long)c->Ebx, (unsigned long)c->Ecx, (unsigned long)c->Edx, (unsigned long)c->Esi,
                    (unsigned long)c->Edi);
            const DWORD *sp = (const DWORD *)c->Esp;     /* (return addresses are in here) */
            fprintf(stderr, "\n[ogxbox-crash] stack:");
            for (int i = 0; i < 32; i++)
                fprintf(stderr, " %08lx", (unsigned long)sp[i]);
        }
        fprintf(stderr, "\n[ogxbox-crash] presenter at \"%s\", smooth thread at \"%s\" (thread %lu crashed)\n",
                (const char *)g_ogxPresentStage, (const char *)g_ogxSmoothStage, (unsigned long)GetCurrentThreadId());
        Ogx_LogMemory("at the crash");
        fflush(stderr);
        flush_stream(stderr);
    }
    return ExceptionContinueSearch;
}

/* `frame`: two pointers on main()'s stack, alive as long as the game. */
void Ogx_CrashLogInstall(void *frame)
{
    void **f = (void **)frame;
    f[1] = (void *)crash_log;
    __asm__ volatile("movl %%fs:0, %%eax\n\tmovl %%eax, (%0)\n\tmovl %0, %%fs:0" : : "r"(f) : "eax", "memory");
}

/* ---- starting again: a setting the start reads (RESOLUTION) --------------
 * Main_Relaunch (main.c): this .xbe launched again, as the dashboard does -- the box reboots
 * into it quickly. The launch data says so to the new run, which skips the intro. */
#include <hal/xbox.h>
#include <hal/audio.h>
static const char k_relaunchTag[] = "OpenSWOS: started again";
#define OGX_LAUNCH_PAGE 0x1000          /* (nxdk's hal/xbox.c LaunchDataPageSize) */

int Ogx_WasRelaunched(void)
{
    unsigned long type = 0;
    const unsigned char *data = NULL;
    return XGetLaunchInfo(&type, &data) == 0 && type == LDT_TITLE && data &&
           memcmp(data, k_relaunchTag, sizeof k_relaunchTag) == 0;
}

/* The last before a reboot: what would go on into it is stopped, each said in the log (a black
 * screen after "quit to the dashboard" left nothing to tell where it was). */
static void stop_devices(void)
{
    extern void OgxNet_Stop(void), Ogx_PresentStop(void), OgxUsb_Stop(void);
    OgxUsb_Stop();
    fprintf(stderr, "[ogxbox] the USB controller has stopped\n");
    fflush(stderr);
    OgxNet_Stop();
    fprintf(stderr, "[ogxbox] the network has stopped\n");
    fflush(stderr);
    Ogx_PresentStop();
    fprintf(stderr, "[ogxbox] the graphics have stopped: reboot\n");
    fflush(stderr);
    flush_stream(stderr);
}

int Ogx_Relaunch(void)
{
    /* (XeImageFileName: \Device\Harddisk0\PartitionN\...\default.xbe; a launch path wants
     *  the last backslash as ';') */
    if (!XeImageFileName->Buffer || !XeImageFileName->Length || XeImageFileName->Length >= sizeof LaunchDataPage->Header.szLaunchPath)
        return 0;
    if (!LaunchDataPage && !(LaunchDataPage = MmAllocateContiguousMemory(OGX_LAUNCH_PAGE)))
        return 0;
    PLAUNCH_DATA_PAGE page = LaunchDataPage;
    MmPersistContiguousMemory(page, OGX_LAUNCH_PAGE, TRUE);
    memset(page, 0, OGX_LAUNCH_PAGE);
    page->Header.dwLaunchDataType = LDT_TITLE;
    page->Header.dwTitleId = CURRENT_XBE_HEADER->CertificateHeader->TitleID;
    memcpy(page->Header.szLaunchPath, XeImageFileName->Buffer, XeImageFileName->Length);
    page->Header.szLaunchPath[XeImageFileName->Length] = 0;
    char *slash = strrchr(page->Header.szLaunchPath, '\\');
    if (!slash)
        return 0;
    *slash = ';';
    memcpy(page->LaunchData, k_relaunchTag, sizeof k_relaunchTag);
    /* (the sound chip stopped first: left running, it played its last buffer over and over
     *  through the reboot) */
    XAudioPause();
    fprintf(stderr, "[ogxbox] starting again: %s\n", page->Header.szLaunchPath);
    fflush(stdout);
    fflush(stderr);
    flush_stream(stderr);
    stop_devices();
    HalReturnToFirmware(HalQuickRebootRoutine);
    return 0;
}

/* QUIT TO DASHBOARD (main.c, once the settings are written): straight to the dashboard, the
 * way a title leaves -- the launch data says "dashboard". Not through SDL's teardown and a return
 * from main first: the box reboots anyway, and leaving that way ended on a black screen. */
void Ogx_QuitToDashboard(void)
{
    XAudioPause();                      /* (as for starting again: no last buffer looping) */
    fprintf(stderr, "[ogxbox] quit to the dashboard\n");
    fflush(stdout);
    fflush(stderr);
    flush_stream(stderr);
    stop_devices();
    XLaunchXBE(NULL);
    HalReturnToFirmware(HalQuickRebootRoutine);     /* (XLaunchXBE does not come back) */
}

void Ogx_WatchdogStart(void)
{
    HANDLE t = CreateThread(NULL, 0, watchdog, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
}

/* The TV mode: 640x480 at the dashboard's rate. Not 720x480: pbkit sizes its buffers by the
 * tile pitch (3072 bytes a row) but draws with the 720 pixels' 2880, and the GPU stopped on
 * a "zeta buffer limit error" (a tester, 2026-12-02); nxdk's mode table has no 576-line,
 * 720p or 1080i mode at all. The display's shape (4:3, or 16:9 with the dashboard's
 * widescreen) is what the presenter fits the picture to. */
static int s_daW = 4, s_daH = 3;

void Ogx_DisplayAspect(int *w, int *h) { *w = s_daW; *h = s_daH; }

/* The whole-times picture's lines (game_loop.c, [video] match_view=320x240): 240 -- 2x in
 * 480, 3x in 720 -- or 270 in 1080i, 4x. */
int Ogx_VideoHeight(void) { return XVideoGetMode().height; }

/* The TV pixels the TV hides at each edge, this mode's ([video] xbox_screen_<mode>): what is left is
 * the picture's room. It moves there and, as many whole times as before, gets narrower (or shorter)
 * by what it loses -- never stretched, every pixel still k TV pixels. */
static int s_cut[3][4];
static int mode_index(void)
{
    const int h = XVideoGetMode().height;
    return h >= 1080 ? 2 : h >= 720 ? 1 : 0;
}
void Ogx_SetScreenCuts(const int cut[3][4]) { memcpy(s_cut, cut, sizeof s_cut); }
int Ogx_ScreenModeIndex(void) { return mode_index(); }

static int base240(void) { return XVideoGetMode().height == 1080 ? 270 : 240; }

/* Its multiple: 2 in 480, 3 in 720p, 4 in 1080i (TV pixels a pixel of the whole-times picture). */
int Ogx_View240Multiple(void) { return XVideoGetMode().height / base240(); }

/* The room on a sw x sh back buffer. */
void Ogx_ScreenArea(int sw, int sh, int *x, int *y, int *w, int *h)
{
    const int *c = s_cut[mode_index()];
    *x = c[0];
    *y = c[1];
    *w = sw - c[0] - c[2];
    *h = sh - c[1] - c[3];
    if (*w < sw / 2) { *x = 0; *w = sw; }
    if (*h < sh / 2) { *y = 0; *h = sh; }
}

/* How far it is moved (SCREEN POSITION): right / down positive, in TV pixels. */
void Ogx_ScreenShift(int *x, int *y)
{
    const int *c = s_cut[mode_index()];
    *x = c[0] - c[2];
    *y = c[1] - c[3];
}

/* Its lines: as many whole ones as the room takes, k TV lines each. */
int Ogx_View240Height(void)
{
    const int *c = s_cut[mode_index()];
    const int k = Ogx_View240Multiple(), room = XVideoGetMode().height - c[1] - c[3];
    const int lines = room / k;
    return lines < base240() / 2 ? base240() : lines < base240() ? lines : base240();
}

/* PICTURE SHAPE 4:3 ([video] resolution 4:3, or widescreen=false; main.c, settings_menus.c): the
 * picture stays 4:3 on a 16:9 TV too, with a border either side. */
static int s_originalShape;
void Ogx_SetOriginalShape(int on) { s_originalShape = on; }

/* Its width: square pixels on this display -- 320 on 4:3, 426 on 16:9 (720p: exactly 3x,
 * 1278x720), 480 in 1080i (4x, 1920x1080); with ORIGINAL 4:3 whatever the TV (320, 360 in
 * 1080i). */
int Ogx_View240Width(void)
{
    const VIDEO_MODE m = XVideoGetMode();
    const int *c = s_cut[mode_index()];
    const int room = m.width - c[0] - c[2];
    int w = base240() * s_daW / s_daH;                 /* (the whole screen's, in square pixels) */
    const int k = Ogx_View240Multiple();
    if (room >= m.width / 2) {                          /* (what the TV shows of it) */
        if (w * k <= m.width) {                         /* (k TV pixels a pixel: as many as fit) */
            if (room / k < w)
                w = room / k;
        } else
            w = w * room / m.width;                     /* (480 on a 16:9 TV: not whole times anyway) */
    }
    if (s_originalShape && w > base240() * 4 / 3)
        w = base240() * 4 / 3;
    return w & ~1;
}

void Ogx_LogMemory(const char *when)
{
    MM_STATISTICS ms;
    ms.Length = sizeof ms;
    if (NT_SUCCESS(MmQueryStatistics(&ms)))
        fprintf(stderr, "[ogxbox] memory %s: %lu KB free\n", when, (unsigned long)ms.AvailablePages * 4);
}

/* malloc's side of it: what is in use, what it holds without use (holes: too small, or between
 * blocks in use), after giving back what it can. */
struct mallinfo { size_t arena, ordblks, smblks, hblks, hblkhd, usmblks, fsmblks, uordblks, fordblks, keepcost; };
struct mallinfo dlmallinfo(void);
int dlmalloc_trim(size_t pad);

void Ogx_LogHeap(const char *when)
{
    dlmalloc_trim(0);
    const struct mallinfo m = dlmallinfo();
    fprintf(stderr, "[ogxbox] malloc %s: %lu KB in use, %lu KB held free in %lu pieces\n", when,
            (unsigned long)(m.uordblks / 1024), (unsigned long)(m.fordblks / 1024), (unsigned long)m.ordblks);
    Ogx_LogMemory(when);
}

/* 640x480 after all (Ogx_PresentInit, when the presenter does not fit in a bigger mode). */
int Ogx_VideoFallback480(void)
{
    const DWORD av = XVideoGetEncoderSettings();
    s_daW = 4; s_daH = 3;
    if (av & VIDEO_WIDESCREEN) { s_daW = 16; s_daH = 9; }
    fprintf(stderr, "[ogxbox] back to 640x480\n");
    return XVideoSetMode(640, 480, 32, REFRESH_DEFAULT) ? 1 : 0;
}

/* The box's video standard (the dashboard's AV settings, bits 8-15: 1 NTSC-M, 2 NTSC-J, 3 PAL) and
 * the TV mode it is in, for VIDEO OPTIONS' MONITOR: "NTSC-M 720P 16:9". */
void Ogx_TvDesc(char *out, int size)
{
    const DWORD av = XVideoGetEncoderSettings();
    const unsigned standard = (unsigned)(av & 0xFF00) >> 8;
    const VIDEO_MODE m = XVideoGetMode();
    const char *std = standard == 1 ? "NTSC-M" : standard == 2 ? "NTSC-J" : standard == 3 ? "PAL" : "?";
    char mode[16];
    if (m.height >= 1080)     snprintf(mode, sizeof mode, "1080I");
    else if (m.height >= 720) snprintf(mode, sizeof mode, "720P");
    else snprintf(mode, sizeof mode, "%d%s", m.height, m.refresh == 50 ? " 50HZ" : (av & VIDEO_MODE_480P) ? "P" : "I");
    snprintf(out, (size_t)size, "%s %s %d:%d", std, mode, s_daW, s_daH);
}

/* The TV mode ([video] xbox_resolution, `want`: 0 auto, 480, 720, 1080), if the dashboard
 * allows it (component cable, NTSC, the mode ticked), else the next lower. Auto: 720p --
 * 240 lines exactly three times, always 16:9 with square pixels. 1080i: 270 lines four
 * times, two frame buffers and no depth buffer (third_party/pbkit_ogxbox). Else 640x480
 * (480p, 480i, PAL60, PAL 50 letterboxed). */
int Ogx_SetVideoMode(int want)
{
    const DWORD av = XVideoGetEncoderSettings();
    const int hdtv = (av & VIDEO_ADAPTER_MASK) == AV_PACK_HDTV;
    int ok = 0;
    if (!want)
        want = 720;
    if (want >= 1080 && hdtv && (av & VIDEO_MODE_1080I) && XVideoSetMode(1920, 1080, 32, REFRESH_DEFAULT)) {
        ok = 1;
        s_daW = 16; s_daH = 9;
    }
    if (!ok && want >= 720 && hdtv && (av & VIDEO_MODE_720P) && XVideoSetMode(1280, 720, 32, REFRESH_DEFAULT)) {
        ok = 1;
        s_daW = 16; s_daH = 9;
    }
    if (!ok) {
        if (av & VIDEO_WIDESCREEN) { s_daW = 16; s_daH = 9; }
        ok = XVideoSetMode(640, 480, 32, REFRESH_DEFAULT);
    }
    const VIDEO_MODE vm = XVideoGetMode();
    {   /* (bits 8-15 the standard: the 60 Hz bit alone is no PAL60 -- an NTSC box has it too) */
        const unsigned standard = (unsigned)(av & 0xFF00) >> 8;
        fprintf(stderr, "[ogxbox] dashboard AV settings 0x%08lx: %s%s%s%s%s%s%s; video mode %dx%d at %d Hz, display %d:%d\n",
                (unsigned long)av, standard == 1 ? "NTSC-M" : standard == 2 ? "NTSC-J" : standard == 3 ? "PAL" : "standard ?",
                av & VIDEO_MODE_480P ? " 480p" : "", av & VIDEO_MODE_720P ? " 720p" : "",
                av & VIDEO_MODE_1080I ? " 1080i" : "", av & VIDEO_WIDESCREEN ? " widescreen" : "",
                av & VIDEO_LETTERBOX ? " letterbox" : "", standard == 3 && (av & VIDEO_60Hz) ? " PAL60" : "",
                vm.width, vm.height, vm.refresh, s_daW, s_daH);
    }
    {
        MM_STATISTICS ms;
        ms.Length = sizeof ms;
        if (NT_SUCCESS(MmQueryStatistics(&ms)))
            fprintf(stderr, "[ogxbox] memory: %lu of %lu pages free (4 KB each)\n",
                    (unsigned long)ms.AvailablePages, (unsigned long)ms.TotalPhysicalPages);
    }
    return ok ? 1 : 0;
}

/* localtime: nxdk's returns NULL, always -- and miniz (a replay's zip after an online match)
 * dates every file with it and reads the NULL: the crash on the way back to the lobby
 * (2026-12-05). This one is gmtime moved by the dashboard's time zone (XC_TIMEZONE_BIAS:
 * minutes to add to local time for UTC). Summer time is not added: the dashboard keeps its
 * rule as a date pattern, and nothing here needs local time to the hour. Linked from the
 * game's objects, it replaces the library's. */
#include <time.h>
struct tm *localtime(const time_t *t)
{
    static LONG s_bias;
    static int s_read;
    if (!s_read) {
        ULONG type, got = 0;
        LONG bias = 0;
        if (NT_SUCCESS(ExQueryNonVolatileSetting(XC_TIMEZONE_BIAS, &type, &bias, sizeof bias, &got)))
            s_bias = bias;
        s_read = 1;
    }
    if (!t)
        return NULL;
    const time_t local = *t - (time_t)s_bias * 60;
    return gmtime(&local);
}

#endif /* SWOS_OGXBOX_BUILD */
